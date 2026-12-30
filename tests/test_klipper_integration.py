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

        async def capture_post(path):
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


if __name__ == "__main__":
    unittest.main()
