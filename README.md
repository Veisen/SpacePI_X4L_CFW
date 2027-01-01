# Space Pi X4L Custom Firmware

**Languages:** English | [Čeština](docs/README.cs.md) | [Deutsch](docs/README.de.md) | [Polski](docs/README.pl.md)

[![Build and release](https://github.com/Veisen/SpacePI_X4L_CFW/actions/workflows/build.yml/badge.svg)](https://github.com/Veisen/SpacePI_X4L_CFW/actions/workflows/build.yml)
[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg)](LICENSE)

Local-first custom firmware for the **Creality Space Pi X4L**: a GD32F303CB controller paired with an ESP32-C3 Super Mini for Wi-Fi, web control, MQTT, and firmware updates.

> **Compatibility:** This project is for the Space Pi X4L with a **GD32F303CB**. Space Pi / Space Pi Plus X2 and DB-04 models use an STC32 and are not supported.
>
> **Mains warning:** Disconnect the dryer from mains before opening it or connecting an ST-Link. Never power the ESP32 over USB while it is also connected to the dryer's 5 V rail.

## Contents

- [Architecture](#architecture)
- [Features and safety](#features-and-safety)
- [Wiring](#wiring)
- [Flash and update](#flash-and-update)
- [Optional Klipper and Moonraker integration](#optional-klipper-and-moonraker-integration)
- [Build and releases](#build-and-releases)
- [License](#license)

## Architecture

```mermaid
flowchart LR
    subgraph Dryer["Space Pi X4L"]
        Sensors["2x AHT20<br/>2x heater NTC"] --> MCU["GD32F303CB<br/>bootloader + control app"]
        LocalUI["Buttons + LCD"] <--> MCU
        MCU --> Outputs["2x PTC heaters<br/>2x fans"]
        MCU <-->|UART 115200| ESP["ESP32-C3"]
        ESP -->|MCU firmware update over UART| MCU
    end

    Browser["Browser / Web UI"] <-->|Wi-Fi / HTTP| ESP
    Broker["MQTT broker"] <-->|Wi-Fi / MQTT| ESP
    Klipper["Klipper + Moonraker<br/>(optional)"] <-->|HTTP API| ESP

    STLink["ST-Link + OpenOCD"] -->|SWD| MCU
    USB["USB + esptool"] --> ESP
    Actions["GitHub Actions"] --> Releases["Firmware release assets"]
```

| Component | Responsibility |
| --- | --- |
| **GD32F303CB** | Reads both AHT20 and NTC sensors, controls the heaters and fans, runs local buttons/LCD and drying cycles, and enforces the device-side safety limits. An already-running cycle continues if the ESP32 connection is lost. |
| **ESP32-C3** | Provides Wi-Fi setup, web UI, HTTP and MQTT APIs, stores network/profile/calibration settings in NVS, runs humidity-triggered automation, and can update the GD32 through its UART bootloader. |
| **Klipper / Moonraker** | Optional host integration. Klipper reads status and exposes chamber controls; Moonraker forwards G-code remote methods to the ESP32 HTTP API. |
| **Tools / Actions** | `tools/` backs up and flashes the controllers. GitHub Actions builds the three firmware targets and packages release binaries. |

The GD32 is the authority for heater outputs and safety. The ESP32 supplies network features and commands; it does not replace the GD32's local control loop.

## Features and safety

- Independent left/right chamber targets, timers, profiles, local controls, and status.
- Default target limit is 70 °C; optional high-temperature mode allows up to 90 °C.
- Preheating completes after the target is stable for 30 seconds. Optional anti-overdry **RH hold** (`HOLD` / `PAUZA`, enabled by default for manual starts) pauses heating after RH stays ≤ target for 5 minutes (configurable) and resumes when RH rises by the configured hysteresis (+5% for 30 s by default). At timer end, if RH is still above target, an optional RH-finish extension runs up to 4 hours.
- Optional **continuous mode** (`continuous=1`, or per-preset **Keep dry**) monitors humidity indefinitely until stopped manually or by `DRYER_PRINT_END` (used by default in `DRYER_PRINT_START MODE=DRY`).
- Up to 12 user-configured filament profiles managed directly in the web UI via **+ Add type / Edit / Delete** modal (with 4 built-in profiles when the ESP32 is disconnected).
- Redesigned dark web UI with status pills (`MANUAL` / `PRINT` / `HOLD (RH OK)`), one-click profile quick-start chips, a lightweight **12-hour temperature & RH SVG history graph**, collapsible **RH hold** and **Auto-Dry & calibration** settings, and unified `/setup` and `/update` pages.
- Full UI localization in Czech, English, German, Polish, Slovak, Russian, French, and Spanish. LCD labels use short transliterations where the 7-segment display supports them.
- Device-wide °C / °F selection stored on the ESP32 and synchronized to the GD32 LCD.
- ESP32 OTA uploads embed and automatically flash the matching GD32 application over UART when the version differs.

### Safety behavior

- Independent hardware watchdog, 85 °C chamber cutoff (105 °C in high-temp override), and 140 °C NTC overtemperature protection.
- AHT20 reads use a 3-failure debounce so a single transient I2C/CRC glitch does not abort an active drying cycle; sustained invalid readings stop heating for that chamber without auto-resume.
- A **no-rise fault** (`HEATER_NO_RISE`) triggers if the NTC fails to rise by 3 °C during 3 minutes of sustained heater demand above 50% (TTL keepalives from the ESP32 no longer reset this timer).
- A **stuck-heater fault** (`HEATER_STUCK_ON`) latches if an idle chamber's NTC rises more than 10 °C above its off-state minimum and exceeds 60 °C after a 90-second delay.
- Fan lead-in runs for 3 seconds before heater output starts, and after-run continues for at least 60 seconds, until the NTC drops to ≤ 45 °C, or up to 15 minutes.
- Fan control verifies the commanded output only; it does **not** measure fan rotation or airflow. Inspect the heater switching hardware if a stuck-heater fault occurs.
- `ptc` in status / MQTT / Klipper reports active heater demand (`ptc_active`), avoiding aliasing glitches from the 2-second software PWM window.

The RH finish target is adjustable from 5% to 60% RH (default 20%). AHT20 calibration offsets are limited to ±5 °C and ±15 RH percentage points and affect normal readings and PID control only (not raw hard-cutoff protection).

### LCD and local controls

The LCD shows the selected chamber (`L`/`R`), temperature, humidity, remaining time, active heating animation, and filament label. Select °C or °F in the web UI; the ESP32 stores the choice and syncs it to the LCD when linked.

- Short-press `L/R` to switch between left and right chambers.
- Press `SET` briefly to cycle through temperature, duration, profile, RH-finish on/off, RH-finish target, and continuous keep-dry (`Cn-On` / `Cn-OFF`) editing. Passing through the profile step does **not** overwrite your current settings until you press `+` / `−`.
- Press `+` / `−` to start editing temperature from the main screen or adjust the active value (1° in selected unit, 30 min, 1% RH, switch profile, or toggle continuous mode). Editing temperature or duration switches the cycle label to manual (`USEr` / `rUCnI`).
- Hold `SET` for at least 1.5 seconds to start or stop the selected chamber.
- Hold `L/R` for at least 1.5 seconds to open the standalone system menu for **units (`UnIt C` / `UnIt F`)** and **language (`LG CS` … `LG ES`)**. Language, °C/°F, RH hold settings, and up to 12 profiles are persisted in the reserved last 2 KB GD32 Flash page (`0x0801F800`, outside the OTA region) for full offline operation without an ESP32.

For the button sequence and details, see the [LCD and local-controls guide](docs/lcd-guide-en.md) (also in [CS](docs/lcd-guide-cs.md) / [DE](docs/lcd-guide-de.md) / [PL](docs/lcd-guide-pl.md)).

### HTTP and MQTT quick reference

```text
GET  /api/language
POST /api/language?lang=en
GET  /api/unit
POST /api/unit?unit=F
GET  /api/status
GET  /api/presets
GET  /api/history
GET  /api/rh_cfg
POST /api/rh_cfg?pause_s=300&hyst_pct=5&resume_s=30
POST /api/set?zone=L&target=60&minutes=240&fan=1&rh_finish=1&rh_target=20&source=manual&continuous=0
POST /api/stop?zone=L
POST /api/auto?zone=L&enable=1&rh=25&target=60&minutes=180
POST /api/cal?zone=L&temp_offset=1.2&rh_offset=-3.0
POST /api/preset?slot=4&label=NYLON&target=65&minutes=360&rh_finish=1&rh_target=20&keep_dry=1
POST /api/preset_delete?slot=4
POST /api/preset_count?count=6
```

When MQTT is configured, status is published to `<mqtt_base>/status`, profiles to `<mqtt_base>/presets`, and lifecycle events (`DRY_DONE`, `HOLD_ENTER`, `HOLD_RESUME`, `FAULT`) to `<mqtt_base>/event`. Commands use `<mqtt_base>/L/set` and `<mqtt_base>/R/set`; calibration uses `<mqtt_base>/L/cal/set` with payload `1.2,-3.0`; profile count uses `<mqtt_base>/preset/count/set`; a profile uses `<mqtt_base>/preset/4/set` with payload `NYLON,65,360,1,20`.

## Wiring

### ESP32-C3 UART and 5 V power (from LCD connector)

| GD32F303CB / Board | ESP32-C3 Super Mini | Function | Reference wire in photos |
| --- | --- | --- | --- |
| `PB6` (USART0 TX) | `GPIO20` (RX) | UART 115200 8N1 | Green |
| `PB7` (USART0 RX) | `GPIO21` (TX) | UART 115200 8N1 | White |
| `GND` | `GND` | Common ground | Black |
| LCD connector `J12`, pin 3 | `5V` | ESP32 5 V power (verify voltage on your board revision) | Red |

#### 1. ESP32-C3 Super Mini pin connections

![Close-up of the ESP32-C3 Super Mini with soldered power and UART wires](docs/images/esp32-c3-closeup.png)

*Underside of the ESP32-C3 Super Mini showing the four wires in this assembly: **red** to `5V`, **black** to `GND`, **green** to `GPIO20` (RX), and **white** to `GPIO21` (TX). Always double-check labels on your own board.*

#### 2. Connecting UART and GND to the GD32 controller board

![ESP32-C3 connected to the UART header on the main controller board](docs/images/esp32-connected-controller.png)

*UART (`green` / `white`) and `GND` (`black`) connected from the ESP32-C3 to the UART header next to the LCD connector on the GD32 controller board. Confirm TX/RX crossover (`PB6` → `GPIO20`, `PB7` → `GPIO21`) before powering on.*

#### 3. Taking 5 V power from the rear of the LCD board

![Rear of the LCD board showing the red 5 V power wire soldered to the LCD connector](docs/images/lcd-board-rear.png)

*Rear view of the LCD PCB showing where the **red** 5 V power lead is tapped from the LCD connector header (top right pin). The five vertical pads labelled `VCC`, `DIO`, `CLK`, `GND`, `RST` below it are the SWD pads. Verify voltage with a multimeter before connecting the ESP32.*

On the documented `Dryer_Pro_V14` board, J12 pin 3 supplies 5 V through an AMS1117 regulator from 12 V. Monitor the regulator and 5 V rail; use a 12 V-to-5 V buck converter if the regulator overheats or the rail sags.

### `Dryer_Pro_V14` MCU pinout summary

| Signal | GD32F303CB pin | Notes |
| --- | --- | --- |
| Left PTC heater | `PA9` | Active HIGH |
| Right PTC heater | `PA10` | Active HIGH |
| Fan 1 / Fan 2 | `PB0` / `PB1` | Active HIGH |
| NTC 1 / NTC 2 | `PA0` / `PA1` | ADC0 + DMA0 |
| AHT20 Left / Right | `PB12/PB13` / `PB14/PB15` | Soft-I2C, address `0x38` |
| LCD SCL / SDA | `PB10` / `PB11` | Soft-I2C |
| USART0 TX / RX | `PB6` / `PB7` | Remapped, 115200 8N1 |

### ST-Link to GD32 (SWD)

On the documented `Dryer_Pro_V14` board, the five J25 holes are labelled `RST GND CLK DIO VCC` (on the LCD board rear photo above they appear top-to-bottom as `VCC DIO CLK GND RST`). Connect by signal:

| ST-Link V2 | J25 | GD32F303CB |
| --- | --- | --- |
| `3.3V` | `VCC` | Target supply for the documented board |
| `GND` | `GND` | Common ground |
| `SWCLK` | `CLK` | `PA14 / SWCLK` |
| `SWDIO` | `DIO` | `PA13 / SWDIO` |
| `NRST` | `RST` | Optional; reported unreliable with OpenOCD |

![J25 SWD and J26 UART headers on the control board](https://raw.githubusercontent.com/3d-cnc/SpacePi-X4L/main/docs/photos/headers-j25-j26.webp)

The `3.3V` to `VCC` connection is documented for this board revision only, while the dryer is **unplugged from mains**. **Never connect 5 V to SWD `VCC`, and remove the ST-Link 3.3 V lead before reconnecting mains.** `SWO` is not used.

Photo credit: [3d-cnc/SpacePi-X4L hardware notes](https://github.com/3d-cnc/SpacePi-X4L/blob/main/docs/HARDWARE.md) (MIT license).

## Flash and update

Download binaries from [GitHub Releases](https://github.com/Veisen/SpacePI_X4L_CFW/releases) or build locally with PlatformIO.

### 1. Back up the GD32 first

```shell
python tools/flash.py backup --dry-run
python tools/flash.py backup
```

### 2. Flash the GD32 over SWD

```shell
python tools/flash.py gd32 --dry-run
python tools/flash.py gd32
```

Programs and verifies `gd32_full_flash.bin` at `0x08000000` (8 KB bootloader + app at `0x08002000`).

### 3. Flash the ESP32 over USB

```shell
python tools/flash.py esp32 --port COM5 --dry-run
python tools/flash.py esp32 --port COM5
```

Replace `COM5` with your serial port (e.g. `/dev/ttyUSB0` on Linux). Do **not** flash `spacepi_x4l_esp32_ota.bin` alone at `0x0000`; it is an application/OTA image for offset `0x10000`.

PowerShell alternatives are available in `tools/` (`Backup-GD32.ps1`, `Flash-GD32.ps1`, `Flash-ESP32.ps1`).

### Wi-Fi OTA updates

Once the GD32 bootloader is installed, an ST-Link is no longer needed:

1. Download or build `spacepi_x4l_esp32_ota.bin`.
2. Open `http://filament-dryer.local/update` and upload the `.bin` file.
3. The ESP32 reboots, checks the GD32 version, automatically flashes the embedded GD32 app over UART if needed, and re-syncs all settings (hi-temp, calibration, profiles, language, °C/°F).

## Optional Klipper and Moonraker integration

Files in [`klipper/`](./klipper/) expose chamber status, heaters, Mainsail time sliders, and G-code controls:

1. Copy `klipper/http_dryer.py` into Klipper's `klippy/extras/` and `klipper/dryer.py` into Moonraker's `moonraker/components/`.
2. Merge `klipper/moonraker.cfg` into your Moonraker config (avoid duplicate sections).
3. Include `klipper/dryer.cfg` in your printer configuration.
4. Restart Klipper and Moonraker.

Macros: `DRYER_START`, `DRYER_STOP`, `DRYER_AUTO`, `DRYER_STATUS`. `DRYER_START` supports targets up to 90 °C (enforced by the ESP32/GD32 based on High-Temp mode).

> **Security note:** The ESP32 HTTP API has no authentication. Keep the dryer and Moonraker on a trusted local network.

## Build and releases

```shell
pio run -e gd32f303cb_boot
pio run -e gd32f303cb_app
pio run -e esp32c3_supermini
```

GitHub Actions builds all three targets and packages release binaries. Pushing a `v*` tag creates a GitHub Release.

## License

Distributed under **GNU GPL-3.0-only**; see [LICENSE](LICENSE).
