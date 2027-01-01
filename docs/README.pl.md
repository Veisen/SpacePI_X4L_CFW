# Space Pi X4L – Custom Firmware

**Języki:** [English](../README.md) | [Čeština](README.cs.md) | [Deutsch](README.de.md) | Polski

[![Build and release](https://github.com/Veisen/SpacePI_X4L_CFW/actions/workflows/build.yml/badge.svg)](https://github.com/Veisen/SpacePI_X4L_CFW/actions/workflows/build.yml)
[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg)](../LICENSE)

Lokalne custom firmware dla **Creality Space Pi X4L**: kontroler **GD32F303CB** wraz z modułem **ESP32-C3 Super Mini** do obsługi Wi-Fi, panelu webowego, MQTT oraz aktualizacji OTA.

> **Kompatybilność:** Wyłącznie Space Pi X4L z **GD32F303CB**. Modele X2 oraz DB-04 używają STC32 i nie są wspierane.
>
> **Uwaga (230 V):** Przed otwarciem suszarki lub podłączeniem ST-Linka odłącz ją od sieci. Nigdy nie zasilaj ESP32 jednocześnie przez USB i linię 5 V suszarki.

## Funkcje i bezpieczeństwo

- Niezależne sterowanie lewą (`L`) i prawą (`R`) komorą (temperatura, czas, profile, przyciski LCD).
- Domyślny limit 70 °C; opcjonalny tryb High-Temp do 90 °C (limit awaryjny 105 °C).
- Do 12 profili filamentów zarządzanych przez okno **+ Dodaj typ / Edytuj / Usuń** w panelu WWW.
- Odświeżony ciemny panel webowy, statusy w formie etykiet (`RĘCZNIE` / `DRUK` / `PAUZA (RH OK)`), **12-godzinny wykres SVG**, zwijane sekcje **Ustawienia pauzy RH** i **Auto-Dry i kalibracja** oraz spójne strony `/setup` i `/update`.
- Ochrona przed przesuszeniem (`DRY_CYCLE_HOLD`): wstrzymuje grzanie po 5 min przy RH ≤ cel (konfigurowalne) i wznawia po wzroście o histerezę (+5% przez 30 s); opcjonalny **tryb ciągły** (`continuous=1` / `keep_dry`).
- 8 języków (CZ, EN, DE, PL, SK, RU, FR, ES) oraz globalny wybór **°C / °F** (synchronizowany z LCD).
- **Zabezpieczenia:** watchdog, odcięcie komory 85 °C / 105 °C, limit NTC 140 °C, debounce błędów AHT20 (3 kolejne błędy), `HEATER_NO_RISE`, zatrzask `HEATER_STUCK_ON`, wyprzedzenie i wybieg wentylatorów.

Szczegółowy opis przycisków i wyświetlacza znajdziesz w [instrukcji LCD i sterowania lokalnego](lcd-guide-pl.md).

## Okablowanie (UART i zasilanie 5 V z gniazda LCD)

| GD32F303CB / Płyta | ESP32-C3 Super Mini | Funkcja | Kolor przewodu na zdjęciach |
| --- | --- | --- | --- |
| `PB6` (USART0 TX) | `GPIO20` (RX) | UART 115200 8N1 | Zielony |
| `PB7` (USART0 RX) | `GPIO21` (TX) | UART 115200 8N1 | Biały |
| `GND` | `GND` | Wspólna masa | Czarny |
| Złącze LCD `J12`, pin 3 | `5V` | Zasilanie 5 V (sprawdź napięcie!) | Czerwony |

### 1. Połączenia na module ESP32-C3 Super Mini

![Zbliżenie ESP32-C3 Super Mini z przylutowanymi przewodami zasilania i UART](images/esp32-c3-closeup.png)

*Spód modułu ESP32-C3 Super Mini: **czerwony** = `5V`, **czarny** = `GND`, **zielony** = `GPIO20` (RX), **biały** = `GPIO21` (TX). Zawsze sprawdź oznaczenia na swoim module.*

### 2. Podłączenie UART i GND do płyty GD32

![ESP32-C3 podłączony do złącza UART na płycie głównej](images/esp32-connected-controller.png)

*Przewody UART (**zielony** / **biały**) i **GND** (**czarny**) podłączone do złącza UART obok gniazda LCD na płycie GD32. Sprawdź skrzyżowanie TX/RX (`PB6` → `GPIO20`, `PB7` → `GPIO21`).*

### 3. Pobór 5 V z tylnej strony płytki LCD

![Tył płytki LCD z czerwonym przewodem 5 V](images/lcd-board-rear.png)

*Tył płytki LCD: **czerwony** przewód 5 V przylutowany do pinu złącza LCD u góry po prawej. Poniżej znajdują się pola SWD (`VCC`, `DIO`, `CLK`, `GND`, `RST`). Zmierz napięcie multimetrem przed podłączeniem ESP32.*

### Pinout `Dryer_Pro_V14` (GD32F303CB)

- Grzałka PTC Lewa / Prawa: `PA9` / `PA10` (aktywne HIGH)
- Wentylator 1 / 2: `PB0` / `PB1`
- NTC 1 / 2: `PA0` / `PA1`
- AHT20 Lewy / Prawy: `PB12/PB13` / `PB14/PB15` (Soft-I2C, `0x38`)
- LCD SCL / SDA: `PB10` / `PB11`
- USART0 TX / RX: `PB6` / `PB7` (115200 8N1)

## Flashowanie i aktualizacje OTA

```shell
python tools/flash.py backup
python tools/flash.py gd32
python tools/flash.py esp32 --port COM5
```

Po wgraniu bootloadera GD32 wystarczy przesłać `spacepi_x4l_esp32_ota.bin` przez `http://filament-dryer.local/update`.

## Build i licencja

```shell
pio run -e gd32f303cb_boot
pio run -e gd32f303cb_app
pio run -e esp32c3_supermini
```

**GNU GPL-3.0-only** — zobacz [LICENSE](../LICENSE).
