# Návod k LCD a místnímu ovládání

**Jazyky:** [English](lcd-guide-en.md) | Čeština | [Deutsch](lcd-guide-de.md) | [Polski](lcd-guide-pl.md)

Tento návod popisuje tlačítka na panelu **Space Pi X4L** a údaje na segmentovém LCD přesně podle aktuálního firmwaru (`X4L-1.4.17`). ESP32 není pro místní ovládání nutný — jazyk, jednotky teploty, nastavení RH pauzy i až 12 profilů se ukládají do vyhrazené poslední 2KB stránky Flash paměti GD32 (`0x0801F800`, mimo oblast OTA aktualizací).

Před otevřením sušičky ji vždy odpoj ze síťového napájení.

## Tlačítka

| Tlačítko | Krátký stisk | Dlouhý stisk |
| --- | --- | --- |
| `L/R` (`PA2`) | Přepne vybranou komoru mezi levou (`L`) a pravou (`R`). Pokud právě upravuješ hodnotu, úprava se na původní komoře ukončí. | Podržením alespoň **1,5 s** otevře systémové menu pro **jednotky (`UnIt C` / `UnIt F`)** a **jazyk (`LG CS`, `LG EN`, `LG DE`, `LG PL`, `LG SLO`, `LG RU`, `LG FR`, `LG ES`)**. Krátkým stiskem `SET` přepneš mezi jednotkou a jazykem, `+`/`−` mění hodnotu. Změna se uloží do Flash GD32 (a při připojení i do ESP32). |
| `+` (`PA4`) | Zvýší upravovanou hodnotu. Na běžné obrazovce spustí úpravu teploty. | — |
| `−` (`PA3`) | Sníží upravovanou hodnotu. Na běžné obrazovce spustí úpravu teploty. | — |
| `SET` / ozubené kolo (`PA5`) | Posune se na další položku k úpravě. | Podržením alespoň **1,5 s** spustí nebo zastaví vybranou komoru. |

Po krátkém stisku `SET` se režim úprav cyklí v tomto pořadí:

1. **Teplota** — číslice teploty blikají, `+` / `−` mění o `1 °C` (nebo `1 °F` v režimu Fahrenheit) v rozsahu `35 °C` až `70 °C` (případně `90 °C` v High-Temp režimu) a přepne popisek cyklu na `rUCnI`.
2. **Doba sušení** — čas bliká, `+` / `−` mění o `30 min` v rozsahu `0:30` až `24:00` a přepne popisek cyklu na `rUCnI`.
3. **Filamentový profil** — název profilu bliká, `+` / `−` přepíná uložené profily (bez ESP32 jsou k dispozici 4 výchozí: `PLA`, `TPU`, `PETG`, `PC`; s ESP32 až 12) a přebere i jejich nastavení `keep_dry`. Samotný průchod přes tuto položku tlačítkem `SET` nepřepíše běžící teplotu ani čas, dokud nezmáčkneš `+` / `−`.
4. **Dokončení podle vlhkosti (zapnuto/vypnuto)** — zobrazí se `RH-ON` nebo `RH-OFF`. `+` zapne, `−` vypne (vypnutí vypne i nepřetržitý režim).
5. **Cílová vlhkost pro dokončení** — zobrazí se popisek `RH CIL` a hodnota RH bliká, `+` / `−` mění o `1 %` v rozsahu `5–60 %` (výchozí `20 %`).
6. **Nepřetržitý režim (`Cn-On` / `Cn-OFF`)** — `+` zapne nepřetržité udržování RH bez časového limitu (zároveň zapne `RH-ON` a jako náhled času zobrazí `00:00:00`), `−` vypne.
7. **Návrat na běžné zobrazení**.

U běžící komory se změna pomocí `+` / `−` použije okamžitě (buď se pošle přes ESP32 jako `BTN APPLY`, nebo se lokálně aktualizuje cyklus na GD32). Pokud se **5 sekund** nestiskne žádné tlačítko, režim úprav se ukončí bez zastavení běžícího sušení.

## Co LCD zobrazuje

- **`L` nebo `R`** označuje aktuálně zobrazenou a ovládanou komoru.
- **Teplota a `°C` / `°F`** ukazují aktuální teplotu z AHT20 (při úpravě teploty nebo profilu náhled cílové teploty).
- **RH (%)** ukazuje relativní vlhkost (při úpravě cílové vlhkosti blikající cíl; během fáze doušušování podle RH hodnota bliká).
- **Čas (`HH:MM:SS`)**:
  - při **předehřevu** (`OHrEU`) zobrazuje nastavenou délku cyklu (odpočet začne po 30 s stabilního dosažení cíle),
  - při **sušení** a v **RH pauze** (`PAUZA`) zobrazuje zbývající dobu cyklu (v nepřetržitém režimu `continuous=1` ukazuje `00:00:00`),
  - při **doušušování podle RH** zobrazuje zbývající limit prodloužení (až 4 hodiny).
- **Animovaný 7dílný indikátor** běží plynule vždy, když je topení aktivně požadováno (`ptc_active`) jak při předehřevu, tak při sušení. V pauze (`PAUZA`) je topení vypnuté.
- **Textový popisek (6 znaků)** ukazuje název profilu, `OHrEU` při předehřevu presetu, `rUCnI` při ručním startu, `PrInt` při spuštění z tiskového makra, `PAUZA` při ochraně proti přesušení (RH ≤ cíl), `RH-ON`/`RH-OFF`, `RH CIL` nebo `CIDLO` při chybě čidla (chyba AHT20 se vyhodnotí až po 3 po sobě jdoucích neplatných čteních). Kvůli limitu 7segmentového displeje se nepoužívá diakritika a některá písmena (`K`, `M`, `W`, `X`) se zobrazí jako `-`.
- Zablokovaná bezpečnostní chyba **`HEATER_STUCK_ON`** se nedá zrušit tlačítky — nejprve zkontroluj hardware topení/spínání a poté zařízení vypni a zapni.

## Volba jazyka a jednotek °C / °F

Jazyk i jednotku teploty vybereš v horní liště nového webového rozhraní (případně na stránkách `/setup` a `/update`). Obě volby jsou uložené v ESP32 a při aktivním spojení se synchronizují na LCD.

![Nové webové rozhraní Space Pi X4L s výběrem jazyka a jednotky teploty v horní liště.](./images/dryer-web-dashboard.png)

Místní tlačítka jednotku ani jazyk nepřepínají. Převod °C / °F ovlivňuje jen zobrazení a vstupy; regulace, bezpečnostní limity i HTTP/MQTT API zůstávají uvnitř v °C. Po restartu GD32 bez připojeného ESP32 se LCD spustí s výchozí **češtinou** a **°C**, dokud se ESP32 znovu nespojí.

## Fotografie zapojení

Fotografie propojení UART, GND a červeného 5V kabelu z konektoru LCD najdeš v části [Zapojení v českém README](README.cs.md#zapojení-uart-a-napájení-z-lcd) (nebo v anglickém [README.md](../README.md#wiring)). Před zapojením vždy ověř revizi své desky a napětí multimetrem.
