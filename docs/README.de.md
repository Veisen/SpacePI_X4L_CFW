# Space Pi X4L – Custom Firmware

**Sprachen:** [English](../README.md) | [Čeština](README.cs.md) | Deutsch | [Polski](README.pl.md)

[![Build and release](https://github.com/Veisen/SpacePI_X4L_CFW/actions/workflows/build.yml/badge.svg)](https://github.com/Veisen/SpacePI_X4L_CFW/actions/workflows/build.yml)
[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg)](../LICENSE)

Lokale Custom-Firmware für den **Creality Space Pi X4L**: **GD32F303CB**-Steuerung kombiniert mit einem **ESP32-C3 Super Mini** für WLAN, Web-UI, MQTT und OTA-Updates.

> **Kompatibilität:** Nur für den Space Pi X4L mit **GD32F303CB**. X2- und DB-04-Modelle nutzen einen STC32 und werden nicht unterstützt.
>
> **Netzspannung:** Gerät vor dem Öffnen oder Anschließen eines ST-Link vom Stromnetz trennen. Den ESP32 niemals gleichzeitig über USB und die 5-V-Schiene des Trockners versorgen.

## Funktionen und Sicherheit

- Unabhängige linke (`L`) und rechte (`R`) Kammer mit eigenem Zielwert, Timer, Profilen und lokaler Steuerung.
- Standardlimit 70 °C; optionaler High-Temp-Modus bis 90 °C (Notabschaltung 105 °C).
- Bis zu 12 Filamentprofile direkt über den **+ Typ hinzufügen / Bearbeiten / Löschen**-Dialog in der Web-UI.
- Überarbeitete dunkle Web-UI mit Status-Badges (`MANUELL` / `DRUCK` / `PAUSE (RH OK)`), Schnellstart-Profilen, **12-h-SVG-Verlaufsdiagramm**, einklappbaren **RH-Pausen-** und **Auto-Dry & Kalibrierung**-Einstellungen sowie einheitlichen `/setup`- und `/update`-Seiten.
- Schutz vor Übertrocknung (`DRY_CYCLE_HOLD`): pausiert die Heizung nach 5 min bei RH ≤ Ziel (konfigurierbar) und setzt fort, wenn RH um die Hysterese (+5 % für 30 s) steigt; optionaler **Dauerbetrieb** (`continuous=1` / `keep_dry`).
- 8 Sprachen (CZ, EN, DE, PL, SK, RU, FR, ES) und geräteweite Umschaltung **°C / °F** (inkl. LCD-Sync).
- **Sicherheitsfunktionen:** Watchdog, 85 °C / 105 °C Kammerabschaltung, 140 °C NTC-Schutz, AHT20-Debounce (3 Fehler in Folge), `HEATER_NO_RISE` (wird nicht mehr durch ESP32-TTL-Refresh zurückgesetzt), `HEATER_STUCK_ON`-Latch, Lüftervorlauf (3 s) und Nachlauf.

Eine ausführliche Beschreibung der Tasten und Anzeigen findest du in der [LCD- und Tastenanleitung](lcd-guide-de.md).

## Verkabelung (UART und 5 V vom LCD-Anschluss)

| GD32F303CB / Platine | ESP32-C3 Super Mini | Funktion | Kabelfarbe auf Fotos |
| --- | --- | --- | --- |
| `PB6` (USART0 TX) | `GPIO20` (RX) | UART 115200 8N1 | Grün |
| `PB7` (USART0 RX) | `GPIO21` (TX) | UART 115200 8N1 | Weiß |
| `GND` | `GND` | Gemeinsame Masse | Schwarz |
| LCD-Stecker `J12`, Pin 3 | `5V` | 5-V-Versorgung (Spannung prüfen!) | Rot |

### 1. Lötstellen am ESP32-C3 Super Mini

![Detailaufnahme des ESP32-C3 Super Mini mit Strom- und UART-Leitungen](images/esp32-c3-closeup.png)

*Unterseite des ESP32-C3 Super Mini: **rot** = `5V`, **schwarz** = `GND`, **grün** = `GPIO20` (RX), **weiß** = `GPIO21` (TX). Pinbelegung immer direkt auf dem eigenen Modul prüfen.*

### 2. UART und GND am GD32-Controller

![ESP32-C3 am UART-Anschluss der Hauptplatine](images/esp32-connected-controller.png)

*UART (**grün** / **weiß**) und **GND** (**schwarz**) am UART-Header neben dem LCD-Stecker der GD32-Hauptplatine. TX/RX-Kreuzung prüfen (`PB6` → `GPIO20`, `PB7` → `GPIO21`).*

### 3. 5-V-Abgriff auf der Rückseite der LCD-Platine

![Rückseite der LCD-Platine mit rotem 5-V-Kabel](images/lcd-board-rear.png)

*Rückseite der LCD-Platine: Das **rote** 5-V-Kabel ist oben rechts am LCD-Stecker angelötet. Darunter liegen die SWD-Pads (`VCC`, `DIO`, `CLK`, `GND`, `RST`). Spannung vor dem Anschließen mit einem Multimeter prüfen.*

### `Dryer_Pro_V14` Pinbelegung (GD32F303CB)

- PTC Links / Rechts: `PA9` / `PA10` (aktiv HIGH)
- Lüfter 1 / 2: `PB0` / `PB1`
- NTC 1 / 2: `PA0` / `PA1`
- AHT20 Links / Rechts: `PB12/PB13` / `PB14/PB15` (Soft-I2C, `0x38`)
- LCD SCL / SDA: `PB10` / `PB11`
- USART0 TX / RX: `PB6` / `PB7` (115200 8N1)

## Flashen und OTA-Update

```shell
python tools/flash.py backup
python tools/flash.py gd32
python tools/flash.py esp32 --port COM5
```

Nach Installation des GD32-Bootloaders genügt der Upload von `spacepi_x4l_esp32_ota.bin` über `http://filament-dryer.local/update`. Der ESP32 aktualisiert die GD32-App automatisch per UART und synchronisiert alle Einstellungen neu.

### HTTP-API (Kurzübersicht)

```text
GET  /api/status
GET  /api/presets
POST /api/set?zone=L&target=60&minutes=240&fan=1&rh_finish=1&rh_target=20&source=manual&continuous=0
POST /api/stop?zone=L
POST /api/preset?slot=4&label=NYLON&target=65&minutes=360&rh_finish=1&rh_target=20&keep_dry=1
GET  /api/history
GET  /api/rh_cfg
POST /api/rh_cfg?pause_s=300&hyst_pct=5&resume_s=30
POST /api/preset_delete?slot=4
```

## Build & Lizenz

```shell
pio run -e gd32f303cb_boot
pio run -e gd32f303cb_app
pio run -e esp32c3_supermini
```

**GNU GPL-3.0-only** — siehe [LICENSE](../LICENSE).
