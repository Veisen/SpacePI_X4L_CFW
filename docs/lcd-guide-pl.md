# Instrukcja LCD i sterowania lokalnego

**Języki:** [English](lcd-guide-en.md) | [Čeština](lcd-guide-cs.md) | [Deutsch](lcd-guide-de.md) | Polski

Ten poradnik opisuje przyciski oraz wyświetlacz LCD suszarki **Space Pi X4L** zgodnie z firmware `X4L-1.4.17`. Do obsługi lokalnej nie jest wymagany ESP32 — język, jednostka temperatury, ustawienia pauzy RH oraz do 12 profili zapisują się w ostatniej zarezerwowanej stronie Flash 2 KB układu GD32 (`0x0801F800`, poza obszarem OTA).

Przed otwarciem suszarki zawsze odłącz ją od sieci 230 V.

## Przyciski

| Przycisk | Krótkie naciśnięcie | Długie naciśnięcie |
| --- | --- | --- |
| `L/R` (`PA2`) | Przełącza wybraną komorę między lewą (`L`) a prawą (`R`). Przerywa edycję poprzedniej komory. | Przytrzymaj **1,5 s**, aby otworzyć menu systemowe **jednostek (`UnIt C`/`UnIt F`)** i **języka (`LG CS`/`EN`/`DE`/`PL`/`SLO`/`RU`/`FR`/`ES`)**. `SET` przełącza, `+`/`−` zmienia. Zapisywane we Flash GD32 (i synchronizowane z ESP32). |
| `+` (`PA4`) | Zwiększa edytowaną wartość. Z ekranu głównego uruchamia edycję temperatury. | — |
| `−` (`PA3`) | Zmniejsza edytowaną wartość. Z ekranu głównego uruchamia edycję temperatury. | — |
| `SET` / koło zębate (`PA5`) | Przechodzi do kolejnego ustawienia. | Przytrzymanie przez co najmniej **1,5 s** uruchamia lub zatrzymuje komorę. |

Krótkie naciśnięcie `SET` przełącza tryby w kolejności:

1. **Temperatura** — cyfry migają; `+` / `−` zmienia o `1 °C` (lub `1 °F`) w zakresie `35–70 °C` (`90 °C` w trybie High-Temp) i przełącza na tryb ręczny (`rECZny`).
2. **Czas suszenia** — zegar miga; `+` / `−` zmienia co `30 min` (`0:30`–`24:00`) i przełącza na tryb ręczny (`rECZny`).
3. **Profil filamentu** — nazwa profilu miga; `+` / `−` przełącza profile (offline 4 domyślne: `PLA`, `TPU`, `PETG`, `PC`; z ESP32 do 12) razem z ustawieniem `keep_dry`. Samo przejście przyciskiem `SET` nie nadpisuje działającego cyklu, dopóki nie naciśniesz `+` / `−`.
4. **Zakończenie przy wilgotności (wł./wył.)** — pokazuje `RH-ON` lub `RH-OFF`. `+` włącza, `−` wyłącza (wyłącza też tryb ciągły).
5. **Docelowa wilgotność** — pokazuje `RH CEL`, cyfry RH migają; `+` / `−` zmienia o `1%` (`5–60%`, domyślnie `20%`).
6. **Tryb ciągły (`Cn-On` / `Cn-OFF`)** — `+` włącza utrzymywanie RH bez limitu czasu (włącza też `RH-ON`, podgląd `00:00:00`), `−` wyłącza.
7. **Powrót do widoku głównego**.

W działającej komorze zmiany `+` / `−` działają od razu. Po **5 sekundach** bezczynności tryb edycji wyłącza się bez przerywania suszenia.

## Co pokazuje LCD

- **`L` / `R`**: aktywna komora.
- **Temperatura i `°C` / `°F`**: bieżący odczyt AHT20 (lub podgląd celu w trybie edycji).
- **RH (%)**: wilgotność względna (miga podczas edycji celu oraz w fazie dosuszania RH).
- **Czas (`HH:MM:SS`)**: podczas nagrzewania (`GrZEJ`) pokazuje ustawiony czas (odliczanie rusza po 30 s stabilnej temperatury), podczas suszenia i pauzy RH (`PAUZA`) pozostały czas (lub `00:00:00` w trybie ciągłym), a w fazie RH pozostały limit wydłużenia (do 4 h).
- **7-segmentowa animacja grzania**: działa płynnie zawsze przy aktywnym żądaniu grzania (`ptc_active`), zatrzymuje się w trybie `PAUZA`.
- **Etykieta 6-znakowa**: nazwa profilu, `GrZEJ`, `rECZny` dla startu ręcznego, `PrInt` podczas druku, `PAUZA` przy osiągniętej wilgotności RH, `RH-ON`/`RH-OFF`, `RH CEL` albo `SENSOR` przy błędzie czujnika (AHT20 po 3 kolejnych nieudanych odczytach). Litery `K`, `M`, `W`, `X` wyświetlają się jako `-`.
- Zatrzask **`HEATER_STUCK_ON`** nie znika po naciśnięciu przycisku — sprawdź sprzęt i uruchom urządzenie ponownie.

## Wybór języka i °C / °F

Język i jednostkę wybierzesz w górnym pasku nowego panelu webowego (lub na `/setup` i `/update`).

![Nowy panel webowy Space Pi X4L z wyborem języka i jednostki temperatury.](./images/dryer-web-dashboard.png)

Po restarcie GD32 bez ESP32 wyświetlacz startuje z językiem **czeskim** i **°C** do momentu ponownego połączenia.

## Zdjęcia okablowania

Zdjęcia podłączenia UART, GND i czerwonego przewodu 5 V ze złącza LCD znajdziesz w [README.pl.md](README.pl.md#okablowanie-uart-i-zasilanie-5-v-z-gniazda-lcd).
