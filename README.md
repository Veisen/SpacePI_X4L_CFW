# Creality Space Pi X4L – Custom Firmware (GD32 + ESP32-C3)

Open-source, local-first custom firmware for the **Creality Space Pi X4L** filament dryer (mainboard with **GD32F303CB**), paired with an **ESP32-C3 Super Mini** for Wi-Fi, Web UI, MQTT, Auto-Dry, and one-click All-in-One OTA updates.

> **Hardware Compatibility Notice:**  
> This firmware is strictly for the **Space Pi X4L** based on the **GD32F303CB** (ARM Cortex-M4) MCU.  
> Older **Space Pi / Space Pi Plus (X2, DB-04)** models use an **STC32 (8051)** microcontroller and are **not supported**.

---

## Features

- **Independent L/R Chamber Control:** Separate temperature targets (up to 70 °C), timers, presets, and local button controls.
- **Hardware Safety on GD32:** Independent watchdog, 85 °C hard chamber cutoff, 140 °C NTC overtemp protection, and automatic heater shutdown on ESP32 link loss.
- **Celsius / Fahrenheit (`°C` / `°F`):** Switchable display units via UART (`UNIT C` / `UNIT F`).
- **ESP32-C3 Web UI & Setup Wizard:** Built-in captive portal AP (`Filament-Dryer-Setup`) for Wi-Fi & MQTT configuration, live status dashboard, and humidity-triggered **Auto-Dry**.
- **All-in-One OTA Updates:** A custom 8 KB UART bootloader on the GD32 allows the ESP32-C3 to embed and automatically flash the GD32 firmware over UART whenever a new release is uploaded via `/update`.

---

## Wiring (GD32 ↔ ESP32-C3 Super Mini)

| GD32F303CB | ESP32-C3 Super Mini | Function |
| :--- | :--- | :--- |
| `PB6` (USART0 TX) | `GPIO20` (RX) | UART 115200 8N1 |
| `PB7` (USART0 RX) | `GPIO21` (TX) | UART 115200 8N1 |
| `GND` | `GND` | Common Ground |
| `3.3V` / `5V` | `3V3` / `5V` | Power |

---

## Installation

### 1. First-Time Flash (ST-Link + USB-C)

1. Download `gd32_full_flash.bin` and `spacepi_x4l_esp32_ota.bin` from the [Releases](../../releases) page.
2. Flash **`gd32_full_flash.bin`** to the GD32F303CB at address **`0x08000000`** using an ST-Link (this image already combines the 8 KB bootloader at `0x08000000` and the application at `0x08002000`).
3. Flash the ESP32-C3 Super Mini via USB-C using PlatformIO (`pio run -e esp32c3_supermini -t upload`).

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
