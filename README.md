# Creality Space Pi X4L – Custom Firmware (GD32 + ESP32-C3)

Open-source, local-first custom firmware for the **Creality Space Pi X4L** filament dryer (mainboard with **GD32F303CB**), paired with an **ESP32-C3 Super Mini** for Wi-Fi, Web UI, MQTT, Auto-Dry, and one-click All-in-One OTA updates.

> **Hardware Compatibility Notice:**  
> This firmware is strictly for the **Space Pi X4L** based on the **GD32F303CB** (ARM Cortex-M4) MCU.  
> Older **Space Pi / Space Pi Plus (X2, DB-04)** models use an **STC32 (8051)** microcontroller and are **not supported**.

---

## Features

- **Independent L/R Chamber Control:** Separate temperature targets (up to 70 °C), timers, presets, and local button controls.
- **Hardware Safety on GD32:** Independent watchdog, 85 °C hard chamber cutoff, and 140 °C NTC overtemp protection. An active drying cycle continues if the ESP32 link is lost. During active heating, the GD32 commands the fan on and delays heater output for three seconds; after heating, it runs the fan for at least 60 seconds and until the NTC is at or below 45 °C (15-minute maximum).
- **Preheat and RH Finish:** The drying timer starts after the target temperature has been stable for 30 seconds. Optionally continue drying until humidity is at or below the selected threshold for five minutes, with a four-hour extension limit.
- **Programmable Filament Presets:** Configure up to 12 named profiles online with temperature, minimum time, and optional RH finish. Four built-in profiles remain available when the ESP32 link is absent.
- **Celsius / Fahrenheit (`°C` / `°F`):** Switchable display units via UART (`UNIT C` / `UNIT F`).
- **ESP32-C3 Web UI & Setup Wizard:** Built-in captive portal AP (`Filament-Dryer-Setup`) for Wi-Fi & MQTT configuration, live status dashboard, and humidity-triggered **Auto-Dry**.
- **All-in-One OTA Updates:** A custom 8 KB UART bootloader on the GD32 allows the ESP32-C3 to embed and automatically flash the GD32 firmware over UART whenever a new release is uploaded via `/update`.

### Drying Cycle Controls

- The optional RH finish can be enabled in the web UI or from the physical LCD controls. Its target is adjustable from 5% to 60% RH; the default is 20%.
- LCD preset selection uses the existing **SET → preset → + / -** controls; a long press starts the selected profile. Online, the number of profiles follows the saved Web UI count (up to 12); without ESP32, the four built-in profiles are restored. Profile changes affect future starts, not an already-running cycle.
- Configure profile names (1–6 letters/digits), temperature, duration, and optional RH finish in **Programovatelné profily** in the Web UI. The small segmented LCD displays the short label using approximate 7-segment letter shapes.
- Per-chamber AHT20 calibration is available in the web UI and through HTTP/MQTT. Temperature correction is limited to ±5 °C and RH correction to ±15 percentage points; both default to zero. Corrections affect normal readings and control, not raw overtemperature protection. Values are stored in ESP32 NVS and reapplied to the GD32 over UART.
- On the LCD, press **SET** to cycle through temperature, time, preset, RH finish on/off, and RH target. Use **+ / -** to change the selected value; the RH options are identified by `RH ON`, `RH OFF`, and `RH SET`.
- While the GD32 is preheating, the LCD shows `PRE` and blinks the heater indicator. The selected minimum drying time begins only after the target temperature remains stable for 30 seconds.
- If either the chamber AHT20 or heater NTC becomes invalid, that chamber stops heating and reports a sensor fault; it does not automatically resume when the sensor recovers.
- The GD32 reports a no-rise fault if NTC temperature fails to rise by 3 °C during three minutes of sustained heater demand above 50%. It also latches a suspected stuck-heater fault if the NTC rises more than 10 °C from its off-state minimum and exceeds 60 °C; inspect the heater switching hardware before resetting the controller. Fan control checks only the commanded output, not actual fan rotation or airflow.
- After that minimum time, enabled RH finish continues for up to four hours and completes when the RH target is met continuously for five minutes. If the RH sensor is unavailable or the target is not reached before the extension limit, the cycle stops with a fault.
- HTTP calibration example: `POST /api/cal?zone=L&temp_offset=1.2&rh_offset=-3.0`. MQTT uses `<mqtt_base>/L/cal/set` with payload `1.2,-3.0` (or `R` for the other chamber). The values are also included in the `/api/status` and `<mqtt_base>/status` JSON.
- HTTP preset configuration: `GET /api/presets`, then `POST /api/preset_count?count=6` and `POST /api/preset?slot=4&label=NYLON&target=65&minutes=360&rh_finish=1&rh_target=20`. MQTT uses `<mqtt_base>/preset/count/set` (count) and the zero-based `<mqtt_base>/preset/4/set` with payload `NYLON,65,360,1,20`; profile data is published retained on `<mqtt_base>/presets`.

---

## Wiring (GD32 ↔ ESP32-C3 Super Mini)

| GD32F303CB | ESP32-C3 Super Mini | Function |
| :--- | :--- | :--- |
| `PB6` (USART0 TX) | `GPIO20` (RX) | UART 115200 8N1 |
| `PB7` (USART0 RX) | `GPIO21` (TX) | UART 115200 8N1 |
| `GND` | `GND` | Common Ground |
| LCD connector `J12` pin 3 (5 V) | `5V` | ESP power; verify voltage on your board revision |

On the documented `Dryer_Pro_V14` board, the 5 V rail is produced by an AMS1117 from 12 V and is available at J12 pin 3. The linear regulator may become hot when powering the ESP32; monitor it during operation and use a 12 V-to-5 V buck converter if it gets too hot or the 5 V rail sags. Do not connect the ESP32's USB power and dryer 5 V at the same time.

