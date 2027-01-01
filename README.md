<div align="center">

# Space Pi X4L Custom Firmware

**Local-first open firmware for the Creality Space Pi X4L filament dryer**  
GD32F303CB safety & control core · optional ESP32-C3 Super Mini for Wi-Fi, Web UI, MQTT & Klipper

[![Build and release](https://github.com/Veisen/SpacePI_X4L_CFW/actions/workflows/build.yml/badge.svg)](https://github.com/Veisen/SpacePI_X4L_CFW/actions/workflows/build.yml)
[![Latest release](https://img.shields.io/github/v/release/Veisen/SpacePI_X4L_CFW?color=2ea043)](https://github.com/Veisen/SpacePI_X4L_CFW/releases/latest)
[![Platform](https://img.shields.io/badge/MCU-GD32F303CB%20%2B%20ESP32--C3-blue)](#architecture)
[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-lightgrey.svg)](LICENSE)

**English** · [Čeština](docs/README.cs.md) · [Deutsch](docs/README.de.md) · [Polski](docs/README.pl.md)  
[LCD Guide (EN)](docs/lcd-guide-en.md) · [CS](docs/lcd-guide-cs.md) · [DE](docs/lcd-guide-de.md) · [PL](docs/lcd-guide-pl.md) · [Releases](https://github.com/Veisen/SpacePI_X4L_CFW/releases)

<br/>

<img src="docs/images/dryer-web-dashboard.png" alt="Space Pi X4L dark web dashboard showing dual chambers, anti-overdry HOLD state, manual/print source badges, and programmable profiles" width="900"/>

</div>

> [!IMPORTANT]
> **Compatibility:** Only for the **Space Pi X4L** with a **GD32F303CB** MCU. Space Pi / Space Pi Plus X2 and DB-04 models use an STC32 and are **not** supported.

> [!CAUTION]
> **Mains safety:** Always disconnect the dryer from mains before opening it or connecting an ST-Link. **Never** power the ESP32 via USB while it is connected to the dryer's 5 V rail, and **never** connect 5 V to SWD `VCC`.

---

## Highlights

| Feature | Details |
| --- | --- |
| **Dual-zone control** | Independent left (`L`) & right (`R`) targets, timers, sensors, heaters, fans, and local controls |
| **Anti-overdry RH hold** | Automatically pauses heating (`HOLD` / `PAUZA`) once RH ≤ target for 5 min, resumes if RH rises by hysteresis (+5% for 30 s) — fully configurable |
| **Continuous keep-dry (`∞`)** | Keep filament bone-dry throughout long prints (`DRYER_PRINT_START MODE=DRY`) or per-preset `keep_dry` until stopped / `DRYER_PRINT_END` |
| **Source-aware LCD & UI** | Distinguishes **Preset** (`HEATUP` / `OHrEU` → filament), **Manual** (`USER` / `rUCnI`), **Print** (`PRINT` / `PrInt`), and **Hold** (`HOLD` / `PAUZA`) |
| **Full offline persistence** | Up to **12 custom profiles**, language, `°C`/`°F`, and RH hold settings stored in GD32 Flash (`0x0801F800`, outside OTA) — works even without an ESP32 |
| **Modern dark Web UI** | Status pills, quick-start chips, **+ Add / Edit / Delete** profile modal, **12 h inline SVG temp & RH history graph**, low-power **Standby**, unified `/setup` & `/update` |
| **8 languages & `°C`/`°F`** | CS, EN, DE, PL, SK, RU, FR, ES on Web UI and 7-segment LCD, switchable from Web UI or long-press `L/R` |
| **One-click Wi-Fi OTA** | Uploading `spacepi_x4l_esp32_ota.bin` automatically flashes the matching GD32 app over UART when versions differ + GitHub Release update check |
| **Klipper / Moonraker** | Optional `heater_generic`, humidity sensor, Mainsail time slider, `DRYER_*` macros, and sidebar link (`navi.json`) |

---

## Contents

- [Architecture](#architecture)
- [Safety behavior](#safety-behavior)
- [LCD & local controls](#lcd--local-controls)
- [Wiring](#wiring)
- [Flash & OTA updates](#flash--ota-updates)
- [HTTP & MQTT API](#http--mqtt-api)
- [Klipper & Moonraker integration](#klipper--moonraker-integration)
- [Build & license](#build--license)

---

## Architecture

The **GD32F303CB** is the authority for heater outputs, sensors, and safety — an active drying cycle continues even if Wi-Fi or the ESP32 goes offline. The **ESP32-C3** adds networking, Web UI, MQTT, automation, 12 h history, and UART firmware updates.

```mermaid
flowchart LR
    subgraph Dryer["Space Pi X4L"]
        Sensors["2× AHT20<br/>2× heater NTC"] --> MCU["GD32F303CB<br/>bootloader + app + 2 KB NV"]
        LocalUI["4 Buttons + LCD"] <--> MCU
        MCU --> Outputs["2× PTC heaters<br/>2× fans"]
        MCU <-->|UART 115200| ESP["ESP32-C3 Super Mini"]
        ESP -->|UART OTA| MCU
    end

    Browser["Web UI"] <-->|Wi-Fi / HTTP| ESP
    Broker["MQTT broker"] <-->|MQTT + events| ESP
    Klipper["Klipper + Moonraker<br/>(optional)"] <-->|HTTP API| ESP
```

| Part | Flash / RAM | Role |
| --- | --- | --- |
| **GD32F303CB** | 128 KB Flash / 32 KB RAM<br/>*(~43 KB app, 2 KB NV @ `0x0801F800`)* | Reads AHT20 + NTC, drives PTC/fans, runs LCD/buttons & drying state machine, enforces all safety cutoffs |
| **ESP32-C3** | 4 MB Flash / 320 KB RAM | Wi-Fi setup wizard, Web UI, HTTP/MQTT API, NVS config, 12 h SVG history ring buffer, Auto-Dry, OTA update check |

---

## Safety behavior

| Protection | Limit / Trigger |
| --- | --- |
| **Hardware watchdog** | Independent 3.0 s watchdog (resets MCU if main loop stalls) |
| **Chamber cutoff** | **70 °C** default soft max / **85 °C** hard cutoff (**90 °C / 105 °C** in optional High-Temp mode) |
| **Heater NTC limit** | **140 °C** overtemperature cutoff |
| **AHT20 debounce** | 3 consecutive failed I2C/CRC reads before latching `FAULT_SENSOR` (ignores single transient glitches) |
| **Heater no-rise** | `HEATER_NO_RISE` if NTC rises < 3 °C over 3 min at > 50% heater demand (not reset by ESP32 TTL pings) |
| **Stuck heater** | `HEATER_STUCK_ON` latches if an idle chamber's NTC exceeds 60 °C and rises > 10 °C above its off-state minimum (90 s delay) |
| **Fan lead-in / after-run** | 3 s lead-in before heating; after-run ≥ 60 s, until NTC ≤ 45 °C, or max 15 min |
| **PWM-free telemetry** | `ptc` reports active heater demand (`ptc_active`), avoiding 2 s PWM window aliasing |

> [!NOTE]
> Fan control verifies the commanded output only — it does **not** measure RPM or airflow. If `HEATER_STUCK_ON` latches, inspect the heater switching hardware before power-cycling.

---

## LCD & local controls

| Button | Short press | Long press (≥ 1.5 s) |
| --- | --- | --- |
| **`L/R`** (`PA2`) | Switch between left (`L`) and right (`R`) chamber (cancels edit) | Open system menu: **`UnIt C/F`** → **`LG CS … LG ES`** |
| **`+` / `−`** (`PA4`/`PA3`) | Start editing temperature or adjust active value (`1°`, `30 min`, `1% RH`, toggle) | — |
| **`SET`** (`PA5`) | Cycle: **Temp → Time → Profile → `rH-On/OFF` → `RH CIL` → `Cn-On/OFF` → normal** | Start or stop the selected chamber |

- Editing **Temp** or **Time** switches the cycle source to **manual** (`rUCnI` / `USEr`). Selecting a **Profile** restores preset mode and loads its `keep_dry` flag.
- **No unnecessary Flash wear:** GD32 compares the full config + CRC32 byte-for-byte before erasing (`0x0801F800`) and debounces bursts for 2 s.
- Full button walkthrough: [English](docs/lcd-guide-en.md) · [Čeština](docs/lcd-guide-cs.md) · [Deutsch](docs/lcd-guide-de.md) · [Polski](docs/lcd-guide-pl.md)

---

## Wiring

### ESP32-C3 UART & 5 V power (from LCD connector)

| GD32F303CB / Board | ESP32-C3 Super Mini | Function | Wire color (reference) |
| --- | --- | --- | --- |
| `PB6` (USART0 TX) | `GPIO20` (RX) | UART 115200 8N1 | Green |
| `PB7` (USART0 RX) | `GPIO21` (TX) | UART 115200 8N1 | White |
| `GND` | `GND` | Common ground | Black |
| LCD connector `J12`, pin 3 | `5V` | 5 V power *(verify voltage first!)* | Red |

<table>
  <tr>
    <td align="center" width="33%">
      <img src="docs/images/esp32-c3-closeup.png" alt="ESP32-C3 Super Mini closeup"/><br/>
      <sub><b>1. ESP32-C3 pins</b><br/>Red: 5V · Black: GND · Green: GPIO20 · White: GPIO21</sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/images/esp32-connected-controller.png" alt="ESP32-C3 connected to controller UART"/><br/>
      <sub><b>2. Controller UART header</b><br/>Green/white TX↔RX crossover + black GND</sub>
    </td>
    <td align="center" width="33%">
      <img src="docs/images/lcd-board-rear.png" alt="Rear of LCD board with red 5V power wire"/><br/>
      <sub><b>3. LCD rear 5 V tap</b><br/>Red wire on top-right pin; SWD pads below</sub>
    </td>
  </tr>
</table>

<details>
<summary><b>ST-Link (SWD) & full <code>Dryer_Pro_V14</code> pinout</b></summary>

#### ST-Link V2 → J25 (SWD)

| ST-Link V2 | J25 | GD32F303CB |
| --- | --- | --- |
| `3.3V` | `VCC` | Target supply *(remove before plugging in mains!)* |
| `GND` | `GND` | Common ground |
| `SWCLK` | `CLK` | `PA14 / SWCLK` |
| `SWDIO` | `DIO` | `PA13 / SWDIO` |
| `NRST` | `RST` | Optional *(reported unreliable with OpenOCD)* |

![J25 SWD and J26 UART headers on the control board](https://raw.githubusercontent.com/3d-cnc/SpacePi-X4L/main/docs/photos/headers-j25-j26.webp)

<sub>Photo credit: <a href="https://github.com/3d-cnc/SpacePi-X4L/blob/main/docs/HARDWARE.md">3d-cnc/SpacePi-X4L hardware notes</a> (MIT license).</sub>

#### `Dryer_Pro_V14` MCU signals

| Signal | GD32F303CB pin | Notes |
| --- | --- | --- |
| Left / Right PTC heater | `PA9` / `PA10` | Active HIGH |
| Fan 1 / Fan 2 | `PB0` / `PB1` | Active HIGH |
| NTC 1 / NTC 2 | `PA0` / `PA1` | ADC0 + DMA0 |
| AHT20 Left / Right | `PB12/PB13` / `PB14/PB15` | Soft-I2C, `0x38` |
| LCD SCL / SDA | `PB10` / `PB11` | Soft-I2C |
| LCD power / backlight | `PA6` | Off in Standby |
| USART0 TX / RX | `PB6` / `PB7` | Remapped, 115200 8N1 |

</details>

---

## Flash & OTA updates

Download prebuilt binaries from **[GitHub Releases](https://github.com/Veisen/SpacePI_X4L_CFW/releases/latest)** — choose whichever method fits you best:

- **Browser (ESP32-C3 only):** **[Web Flasher (ESP Web Tools)](https://veisen.github.io/SpacePI_X4L_CFW/)** — zero install in Chrome/Edge/Opera over USB.
- **Desktop GUI (GD32 + ESP32):** run `python tools/flash_gui.py` or grab `SpacePi-X4L-Flasher.exe` from Releases.
- **CLI (`tools/flash.py`):**

```shell
# Check OpenOCD, esptool, serial ports, and (optionally) ST-Link
python tools/flash.py doctor --probe-stlink

# 1. Always back up the original GD32 firmware first
python tools/flash.py backup --dry-run
python tools/flash.py backup

# 2. Flash GD32 bootloader + app over ST-Link (0x08000000)
python tools/flash.py gd32 --dry-run
python tools/flash.py gd32

# 3. Flash ESP32-C3 over USB (--port is optional when 1 serial port is connected)
python tools/flash.py esp32 --dry-run
python tools/flash.py esp32

# Optional: back up / restore the 2 KB GD32 NV settings page (0x0801F800)
python tools/flash.py backup-nv
python tools/flash.py restore-nv --file backup/gd32-nv-YYYYMMDD-HHMMSS.bin
```

> **Do not** flash `spacepi_x4l_esp32_ota.bin` alone at `0x0000` — it is an OTA app image for offset `0x10000`.  
> PowerShell helpers are also included in `tools/` (`Backup-GD32.ps1`, `Flash-GD32.ps1`, `Flash-ESP32.ps1`).

### Wi-Fi OTA (after initial bootloader flash)

1. Download `spacepi_x4l_esp32_ota.bin` from Releases.
2. Open **`http://filament-dryer.local/update`** and upload the `.bin` file.
3. The ESP32 restarts with a live progress UI, automatically flashes the embedded GD32 app over UART if the version changed, and re-syncs all settings.

---

## HTTP & MQTT API

<details>
<summary><b>Show HTTP endpoints & MQTT topics</b></summary>

```text
GET  /api/status
GET  /api/presets
GET  /api/history
GET  /api/rh_cfg
GET  /api/export       # downloads JSON settings/profiles backup (no passwords)
POST /api/rh_cfg?pause_s=300&hyst_pct=5&resume_s=30
GET  /api/language     | POST /api/language?lang=en
GET  /api/unit         | POST /api/unit?unit=F
POST /api/set?zone=L&target=60&minutes=240&fan=1&rh_finish=1&rh_target=20&source=manual&continuous=0
POST /api/stop?zone=L
POST /api/standby?enable=1
POST /api/auto?zone=L&enable=1&rh=25&target=60&minutes=180
POST /api/cal?zone=L&temp_offset=1.2&rh_offset=-3.0
POST /api/preset?slot=4&label=NYLON&target=65&minutes=360&rh_finish=1&rh_target=20&keep_dry=1
POST /api/preset_delete?slot=4
POST /api/preset_count?count=6
```

**MQTT topics** (when broker is configured in `/setup`):
- Publish: `<mqtt_base>/status`, `<mqtt_base>/presets`, `<mqtt_base>/availability`
- Events: `<mqtt_base>/event` (`DRY_DONE`, `HOLD_ENTER`, `HOLD_RESUME`, `FAULT`)
- Subscribe: `<mqtt_base>/L/set`, `<mqtt_base>/R/set`, `<mqtt_base>/L/cal/set` (`1.2,-3.0`), `<mqtt_base>/preset/count/set`, `<mqtt_base>/preset/<slot>/set` (`NYLON,65,360,1,20`), `<mqtt_base>/stop`, `<mqtt_base>/standby/set`

</details>

---

## Klipper & Moonraker integration

<details>
<summary><b>Show setup & macros</b></summary>

Files in [`klipper/`](./klipper/) expose both chambers as `heater_generic` with humidity sensors, Mainsail time sliders, sidebar navigation (`navi.json`), and G-code macros:

1. Copy `klipper/http_dryer.py` → Klipper `klippy/extras/` and `klipper/dryer.py` → Moonraker `moonraker/components/`.
2. Merge `klipper/moonraker.cfg` into your Moonraker config (avoid duplicates).
3. Include `klipper/dryer.cfg` in your printer configuration.
4. *(Optional)* Copy `klipper/navi.json` to `printer_data/config/.theme/navi.json` for a sidebar link in Mainsail.
5. Restart Klipper and Moonraker.

| Macro | Purpose |
| --- | --- |
| `DRYER_START` | Start chamber (`ZONE`, `FILAMENT` or `TEMP`/`MINS`, `RH_FINISH`, `RH_TARGET`, `SOURCE`, `CONTINUOUS`) |
| `DRYER_STOP` | Stop one or both chambers |
| `DRYER_AUTO` | Enable/disable humidity-triggered Auto-Dry |
| `DRYER_PRINT_START` | `MODE=HOLD` (keep-dry thresholds) or `MODE=DRY` (`CONTINUOUS=1` + RH hold for full print) |
| `DRYER_PRINT_END` | Disable Auto-Dry and enter low-power Standby |
| `DRYER_STANDBY` / `DRYER_WAKE` | Toggle Standby mode |
| `DRYER_UPDATE` | Trigger 1-click GitHub OTA update on the dryer (`/api/update_install`, requires idle chambers) |
| `DRYER_STATUS` | Print online state, temp, RH, target, remaining/`inf`, phase, source, fault, data age & available updates |

> [!WARNING]
> The ESP32 HTTP API has no authentication — keep the dryer and Moonraker on a trusted local network.

</details>

---

## Build & license

```shell
pio run -e gd32f303cb_boot
pio run -e gd32f303cb_app
pio run -e esp32c3_supermini
```

Unit tests (`python -m unittest discover -s tests -v` + `tests/test_safety.c` in CI) run automatically on GitHub Actions. Pushing a `v*` tag creates a GitHub Release with all flashable binaries.

Licensed under **GNU GPL-3.0-only** — see [LICENSE](LICENSE).
