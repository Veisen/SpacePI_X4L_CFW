import re
import threading
import unittest
from pathlib import Path
from unittest.mock import patch

from klipper.dryer import FilamentDryer
from klipper.http_dryer import HttpDryerHeater, _DryerHumiditySensor


class _Server:
    def __init__(self):
        self.remote_methods = {}

    def register_remote_method(self, name, method):
        self.remote_methods[name] = method

    def error(self, message):
        return ValueError(message)

    def lookup_component(self, name):
        return self.http_client


class _Config:
    def __init__(self):
        self.server = _Server()

    def get_server(self):
        return self.server

    def get(self, name, default):
        return default

    def getfloat(self, name, default, minval=None):
        return default


class _KlipperConfig:
    def __init__(self, printer):
        self.printer = printer

    def get_printer(self):
        return self.printer

    def get_name(self):
        return "http_dryer dryer_l"

    def get(self, name, default):
        return default

    def getint(self, name, default, minval=None, maxval=None):
        return default

    def getfloat(self, name, default, minval=None, maxval=None):
        return default

    def error(self, message):
        return ValueError(message)


class KlipperMoonrakerIntegrationTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.config = _Config()
        self.dryer = FilamentDryer(self.config)
        self._post = self.dryer._post
        self.requests = []

        async def capture_post(path, timeout=None):
            self.requests.append(path)

        self.dryer._post = capture_post

    async def test_auto_remote_method_is_registered_and_calls_firmware_api(self):
        self.assertIn("dryer_auto", self.config.server.remote_methods)
        await self.dryer.dryer_auto(
            zone="R", enable=0, rh=80, target=100, minutes=900
        )
        self.assertEqual(
            self.requests,
            ["/api/auto?enable=0&rh=60.0&target=90.0&minutes=720&zone=1"],
        )

    async def test_invalid_zone_does_not_fall_back_to_both_chambers(self):
        with self.assertRaisesRegex(ValueError, "expected L, R, or ALL"):
            await self.dryer.dryer_stop(zone="typo")
        self.assertEqual(self.requests, [])

    async def test_http_request_failure_propagates_to_remote_macro(self):
        class OfflineClient:
            async def request(self, **kwargs):
                raise RuntimeError("device is unreachable")

        self.config.server.http_client = OfflineClient()
        with self.assertRaisesRegex(RuntimeError, "device is unreachable"):
            await self._post("/api/set")

    async def test_http_error_status_propagates_to_remote_macro(self):
        class ErrorResponse:
            status_code = 400

            def has_error(self):
                return True

        class ErrorClient:
            async def request(self, **kwargs):
                return ErrorResponse()

        self.config.server.http_client = ErrorClient()
        with self.assertRaisesRegex(ValueError, "HTTP 400"):
            await self._post("/api/set")

    async def test_config_sections_and_remote_methods_are_consistent(self):
        config = Path("klipper/dryer.cfg").read_text(encoding="utf-8")
        for line in config.splitlines():
            if line.lstrip().startswith("["):
                self.assertEqual(line, line.lstrip())

        macro_methods = set(
            re.findall(r'action_call_remote_method\("([^"]+)"', config)
        )
        self.assertTrue(macro_methods)
        self.assertLessEqual(macro_methods, self.config.server.remote_methods.keys())

    async def test_existing_heater_is_not_silently_overwritten(self):
        class Printer:
            def load_object(self, config, name):
                return type(
                    "Heaters",
                    (),
                    {"heaters": {"dryer_l": object()}},
                )()

        with self.assertRaisesRegex(ValueError, "already registered"):
            HttpDryerHeater(_KlipperConfig(Printer()))

    async def test_dryer_start_rejects_non_finite_values_and_forwards_rh_finish(self):
        with self.assertRaisesRegex(ValueError, "finite"):
            await self.dryer.dryer_start(zone="L", target=float("nan"))
        with self.assertRaisesRegex(ValueError, "finite"):
            await self.dryer.dryer_auto(zone="L", rh=float("inf"))
        await self.dryer.dryer_start(
            zone="R", target=85, minutes=180, fan=1, rh_finish=1, rh_target=18.5
        )
        self.assertEqual(
            self.requests,
            ["/api/set?target=85.0&minutes=180&fan=1&rh_finish=1&rh_target=18.5&zone=1"],
        )
        await self.dryer.dryer_start(
            zone="L", target=60, minutes=120, source="print", continuous=1
        )
        self.assertEqual(
            self.requests[-1],
            "/api/set?target=60.0&minutes=120&fan=1&rh_finish=0&continuous=1&source=print&zone=0",
        )
        with self.assertRaisesRegex(ValueError, "source"):
            await self.dryer.dryer_start(zone="L", target=60, source="bogus")

    async def test_dryer_standby_remote_method(self):
        self.assertIn("dryer_standby", self.config.server.remote_methods)
        await self.dryer.dryer_standby(enable=1)
        await self.dryer.dryer_standby(enable=0)
        self.assertEqual(
            self.requests,
            ["/api/standby?enable=1", "/api/standby?enable=0"],
        )

    async def test_dryer_update_remote_method(self):
        self.assertIn("dryer_update", self.config.server.remote_methods)
        await self.dryer.dryer_update()
        self.assertEqual(self.requests, ["/api/update_install"])


