# Space Pi X4L Custom Firmware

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

- Independent left/right chamber targets, timers, presets, local controls, and status.
- Default target limit is 70 °C; the firmware's optional high-temperature mode allows up to 90 °C.
- Preheating completes after the target is stable for 30 seconds. Optional humidity finish requires the RH target to remain satisfied for five minutes and has a four-hour extension limit.
- Up to 12 user-configured filament profiles. Four built-in profiles are available when the ESP32 is disconnected.
- Web UI setup wizard creates the `Filament-Dryer-Setup` access point. The dashboard provides status, calibration, profiles, and humidity-based Auto-Dry.
- Dashboard, setup, and firmware update pages support Czech, English, German, Polish, Slovak, Russian, French, or Spanish. The device-wide choice is stored on the ESP32; LCD labels use short transliterations where the segment display supports them.
- Temperature units are selected device-wide in the web UI. The ESP32 stores the selection and sends it to the LCD; the LCD and web UI support both Celsius and Fahrenheit.
- ESP32 OTA uploads can include and automatically flash the matching GD32 application.

### Safety behavior

- GD32 protections include an independent watchdog, an 85 °C chamber cutoff, and 140 °C NTC overtemperature protection.
- Invalid chamber or NTC sensor readings stop heating for that chamber. Heating does not automatically resume when a sensor recovers.
- A no-rise fault is reported if the NTC fails to rise by 3 °C during three minutes of sustained heater demand above 50%.
- A suspected stuck-heater fault is latched if the NTC rises more than 10 °C from its off-state minimum and exceeds 60 °C.
- The GD32 turns the fan on during heating, delays heater output for three seconds at cycle start, and runs the fan for at least 60 seconds afterward, until the NTC is at or below 45 °C, or for a maximum of 15 minutes.
- Fan control verifies the commanded output only; it does **not** detect fan rotation or airflow. Inspect the heater switching hardware if a stuck-heater fault occurs.

The RH finish target is adjustable from 5% to 60% RH (default 20%). AHT20 calibration offsets are limited to ±5 °C and ±15 RH percentage points; they affect normal readings and control, not raw NTC overtemperature protection. Calibration and profiles are stored by the ESP32 and sent to the GD32.

### LCD and local controls

The LCD shows the selected chamber (L/R), temperature, humidity, remaining time, and status. Select Celsius or Fahrenheit using the temperature-unit selector in the web UI; the setting is saved by the ESP32 and synchronized to the LCD when the ESP32-GD32 link is active. The LCD buttons themselves do not change the unit. After a GD32 restart while the ESP32 is disconnected, the LCD uses Celsius until the ESP32 reconnects.

- Short-press the L/R button to switch the selected chamber.
- Press `SET` briefly to cycle through temperature, time, preset, humidity-finish on/off, and humidity-finish target editing. The edited digits or preset blink where supported; RH-finish mode shows its current on/off state.
- You can also press `+` / `−` from the normal screen to start temperature editing. Use them to change the selected value: one degree in the selected unit, 30 minutes, or 1 RH percentage point. In preset mode, `+` / `−` selects a profile.
- Hold `SET` for at least 1.5 seconds to start or stop the selected chamber.

The web UI displays converted temperatures and converts entries back to Celsius before sending control commands. Temperature control and safety limits remain in Celsius internally; HTTP and MQTT temperature values also remain in Celsius for API compatibility.

For the button sequence and annotated photos, see the [illustrated LCD and local-controls guide (Czech)](./docs/lcd-guide-cs.md).

### HTTP and MQTT quick reference

The HTTP API is available on the ESP32 on the local network:

```text
GET  /api/language
POST /api/language?lang=en
GET  /api/unit
POST /api/unit?unit=F
GET  /api/status
POST /api/set?zone=L&target=60&minutes=240&fan=1
POST /api/stop?zone=L
POST /api/auto?zone=L&enable=1&rh=25&target=60&minutes=180
POST /api/cal?zone=L&temp_offset=1.2&rh_offset=-3.0
```

Profiles are read with `GET /api/presets`; configure the count with `POST /api/preset_count?count=6`, then set a zero-based slot, for example `POST /api/preset?slot=4&label=NYLON&target=65&minutes=360&rh_finish=1&rh_target=20`.

