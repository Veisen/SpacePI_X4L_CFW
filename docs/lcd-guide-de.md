# LCD- und Tastenanleitung

**Sprachen:** [English](lcd-guide-en.md) | [Čeština](lcd-guide-cs.md) | Deutsch | [Polski](lcd-guide-pl.md)

Diese Anleitung beschreibt die Tasten und das Segment-LCD des **Space Pi X4L** (geprüft für Firmware `X4L-1.4.19`). Für die lokale Bedienung wird kein ESP32 benötigt — Sprache, Temperatureinheit, RH-Pausen-Einstellungen und bis zu 12 Profile werden in der reservierten letzten 2-KB-Flash-Seite des GD32 (`0x0801F800`, außerhalb von OTA) gespeichert.

Vor dem Öffnen immer den Netzstecker ziehen.

## Tasten

| Taste | Kurzer Druck | Langer Druck |
| --- | --- | --- |
| `L/R` (`PA2`) | Wechselt zwischen linker (`L`) und rechter (`R`) Kammer. Beendet eine laufende Bearbeitung der vorherigen Kammer. | Mindestens **1,5 s** halten für das Systemmenü **Einheit (`UnIt C`/`UnIt F`)** und **Sprache (`LG CS`/`EN`/`DE`/`PL`/`SLO`/`RU`/`FR`/`ES`)**. `SET` wechselt, `+`/`−` ändert. Wird im GD32-Flash gespeichert (und mit ESP32 synchronisiert). |
| `+` (`PA4`) | Erhöht den aktiven Wert. Startet vom Hauptbildschirm die Temperaturbearbeitung. | — |
| `−` (`PA3`) | Verringert den aktiven Wert. Startet vom Hauptbildschirm die Temperaturbearbeitung. | — |
| `SET` / Zahnrad (`PA5`) | Wechselt zum nächsten Bearbeitungspunkt. | Mindestens **1,5 s** halten, um die gewählte Kammer zu starten oder zu stoppen. |

Kurzes Drücken von `SET` schaltet in dieser Reihenfolge durch:

1. **Temperatur** — Ziffern blinken; `+` / `−` ändert um `1 °C` (bzw. `1 °F`) im Bereich `35 °C` bis `70 °C` (`90 °C` im High-Temp-Modus) und schaltet auf manuellen Modus (`HAnd`).
2. **Dauer** — Zeitanzeige blinkt; `+` / `−` ändert in `30 min`-Schritten (`0:30` bis `24:00`) und schaltet auf manuellen Modus (`HAnd`).
3. **Filamentprofil** — Profilname blinkt; `+` / `−` wählt gespeicherte Profile (offline 4 Standardprofile: `PLA`, `TPU`, `PETG`, `PC`; mit ESP32 bis zu 12) inklusive `keep_dry`. Das bloße Durchschalten mit `SET` überschreibt laufende Werte **nicht**, solange nicht `+` / `−` gedrückt wird.
4. **Feuchte-Ende (ein/aus)** — zeigt `RH-ON` oder `RH-OFF`. `+` aktiviert, `−` deaktiviert (deaktiviert auch den Dauerbetrieb).
5. **Ziel-Feuchte** — zeigt `RHSOLL`, RH-Ziffern blinken; `+` / `−` ändert um `1 %` (`5–60 %`, Standard `20 %`).
6. **Dauerbetrieb (`Cn-On` / `Cn-OFF`)** — `+` aktiviert unbegrenztes RH-Halten (aktiviert auch `RH-ON`, Vorschau `00:00:00`), `−` deaktiviert.
7. **Zurück zur Normalansicht**.

Bei einer laufenden Kammer wirken Änderungen per `+` / `−` sofort. Nach **5 Sekunden** ohne Eingabe endet der Bearbeitungsmodus, ohne den Trocknungszyklus zu stoppen.

## LCD-Anzeige

- **`L` / `R`**: gewählte Kammer.
- **Temperatur & `°C` / `°F`**: aktueller AHT20-Wert (beim Bearbeiten der Zielwert).
- **RH (%)**: relative Luftfeuchte (blinkt beim Bearbeiten des Ziels und in der Feuchte-Endphase).
- **Zeit (`HH:MM:SS`)**: beim Vorheizen (`HEIZ`) die eingestellte Gesamtdauer (Countdown startet nach 30 s stabiler Zieltemperatur), beim Trocknen und in der RH-Pause (`PAUSE`) die Restzeit (oder `00:00:00` im Dauerbetrieb), beim Feuchte-Ende das verbleibende Verlängerungslimit (max. 4 h).
- **7-stufige Heiz-Animation**: läuft gleichmäßig bei aktiver Heizanforderung (`ptc_active`), pausiert während `PAUSE`.
- **6-stelliger Text**: Profilname, `HEIZ` beim Vorheizen, `HAnd` im manuellen Modus, `PrInt` beim Druck, `PAUSE` bei erreichter Ziel-RH, `RH-ON`/`RH-OFF`, `RHSOLL` oder `SENSOR` bei Sensorfehler (AHT20 nach 3 aufeinanderfolgenden Fehlern). Die Zeichen `K`, `M`, `W`, `X` erscheinen auf dem Segmentdisplay als `-`.
- Ein verriegelter **`HEATER_STUCK_ON`**-Fehler lässt sich nicht per Taste löschen — zuerst Hardware prüfen, dann neu starten.

## Sprache und °C / °F

Sprache und Temperatureinheit werden in der oberen Leiste der Web-UI (oder auf `/setup` und `/update`) gewählt und auf dem LCD synchronisiert.

![Neues Space Pi X4L Web-Dashboard mit Sprach- und Einheitenwahl.](./images/dryer-web-dashboard.png)

Nach einem GD32-Neustart ohne ESP32 startet das LCD in **Tschechisch** und **°C**, bis der ESP32 wieder verbunden ist.

## Verkabelungsfotos

Fotos von UART, GND und dem roten 5-V-Kabel am LCD-Stecker findest du in [README.de.md](README.de.md#verkabelung-uart-und-5-v-vom-lcd-anschluss).
