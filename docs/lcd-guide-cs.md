# Návod k LCD a místnímu ovládání

Tento návod popisuje tlačítka na panelu Space Pi X4L a údaje na segmentovém LCD. ESP32 není potřeba k místnímu ovládání sušičky; pokud je ale připojené, pokračuje v synchronizaci nastavení a webového ovládání.

Před manipulací uvnitř sušičky ji odpoj od síťového napájení. Fotografie zapojení níže jsou pouze orientační.

## Tlačítka

| Tlačítko | Krátký stisk | Dlouhý stisk |
| --- | --- | --- |
| `L/R` | Přepne vybranou komoru mezi levou (`L`) a pravou (`R`). | — |
| `+` | Zvýší právě upravovanou hodnotu. Pokud se neupravuje žádná položka, začne upravovat teplotu. | — |
| `−` | Sníží právě upravovanou hodnotu. Pokud se neupravuje žádná položka, začne upravovat teplotu. | — |
| `SET` / tlačítko s ozubeným kolem | Přejde na další položku k úpravě. | Podržením alespoň 1,5 sekundy spustí nebo zastaví vybranou komoru. |

Po krátkém stisku `SET` se položky cyklí v tomto pořadí:

1. Teplota
2. Doba sušení
3. Filamentový profil
4. Dokončení podle vlhkosti zapnuto/vypnuto
5. Cílová vlhkost pro dokončení
6. Návrat na běžné zobrazení

Upravovaná čísla nebo profil blikají, pokud to daná obrazovka podporuje. V režimu dokončení podle vlhkosti LCD zobrazuje stav `ON` nebo `OFF`. Stisk `+` / `−` mění teplotu o jeden stupeň zvolené jednotky, dobu o 30 minut, profil přepíná na další/předchozí a cílovou vlhkost mění o jeden procentní bod. U běžící komory se změny použijí ihned.

Pokud se pět sekund nestiskne žádné tlačítko, úprava skončí a LCD se vrátí na běžnou obrazovku. Běžící sušení tím neskončí. Dlouhé podržení `SET` komoru spustí nebo zastaví.

## Co LCD zobrazuje

- `L` nebo `R` označuje vybranou komoru.
- Teplota a symbol `°C` / `°F` ukazují aktuální teplotu; při úpravě teploty se místo ní zobrazuje upravovaná hodnota.
- Hodnota RH je relativní vlhkost. Čas při sušení ukazuje zbývající dobu.
- Název profilu nebo krátký stavový popisek se zobrazuje na konci LCD. Segmentový displej nemá plnou znakovou sadu, proto jsou popisky zkrácené nebo přepsané bez diakritiky.
- Animovaný indikátor ukazuje, že je zapnuté topení.

![Zadní strana desky LCD s osazenými tlačítky; fotografie je orientační, nejde o pinout.](./images/lcd-board-rear.png)

*Zadní strana modulu LCD. Tlačítka ovládej z přední strany panelu.*

## Volba °C / °F

Jednotku zvol v rozbalovacím seznamu **Jednotky teploty** (v angličtině **Temperature unit**) v horní části webového dashboardu, případně v Nastavení nebo na stránce Update. Volba je společná pro zařízení, ukládá se v ESP32 a při aktivním spojení ESP32–GD32 předá LCD. Místní tlačítka jednotku nepřepínají.

![Dashboard s výběrem jazyka a teplotní jednotky v horní části.](./images/dryer-web-dashboard.png)

Převod ovlivňuje pouze zobrazení a hodnoty zadávané ve webovém UI. Regulace, bezpečnostní limity i hodnoty HTTP/MQTT API zůstávají v °C. Pokud se GD32 restartuje, zatímco je ESP32 odpojené, LCD do dalšího spojení s ESP32 používá °C.

## Fotografie zapojení ESP32

Následující snímky ukazují konkrétní sestavení ESP32-C3 a řídicí desky. Jsou pouze orientační: barvy vodičů ani jejich poloha na fotografii nejsou pinout. Pro zapojení použij tabulku v části [Wiring](../README.md#wiring) a ověř svou revizi desky.

![Detail modulu ESP32-C3 a připojených vodičů; barvy vodičů neurčují jejich funkci.](./images/esp32-c3-closeup.png)

*Detail modulu ESP32-C3 po připojení vodičů.*

![Místo připojení modulu ESP32-C3 k řídicí desce, označené červeným vodičem.](./images/esp32-connected-controller.png)

*Červený vodič na fotografii ukazuje propojení ESP32-C3 s řídicí deskou. Barva vodiče je pouze identifikační pro tento konkrétní snímek; zapojení pinů vždy ověř podle tabulky Wiring a své revize desky.*