class HttpDryerStatusTests(unittest.TestCase):
    def test_status_reports_unknown_freshness_and_detects_stale_data(self):
        heater = HttpDryerHeater.__new__(HttpDryerHeater)
        heater._lock = threading.Lock()
        heater.poll_interval = 2.0
        heater._last_success_time = None
        heater.temp = 0.0
        heater.target = 0.0
        heater.power = 0.0
        heater.rh = 0.0
        heater.minutes = 360
        heater.remaining_s = 0

        with patch("klipper.http_dryer.time.monotonic", return_value=100.0):
            status = heater.get_status(100.0)
        self.assertFalse(status["online"])
        self.assertIsNone(status["status_age_s"])

        heater._last_success_time = 95.0
        with patch("klipper.http_dryer.time.monotonic", return_value=100.0):
            status = heater.get_status(100.0)
        self.assertTrue(status["online"])
        self.assertEqual(status["status_age_s"], 5.0)

        heater._last_success_time = 93.0
        with patch("klipper.http_dryer.time.monotonic", return_value=100.0):
            status = heater.get_status(100.0)
        self.assertFalse(status["online"])
        self.assertEqual(status["status_age_s"], 7.0)

    def test_humidity_sensor_reports_chamber_temperature_and_humidity(self):
        heater = type("Heater", (), {})()
        heater._lock = threading.Lock()
        heater.temp = 46.25
        heater.rh = 21.7

        sensor = _DryerHumiditySensor(heater)
        self.assertEqual(
            sensor.get_status(0.0),
            {"temperature": 46.25, "humidity": 21.7},
        )

    def test_set_temp_rejects_nan_and_stops_below_one_degree(self):
        heater = HttpDryerHeater.__new__(HttpDryerHeater)
        heater._lock = threading.Lock()
        heater.zone = 0
        heater.min_temp = 0.0
        heater.max_temp = 70.0
        heater.default_minutes = 360
        heater.minutes = 360
        heater.target = 60.0
        heater.power = 1.0
        heater.remaining_s = 3600
        heater._optimistic_until = 0.0
        posted = []
        heater._post_async = posted.append

        with self.assertRaisesRegex(ValueError, "finite"):
            heater.set_temp(float("nan"))
        heater.set_temp(0.5)
        self.assertEqual(heater.target, 0.0)
        self.assertEqual(heater.power, 0.0)
        self.assertEqual(posted, ["/api/stop?zone=0"])

    def test_payload_respects_gd32_online_fault_and_optimistic_window(self):
        heater = HttpDryerHeater.__new__(HttpDryerHeater)
        heater._lock = threading.Lock()
        heater.zone = 0
        heater.poll_interval = 2.0
        heater.temp = 0.0
        heater.rh = 0.0
        heater.target = 60.0
        heater.power = 0.0
        heater.remaining_s = 7200
        heater.minutes = 120
        heater._last_success_time = None
        heater._optimistic_until = 105.0

        stale = {
            "online": True,
            "zones": [
                {
                    "active": False,
                    "temp_c": 24.5,
                    "rh_pct": 40.0,
                    "target_c": 0.0,
                    "ptc": False,
                    "fan": False,
                    "ntc_c": 25.0,
                    "phase": "IDLE",
                    "fault": 0,
                    "fault_str": "NONE",
                    "remaining_s": 0,
                }
            ],
        }
        heater._apply_status_payload(stale, now=100.0)
        self.assertEqual(heater.target, 60.0)

        offline_fault = {
            "online": False,
            "zones": [
                {
                    "active": True,
                    "temp_c": 66.0,
                    "rh_pct": 22.0,
                    "target_c": 60.0,
                    "ptc": True,
                    "fan": True,
                    "ntc_c": 88.0,
                    "phase": "DRYING",
                    "fault": 3,
                    "fault_str": "OVERTEMP",
                    "remaining_s": 1000,
                }
            ],
        }
        heater._apply_status_payload(offline_fault, now=101.0)
        with patch("klipper.http_dryer.time.monotonic", return_value=101.0):
            status = heater.get_status(101.0)
        self.assertFalse(status["online"])
        self.assertEqual(status["target"], 0.0)
        self.assertEqual(status["power"], 0.0)
        self.assertEqual(status["fault"], 3)
        self.assertEqual(status["fault_str"], "OVERTEMP")
        self.assertEqual(status["ntc_c"], 88.0)

        hold_payload = {
            "online": True,
            "fw_ver": "X4L-1.4.20",
            "update_avail": True,
            "latest_ver": "v1.4.21",
            "zones": [
                {
                    "active": True,
                    "temp_c": 58.0,
                    "rh_pct": 18.0,
                    "target_c": 60.0,
                    "ptc": False,
                    "fan": False,
                    "ntc_c": 42.0,
                    "phase": "HOLD",
                    "source": "PRINT",
                    "continuous": True,
                    "rh_finish": True,
                    "rh_target": 18.5,
                    "auto": True,
                    "auto_rh": 30.0,
                    "auto_t": 55.0,
                    "fault": 0,
                    "fault_str": "NONE",
                    "remaining_s": 0,
                }
            ],
        }
        heater._apply_status_payload(hold_payload, now=102.0)
        with patch("klipper.http_dryer.time.monotonic", return_value=102.0):
            hold_status = heater.get_status(102.0)
        self.assertEqual(hold_status["phase"], "HOLD")
        self.assertEqual(hold_status["source"], "PRINT")
        self.assertTrue(hold_status["continuous"])
        self.assertFalse(hold_status["ptc"])
        self.assertTrue(hold_status["rh_finish"])
        self.assertEqual(hold_status["rh_target"], 18.5)
        self.assertTrue(hold_status["auto"])
        self.assertEqual(hold_status["auto_rh"], 30.0)
        self.assertEqual(hold_status["auto_t"], 55.0)
        self.assertEqual(hold_status["fw_ver"], "X4L-1.4.20")
        self.assertTrue(hold_status["update_avail"])
        self.assertEqual(hold_status["latest_ver"], "v1.4.21")

    def test_register_pin_config_sets_access_tracking_and_status(self):
        class FakeConfigFile:
            def __init__(self):
                self.access_tracking = {}
                self.status_settings = {}
                self.status_raw_config = {}

        cfg = FakeConfigFile()

        class FakePrinter:
            def lookup_object(self, name):
                assert name == "configfile"
                return cfg

        heater = HttpDryerHeater.__new__(HttpDryerHeater)
        heater.printer = FakePrinter()
        heater.pin_section = "output_pin dryer_l_time"
        heater.heater_section = "heater_generic dryer_l"
        heater.max_hours = 12.0
        heater.min_temp = 0.0
        heater.max_temp = 70.0
        heater._register_pin_config()

        self.assertEqual(cfg.access_tracking[("output_pin dryer_l_time", "pwm")], True)
        self.assertEqual(cfg.access_tracking[("output_pin dryer_l_time", "scale")], 12.0)
        self.assertEqual(cfg.access_tracking[("heater_generic dryer_l", "min_temp")], 0.0)
        self.assertEqual(cfg.access_tracking[("heater_generic dryer_l", "max_temp")], 70.0)
        self.assertEqual(cfg.status_settings["output_pin dryer_l_time"]["pwm"], True)
        self.assertEqual(cfg.status_settings["heater_generic dryer_l"]["max_temp"], 70.0)
        self.assertEqual(cfg.status_raw_config["output_pin dryer_l_time"]["pwm"], "True")

    def test_cmd_set_heater_temperature_updates_target_and_rejects_nan(self):
        class FakeGcmd:
            def __init__(self, target):
                self._target = target

            def get_float(self, name, default):
                return self._target

            def error(self, msg):
                return ValueError(msg)

        heater = HttpDryerHeater.__new__(HttpDryerHeater)
        calls = []
        heater.set_temp = calls.append
        heater.cmd_SET_HEATER_TEMPERATURE(FakeGcmd(62.5))
        self.assertEqual(calls, [62.5])
        with self.assertRaisesRegex(ValueError, "finite"):
            heater.cmd_SET_HEATER_TEMPERATURE(FakeGcmd(float("nan")))

    def test_set_temp_appends_optional_rh_finish_params(self):
        heater = HttpDryerHeater.__new__(HttpDryerHeater)
        heater._lock = threading.Lock()
        heater.zone = 1
        heater.min_temp = 0.0
        heater.max_temp = 70.0
        heater.default_minutes = 360
        heater.minutes = 240
        heater.target = 0.0
        heater.power = 0.0
        heater.remaining_s = 0
        heater._optimistic_until = 0.0
        heater.rh_finish = True
        heater.rh_target = 22.5
        heater.continuous = False
        posted = []
        heater._post_async = posted.append

        heater.set_temp(55.0)
        self.assertEqual(
            posted,
            ["/api/set?zone=1&target=55.0&minutes=240&fan=1&source=manual&rh_finish=1&rh_target=22.5"],
        )
        posted.clear()
        heater.rh_finish = False
        heater.continuous = True
        heater.set_temp(55.0)
        self.assertEqual(
            posted,
            ["/api/set?zone=1&target=55.0&minutes=240&fan=1&source=manual&rh_finish=0&continuous=1"],
        )


if __name__ == "__main__":
    unittest.main()
