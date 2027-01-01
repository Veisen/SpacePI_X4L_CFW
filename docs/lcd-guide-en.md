# LCD and Local Controls Guide

**Languages:** English | [Čeština](lcd-guide-cs.md) | [Deutsch](lcd-guide-de.md) | [Polski](lcd-guide-pl.md)

This guide describes the front-panel buttons and segment LCD on the **Space Pi X4L**, verified against firmware `X4L-1.4.19`. The ESP32 is not required for local operation — language, temperature units, RH hold settings, and up to 12 profiles are persisted in the reserved last 2 KB Flash page of the GD32 (`0x0801F800`, outside the OTA region).

Always disconnect the dryer from mains before opening it.

## Buttons

| Button | Short press | Long press |
| --- | --- | --- |
| `L/R` (`PA2`) | Switches between the left (`L`) and right (`R`) chamber. Cancels editing on the previous chamber if active. | Hold for at least **1.5 s** to open the system menu for **units (`UnIt C` / `UnIt F`)** and **language (`LG CS`, `LG EN`, `LG DE`, `LG PL`, `LG SLO`, `LG RU`, `LG FR`, `LG ES`)**. Press `SET` to switch items, `+`/`−` to change. Saved to GD32 Flash (and synced to ESP32 when connected). |
| `+` (`PA4`) | Increases the active value. Starts temperature editing from the main screen. | — |
| `−` (`PA3`) | Decreases the active value. Starts temperature editing from the main screen. | — |
| `SET` / gear (`PA5`) | Cycles to the next editable item. | Hold for at least **1.5 s** to start or stop the selected chamber. |

Short-pressing `SET` cycles through these modes in order:

1. **Temperature** — temperature digits blink; `+` / `−` adjusts by `1 °C` (or `1 °F` in Fahrenheit mode) between `35 °C` and `70 °C` (`90 °C` in High-Temp mode) and switches the cycle label to manual (`USEr` / `rUCnI`).
2. **Duration** — timer digits blink; `+` / `−` adjusts in `30 min` steps between `0:30` and `24:00` and switches the cycle label to manual.
3. **Filament profile** — profile label blinks; `+` / `−` cycles stored profiles (4 built-in when ESP32 is offline: `PLA`, `TPU`, `PETG`, `PC`; up to 12 when synced) including each profile's `keep_dry` setting. Passing through this step with `SET` alone does **not** overwrite a running chamber's settings until you press `+` / `−`.
4. **Humidity finish (on/off)** — shows `RH-ON` or `RH-OFF`. Press `+` to enable, `−` to disable (also disables continuous mode).
5. **Humidity finish target** — shows `RH SET` and blinks the RH digits; `+` / `−` adjusts by `1%` between `5%` and `60%` (default `20%`).
6. **Continuous mode (`Cn-On` / `Cn-OFF`)** — press `+` to hold RH indefinitely until stopped (also enables `RH-ON` and previews `00:00:00`), `−` to disable.
7. **Return to normal view**.

On a running chamber, `+` / `−` changes apply immediately (via `BTN APPLY` when ESP32 is online, or locally on the GD32 when offline). After **5 seconds** of inactivity, editing exits automatically without stopping an active drying cycle.

## What the LCD displays

- **`L` or `R`** indicates the selected chamber.
- **Temperature and `°C` / `°F`** show the current AHT20 chamber reading (or the target preview while editing temperature or profile).
- **RH (%)** shows relative humidity (blinks the target while editing RH finish target, and blinks during the RH-finish phase).
- **Timer (`HH:MM:SS`)**:
  - during **preheat** (`HEAtUP`), shows the configured drying duration (countdown begins once target is stable for 30 s),
  - during **drying** and **RH hold** (`HOLD`), shows remaining time (or `00:00:00` in continuous mode),
  - during **RH finish**, shows remaining extension timeout (up to 4 hours).
- **7-segment heating bar animation** runs smoothly whenever heating is actively demanded (`ptc_active`) in both preheat and drying (stopped during `HOLD`).
- **6-character status label** shows the active profile, `HEAtUP` during preset preheat, `USEr` for manual start, `PrInt` for print-mode drying, `HOLD` while paused below the RH target, `RH-ON`/`RH-OFF`, `RH SET`, or `SENSOR` on fault (AHT20 faults require 3 consecutive failed reads). Due to 7-segment limits, some letters (`K`, `M`, `W`, `X`) render as `-`.
- A latched **`HEATER_STUCK_ON`** safety fault cannot be cleared with the buttons — inspect the heater/switching hardware first, then power-cycle the unit.

## Language and °C / °F selection

Choose both language and temperature unit from the top bar of the redesigned web dashboard (or on `/setup` and `/update`). Both settings are stored on the ESP32 and synced to the LCD while linked.

![Redesigned Space Pi X4L web dashboard showing language and temperature unit selectors in the top bar.](./images/dryer-web-dashboard.png)

Local buttons cannot change the unit or language. Conversion affects display and web UI inputs only; internal PID control, safety limits, and HTTP/MQTT APIs remain in °C. If the GD32 restarts while the ESP32 is disconnected, the LCD starts in **Czech** and **°C** until the ESP32 reconnects.

## Wiring photos

Photos of UART, GND, and the red 5 V power wire from the LCD connector are in the [Wiring section of README.md](../README.md#wiring). Always verify your board revision and check voltage with a multimeter before connecting the ESP32.