When MQTT is configured, status is published to `<mqtt_base>/status`. Commands use `<mqtt_base>/L/set` and `<mqtt_base>/R/set`; calibration uses `<mqtt_base>/L/cal/set` with payload `1.2,-3.0`. Profile count uses `<mqtt_base>/preset/count/set`; a profile uses the zero-based topic `<mqtt_base>/preset/4/set` and payload `NYLON,65,360,1,20`.

## Wiring

| GD32F303CB | ESP32-C3 Super Mini | Function |
| --- | --- | --- |
| `PB6` (USART0 TX) | `GPIO20` (RX) | UART 115200 8N1 |
| `PB7` (USART0 RX) | `GPIO21` (TX) | UART 115200 8N1 |
| `GND` | `GND` | Common ground |
| LCD connector `J12`, pin 3 | `5V` | ESP32 power; verify the voltage on your board revision |

![Example showing where the ESP32-C3 module connects to the dryer controller; the red lead only marks the connection in this photo.](./docs/images/esp32-connected-controller.png)

*The photo shows the physical ESP32 connection point. Wire color is only an identifier in this image, not a pinout; follow the table above and verify your board revision.*

On the documented `Dryer_Pro_V14` board, J12 pin 3 supplies 5 V through an AMS1117 regulator from 12 V. Monitor the regulator and 5 V rail; use a 12 V-to-5 V buck converter if the regulator overheats or the rail sags.

### ST-Link to GD32 (SWD)

On the documented `Dryer_Pro_V14` board, the five J25 holes are labelled, in order, `RST GND CLK DIO VCC`. Soldering a header may be required. Connect the ST-Link V2 by signal:

| ST-Link V2 | J25 | GD32F303CB |
| --- | --- | --- |
| `3.3V` | `VCC` | Target supply for the documented board |
| `GND` | `GND` | Common ground |
| `SWCLK` | `CLK` | `PA14 / SWCLK` |
| `SWDIO` | `DIO` | `PA13 / SWDIO` |
| `NRST` | `RST` | Optional; the reference guide reports it is unreliable with OpenOCD |

