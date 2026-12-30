import json
import logging
import threading
import time
import urllib.request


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

        self.minutes = self.default_minutes
        self.temp = 0.0
        self.rh = 0.0
        self.target = 0.0
        self.power = 0.0
        self.remaining_s = 0
        self._lock = threading.Lock()
        self._poll_enabled = threading.Event()
        self._last_success_time = None

        # 1) Registrace do Klipper heaters -> panel Teploty v Mainsailu
        pheaters = self.printer.load_object(config, "heaters")
        if self.short_name in pheaters.heaters:
            raise config.error("Heater %s already registered" % (self.short_name,))
        pheaters.heaters[self.short_name] = self
        pheaters.available_heaters.append(self.full_name)
        pheaters.register_sensor(config, self)

        # Mainsail attaches the AHT20 humidity value to the matching heater row.
        self.printer.add_object(
            "aht2x {}".format(self.short_name),
            _DryerHumiditySensor(self),
        )

        # 2) Virtuální output_pin -> slider v panelu Různé (Miscellaneous)
        self.pin_name = f"{self.short_name}_time"
        pin_section = f"output_pin {self.pin_name}"
        self.printer.add_object(pin_section, _DryerTimePin(self))

        configfile = self.printer.lookup_object("configfile")
        configfile.status_settings[pin_section] = {
            "pwm": True,
            "scale": float(self.max_hours),
        }
        configfile.status_raw_config[pin_section] = {
            "pwm": "True",
            "scale": str(self.max_hours),
        }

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

        self.printer.register_event_handler("klippy:ready", self._on_ready)
        self.printer.register_event_handler("klippy:disconnect", self._on_disconnect)
        threading.Thread(target=self._poll_loop, daemon=True).start()

    def _on_ready(self):
        self._poll_enabled.set()

    def _on_disconnect(self):
        self._poll_enabled.clear()

    def _poll_loop(self):
        status_url = f"{self.url}/api/status"
        while True:
            if not self._poll_enabled.wait(timeout=1.0):
                continue
            try:
                with urllib.request.urlopen(status_url, timeout=3.0) as resp:
                    data = json.loads(resp.read().decode("utf-8"))
                    z = data["zones"][self.zone]
                    with self._lock:
                        self.temp = float(z.get("temp_c", 0.0))
                        self.rh = float(z.get("rh_pct", 0.0))
                        active = bool(z.get("active"))
                        self.target = float(z.get("target_c", 0.0)) if active else 0.0
                        self.power = 1.0 if z.get("ptc") else 0.0
                        self.remaining_s = int(z.get("remaining_s", 0)) if active else 0
                        self._last_success_time = time.monotonic()
            except Exception as exc:
                logging.debug("http_dryer %s poll error: %s", self.short_name, exc)
            time.sleep(self.poll_interval)

    def _post_async(self, path):
        def worker():
            try:
                req = urllib.request.Request(f"{self.url}{path}", method="POST")
                with urllib.request.urlopen(req, timeout=4.0):
                    pass
            except Exception as exc:
                logging.warning("http_dryer %s POST %s failed: %s", self.short_name, path, exc)
        threading.Thread(target=worker, daemon=True).start()

    def _apply_minutes(self, mins):
        with self._lock:
            self.minutes = mins
            active_target = self.target
            if mins <= 0:
                self.target = 0.0
                self.remaining_s = 0
            elif active_target > 0.0:
                self.remaining_s = mins * 60

        if mins <= 0:
            if active_target > 0.0:
                self._post_async(f"/api/stop?zone={self.zone}")
        elif active_target > 0.0:
            self._post_async(
                f"/api/set?zone={self.zone}&target={active_target:.1f}&minutes={mins}&fan=1"
            )

    def cmd_SET_PIN(self, gcmd):
        hours = gcmd.get_float("VALUE", minval=0.0, maxval=self.max_hours)
        mins = int(round(hours * 60.0))
        self._apply_minutes(mins)

    def cmd_SET_DRYER_TIME(self, gcmd):
        mins = gcmd.get_int("MINUTES", self.default_minutes, minval=0, maxval=1440)
        self._apply_minutes(mins)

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
        if deg <= 0.0:
            with self._lock:
                self.target = 0.0
                self.remaining_s = 0
            self._post_async(f"/api/stop?zone={self.zone}")
        else:
            deg = max(self.min_temp, min(self.max_temp, deg))
            with self._lock:
                self.target = deg
                if self.minutes <= 0:
                    self.minutes = self.default_minutes
                mins = self.minutes
                self.remaining_s = mins * 60
            self._post_async(
                f"/api/set?zone={self.zone}&target={deg:.1f}&minutes={mins}&fan=1"
            )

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
            return {
                "temperature": round(self.temp, 2),
                "target": round(self.target, 2),
                "power": self.power,
                "humidity": round(self.rh, 1),
                "minutes": self.minutes,
                "remaining_s": self.remaining_s,
                "online": age is not None and age <= max(5.0, self.poll_interval * 3),
                "status_age_s": None if age is None else round(age, 1),
            }


def load_config_prefix(config):
    return HttpDryerHeater(config)