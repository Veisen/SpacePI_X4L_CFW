import json
import logging
import math
import queue
import threading
import time
import urllib.request


_SHARED_POLL_LOCK = threading.Lock()
_SHARED_STATUS_CACHE = {}  # url -> (timestamp, data)


def _fetch_shared_status(status_url, max_age):
    """Share /api/status responses across L/R zones to reduce load on ESP32."""
    now = time.monotonic()
    with _SHARED_POLL_LOCK:
        cached = _SHARED_STATUS_CACHE.get(status_url)
        if cached is not None and (now - cached[0]) < max_age:
            return cached[1]
    with urllib.request.urlopen(status_url, timeout=3.0) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    with _SHARED_POLL_LOCK:
        _SHARED_STATUS_CACHE[status_url] = (time.monotonic(), data)
    return data


class _DryerTimePin:
    """Virtuální output_pin pro Mainsail slider (v hodinách)."""
    def __init__(self, heater):
        self.heater = heater

    def get_status(self, eventtime):
        return {"value": self.heater.get_time_slider_value()}


class _DryerHumiditySensor:
    def __init__(self, heater):
        self.heater = heater

    def get_status(self, eventtime):
        with self.heater._lock:
            return {
                "temperature": self.heater.temp,
                "humidity": self.heater.rh,
            }


