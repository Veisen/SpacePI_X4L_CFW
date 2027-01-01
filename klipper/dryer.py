from __future__ import annotations

import math
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from ..confighelper import ConfigHelper
    from .http_client import HttpClient


class FilamentDryer:
    def __init__(self, config: ConfigHelper) -> None:
        self.server = config.get_server()
        self.url: str = config.get("url", "http://filament-dryer.local").rstrip("/")
        self.timeout: float = config.getfloat("timeout", 5.0, minval=1.0)

        self.server.register_remote_method("dryer_start", self.dryer_start)
        self.server.register_remote_method("dryer_stop", self.dryer_stop)
        self.server.register_remote_method("dryer_auto", self.dryer_auto)
        self.server.register_remote_method("dryer_standby", self.dryer_standby)
        self.server.register_remote_method("dryer_update", self.dryer_update)

    def _zone_query(self, zone: str) -> str:
        normalized = str(zone).strip().upper()
        if normalized in ("0", "L"):
            return "zone=0"
        if normalized in ("1", "R"):
            return "zone=1"
        if normalized == "ALL":
            return ""
        raise self.server.error(
            "Invalid dryer zone '{}'; expected L, R, or ALL.".format(zone)
        )

    def _finite_float(self, name: str, value: float) -> float:
        number = float(value)
        if not math.isfinite(number):
            raise self.server.error(
                "Invalid dryer {}: value must be finite.".format(name)
            )
        return number

    async def _post(self, path: str, timeout: float | None = None) -> None:
        http_client: HttpClient = self.server.lookup_component("http_client")
        full_url = f"{self.url}{path}"
        resp = await http_client.request(
            method="POST",
            url=full_url,
            request_timeout=self.timeout if timeout is None else timeout,
        )
        if resp.has_error():
            raise self.server.error(
                "FilamentDryer request failed with HTTP {}".format(
                    resp.status_code
                )
            )

    async def dryer_start(
        self,
        zone: str = "L",
        target: float = 60.0,
        minutes: int = 240,
        fan: int = 1,
        rh_finish: int = 0,
        rh_target: float = 20.0,
        source: str = "",
        continuous: int = 0,
    ) -> None:
        zone_query = self._zone_query(zone)
        z_param = "&" + zone_query if zone_query else ""
        t_val = self._finite_float("target", target)
        t = max(30.0, min(90.0, t_val))
        m = max(1, min(1440, int(minutes)))
        f = 1 if int(fan) != 0 else 0
        rh_en = 1 if int(rh_finish) != 0 else 0
        rh_val = self._finite_float("rh_target", rh_target)
        rh_t = max(5.0, min(60.0, rh_val))
        cont = 1 if int(continuous) != 0 else 0
        src = str(source).strip().lower() if source is not None else ""
        if src not in ("", "preset", "manual", "print"):
            raise ValueError(f"Unsupported dryer source: {source!r}")

        extra = f"&rh_finish=1&rh_target={rh_t:.1f}" if rh_en else "&rh_finish=0"
        if cont:
            extra += "&continuous=1"
        if src:
            extra += f"&source={src}"
        await self._post(
            f"/api/set?target={t:.1f}&minutes={m}&fan={f}{extra}{z_param}"
        )

    async def dryer_stop(self, zone: str = "ALL") -> None:
        zone_query = self._zone_query(zone)
        z_param = "?" + zone_query if zone_query else ""
        await self._post("/api/stop{}".format(z_param))

    async def dryer_standby(self, enable: int = 1) -> None:
        enabled = 1 if int(enable) != 0 else 0
        await self._post("/api/standby?enable={}".format(enabled))

    async def dryer_update(self) -> None:
        await self._post("/api/update_install", timeout=max(self.timeout, 45.0))

    async def dryer_auto(
        self,
        zone: str = "L",
        enable: int = 1,
        rh: float = 25.0,
        target: float = 60.0,
        minutes: int = 180,
    ) -> None:
        zone_query = self._zone_query(zone)
        z_param = "&" + zone_query if zone_query else ""
        enabled = 1 if int(enable) != 0 else 0
        humidity = max(15.0, min(60.0, self._finite_float("rh", rh)))
        temperature = max(35.0, min(90.0, self._finite_float("target", target)))
        max_minutes = max(15, min(720, int(minutes)))
        await self._post(
            "/api/auto?enable={}&rh={:.1f}&target={:.1f}&minutes={}{}".format(
                enabled, humidity, temperature, max_minutes, z_param
            )
        )


def load_component(config: ConfigHelper) -> FilamentDryer:
    return FilamentDryer(config)
