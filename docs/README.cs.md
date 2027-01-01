# Space Pi X4L – Custom Firmware

**Jazyky:** [English](../README.md) | Čeština | [Deutsch](README.de.md) | [Polski](README.pl.md)

[![Build and release](https://github.com/Veisen/SpacePI_X4L_CFW/actions/workflows/build.yml/badge.svg)](https://github.com/Veisen/SpacePI_X4L_CFW/actions/workflows/build.yml)
[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg)](../LICENSE)

Lokální custom firmware pro **Creality Space Pi X4L**: řídicí deska s **GD32F303CB** doplněná o **ESP32-C3 Super Mini** pro Wi-Fi, webové ovládání, MQTT a bezdrátové aktualizace (OTA).

> **Kompatibilita:** Pouze pro Space Pi X4L s čipem **GD32F303CB**. Modely Space Pi / Plus X2 a DB-04 používají STC32 a nejsou podporované.
>
> **Varování (230 V):** Před otevřením sušičky nebo připojením ST-Linku ji vždy odpoj ze sítě. Nikdy nenapájej ESP32 přes USB zároveň s připojenou 5V větví ze sušičky.

## Obsah

- [Architektura](#architektura)
- [Funkce a bezpečnost](#funkce-a-bezpečnost)
- [Zapojení (UART a napájení z LCD)](#zapojení-uart-a-napájení-z-lcd)
- [Flashování a OTA aktualizace](#flashování-a-ota-aktualizace)
- [Klipper a Moonraker (volitelné)](#klipper-a-moonraker-volitelné)
- [Build](#build)
- [Licence](#licence)

## Architektura

| Komponenta | Zodpovědnost |
| --- | --- |
| **GD32F303CB** | Čte oba AHT20 i NTC senzory, řídí topení a ventilátory, obsluhuje tlačítka/LCD a sušicí cykly a vynucuje hardwarové bezpečnostní limity. Běžící cyklus pokračuje i při výpadku spojení s ESP32. |
| **ESP32-C3** | Zajišťuje Wi-Fi, web UI, HTTP a MQTT API, ukládá nastavení/profily/kalibraci do NVS, řídí Auto-Dry podle vlhkosti a umí přes UART bootloader aktualizovat GD32. |
| **Klipper / Moonraker** | Volitelná integrace přes HTTP API (teploty, vlhkost, posuvníky času, makra). |

## Funkce a bezpečnost

- Nezávislé nastavení levé (`L`) a pravé (`R`) komory, časovač, profily i lokální ovládání.
- Výchozí limit 70 °C; volitelný High-Temp režim umožňuje až 90 °C (nouzový strop 105 °C).
- Až 12 filamentových profilů přímo ve web UI přes dialog **+ Přidat typ / Upravit / Smazat** (bez ESP32 jsou dostupné 4 vestavěné profily).
- Přepracované tmavé web UI: přehledné karty komor, stavové pilulky (`RUČNĚ` / `TISK` / `PAUZA (RH OK)`), **12h SVG graf teploty a RH**, rozbalovací **Nastavení RH pauzy** a **Auto-Dry a kalibrace**, sjednocené stránky `/setup` a `/update`.
- Ochrana proti přesušení (`DRY_CYCLE_HOLD`): při vlhkosti ≤ cíl po 5 min (nastavitelné) se topení samo vypne a při nárůstu o hysterezi (+5 % RH po 30 s) se znovu zapne; volitelný **nepřetržitý režim** (`continuous=1`, u presetů `keep_dry`) hlídá RH až do `STOP` nebo `DRYER_PRINT_END`.
- Lokalizace do 8 jazyků (CZ, EN, DE, PL, SK, RU, FR, ES) a přepínání **°C / °F** (synchronizované i na LCD).
- **Bezpečnostní ochrany:** watchdog, nouzový strop komory 85 °C (105 °C High-Temp), limit NTC 140 °C, debounce chyb AHT20 (3 po sobě jdoucí chyby), ochrana `HEATER_NO_RISE` (3 min bez růstu NTC o 3 °C — už se neresetuje TTL refreshem z ESP32), zablokování `HEATER_STUCK_ON` (nárůst > 10 °C a > 60 °C u vypnuté komory po 90 s), 3s předstih a doběh ventilátorů.
- Stav `ptc` hlásí aktivní požadavek topení (`ptc_active`) bez artefaktů z 2s softwarového PWM okna.

Podrobný popis tlačítek najdeš v [návodu k LCD a místnímu ovládání](lcd-guide-cs.md).

## Zapojení (UART a napájení z LCD)

| Deska GD32F303CB / LCD | ESP32-C3 Super Mini | Funkce | Barva vodiče na fotkách |
| --- | --- | --- | --- |
| `PB6` (USART0 TX) | `GPIO20` (RX) | UART 115200 8N1 | Zelený |
| `PB7` (USART0 RX) | `GPIO21` (TX) | UART 115200 8N1 | Bílý |
| `GND` | `GND` | Společná zem | Černý |
| LCD konektor `J12`, pin 3 | `5V` | Napájení ESP32 5 V (ověř napětí na své revizi) | Červený |

### 1. Napájení a UART na modulu ESP32-C3 Super Mini

![Detail spodní strany ESP32-C3 Super Mini s připájenými vodiči napájení a UART](images/esp32-c3-closeup.png)

*Spodní strana ESP32-C3 Super Mini se 4 vodiči: **červený** na `5V`, **černý** na `GND`, **zelený** na `GPIO20` (RX), **bílý** na `GPIO21` (TX). Vždy si zkontroluj popisky přímo na svém modulu.*

### 2. Připojení UART a GND k řídicí desce GD32

![Připojení vodičů UART a GND z ESP32-C3 na řídicí desku GD32](images/esp32-connected-controller.png)

*Propojení UART (**zelený** / **bílý**) a **GND** (**černý**) z ESP32-C3 do UART konektoru hned vedle bílého LCD konektoru na řídicí desce. Zkontroluj křížení TX/RX (`PB6` → `GPIO20`, `PB7` → `GPIO21`).*

### 3. Odběr 5 V napájení ze zadní strany desky LCD

![Zadní strana desky LCD s červeným 5V vodičem připájeným na pin LCD konektoru](images/lcd-board-rear.png)

*Zadní strana modulu LCD: **červený** 5V vodič je připájen na pin LCD konektoru nahoře vpravo. Pět svislých plošek `VCC`, `DIO`, `CLK`, `GND`, `RST` pod ním jsou SWD piny pro ST-Link. Před připojením ESP32 změř napětí multimetrem.*

Na revizi `Dryer_Pro_V14` napájí pin 3 konektoru J12 větev 5 V přes regulátor AMS1117 z 12 V. Sleduj teplotu regulátoru; pokud by se přehříval, použij externí DC-DC měnič 12 V → 5 V.

### Pinout `Dryer_Pro_V14` (GD32F303CB)

| Signál | Pin GD32 | Poznámka |
| --- | --- | --- |
| Levé topení PTC | `PA9` | Aktivní HIGH |
| Pravé topení PTC | `PA10` | Aktivní HIGH |
| Ventilátor 1 / 2 | `PB0` / `PB1` | Aktivní HIGH |
| NTC 1 / NTC 2 | `PA0` / `PA1` | ADC0 + DMA0 |
| AHT20 Levá / Pravá | `PB12/PB13` / `PB14/PB15` | Soft-I2C, adresa `0x38` |
| LCD SCL / SDA | `PB10` / `PB11` | Soft-I2C |
| USART0 TX / RX | `PB6` / `PB7` | Remapovaný, 115200 8N1 |

### ST-Link → GD32 (SWD)

| ST-Link V2 | J25 | GD32F303CB |
| --- | --- | --- |
| `3.3V` | `VCC` | Napájení při vypojené síti (jen pro ověřenou revizi) |
| `GND` | `GND` | Společná zem |
| `SWCLK` | `CLK` | `PA14 / SWCLK` |
| `SWDIO` | `DIO` | `PA13 / SWDIO` |
| `NRST` | `RST` | Volitelné (s OpenOCD bývá nespolehlivé) |

![Konektory J25 SWD a J26 UART na řídicí desce](https://raw.githubusercontent.com/3d-cnc/SpacePi-X4L/main/docs/photos/headers-j25-j26.webp)

**Nikdy nepřipojuj 5 V na SWD `VCC` a před zapojením do 230 V vždy odpoj 3,3 V ze ST-Linku.**

## Flashování a OTA aktualizace

```shell
python tools/flash.py backup
python tools/flash.py gd32
python tools/flash.py esp32 --port COM5
```

Po instalaci bootloaderu do GD32 stačí nahrávat `spacepi_x4l_esp32_ota.bin` přes webové rozhraní `http://filament-dryer.local/update`. ESP32 po restartu porovná verzi GD32, případně automaticky dohraje vložený GD32 firmware přes UART a znovu nasynchronizuje veškeré nastavení.

### HTTP API (rychlý přehled)

```text
GET  /api/status
GET  /api/presets
POST /api/set?zone=L&target=60&minutes=240&fan=1&rh_finish=1&rh_target=20&source=manual&continuous=0
POST /api/stop?zone=L
POST /api/auto?zone=L&enable=1&rh=25&target=60&minutes=180
POST /api/cal?zone=L&temp_offset=1.2&rh_offset=-3.0
POST /api/preset?slot=4&label=NYLON&target=65&minutes=360&rh_finish=1&rh_target=20&keep_dry=1
GET  /api/history
GET  /api/rh_cfg
POST /api/rh_cfg?pause_s=300&hyst_pct=5&resume_s=30
POST /api/preset_delete?slot=4
POST /api/language?lang=cs
POST /api/unit?unit=C
```

## Klipper a Moonraker (volitelné)

Soubory jsou ve složce [`../klipper/`](../klipper/):
1. `http_dryer.py` → `klippy/extras/`
2. `dryer.py` → `moonraker/components/`
3. Přidat obsah `moonraker.cfg` do Moonrakeru a includovat `dryer.cfg` v Klipperu.

Makro `DRYER_START` podporuje až 90 °C (skutečný limit 70/90 °C hlídá ESP32/GD32 podle High-Temp režimu). HTTP API nemá autentizaci — používej ho pouze v důvěryhodné lokální síti.

## Build

```shell
pio run -e gd32f303cb_boot
pio run -e gd32f303cb_app
pio run -e esp32c3_supermini
```

## Licence

**GNU GPL-3.0-only** — viz [LICENSE](../LICENSE).