class HttpDryerHeater:
    def __init__(self, config):
        self.printer = config.get_printer()
        self.full_name = config.get_name()              # napr. "http_dryer dryer_l"
        self.short_name = self.full_name.split()[-1]    # napr. "dryer_l"

        self.url = config.get("url", "http://filament-dryer.local").rstrip("/")
        self.zone = config.getint("zone", 0, minval=0, maxval=1)
        self.default_minutes = config.getint("default_minutes", 360, minval=1, maxval=1440)
        self.max_hours = config.getfloat("max_hours", 12.0, minval=1.0, maxval=24.0)
        self.poll_interval = config.getfloat("poll_interval", 2.0, minval=1.0)
        self.min_temp = config.getfloat("min_temp", 0.0)
        self.max_temp = config.getfloat("max_temp", 70.0)
        self.rh_finish = bool(config.getint("rh_finish", 1, minval=0, maxval=1)) if hasattr(config, "getint") else True
        self.rh_target = config.getfloat("rh_target", 20.0)
        self.continuous = bool(config.getint("continuous", 0, minval=0, maxval=1)) if hasattr(config, "getint") else False
        if not math.isfinite(self.min_temp) or not math.isfinite(self.max_temp):
            raise config.error("min_temp and max_temp must be finite")
        if self.min_temp > self.max_temp:
            raise config.error("min_temp must be <= max_temp")
        if not math.isfinite(self.rh_target) or self.rh_target < 5.0 or self.rh_target > 60.0:
            raise config.error("rh_target must be between 5.0 and 60.0")

        self.minutes = self.default_minutes
        self.temp = 0.0
        self.rh = 0.0
        self.target = 0.0
        self.power = 0.0
        self.ptc = False
        self.fan = False
        self.ntc_c = None
        self.phase = "IDLE"
        self.source = "PRESET"
        self.continuous = False
        self.auto = False
        self.auto_rh = 25.0
        self.auto_t = 60.0
        self._live_rh_finish = self.rh_finish
        self._live_rh_target = self.rh_target
        self.fault = 0
        self.fault_str = "NONE"
        self.gd32_online = False
        self.standby = False
        self.remaining_s = 0
        self._lock = threading.Lock()
        self._poll_enabled = threading.Event()
        self._stop_event = threading.Event()
        self._cmd_queue = queue.Queue()
        self._last_success_time = None
        self._optimistic_until = 0.0

        # 1) Registrace jako heater_generic -> Mainsail zobrazí i editovatelné pole cílové teploty
        self.heater_section = f"heater_generic {self.short_name}"
        pheaters = self.printer.load_object(config, "heaters")
        if self.short_name in pheaters.heaters:
            raise config.error("Heater %s already registered" % (self.short_name,))
        pheaters.heaters[self.short_name] = self
        if self.heater_section not in pheaters.available_heaters:
            pheaters.available_heaters.append(self.heater_section)
        if hasattr(pheaters, "available_sensors") and self.heater_section not in pheaters.available_sensors:
            pheaters.available_sensors.append(self.heater_section)
        self.printer.add_object(self.full_name, self)
        self.printer.add_object(self.heater_section, self)

        # Mainsail attaches the AHT20 humidity value to the matching heater row.
        self.printer.add_object(
            "aht2x {}".format(self.short_name),
            _DryerHumiditySensor(self),
        )

        # 2) Virtuální output_pin -> slider v panelu Různé (Miscellaneous)
        self.pin_name = f"{self.short_name}_time"
        self.pin_section = f"output_pin {self.pin_name}"
        self.printer.add_object(self.pin_section, _DryerTimePin(self))
        self._register_pin_config()

        # 3) G-code příkazy (SET_PIN volá přímo slider z Mainsailu)
        gcode = self.printer.lookup_object("gcode")
        gcode.register_mux_command(
            "SET_PIN",
            "PIN",
            self.pin_name,
            self.cmd_SET_PIN,
            desc="Nastavi cas suseni ze slideru (hodiny)",
        )
        gcode.register_mux_command(
            "SET_DRYER_TIME",
            "HEATER",
            self.short_name,
            self.cmd_SET_DRYER_TIME,
            desc="Nastavi cas suseni v minutach",
        )
        gcode.register_mux_command(
            "SET_HEATER_TEMPERATURE",
            "HEATER",
            self.short_name,
            self.cmd_SET_HEATER_TEMPERATURE,
            desc="Sets a heater temperature",
        )

        self.printer.register_event_handler("klippy:ready", self._on_ready)
        self.printer.register_event_handler("klippy:disconnect", self._on_disconnect)
        threading.Thread(target=self._poll_loop, daemon=True).start()
        threading.Thread(target=self._cmd_loop, daemon=True).start()

    def _register_pin_config(self):
        # Klipper rebuilds status_settings from access_tracking during startup,
        # so writing only status_settings in __init__ gets wiped before ready.
        configfile = self.printer.lookup_object("configfile")
        if hasattr(configfile, "access_tracking"):
            configfile.access_tracking[(self.pin_section, "pwm")] = True
            configfile.access_tracking[(self.pin_section, "scale")] = float(self.max_hours)
            configfile.access_tracking[(self.heater_section, "min_temp")] = float(self.min_temp)
            configfile.access_tracking[(self.heater_section, "max_temp")] = float(self.max_temp)
        if hasattr(configfile, "status_settings"):
            configfile.status_settings[self.pin_section] = {
                "pwm": True,
                "scale": float(self.max_hours),
            }
            configfile.status_settings[self.heater_section] = {
                "min_temp": float(self.min_temp),
                "max_temp": float(self.max_temp),
            }
        if hasattr(configfile, "status_raw_config"):
            configfile.status_raw_config[self.pin_section] = {
                "pwm": "True",
                "scale": str(self.max_hours),
            }
            configfile.status_raw_config[self.heater_section] = {
                "min_temp": str(self.min_temp),
                "max_temp": str(self.max_temp),
            }

    def _on_ready(self):
        self._register_pin_config()
        self._poll_enabled.set()

    def _on_disconnect(self):
        self._poll_enabled.clear()
        self._stop_event.set()
        self._cmd_queue.put(None)

    def _apply_status_payload(self, data, now=None):
        if now is None:
            now = time.monotonic()
        z = data["zones"][self.zone]
        gd32_online = bool(data.get("online", True))
        with self._lock:
            temp_raw = z.get("temp_c")
            rh_raw = z.get("rh_pct")
            ntc_raw = z.get("ntc_c")
            self.temp = float(temp_raw) if temp_raw is not None else self.temp
            self.rh = float(rh_raw) if rh_raw is not None else self.rh
            self.ntc_c = float(ntc_raw) if isinstance(ntc_raw, (int, float)) else None
            self.fan = bool(z.get("fan", False))
            self.phase = str(z.get("phase", "IDLE"))
            self.source = str(z.get("source", "PRESET"))
            self.continuous = bool(z.get("continuous", False))
            self.fault = int(z.get("fault", 0))
            self.fault_str = str(z.get("fault_str", "NONE"))
            self.gd32_online = gd32_online
            self.standby = bool(data.get("standby", False))
            self.fw_ver = str(data.get("fw_ver", ""))
            self.update_avail = bool(data.get("update_avail", False))
            self.latest_ver = str(data.get("latest_ver", ""))
            self.auto = bool(z.get("auto", False))
            auto_rh_raw = z.get("auto_rh")
            auto_t_raw = z.get("auto_t")
            if isinstance(auto_rh_raw, (int, float)):
                self.auto_rh = float(auto_rh_raw)
            if isinstance(auto_t_raw, (int, float)):
                self.auto_t = float(auto_t_raw)
            if "rh_finish" in z:
                self._live_rh_finish = bool(z.get("rh_finish", False))
            live_rh_target = z.get("rh_target")
            if isinstance(live_rh_target, (int, float)):
                self._live_rh_target = float(live_rh_target)

            keep_optimistic = now < self._optimistic_until and self.fault == 0
            if not keep_optimistic:
                active = bool(z.get("active")) and gd32_online
                ptc_on = bool(z.get("ptc", False)) and gd32_online
                self.target = float(z.get("target_c", 0.0)) if active else 0.0
                self.ptc = ptc_on
                self.power = 1.0 if ptc_on else 0.0
                self.remaining_s = int(z.get("remaining_s", 0)) if active else 0
            self._last_success_time = now

    def _poll_loop(self):
        status_url = f"{self.url}/api/status"
        cache_age = max(0.5, self.poll_interval * 0.5)
        while not self._stop_event.is_set():
            if not self._poll_enabled.wait(timeout=1.0):
                continue
            if self._stop_event.is_set():
                break
            try:
                data = _fetch_shared_status(status_url, cache_age)
                self._apply_status_payload(data)
            except Exception as exc:
                logging.debug("http_dryer %s poll error: %s", self.short_name, exc)
            self._stop_event.wait(timeout=self.poll_interval)

    def _cmd_loop(self):
        """Serialize POST commands so rapid slider changes stay in order."""
        while not self._stop_event.is_set():
            path = self._cmd_queue.get()
            if path is None:
                break
            try:
                req = urllib.request.Request(f"{self.url}{path}", method="POST")
                with urllib.request.urlopen(req, timeout=4.0) as resp:
                    body = resp.read().decode("utf-8")
                    if body:
                        try:
                            data = json.loads(body)
                            with self._lock:
                                self._optimistic_until = 0.0
                            self._apply_status_payload(data)
                        except ValueError:
                            pass
            except Exception as exc:
                logging.warning("http_dryer %s POST %s failed: %s", self.short_name, path, exc)

    def _build_set_path(self, target, mins):
        path = f"/api/set?zone={self.zone}&target={target:.1f}&minutes={mins}&fan=1&source=manual"
        if getattr(self, "rh_finish", True):
            rh_t = float(getattr(self, "rh_target", 20.0))
            path += f"&rh_finish=1&rh_target={rh_t:.1f}"
        else:
            path += "&rh_finish=0"
        if getattr(self, "continuous", False):
            path += "&continuous=1"
        return path

    def _post_async(self, path):
        self._cmd_queue.put(path)

    def _apply_minutes(self, mins):
        mins = max(0, min(1440, int(mins)))
        with self._lock:
            self.minutes = mins
            active_target = self.target
            if mins <= 0:
                self.target = 0.0
                self.ptc = False
                self.power = 0.0
                self.remaining_s = 0
                self._optimistic_until = time.monotonic() + 3.0
            elif active_target >= 1.0:
                self.remaining_s = mins * 60
                self._optimistic_until = time.monotonic() + 3.0

        if mins <= 0:
            if active_target >= 1.0:
                self._post_async(f"/api/stop?zone={self.zone}")
        elif active_target >= 1.0:
            self._post_async(self._build_set_path(active_target, mins))

    def cmd_SET_PIN(self, gcmd):
        hours = gcmd.get_float("VALUE", minval=0.0, maxval=self.max_hours)
        if not math.isfinite(hours):
            raise gcmd.error("VALUE must be finite")
        mins = int(round(hours * 60.0))
        self._apply_minutes(mins)

    def cmd_SET_DRYER_TIME(self, gcmd):
        mins = gcmd.get_int("MINUTES", self.default_minutes, minval=0, maxval=1440)
        self._apply_minutes(mins)

    def cmd_SET_HEATER_TEMPERATURE(self, gcmd):
        temp = gcmd.get_float("TARGET", 0.0)
        if not math.isfinite(temp):
            raise gcmd.error("TARGET must be finite")
        self.set_temp(temp)

    def get_time_slider_value(self):
        max_s = self.max_hours * 3600.0
        with self._lock:
            if self.target > 0.0 and self.remaining_s > 0:
                sec = float(self.remaining_s)
            else:
                sec = float(self.minutes * 60)
        return round(max(0.0, min(1.0, sec / max_s)), 4)

    def set_temp(self, degrees):
        deg = float(degrees)
        if not math.isfinite(deg):
            raise ValueError("Target temperature must be finite")
        # Firmware treats targets < 1.0 C as STOP.
        if deg < 1.0:
            with self._lock:
                self.target = 0.0
                self.ptc = False
                self.power = 0.0
                self.remaining_s = 0
                self._optimistic_until = time.monotonic() + 3.0
            self._post_async(f"/api/stop?zone={self.zone}")
        else:
            deg = max(max(1.0, self.min_temp), min(self.max_temp, deg))
            with self._lock:
                self.target = deg
                if self.minutes <= 0:
                    self.minutes = self.default_minutes
                mins = self.minutes
                self.remaining_s = mins * 60
                self._optimistic_until = time.monotonic() + 3.0
            self._post_async(self._build_set_path(deg, mins))

    def get_temp(self, eventtime):
        with self._lock:
            return self.temp, self.target

    def check_busy(self, eventtime):
        return False

    def get_status(self, eventtime):
        now = time.monotonic()
        with self._lock:
            age = (
                None
                if self._last_success_time is None
                else max(0.0, now - self._last_success_time)
            )
            gd32_online = getattr(self, "gd32_online", True)
            http_fresh = age is not None and age <= max(5.0, self.poll_interval * 3)
            return {
                "temperature": round(self.temp, 2),
                "target": round(self.target, 2),
                "power": self.power,
                "ptc": bool(getattr(self, "ptc", self.power > 0.0)),
                "humidity": round(self.rh, 1),
                "minutes": self.minutes,
                "remaining_s": self.remaining_s,
                "fan": bool(getattr(self, "fan", False)),
                "ntc_c": getattr(self, "ntc_c", None),
                "phase": getattr(self, "phase", "IDLE"),
                "source": getattr(self, "source", "PRESET"),
                "continuous": bool(getattr(self, "continuous", False)),
                "rh_finish": bool(getattr(self, "_live_rh_finish", getattr(self, "rh_finish", False))),
                "rh_target": round(float(getattr(self, "_live_rh_target", getattr(self, "rh_target", 20.0))), 1),
                "auto": bool(getattr(self, "auto", False)),
                "auto_rh": round(float(getattr(self, "auto_rh", 25.0)), 1),
                "auto_t": round(float(getattr(self, "auto_t", 60.0)), 1),
                "fault": int(getattr(self, "fault", 0)),
                "fault_str": getattr(self, "fault_str", "NONE"),
                "online": http_fresh and gd32_online,
                "standby": bool(getattr(self, "standby", False)),
                "fw_ver": str(getattr(self, "fw_ver", "")),
                "update_avail": bool(getattr(self, "update_avail", False)),
                "latest_ver": str(getattr(self, "latest_ver", "")),
                "status_age_s": None if age is None else round(age, 1),
            }


def load_config_prefix(config):
    return HttpDryerHeater(config)