![J25 SWD and J26 UART headers on the control board](https://raw.githubusercontent.com/3d-cnc/SpacePi-X4L/main/docs/photos/headers-j25-j26.webp)

The `3.3V` to `VCC` connection is documented for this board revision only: the reference guide uses it to power the GD32 while the dryer is unplugged from mains. Verify that your board is the same revision, check the ST-Link's output specifications, and follow the guide's isolation check before connecting. **Never connect 5 V, and remove the ST-Link 3.3 V lead before reconnecting mains.** Do not assume another board revision or ST-Link clone has the same pinout or power behavior. `SWO` is not used.

Photo and board-specific pinout: [3d-cnc/SpacePi-X4L hardware notes](https://github.com/3d-cnc/SpacePi-X4L/blob/main/docs/HARDWARE.md). See its [conversion guide](https://github.com/3d-cnc/SpacePi-X4L/blob/main/docs/GUIDE.md) for the isolation check and complete procedure. The linked project and its photo are MIT-licensed; see its [LICENSE](https://github.com/3d-cnc/SpacePi-X4L/blob/main/LICENSE) (copyright © 2026 3d-cnc).

## Flash and update

Download binaries from [GitHub Releases](https://github.com/Veisen/SpacePI_X4L_CFW/releases) or a GitHub Actions artifact. The cross-platform Python CLI can download the latest published release automatically; use `--tag` to select a version or pass local files for offline work.

### 1. Back up the GD32 first

```shell
python tools/flash.py backup --dry-run
python tools/flash.py backup
```

The backup command reads the GD32 flash twice, compares SHA-256 hashes, and saves the image only if they match. It refuses to read protected flash and never changes protection settings. Backups and checksum files are stored under the Git-ignored `backup/` directory.

### 2. Flash the GD32 over SWD

```shell
python tools/flash.py gd32 --dry-run
python tools/flash.py gd32
```

This programs and verifies `gd32_full_flash.bin` at `0x08000000`. The image contains the 8 KB bootloader followed by the application at `0x08002000`. The actual flash operation requires a connected ST-Link, OpenOCD, and confirmation that the dryer is disconnected from mains. It does not build firmware locally.

### 3. Flash the ESP32 over USB

```shell
python tools/flash.py esp32 --port COM5 --dry-run
python tools/flash.py esp32 --port COM5
```

Replace `COM5` with the ESP32 serial port (for example, `/dev/ttyUSB0` on Linux). The CLI writes the bootloader, partition table, `boot_app0`, and application at PlatformIO's offsets and verifies the writes. It does not deliberately erase the NVS data partition. `spacepi_x4l_esp32_ota.bin` is the application image at `0x10000`; do not flash it alone at address `0x0000`.

The CLI requires Python 3.8+ and the standard library. It does not install its external flashing tools:

- ESP32: PlatformIO and `tool-esptoolpy` (`python -m platformio pkg install -g -t platformio/tool-esptoolpy`)
- GD32: OpenOCD (`python -m platformio pkg install -g -t platformio/tool-openocd`)

For GD32 operations, the Python CLI automatically finds the OpenOCD Tcl scripts. If they are missing, it downloads and caches the scripts for the exact OpenOCD source revision on first use. This requires an internet connection; no manual `OPENOCD_SCRIPTS` setup is normally needed.

`--dry-run` previews the operation and does not program the device. Private repository downloads require `gh auth login` or `GH_TOKEN` / `GITHUB_TOKEN` with repository read access.

Windows PowerShell alternatives are available:

```powershell
.\tools\Backup-GD32.ps1 -WhatIf
.\tools\Backup-GD32.ps1
.\tools\Flash-GD32.ps1 -FirmwarePath .\gd32_full_flash.bin -WhatIf
.\tools\Flash-GD32.ps1 -FirmwarePath .\gd32_full_flash.bin
.\tools\Flash-ESP32.ps1 -FirmwareDirectory .\release -Port COM5 -WhatIf
.\tools\Flash-ESP32.ps1 -FirmwareDirectory .\release -Port COM5
```

### Wi-Fi updates

After the GD32 bootloader is installed, an ST-Link is not needed for normal updates:

1. Download `spacepi_x4l_esp32_ota.bin` from a release.
2. Open `http://filament-dryer.local/update` on the local network and upload the file.
3. The ESP32 reboots, checks the GD32 firmware version, and flashes the embedded GD32 application over UART if required.

## Optional Klipper and Moonraker integration

The optional files in [`klipper/`](./klipper/) provide G-code controls, heater status, Mainsail time sliders, and chamber readings.

1. Copy `klipper/http_dryer.py` into Klipper's `klippy/extras/` directory and `klipper/dryer.py` into Moonraker's `moonraker/components/` directory.
2. Merge `klipper/moonraker.cfg` into your Moonraker configuration. Avoid duplicate `[power dryer_l]`, `[power dryer_r]`, or `[dryer]` sections.
3. Include `klipper/dryer.cfg` from your existing printer configuration. `klipper/printer.cfg` is only a one-line example; do not replace your working configuration with it.
4. Restart Klipper and Moonraker.

The macros are `DRYER_START`, `DRYER_STOP`, `DRYER_AUTO`, and `DRYER_STATUS`. In Mainsail's temperature panel, chamber temperature and AHT20 humidity appear on the corresponding chamber row. `DRYER_PRINT_START` is an example for filament slots `FIL0`–`FIL3`; adapt it to your printer before calling it from `PRINT_START`.

These are remote controls/status proxies, not Klipper-managed heaters. They do not provide temperature-wait behavior (`M109` returns without waiting). The ESP32 HTTP API has no authentication: keep the dryer and Moonraker on a trusted network and do not expose the API to the public internet.

## Build and releases

The PlatformIO project has three environments:

```shell
pio run -e gd32f303cb_boot
pio run -e gd32f303cb_app
pio run -e esp32c3_supermini
```

Run `pio run` to build all targets. The ESP32 build embeds `mcu_fw.bin`; the post-build script updates it from the GD32 application. GitHub Actions builds the bootloader, checks that it fits in 8 KB, builds the GD32 application and ESP32 image, and packages release assets. Pushing a `v*` tag creates a GitHub Release.

## License

This project is distributed under **GNU GPL-3.0-only**; see [LICENSE](./LICENSE). Third-party dependencies retain their respective licenses.
