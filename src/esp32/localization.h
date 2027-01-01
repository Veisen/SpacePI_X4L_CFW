#pragma once

static const char LANGUAGE_SCRIPT[] PROGMEM = R"LANG(
const LANGUAGES={
  cs:{
    lang:"Jazyk",temperatureUnit:"Jednotky teploty",dashboard:"Ovládání",setup:"Nastavení",setupTitle:"Průvodce Wi-Fi a MQTT",
    ota:"Aktualizace",firmwareUpdate:"Aktualizace firmware",updateRestarting:"OK, restartuji…",updateFailed:"CHYBA AKTUALIZACE",
    appTitle:"Filament Dryer",wifi:"Wi-Fi",highTemp:"VYSOKÁ TEPLOTA",
    profiles:"Programovatelné profily",count:"Počet",saveCount:"Uložit počet",stopAll:"STOP VŠE",
    left:"Levá komora (L)",right:"Pravá komora (R)",target:"Cíl",remaining:"Zbývá",phase:"Fáze",
    ready:"PŘIPRAVENO",preheat:"PŘEDEHŘEV",drying:"SUŠENÍ",rhFinish:"DOUŠUŠOVÁNÍ",
    sourceManual:"RUČNĚ",sourcePrint:"TISK",hold:"PAUZA (RH OK)",continuousLabel:"Bez časového limitu (do STOP)",
    keepDry:"Držet suchý (∞ / PAUZA)",historyGraph:"Historie (12 h)",
    rhHoldSettings:"Nastavení RH pauzy (proti přesušení)",pauseMin:"Pauza po (min)",hystRh:"Hystereze (+% RH)",resumeSec:"Obnovit po (s)",savedOk:"Uloženo",
    backupRestore:"Záloha a obnova nastavení (JSON)",exportJson:"Exportovat JSON",importJson:"Importovat JSON",
    importOk:"Importováno",importFailed:"Chyba importu",importInvalid:"Neplatný JSON soubor",importSkipped:"přeskočeno (High-Temp vypnuto)",
    installUpdate:"Stáhnout a nainstalovat",downloadingFw:"Stahuji a instaluji firmware z GitHubu…",stopBeforeUpdate:"Před aktualizací zastav obě komory!",
    ntc:"NTC",ptc:"PTC",fan:"VENTILÁTOR",start:"Start",minutes:"min",
    rhFinishCheck:"Dodušovat do RH ≤",calibrationT:"Kalibrace T",calibrate:"Kalibrovat",
    auto:"Auto ≥",save:"Uložit",stop:"STOP",presetName:"Název",humidity:"Vlhkost",
    sensorUnavailable:"RH ČIDLO NEDOSTUPNÉ",on:"ZAP",off:"VYP",
    gd32Online:"GD32 ONLINE",gd32Offline:"GD32 OFFLINE",httpError:"CHYBA HTTP",
    loadingNetworks:"-- načítám --",chooseNetwork:"-- vyber --",wifiNetwork:"Wi-Fi síť",
    ssid:"SSID",wifiPassword:"Heslo Wi-Fi",hostname:"Název zařízení",otaPassword:"OTA heslo",
    mqttBroker:"MQTT broker (prázdné = vypnuto)",mqttPort:"MQTT port",mqttUser:"MQTT uživatel",
    mqttPassword:"MQTT heslo",mqttBase:"Základní MQTT téma",
    highTempWarning:"Vysoká teplota (až 90 °C / 194 °F, nouzový limit 105 °C / 221 °F – na vlastní riziko!)",
    saveConnect:"Uložit a připojit",scanWifi:"Hledat Wi-Fi",savedConnecting:"Uloženo, připojuji k Wi-Fi…",
    upload:"Nahrát",languageSaveFailed:"Jazyk se nepodařilo uložit.",unitSaveFailed:"Jednotku se nepodařilo uložit.",
    presetSaveFailed:"Profil se nepodařilo uložit.",countSaveFailed:"Počet profilů se nepodařilo uložit.",
    calibrationFailed:"Kalibraci se nepodařilo uložit.",
    fault0:"BEZ CHYBY",fault1:"WATCHDOG",fault2:"ČAS VYPRŠEL",fault3:"PŘEHŘÁTÍ",
    fault4:"ČIDLO",fault5:"RH ČAS",fault6:"PŘEDEHŘEV ČAS",fault7:"NETOPÍ",
    fault8:"TOPÍ STÁLE",faultUnknown:"NEZNÁMÁ CHYBA",
    addProfile:"+ Přidat typ",editProfile:"Upravit profil",newProfile:"Nový profil",edit:"Upravit",del:"Smazat",
    cancel:"Zrušit",deleteConfirm:"Smazat profil?",presetDeleteFailed:"Profil se nepodařilo smazat.",
    nameHint:"A–Z, 0–9 (max 6 znaků)",manualControl:"Ruční nastavení",advancedSettings:"Auto-Dry a kalibrace",
    rhTargetLabel:"Cílová vlhkost (RH)",durationLabel:"Doba sušení",rhFinishShort:"RH ≤",
    heater:"Topení",lastOneHint:"Musí zůstat aspoň 1 profil",customTemp:"Teplota",temperatureLabel:"Teplota",
    updateAvailable:"Dostupná nová verze firmwaru",openUpdate:"Otevřít aktualizaci",checkUpdates:"Zkontrolovat aktualizace",
    checkingUpdates:"Kontroluji…",upToDate:"Firmware je aktuální",updateCheckFailed:"Kontrola selhala",
    currentVersion:"Aktuální verze",latestVersion:"Nejnovější verze",downloadOta:"Stáhnout OTA (.bin)",
    openRelease:"Otevřít release",wifiRequired:"Pro kontrolu je potřeba Wi-Fi",notCheckedYet:"Ještě nezkontrolováno",
    manualUploadTitle:"Nahrát firmware (.bin)",
    standby:"Standby",wakeUp:"Probudit",standbyBanner:"Úsporný režim aktivní — LCD je zhasnuté. Spuštěním komory nebo tlačítkem Probudit obnovíš provoz.",
    uploadingFw:"Nahrávám firmware…",verifyingReboot:"Nahráno, restartuji ESP32…",
    waitingReconnect:"Čekám, až se zařízení znovu připojí (může se aktualizovat i GD32)…",
    updateComplete:"Aktualizace dokončena!",redirecting:"Přesměrovávám na ovládání…",
    backToDashboard:"Zpět na ovládání",selectFileFirst:"Nejprve vyber soubor .bin",
    invalidFwFile:"Neplatný nebo prázdný soubor firmwaru"
  },
  en:{
    lang:"Language",temperatureUnit:"Temperature unit",dashboard:"Dashboard",setup:"Settings",setupTitle:"Wi-Fi & MQTT setup",
    ota:"Update",firmwareUpdate:"Firmware update",updateRestarting:"OK, restarting…",updateFailed:"UPDATE ERROR",
    appTitle:"Filament Dryer",wifi:"Wi-Fi",highTemp:"HIGH TEMP",
    profiles:"Programmable profiles",count:"Count",saveCount:"Save count",stopAll:"STOP ALL",
    left:"Left chamber (L)",right:"Right chamber (R)",target:"Target",remaining:"Remaining",phase:"Phase",
    ready:"READY",preheat:"PREHEAT",drying:"DRYING",rhFinish:"RH FINISH",
    sourceManual:"MANUAL",sourcePrint:"PRINT",hold:"HOLD (RH OK)",continuousLabel:"Continuous (until STOP)",
    keepDry:"Keep dry (∞ / HOLD)",historyGraph:"History (12 h)",
    rhHoldSettings:"RH hold settings (anti-overdry)",pauseMin:"Pause after (min)",hystRh:"Hysteresis (+% RH)",resumeSec:"Resume after (s)",savedOk:"Saved",
    backupRestore:"Backup & restore settings (JSON)",exportJson:"Export JSON",importJson:"Import JSON",
    importOk:"Imported",importFailed:"Import failed",importInvalid:"Invalid JSON backup file",importSkipped:"skipped (High-Temp off)",
    installUpdate:"Download & install",downloadingFw:"Downloading and installing firmware from GitHub…",stopBeforeUpdate:"Stop both chambers before updating!",
    ntc:"NTC",ptc:"PTC",fan:"FAN",start:"Start",minutes:"min",
    rhFinishCheck:"Finish at RH ≤",calibrationT:"Temperature calibration",calibrate:"Calibrate",
    auto:"Auto ≥",save:"Save",stop:"STOP",presetName:"Name",humidity:"Humidity",
    sensorUnavailable:"RH SENSOR UNAVAILABLE",on:"ON",off:"OFF",
    gd32Online:"GD32 ONLINE",gd32Offline:"GD32 OFFLINE",httpError:"HTTP ERROR",
    loadingNetworks:"-- scanning --",chooseNetwork:"-- select --",wifiNetwork:"Wi-Fi network",
    ssid:"SSID",wifiPassword:"Wi-Fi password",hostname:"Hostname",otaPassword:"OTA password",
    mqttBroker:"MQTT broker (blank = disabled)",mqttPort:"MQTT port",mqttUser:"MQTT user",
    mqttPassword:"MQTT password",mqttBase:"MQTT base topic",
    highTempWarning:"High-temperature override (up to 90 °C / 194 °F, emergency limit 105 °C / 221 °F — at your own risk!)",
    saveConnect:"Save and connect",scanWifi:"Scan Wi-Fi",savedConnecting:"Saved; connecting to Wi-Fi…",
    upload:"Upload",languageSaveFailed:"Could not save language.",unitSaveFailed:"Could not save temperature unit.",
    presetSaveFailed:"Could not save preset.",countSaveFailed:"Could not save profile count.",
    calibrationFailed:"Could not save calibration.",
    fault0:"NO FAULT",fault1:"WATCHDOG",fault2:"TIME EXPIRED",fault3:"OVERTEMP",
    fault4:"SENSOR",fault5:"RH TIMEOUT",fault6:"PREHEAT TIMEOUT",fault7:"NO HEAT",
    fault8:"HEATER STUCK ON",faultUnknown:"UNKNOWN FAULT",
    addProfile:"+ Add type",editProfile:"Edit profile",newProfile:"New profile",edit:"Edit",del:"Delete",
    cancel:"Cancel",deleteConfirm:"Delete profile?",presetDeleteFailed:"Could not delete profile.",
    nameHint:"A–Z, 0–9 (max 6 chars)",manualControl:"Manual control",advancedSettings:"Auto-Dry & calibration",
    rhTargetLabel:"Target humidity (RH)",durationLabel:"Duration",rhFinishShort:"RH ≤",
    heater:"Heater",lastOneHint:"At least 1 profile required",customTemp:"Target",temperatureLabel:"Temperature",
    updateAvailable:"New firmware available",openUpdate:"Open update",checkUpdates:"Check for updates",
    checkingUpdates:"Checking…",upToDate:"Firmware is up to date",updateCheckFailed:"Check failed",
    currentVersion:"Current version",latestVersion:"Latest version",downloadOta:"Download OTA (.bin)",
    openRelease:"Open release",wifiRequired:"Wi-Fi connection required",notCheckedYet:"Not checked yet",
    manualUploadTitle:"Upload firmware (.bin)",
    standby:"Standby",wakeUp:"Wake up",standbyBanner:"Standby active — LCD is off. Start a chamber or press Wake up to resume.",
    uploadingFw:"Uploading firmware…",verifyingReboot:"Uploaded, rebooting ESP32…",
    waitingReconnect:"Waiting for device to come back online (GD32 may also update)…",
    updateComplete:"Update complete!",redirecting:"Redirecting to dashboard…",
    backToDashboard:"Back to dashboard",selectFileFirst:"Please select a .bin file first",
    invalidFwFile:"Invalid or empty firmware file"
  },
  de:{
    lang:"Sprache",temperatureUnit:"Temperatureinheit",dashboard:"Übersicht",setup:"Einstellungen",setupTitle:"WLAN- und MQTT-Einrichtung",
    ota:"Update",firmwareUpdate:"Firmware-Update",updateRestarting:"OK, Neustart…",updateFailed:"UPDATE-FEHLER",
    appTitle:"Filament Dryer",wifi:"WLAN",highTemp:"HOHE TEMP.",
    profiles:"Trocknungsprofile",count:"Anzahl",saveCount:"Anzahl speichern",stopAll:"ALLE STOPPEN",
    left:"Linke Kammer (L)",right:"Rechte Kammer (R)",target:"Soll",remaining:"Restzeit",phase:"Phase",
    ready:"BEREIT",preheat:"VORHEIZEN",drying:"TROCKNEN",rhFinish:"RH-ENDE",
    sourceManual:"MANUELL",sourcePrint:"DRUCK",hold:"PAUSE (RH OK)",continuousLabel:"Dauerbetrieb (bis STOP)",
    keepDry:"Trocken halten (∞ / PAUSE)",historyGraph:"Verlauf (12 h)",
    rhHoldSettings:"RH-Pausen-Einstellungen",pauseMin:"Pause nach (min)",hystRh:"Hysterese (+% RH)",resumeSec:"Fortsetzen nach (s)",savedOk:"Gespeichert",
    backupRestore:"Sicherung & Wiederherstellung (JSON)",exportJson:"JSON exportieren",importJson:"JSON importieren",
    importOk:"Importiert",importFailed:"Import fehlgeschlagen",importInvalid:"Ungültige JSON-Datei",importSkipped:"übersprungen (High-Temp aus)",
    installUpdate:"Herunterladen & installieren",downloadingFw:"Firmware wird von GitHub geladen und installiert…",stopBeforeUpdate:"Beide Kammern vor dem Update stoppen!",
    ntc:"NTC",ptc:"PTC",fan:"LÜFTER",start:"Start",minutes:"Min.",
    rhFinishCheck:"Ende bei RH ≤",calibrationT:"Temperaturkalibrierung",calibrate:"Kalibrieren",
    auto:"Auto ≥",save:"Speichern",stop:"STOPP",presetName:"Name",humidity:"Feuchte",
    sensorUnavailable:"RH-SENSOR NICHT VERFÜGBAR",on:"EIN",off:"AUS",
    gd32Online:"GD32 ONLINE",gd32Offline:"GD32 OFFLINE",httpError:"HTTP-FEHLER",
    loadingNetworks:"-- suche --",chooseNetwork:"-- auswählen --",wifiNetwork:"WLAN-Netz",
    ssid:"SSID",wifiPassword:"WLAN-Passwort",hostname:"Gerätename",otaPassword:"OTA-Passwort",
    mqttBroker:"MQTT-Broker (leer = aus)",mqttPort:"MQTT-Port",mqttUser:"MQTT-Benutzer",
    mqttPassword:"MQTT-Passwort",mqttBase:"MQTT-Basisthema",
    highTempWarning:"Temperatur-Override (bis 90 °C / 194 °F, Notgrenze 105 °C / 221 °F – auf eigene Gefahr!)",
    saveConnect:"Speichern und verbinden",scanWifi:"WLAN suchen",savedConnecting:"Gespeichert; WLAN-Verbindung wird hergestellt…",
    upload:"Hochladen",languageSaveFailed:"Sprache konnte nicht gespeichert werden.",unitSaveFailed:"Temperatureinheit konnte nicht gespeichert werden.",
    presetSaveFailed:"Profil konnte nicht gespeichert werden.",countSaveFailed:"Profilanzahl konnte nicht gespeichert werden.",
    calibrationFailed:"Kalibrierung konnte nicht gespeichert werden.",
    fault0:"KEIN FEHLER",fault1:"WATCHDOG",fault2:"ZEIT ABGELAUFEN",fault3:"ÜBERTEMPERATUR",
    fault4:"SENSOR",fault5:"RH-ZEITLIMIT",fault6:"AUFWÄRMZEIT",fault7:"HEIZT NICHT",
    fault8:"HEIZUNG AN",faultUnknown:"UNBEKANNTER FEHLER",
    addProfile:"+ Typ hinzufügen",editProfile:"Profil bearbeiten",newProfile:"Neues Profil",edit:"Bearbeiten",del:"Löschen",
    cancel:"Abbrechen",deleteConfirm:"Profil löschen?",presetDeleteFailed:"Profil konnte nicht gelöscht werden.",
    nameHint:"A–Z, 0–9 (max. 6 Zeichen)",manualControl:"Manuelle Steuerung",advancedSettings:"Auto-Dry & Kalibrierung",
    rhTargetLabel:"Ziel-Feuchte (RH)",durationLabel:"Dauer",rhFinishShort:"RH ≤",
    heater:"Heizung",lastOneHint:"Mindestens 1 Profil erforderlich",customTemp:"Temperatur",temperatureLabel:"Temperatur",
    updateAvailable:"Neue Firmware verfügbar",openUpdate:"Update öffnen",checkUpdates:"Nach Updates suchen",
    checkingUpdates:"Prüfe…",upToDate:"Firmware ist aktuell",updateCheckFailed:"Prüfung fehlgeschlagen",
    currentVersion:"Aktuelle Version",latestVersion:"Neueste Version",downloadOta:"OTA herunterladen (.bin)",
    openRelease:"Release öffnen",wifiRequired:"WLAN-Verbindung erforderlich",notCheckedYet:"Noch nicht geprüft",
    manualUploadTitle:"Firmware hochladen (.bin)",
    standby:"Standby",wakeUp:"Aufwecken",standbyBanner:"Standby aktiv — LCD ist aus. Kammer starten oder Aufwecken drücken.",
    uploadingFw:"Firmware wird hochgeladen…",verifyingReboot:"Hochgeladen, ESP32 startet neu…",
    waitingReconnect:"Warte auf Wiederverbindung (GD32 wird ggf. aktualisiert)…",
    updateComplete:"Update abgeschlossen!",redirecting:"Weiterleitung zur Übersicht…",
    backToDashboard:"Zur Übersicht",selectFileFirst:"Bitte zuerst eine .bin-Datei wählen",
    invalidFwFile:"Ungültige oder leere Firmware-Datei"
  },
  pl:{
    lang:"Język",temperatureUnit:"Jednostka temperatury",dashboard:"Panel",setup:"Ustawienia",setupTitle:"Konfiguracja Wi-Fi i MQTT",
    ota:"Aktualizacja",firmwareUpdate:"Aktualizacja firmware",updateRestarting:"OK, ponowne uruchamianie…",updateFailed:"BŁĄD AKTUALIZACJI",
    appTitle:"Filament Dryer",wifi:"Wi-Fi",highTemp:"WYS. TEMP.",
    profiles:"Profile suszenia",count:"Liczba",saveCount:"Zapisz liczbę",stopAll:"STOP WSZYSTKO",
    left:"Lewa komora (L)",right:"Prawa komora (R)",target:"Cel",remaining:"Pozostało",phase:"Etap",
    ready:"GOTOWE",preheat:"NAGRZEW.",drying:"SUSZENIE",rhFinish:"KONIEC RH",
    sourceManual:"RĘCZNIE",sourcePrint:"DRUK",hold:"PAUZA (RH OK)",continuousLabel:"Bez limitu czasu (do STOP)",
    keepDry:"Utrzymuj suchy (∞ / PAUZA)",historyGraph:"Historia (12 h)",
    rhHoldSettings:"Ustawienia pauzy RH",pauseMin:"Pauza po (min)",hystRh:"Histereza (+% RH)",resumeSec:"Wznów po (s)",savedOk:"Zapisano",
    backupRestore:"Kopia i przywracanie ustawień (JSON)",exportJson:"Eksportuj JSON",importJson:"Importuj JSON",
    importOk:"Zaimportowano",importFailed:"Błąd importu",importInvalid:"Nieprawidłowy plik JSON",importSkipped:"pominięto (High-Temp wył.)",
    installUpdate:"Pobierz i zainstaluj",downloadingFw:"Pobieranie i instalacja firmware z GitHub…",stopBeforeUpdate:"Zatrzymaj obie komory przed aktualizacją!",
    ntc:"NTC",ptc:"PTC",fan:"WENT.",start:"Start",minutes:"min",
    rhFinishCheck:"Zakończ przy RH ≤",calibrationT:"Kalibracja temp.",calibrate:"Kalibruj",
    auto:"Auto ≥",save:"Zapisz",stop:"STOP",presetName:"Nazwa",humidity:"Wilgotność",
    sensorUnavailable:"CZUJNIK RH NIEDOSTĘPNY",on:"WŁ.",off:"WYŁ.",
    gd32Online:"GD32 ONLINE",gd32Offline:"GD32 OFFLINE",httpError:"BŁĄD HTTP",
    loadingNetworks:"-- skanowanie --",chooseNetwork:"-- wybierz --",wifiNetwork:"Sieć Wi-Fi",
    ssid:"SSID",wifiPassword:"Hasło Wi-Fi",hostname:"Nazwa hosta",otaPassword:"Hasło OTA",
    mqttBroker:"Broker MQTT (puste = wył.)",mqttPort:"Port MQTT",mqttUser:"Użytkownik MQTT",
    mqttPassword:"Hasło MQTT",mqttBase:"Temat bazowy MQTT",
    highTempWarning:"Limit temperatury (do 90 °C / 194 °F, awaryjny 105 °C / 221 °F – na własne ryzyko!)",
    saveConnect:"Zapisz i połącz",scanWifi:"Skanuj Wi-Fi",savedConnecting:"Zapisano; łączenie z Wi-Fi…",
    upload:"Wyślij",languageSaveFailed:"Nie udało się zapisać języka.",unitSaveFailed:"Nie udało się zapisać jednostki temperatury.",
    presetSaveFailed:"Nie udało się zapisać profilu.",countSaveFailed:"Nie udało się zapisać liczby profili.",
    calibrationFailed:"Nie udało się zapisać kalibracji.",
    fault0:"BRAK BŁĘDU",fault1:"WATCHDOG",fault2:"KONIEC CZASU",fault3:"PRZEGRZANIE",
    fault4:"CZUJNIK",fault5:"LIMIT RH",fault6:"LIMIT GRZANIA",fault7:"BRAK GRZANIA",
    fault8:"GRZAŁKA ON",faultUnknown:"NIEZNANY BŁĄD",
    addProfile:"+ Dodaj typ",editProfile:"Edytuj profil",newProfile:"Nowy profil",edit:"Edytuj",del:"Usuń",
    cancel:"Anuluj",deleteConfirm:"Usunąć profil?",presetDeleteFailed:"Nie udało się usunąć profilu.",
    nameHint:"A–Z, 0–9 (maks. 6 znaków)",manualControl:"Sterowanie ręczne",advancedSettings:"Auto-Dry i kalibracja",
    rhTargetLabel:"Docelowa wilgotność (RH)",durationLabel:"Czas",rhFinishShort:"RH ≤",
    heater:"Grzałka",lastOneHint:"Wymagany co najmniej 1 profil",customTemp:"Temperatura",temperatureLabel:"Temperatura",
    updateAvailable:"Dostępna nowa wersja firmware",openUpdate:"Otwórz aktualizację",checkUpdates:"Sprawdź aktualizacje",
    checkingUpdates:"Sprawdzanie…",upToDate:"Firmware jest aktualne",updateCheckFailed:"Sprawdzanie nie powiodło się",
    currentVersion:"Obecna wersja",latestVersion:"Najnowsza wersja",downloadOta:"Pobierz OTA (.bin)",
    openRelease:"Otwórz wydanie",wifiRequired:"Wymagane połączenie Wi-Fi",notCheckedYet:"Jeszcze nie sprawdzono",
    manualUploadTitle:"Prześlij firmware (.bin)",
    standby:"Standby",wakeUp:"Wybudź",standbyBanner:"Tryb standby aktywny — LCD wyłączone. Uruchom komorę lub kliknij Wybudź.",
    uploadingFw:"Przesyłanie firmware…",verifyingReboot:"Przesłano, restart ESP32…",
    waitingReconnect:"Oczekiwanie na ponowne połączenie (GD32 może się aktualizować)…",
    updateComplete:"Aktualizacja zakończona!",redirecting:"Przekierowanie do panelu…",
    backToDashboard:"Wróć do panelu",selectFileFirst:"Najpierw wybierz plik .bin",
    invalidFwFile:"Nieprawidłowy lub pusty plik firmware"
  },
  sk:{
    lang:"Jazyk",temperatureUnit:"Jednotky teploty",dashboard:"Ovládanie",setup:"Nastavenia",setupTitle:"Nastavenie Wi-Fi a MQTT",
    ota:"Aktualizácia",firmwareUpdate:"Aktualizácia firmvéru",updateRestarting:"OK, reštartujem…",updateFailed:"CHYBA AKTUALIZÁCIE",
    appTitle:"Filament Dryer",wifi:"Wi-Fi",highTemp:"VYS. TEPLOTA",
    profiles:"Profily sušenia",count:"Počet",saveCount:"Uložiť počet",stopAll:"STOP VŠETKO",
    left:"Ľavá komora (L)",right:"Pravá komora (R)",target:"Cieľ",remaining:"Zostáva",phase:"Fáza",
    ready:"PRIPRAVENÉ",preheat:"PREDOHREV",drying:"SUŠENIE",rhFinish:"DOUŠUŠENIE RH",
    sourceManual:"RUČNE",sourcePrint:"TLAČ",hold:"PAUZA (RH OK)",continuousLabel:"Bez časového limitu (do STOP)",
    keepDry:"Držať suchý (∞ / PAUZA)",historyGraph:"História (12 h)",
    rhHoldSettings:"Nastavenie RH pauzy (proti presušeniu)",pauseMin:"Pauza po (min)",hystRh:"Hysteréza (+% RH)",resumeSec:"Obnoviť po (s)",savedOk:"Uložené",
    backupRestore:"Záloha a obnova nastavení (JSON)",exportJson:"Exportovať JSON",importJson:"Importovať JSON",
    importOk:"Importované",importFailed:"Chyba importu",importInvalid:"Neplatný JSON súbor",importSkipped:"preskočené (High-Temp vypnuté)",
    installUpdate:"Stiahnuť a nainštalovať",downloadingFw:"Sťahujem a inštalujem firmware z GitHubu…",stopBeforeUpdate:"Pred aktualizáciou zastav obe komory!",
    ntc:"NTC",ptc:"PTC",fan:"VENTILÁTOR",start:"Štart",minutes:"min",
    rhFinishCheck:"Ukončiť pri RH ≤",calibrationT:"Kalibrácia teploty",calibrate:"Kalibrovať",
    auto:"Auto ≥",save:"Uložiť",stop:"STOP",presetName:"Názov",humidity:"Vlhkosť",
    sensorUnavailable:"RH SNÍMAČ NEDOSTUPNÝ",on:"ZAP",off:"VYP",
    gd32Online:"GD32 ONLINE",gd32Offline:"GD32 OFFLINE",httpError:"CHYBA HTTP",
    loadingNetworks:"-- vyhľadávam --",chooseNetwork:"-- vybrať --",wifiNetwork:"Wi-Fi sieť",
    ssid:"SSID",wifiPassword:"Heslo Wi-Fi",hostname:"Názov zariadenia",otaPassword:"Heslo OTA",
    mqttBroker:"MQTT broker (prázdne = vypnuté)",mqttPort:"MQTT port",mqttUser:"Používateľ MQTT",
    mqttPassword:"Heslo MQTT",mqttBase:"Základná MQTT téma",
    highTempWarning:"Vysoká teplota (do 90 °C / 194 °F, núdzový limit 105 °C / 221 °F – na vlastné riziko!)",
    saveConnect:"Uložiť a pripojiť",scanWifi:"Hľadať Wi-Fi",savedConnecting:"Uložené; pripájam k Wi-Fi…",
    upload:"Nahrať",languageSaveFailed:"Jazyk sa nepodarilo uložiť.",unitSaveFailed:"Jednotku sa nepodarilo uložiť.",
    presetSaveFailed:"Profil sa nepodarilo uložiť.",countSaveFailed:"Počet profilov sa nepodarilo uložiť.",
    calibrationFailed:"Kalibráciu sa nepodarilo uložiť.",
    fault0:"BEZ CHYBY",fault1:"WATCHDOG",fault2:"ČAS VYPRŠAL",fault3:"PREHRIATIE",
    fault4:"SNÍMAČ",fault5:"RH ČAS",fault6:"PREDOHREV ČAS",fault7:"NEKÚRI",
    fault8:"KÚRI STÁLE",faultUnknown:"NEZNÁMA CHYBA",
    addProfile:"+ Pridať typ",editProfile:"Upraviť profil",newProfile:"Nový profil",edit:"Upraviť",del:"Zmazať",
    cancel:"Zrušiť",deleteConfirm:"Zmazať profil?",presetDeleteFailed:"Profil sa nepodarilo zmazať.",
    nameHint:"A–Z, 0–9 (max. 6 znakov)",manualControl:"Ručné ovládanie",advancedSettings:"Auto-Dry a kalibrácia",
    rhTargetLabel:"Cieľová vlhkosť (RH)",durationLabel:"Doba sušenia",rhFinishShort:"RH ≤",
    heater:"Kúrenie",lastOneHint:"Musí zostať aspoň 1 profil",customTemp:"Teplota",temperatureLabel:"Teplota",
    updateAvailable:"Dostupná nová verzia firmvéru",openUpdate:"Otvoriť aktualizáciu",checkUpdates:"Skontrolovať aktualizácie",
    checkingUpdates:"Kontrolujem…",upToDate:"Firmvér je aktuálny",updateCheckFailed:"Kontrola zlyhala",
    currentVersion:"Aktuálna verzia",latestVersion:"Najnovšia verzia",downloadOta:"Stiahnuť OTA (.bin)",
    openRelease:"Otvoriť release",wifiRequired:"Na kontrolu je potrebné Wi-Fi",notCheckedYet:"Ešte nezkontrolované",
    manualUploadTitle:"Nahrať firmvér (.bin)",
    standby:"Standby",wakeUp:"Prebudiť",standbyBanner:"Úsporný režim aktívny — LCD je zhasnuté. Spustením komory alebo tlačidlom Prebudiť obnovíš prevádzku.",
    uploadingFw:"Nahrávam firmvér…",verifyingReboot:"Nahrané, reštartujem ESP32…",
    waitingReconnect:"Čakám na opätovné pripojenie (môže sa aktualizovať aj GD32)…",
    updateComplete:"Aktualizácia dokončená!",redirecting:"Presmerovávam na ovládanie…",
    backToDashboard:"Späť na ovládanie",selectFileFirst:"Najprv vyber súbor .bin",
    invalidFwFile:"Neplatný alebo prázdny súbor firmvéru"
  },
  ru:{
    lang:"Язык",temperatureUnit:"Единицы температуры",dashboard:"Панель",setup:"Настройки",setupTitle:"Настройка Wi-Fi и MQTT",
    ota:"Обновление",firmwareUpdate:"Обновление прошивки",updateRestarting:"OK, перезагрузка…",updateFailed:"ОШИБКА ОБНОВЛЕНИЯ",
    appTitle:"Filament Dryer",wifi:"Wi-Fi",highTemp:"ВЫС. ТЕМП.",
    profiles:"Профили сушки",count:"Количество",saveCount:"Сохранить число",stopAll:"СТОП ВСЁ",
    left:"Левая камера (L)",right:"Правая камера (R)",target:"Цель",remaining:"Осталось",phase:"Этап",
    ready:"ГОТОВО",preheat:"ПРЕДНАГРЕВ",drying:"СУШКА",rhFinish:"ФИНИШ RH",
    sourceManual:"ВРУЧНУЮ",sourcePrint:"ПЕЧАТЬ",hold:"ПАУЗА (RH OK)",continuousLabel:"Без таймера (до STOP)",
    keepDry:"Поддерживать сухость (∞)",historyGraph:"История (12 ч)",
    rhHoldSettings:"Настройки RH паузы",pauseMin:"Пауза через (мин)",hystRh:"Гистерезис (+% RH)",resumeSec:"Возобновить через (с)",savedOk:"Сохранено",
    backupRestore:"Резервная копия настроек (JSON)",exportJson:"Экспорт JSON",importJson:"Импорт JSON",
    importOk:"Импортировано",importFailed:"Ошибка импорта",importInvalid:"Неверный файл JSON",importSkipped:"пропущено (High-Temp выкл.)",
    installUpdate:"Скачать и установить",downloadingFw:"Скачивание и установка прошивки с GitHub…",stopBeforeUpdate:"Остановите обе камеры перед обновлением!",
    ntc:"NTC",ptc:"PTC",fan:"ВЕНТИЛЯТОР",start:"Старт",minutes:"мин",
    rhFinishCheck:"Завершить при RH ≤",calibrationT:"Калибровка температуры",calibrate:"Калибровать",
    auto:"Авто ≥",save:"Сохранить",stop:"СТОП",presetName:"Название",humidity:"Влажность",
    sensorUnavailable:"ДАТЧИК RH НЕДОСТУПЕН",on:"ВКЛ",off:"ВЫКЛ",
    gd32Online:"GD32 В СЕТИ",gd32Offline:"GD32 НЕ В СЕТИ",httpError:"ОШИБКА HTTP",
    loadingNetworks:"-- поиск --",chooseNetwork:"-- выбрать --",wifiNetwork:"Сеть Wi-Fi",
    ssid:"SSID",wifiPassword:"Пароль Wi-Fi",hostname:"Имя устройства",otaPassword:"Пароль OTA",
    mqttBroker:"Брокер MQTT (пусто = выкл.)",mqttPort:"Порт MQTT",mqttUser:"Пользователь MQTT",
    mqttPassword:"Пароль MQTT",mqttBase:"Базовая тема MQTT",
    highTempWarning:"Высокая температура (до 90 °C / 194 °F, аварийный предел 105 °C / 221 °F — на свой риск!)",
    saveConnect:"Сохранить и подключить",scanWifi:"Поиск Wi-Fi",savedConnecting:"Сохранено; подключение к Wi-Fi…",
    upload:"Загрузить",languageSaveFailed:"Не удалось сохранить язык.",unitSaveFailed:"Не удалось сохранить единицы температуры.",
    presetSaveFailed:"Не удалось сохранить профиль.",countSaveFailed:"Не удалось сохранить число профилей.",
    calibrationFailed:"Не удалось сохранить калибровку.",
    fault0:"НЕТ ОШИБКИ",fault1:"WATCHDOG",fault2:"ВРЕМЯ ВЫШЛО",fault3:"ПЕРЕГРЕВ",
    fault4:"ДАТЧИК",fault5:"ЛИМИТ RH",fault6:"ЛИМИТ НАГРЕВА",fault7:"НЕТ НАГРЕВА",
    fault8:"НАГРЕВ ВКЛ",faultUnknown:"НЕИЗВЕСТНАЯ ОШИБКА",
    addProfile:"+ Добавить тип",editProfile:"Изменить профиль",newProfile:"Новый профиль",edit:"Изм.",del:"Удалить",
    cancel:"Отмена",deleteConfirm:"Удалить профиль?",presetDeleteFailed:"Не удалось удалить профиль.",
    nameHint:"A–Z, 0–9 (макс. 6 симв.)",manualControl:"Ручное управление",advancedSettings:"Auto-Dry и калибровка",
    rhTargetLabel:"Целевая влажность (RH)",durationLabel:"Длительность",rhFinishShort:"RH ≤",
    heater:"Нагрев",lastOneHint:"Нужен хотя бы 1 профиль",customTemp:"Темп.",temperatureLabel:"Температура",
    updateAvailable:"Доступна новая прошивка",openUpdate:"Открыть обновление",checkUpdates:"Проверить обновления",
    checkingUpdates:"Проверка…",upToDate:"Прошивка актуальна",updateCheckFailed:"Ошибка проверки",
    currentVersion:"Текущая версия",latestVersion:"Последняя версия",downloadOta:"Скачать OTA (.bin)",
    openRelease:"Открыть релиз",wifiRequired:"Требуется подключение Wi-Fi",notCheckedYet:"Ещё не проверялось",
    manualUploadTitle:"Загрузить прошивку (.bin)",
    standby:"Ожидание",wakeUp:"Разбудить",standbyBanner:"Режим ожидания активен — LCD выключен. Запустите камеру или нажмите Разбудить.",
    uploadingFw:"Загрузка прошивки…",verifyingReboot:"Загружено, перезагрузка ESP32…",
    waitingReconnect:"Ожидание подключения (GD32 также может обновляться)…",
    updateComplete:"Обновление завершено!",redirecting:"Переход к панели…",
    backToDashboard:"К панели",selectFileFirst:"Сначала выберите файл .bin",
    invalidFwFile:"Недопустимый или пустой файл прошивки"
  },
  fr:{
    lang:"Langue",temperatureUnit:"Unité de température",dashboard:"Tableau de bord",setup:"Réglages",setupTitle:"Configuration Wi-Fi et MQTT",
    ota:"Mise à jour",firmwareUpdate:"Mise à jour du firmware",updateRestarting:"OK, redémarrage…",updateFailed:"ÉCHEC DE LA MISE À JOUR",
    appTitle:"Filament Dryer",wifi:"Wi-Fi",highTemp:"TEMP. ÉLEVÉE",
    profiles:"Profils de séchage",count:"Nombre",saveCount:"Enregistrer le nombre",stopAll:"TOUT ARRÊTER",
    left:"Chambre gauche (L)",right:"Chambre droite (R)",target:"Cible",remaining:"Restant",phase:"Phase",
    ready:"PRÊT",preheat:"PRÉCHAUFF.",drying:"SÉCHAGE",rhFinish:"FIN RH",
    sourceManual:"MANUEL",sourcePrint:"IMPRESSION",hold:"PAUSE (RH OK)",continuousLabel:"Continu (jusqu'à STOP)",
    keepDry:"Maintenir sec (∞ / PAUSE)",historyGraph:"Historique (12 h)",
    rhHoldSettings:"Réglages pause RH",pauseMin:"Pause après (min)",hystRh:"Hystérésis (+% RH)",resumeSec:"Reprise après (s)",savedOk:"Enregistré",
    backupRestore:"Sauvegarde & restauration (JSON)",exportJson:"Exporter JSON",importJson:"Importer JSON",
    importOk:"Importé",importFailed:"Échec de l'import",importInvalid:"Fichier JSON invalide",importSkipped:"ignoré (High-Temp désactivé)",
    installUpdate:"Télécharger et installer",downloadingFw:"Téléchargement et installation depuis GitHub…",stopBeforeUpdate:"Arrêtez les deux chambres avant la mise à jour !",
    ntc:"NTC",ptc:"PTC",fan:"VENTIL.",start:"Démarrer",minutes:"min",
    rhFinishCheck:"Finir à RH ≤",calibrationT:"Étalonnage temp.",calibrate:"Étalonner",
    auto:"Auto ≥",save:"Enregistrer",stop:"ARRÊT",presetName:"Nom",humidity:"Humidité",
    sensorUnavailable:"CAPTEUR RH INDISPONIBLE",on:"MARCHE",off:"ARRÊT",
    gd32Online:"GD32 EN LIGNE",gd32Offline:"GD32 HORS LIGNE",httpError:"ERREUR HTTP",
    loadingNetworks:"-- recherche --",chooseNetwork:"-- choisir --",wifiNetwork:"Réseau Wi-Fi",
    ssid:"SSID",wifiPassword:"Mot de passe Wi-Fi",hostname:"Nom d’hôte",otaPassword:"Mot de passe OTA",
    mqttBroker:"Broker MQTT (vide = désactivé)",mqttPort:"Port MQTT",mqttUser:"Utilisateur MQTT",
    mqttPassword:"Mot de passe MQTT",mqttBase:"Sujet MQTT de base",
    highTempWarning:"Limite haute (jusqu’à 90 °C / 194 °F, urgence 105 °C / 221 °F — à vos risques !)",
    saveConnect:"Enregistrer et connecter",scanWifi:"Rechercher le Wi-Fi",savedConnecting:"Enregistré ; connexion au Wi-Fi…",
    upload:"Envoyer",languageSaveFailed:"Impossible d’enregistrer la langue.",unitSaveFailed:"Impossible d’enregistrer l’unité de température.",
    presetSaveFailed:"Impossible d’enregistrer le profil.",countSaveFailed:"Impossible d’enregistrer le nombre de profils.",
    calibrationFailed:"Impossible d’enregistrer l’étalonnage.",
    fault0:"AUCUNE ERREUR",fault1:"WATCHDOG",fault2:"TEMPS ÉCOULÉ",fault3:"SURCHAUFFE",
    fault4:"CAPTEUR",fault5:"DÉLAI RH",fault6:"DÉLAI CHAUFFE",fault7:"NE CHAUFFE PAS",
    fault8:"CHAUFFE ACTIVE",faultUnknown:"ERREUR INCONNUE",
    addProfile:"+ Ajouter type",editProfile:"Modifier le profil",newProfile:"Nouveau profil",edit:"Modifier",del:"Suppr.",
    cancel:"Annuler",deleteConfirm:"Supprimer le profil ?",presetDeleteFailed:"Impossible de supprimer le profil.",
    nameHint:"A–Z, 0–9 (max 6 car.)",manualControl:"Contrôle manuel",advancedSettings:"Auto-Dry & étalonnage",
    rhTargetLabel:"Humidité cible (RH)",durationLabel:"Durée",rhFinishShort:"RH ≤",
    heater:"Chauffe",lastOneHint:"Au moins 1 profil requis",customTemp:"Cible",temperatureLabel:"Température",
    updateAvailable:"Nouvelle version disponible",openUpdate:"Ouvrir la mise à jour",checkUpdates:"Vérifier les mises à jour",
    checkingUpdates:"Vérification…",upToDate:"Le firmware est à jour",updateCheckFailed:"Échec de la vérification",
    currentVersion:"Version actuelle",latestVersion:"Dernière version",downloadOta:"Télécharger OTA (.bin)",
    openRelease:"Ouvrir la version",wifiRequired:"Connexion Wi-Fi requise",notCheckedYet:"Pas encore vérifié",
    manualUploadTitle:"Importer le firmware (.bin)",
    standby:"Veille",wakeUp:"Réveiller",standbyBanner:"Mode veille actif — LCD éteint. Lancez une chambre ou appuyez sur Réveiller.",
    uploadingFw:"Envoi du firmware…",verifyingReboot:"Envoyé, redémarrage de l’ESP32…",
    waitingReconnect:"En attente de reconnexion (le GD32 peut aussi se mettre à jour)…",
    updateComplete:"Mise à jour terminée !",redirecting:"Redirection vers le tableau de bord…",
    backToDashboard:"Retour au tableau de bord",selectFileFirst:"Sélectionnez d’abord un fichier .bin",
    invalidFwFile:"Fichier firmware invalide ou vide"
  },
  es:{
    lang:"Idioma",temperatureUnit:"Unidad de temperatura",dashboard:"Panel",setup:"Ajustes",setupTitle:"Configuración de Wi-Fi y MQTT",
    ota:"Actualización",firmwareUpdate:"Actualización del firmware",updateRestarting:"OK, reiniciando…",updateFailed:"ERROR DE ACTUALIZACIÓN",
    appTitle:"Filament Dryer",wifi:"Wi-Fi",highTemp:"TEMP. ALTA",
    profiles:"Perfiles de secado",count:"Cantidad",saveCount:"Guardar cantidad",stopAll:"DETENER TODO",
    left:"Cámara izquierda (L)",right:"Cámara derecha (R)",target:"Objetivo",remaining:"Restante",phase:"Fase",
    ready:"LISTO",preheat:"PRECALENT.",drying:"SECANDO",rhFinish:"FIN RH",
    sourceManual:"MANUAL",sourcePrint:"IMPRESIÓN",hold:"PAUSA (RH OK)",continuousLabel:"Continuo (hasta STOP)",
    keepDry:"Mantener seco (∞ / PAUSA)",historyGraph:"Historial (12 h)",
    rhHoldSettings:"Ajustes de pausa RH",pauseMin:"Pausa tras (min)",hystRh:"Histéresis (+% RH)",resumeSec:"Reanudar tras (s)",savedOk:"Guardado",
    backupRestore:"Copia y restauración (JSON)",exportJson:"Exportar JSON",importJson:"Importar JSON",
    importOk:"Importado",importFailed:"Error de importación",importInvalid:"Archivo JSON inválido",importSkipped:"omitido (High-Temp desactivado)",
    installUpdate:"Descargar e instalar",downloadingFw:"Descargando e instalando firmware desde GitHub…",stopBeforeUpdate:"¡Detén ambas cámaras antes de actualizar!",
    ntc:"NTC",ptc:"PTC",fan:"VENTILADOR",start:"Iniciar",minutes:"min",
    rhFinishCheck:"Finalizar con RH ≤",calibrationT:"Calibración temp.",calibrate:"Calibrar",
    auto:"Auto ≥",save:"Guardar",stop:"PARAR",presetName:"Nombre",humidity:"Humedad",
    sensorUnavailable:"SENSOR RH NO DISPONIBLE",on:"ON",off:"OFF",
    gd32Online:"GD32 EN LÍNEA",gd32Offline:"GD32 SIN CONEXIÓN",httpError:"ERROR HTTP",
    loadingNetworks:"-- buscando --",chooseNetwork:"-- elegir --",wifiNetwork:"Red Wi-Fi",
    ssid:"SSID",wifiPassword:"Contraseña Wi-Fi",hostname:"Nombre del host",otaPassword:"Contraseña OTA",
    mqttBroker:"Broker MQTT (vacío = desactivado)",mqttPort:"Puerto MQTT",mqttUser:"Usuario MQTT",
    mqttPassword:"Contraseña MQTT",mqttBase:"Tema base MQTT",
    highTempWarning:"Límite alto (hasta 90 °C / 194 °F, emergencia 105 °C / 221 °F — bajo su responsabilidad)",
    saveConnect:"Guardar y conectar",scanWifi:"Buscar Wi-Fi",savedConnecting:"Guardado; conectando a Wi-Fi…",
    upload:"Subir",languageSaveFailed:"No se pudo guardar el idioma.",unitSaveFailed:"No se pudo guardar la unidad de temperatura.",
    presetSaveFailed:"No se pudo guardar el perfil.",countSaveFailed:"No se pudo guardar la cantidad de perfiles.",
    calibrationFailed:"No se pudo guardar la calibración.",
    fault0:"SIN FALLO",fault1:"WATCHDOG",fault2:"TIEMPO AGOTADO",fault3:"SOBRETEMPERATURA",
    fault4:"SENSOR",fault5:"LÍMITE RH",fault6:"LÍMITE CALOR",fault7:"NO CALIENTA",
    fault8:"CALEFACTOR ACTIVO",faultUnknown:"FALLO DESCONOCIDO",
    addProfile:"+ Añadir tipo",editProfile:"Editar perfil",newProfile:"Nuevo perfil",edit:"Editar",del:"Borrar",
    cancel:"Cancelar",deleteConfirm:"¿Eliminar perfil?",presetDeleteFailed:"No se pudo eliminar el perfil.",
    nameHint:"A–Z, 0–9 (máx. 6 car.)",manualControl:"Control manual",advancedSettings:"Auto-Dry y calibración",
    rhTargetLabel:"Humedad objetivo (RH)",durationLabel:"Duración",rhFinishShort:"RH ≤",
    heater:"Calefactor",lastOneHint:"Se requiere al menos 1 perfil",customTemp:"Objetivo",temperatureLabel:"Temperatura",
    updateAvailable:"Nueva versión disponible",openUpdate:"Abrir actualización",checkUpdates:"Buscar actualizaciones",
    checkingUpdates:"Comprobando…",upToDate:"El firmware está actualizado",updateCheckFailed:"Error al comprobar",
    currentVersion:"Versión actual",latestVersion:"Última versión",downloadOta:"Descargar OTA (.bin)",
    openRelease:"Abrir release",wifiRequired:"Se requiere conexión Wi-Fi",notCheckedYet:"Sin comprobar aún",
    manualUploadTitle:"Subir firmware (.bin)",
    standby:"Espera",wakeUp:"Despertar",standbyBanner:"Modo espera activo — LCD apagado. Inicia una cámara o pulsa Despertar.",
    uploadingFw:"Subiendo firmware…",verifyingReboot:"Subido, reiniciando ESP32…",
    waitingReconnect:"Esperando reconexión (GD32 también puede actualizarse)…",
    updateComplete:"¡Actualización completada!",redirecting:"Redirigiendo al panel…",
    backToDashboard:"Volver al panel",selectFileFirst:"Primero selecciona un archivo .bin",
    invalidFwFile:"Archivo de firmware inválido o vacío"
  }
};
let currentLanguage="cs";
let currentTemperatureUnit="C";
function tr(key){return (LANGUAGES[currentLanguage]||LANGUAGES.cs)[key]||LANGUAGES.cs[key]||key;}
async function setDeviceLanguage(language){
  if(!LANGUAGES[language]) return;
  try{
    const response=await fetch('/api/language?lang='+encodeURIComponent(language),{method:'POST'});
    if(!response.ok){alert(tr('languageSaveFailed'));return;}
    currentLanguage=language;
    applyLanguage();
  }catch(e){alert(tr('languageSaveFailed'));}
}
async function setDeviceTemperatureUnit(unit){
  if(unit!=="C"&&unit!=="F") return;
  try{
    const response=await fetch('/api/unit?unit='+encodeURIComponent(unit),{method:'POST'});
    if(!response.ok){setTemperatureUnitFromDevice(currentTemperatureUnit);alert(tr('unitSaveFailed'));return;}
    setTemperatureUnitFromDevice(unit);
  }catch(e){setTemperatureUnitFromDevice(currentTemperatureUnit);alert(tr('unitSaveFailed'));}
}
function setTemperatureUnitFromDevice(unit){
  if(unit!=="C"&&unit!=="F") return;
  if(unit===currentTemperatureUnit){
    document.querySelectorAll('[data-unit-select]').forEach(el=>{el.value=unit;});
    return;
  }
  const previous=currentTemperatureUnit;
  currentTemperatureUnit=unit;
  document.querySelectorAll('[data-unit-select]').forEach(el=>{el.value=unit;});
  document.querySelectorAll('[data-temperature-unit]').forEach(el=>{el.textContent=temperatureUnitSymbol();});
  if(window.onTemperatureUnitChanged) window.onTemperatureUnitChanged(previous,unit);
}
function temperatureFromC(value){return currentTemperatureUnit==="F"?value*1.8+32:value;}
function temperatureToC(value){return currentTemperatureUnit==="F"?(value-32)/1.8:value;}
function temperatureDeltaFromC(value){return currentTemperatureUnit==="F"?value*1.8:value;}
function temperatureDeltaToC(value){return currentTemperatureUnit==="F"?value/1.8:value;}
function temperatureUnitSymbol(){return currentTemperatureUnit==="F"?"°F":"°C";}
function setLocaleFromDevice(language){
  if(!LANGUAGES[language]||language===currentLanguage) return;
  currentLanguage=language;
  translateElements();
}
function translateElements(){
  document.documentElement.lang=currentLanguage;
  document.querySelectorAll('[data-i18n]').forEach(el=>{el.textContent=tr(el.dataset.i18n);});
  document.querySelectorAll('[data-i18n-title]').forEach(el=>{el.title=tr(el.dataset.i18nTitle);});
  document.querySelectorAll('[data-temperature-unit]').forEach(el=>{el.textContent=temperatureUnitSymbol();});
  document.querySelectorAll('[data-lang-select]').forEach(el=>{
    el.value=currentLanguage;
    el.onchange=()=>setDeviceLanguage(el.value);
  });
  document.querySelectorAll('[data-unit-select]').forEach(el=>{
    el.value=currentTemperatureUnit;
    el.onchange=()=>setDeviceTemperatureUnit(el.value);
  });
}
function applyLanguage(){
  translateElements();
  if(window.onLanguageChanged) window.onLanguageChanged();
}
async function initLanguage(){
  try{
    const response=await fetch('/api/language');
    if(response.ok){
      const data=await response.json();
      if(LANGUAGES[data.lang]) currentLanguage=data.lang;
    }
  }catch(e){console.error('Could not load device language',e);}
  try{
    const response=await fetch('/api/unit');
    if(response.ok){
      const data=await response.json();
      if(data.unit==="C"||data.unit==="F") setTemperatureUnitFromDevice(data.unit);
    }
  }catch(e){console.error('Could not load device temperature unit',e);}
  applyLanguage();
}
window.tr=tr;
window.translateElements=translateElements;
window.initLanguage=initLanguage;
window.setLocaleFromDevice=setLocaleFromDevice;
window.setTemperatureUnitFromDevice=setTemperatureUnitFromDevice;
window.temperatureFromC=temperatureFromC;
window.temperatureToC=temperatureToC;
window.temperatureDeltaFromC=temperatureDeltaFromC;
window.temperatureDeltaToC=temperatureDeltaToC;
window.temperatureUnitSymbol=temperatureUnitSymbol;
)LANG";
