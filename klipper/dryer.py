from __future__ import annotations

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

    async def _post(self, path: str) -> None:
        http_client: HttpClient = self.server.lookup_component("http_client")
        full_url = f"{self.url}{path}"
        resp = await http_client.request(
            method="POST",
            url=full_url,
            request_timeout=self.timeout,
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
    ) -> None:
        zone_query = self._zone_query(zone)
        z_param = "&" + zone_query if zone_query else ""
        t = max(30.0, min(90.0, float(target)))
        m = max(1, min(1440, int(minutes)))
        f = 1 if int(fan) != 0 else 0

        await self._post(f"/api/set?target={t:.1f}&minutes={m}&fan={f}{z_param}")

    async def dryer_stop(self, zone: str = "ALL") -> None:
        zone_query = self._zone_query(zone)
        z_param = "?" + zone_query if zone_query else ""
        await self._post("/api/stop{}".format(z_param))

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
        humidity = max(15.0, min(60.0, float(rh)))
        temperature = max(35.0, min(90.0, float(target)))
        max_minutes = max(15, min(720, int(minutes)))
        await self._post(
            "/api/auto?enable={}&rh={:.1f}&target={:.1f}&minutes={}{}".format(
                enabled, humidity, temperature, max_minutes, z_param
            )
        )


def load_component(config: ConfigHelper) -> FilamentDryer:
    return FilamentDryer(config)