---

## Installation

### 1. First-Time Flash (ST-Link + USB-C)

1. Download the firmware artifacts from the [Releases](../../releases) page or the GitHub Actions artifact.
2. Before overwriting the GD32, optionally back up its existing flash using the procedure below.
3. Flash **`gd32_full_flash.bin`** to the GD32F303CB at address **`0x08000000`** using an ST-Link (this image already combines the 8 KB bootloader at `0x08000000` and the application at `0x08002000`).
4. Extract the ESP32 component files and flash the ESP32-C3 Super Mini via USB-C using the script below.

Before flashing, make a read-only backup of the GD32 flash on Windows:

```powershell
.\tools\Backup-GD32.ps1 -WhatIf
.\tools\Backup-GD32.ps1
```

The script reads flash twice, compares the SHA-256 hashes, and only saves the image if both reads match. Backups and their checksum files are stored under `backup/`, which is ignored by Git. It refuses to read when protection is active and never changes protection settings. Disconnect the dryer from mains before connecting the ST-Link; the script may retry the connection under reset if a normal SWD connection fails.

Then flash and verify the GD32 image over SWD. Download and extract `gd32_full_flash.bin` from GitHub Actions (or a Release), then run:

```powershell
.\tools\Flash-GD32.ps1 -FirmwarePath .\gd32_full_flash.bin -WhatIf
.\tools\Flash-GD32.ps1 -FirmwarePath .\gd32_full_flash.bin
```

The first command only previews the operation. The second requires OpenOCD and a connected ST-Link over SWD; it programs at `0x08000000`, verifies the image, then resets the target. It does not build firmware locally. If OpenOCD is not installed, it can be installed with `python -m platformio pkg install -g -t platformio/tool-openocd`. The script requires confirmation that the dryer is disconnected from mains before programming.

To flash the ESP32-C3 from the extracted Actions artifact, identify its serial port (for example `COM5`) and run:

```powershell
.\tools\Flash-ESP32.ps1 -FirmwareDirectory .\release -Port COM5 -WhatIf
.\tools\Flash-ESP32.ps1 -FirmwareDirectory .\release -Port COM5
```

The script writes the bootloader, partition table, `boot_app0`, and application at the same offsets PlatformIO uses, and asks esptool to verify the writes. It does not erase the entire flash, so the NVS data partition is not deliberately erased. The `spacepi_x4l_esp32_ota.bin` file is the application image at `0x10000`; do not flash it alone at address `0x0000`. The script requires Python with PlatformIO and its `tool-esptoolpy` package; install the package if needed with `python -m platformio pkg install -g -t platformio/tool-esptoolpy`. Do not connect USB power while the ESP32 is also powered from the dryer 5 V rail.

### Cross-platform Python CLI

The same operations are also available through `tools/flash.py` on Windows, Linux, and macOS. If `--directory` or `--firmware` is omitted, the CLI downloads the required binaries from the latest published GitHub Release. Use `--tag vX.Y.Z` to select a specific release, or pass a local directory/image to work offline. `--dry-run` still downloads and checks the images but never programs the device.

```shell
python tools/flash.py backup --dry-run
python tools/flash.py backup
python tools/flash.py gd32 --dry-run
python tools/flash.py gd32
python tools/flash.py gd32 --tag v1.2.3
python tools/flash.py gd32 --firmware ./gd32_full_flash.bin
python tools/flash.py esp32 --port COM5 --dry-run
python tools/flash.py esp32 --port COM5
python tools/flash.py esp32 --tag v1.2.3 --port COM5
python tools/flash.py esp32 --directory ./release --port COM5
```

The CLI itself uses Python 3.8+ and the standard library. It does not install PlatformIO, OpenOCD, or esptool automatically: ESP32 flashing requires PlatformIO and its `tool-esptoolpy` package (see the install command above), while GD32 operations require OpenOCD, which can be installed with `python -m platformio pkg install -g -t platformio/tool-openocd`. The CLI can locate an existing OpenOCD on `PATH`, in the PlatformIO package directory, or via `--openocd` / `OPENOCD`. On Linux, use the serial device path for `--port`, for example `/dev/ttyUSB0`.

For private repositories, authenticate with `gh auth login` or set `GH_TOKEN` / `GITHUB_TOKEN` to a token with repository read access. The tool uses the token only for GitHub requests and does not print it. Automatic download requires a published GitHub Release; the Actions workflow publishes one when a `v*` tag is pushed. The PowerShell scripts remain available as Windows alternatives and continue to use local extracted artifacts.

### 2. Future Updates (All-in-One Wi-Fi OTA)

Once the bootloader is installed, you no longer need an ST-Link:

1. Download **`spacepi_x4l_esp32_ota.bin`** from the latest Release.
2. Open `http://filament-dryer.local/update` in your browser and upload the file.
3. The ESP32 updates itself, reboots, checks the GD32 version via `VER`, and automatically flashes the embedded GD32 firmware over UART if needed.

---

## Building from Source

This repository uses a unified [PlatformIO](https://platformio.org/) project containing all three targets (`gd32f303cb_boot`, `gd32f303cb_app`, `esp32c3_supermini`).

```bash
# Build bootloader, GD32 app (auto-copies to mcu_fw.bin), and ESP32 all-in-one firmware
pio run
```

To trigger an automated GitHub Release build:

```bash
git tag v1.0.0
git push origin v1.0.0
```

## License

This project is distributed under **GNU GPL-3.0-only**; see [LICENSE](./LICENSE). Third-party dependencies retain their respective licenses.
