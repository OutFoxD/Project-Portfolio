# MicArray – Firmware & Empfänger (v2.5, 4 Mikrofone)

Firmware für das 4-Mikrofon-Array (Gehäuse v5) mit ESP32-S3-DevKitC-1 (N16R8), 4× INMP441 / MS3625, BMI160,
3× WS2812 und 2× 18650 (ohne SD-Karte). Dazu ein Empfänger für PC/Server und das **Web-Tool**: Flashen und Einstellen
direkt im Browser über USB, ohne Treiber und ohne eigene Software (`webtool/`, Anleitung in `webtool/LIESMICH.md`).

**Online:** https://protofox.at/micarray/ – gebaut aus dem Repository `OutFoxD/Project-Portfolio`, Ordner `_micarray/`.
Eine Änderung an `_micarray/MicArray/`, `web/`, `tools/` oder `test/` dort startet den Workflow `micarray.yml`:
erst die Tests (siehe unten), nur wenn alle bestehen wird kompiliert (Arduino-ESP32 3.3.13) und aufs Web-Tool
gestellt. Zweige `micarray-*` laufen genauso, veröffentlichen aber nichts.

## Strom und USB (ab Gehäuse v5)

- Akku (2× 18650 parallel) → **TP4056-Modul** (Lader + Schutz) → **OUT+ an den 5Vin-Pin** des ESP-Boards, OUT− an GND.
  Der Regler auf dem Board macht die 3,3 V für alles; der **3V3-Pin ist ein Ausgang** (Mics, BMI160, LEDs).
  Kein Buck-Boost, kein USB-Breakout, kein separates BMS.
- **Lötbrücke „IN-OUT“ auf dem ESP-Board offen lassen** (Werkszustand). Sonst hinge die USB-Spannung direkt am Akku.
- Zwei Buchsen außen: **unten LADEN** (TP4056, 1 A), **oben DATEN** (native USB-Buchse des ESP: Web-Tool, Flashen,
  USB-Audio). Die obere versorgt das Gerät, lädt den Akku aber nicht. Ab 2.3 läuft sie als eingebaute
  USB-Seriell-Schnittstelle des Chips: derselbe Port für Firmware und Flashen, Flashen klappt auch bei hängender Firmware.
- GPIO 1 = Akku/2 (R4/R5), GPIO 2 = Ladegerät steckt (R2/R3 an TP4056 IN+). Einen Rechner an der oberen Buchse
  erkennt die Firmware über USB selbst.
- **BMI160 im Deckel**, Litzen direkt anlöten: dort spürt er Fingertipps stärker als Stöße über den Tisch.
  `IMU_IN_LID 1` in `config.h` (Standard) dreht die z-Achse für „auf den Kopf legen“.
- **Touchfläche (optional, ab 2.4):** ein Stück Kupferfolie (etwa 20 × 20 mm) innen unter den Deckel kleben, eine
  Litze an **GPIO 14**. Kein Bauteil, kein Widerstand – der ESP misst die Kapazität durch den Kunststoff. Sie bedient
  sich wie die BOOT-Taste (siehe unten) und weckt aus dem Tiefschlaf, auch ohne BMI160. Wie stark sich der Wert
  beim Berühren ändert, zeigt die Diagnose; die Schwelle (Standard 3 %) steht unter *Einstellungen → Bedienung*.

## Verdrahtung der Mikrofone (neu: 4 Stück, übers Kreuz)

Die Mics liegen im Quadrat, 50 mm von der Mitte. Der Pfeil oben auf dem Gehäuse zeigt auf Mic 1, von oben gesehen gegen den Uhrzeigersinn folgen Mic 2, 3, 4.
Gegenüberliegende Mics teilen sich eine Datenleitung. So misst jeder I2S-Block eine Diagonale, und die Kalibrierung kann den Versatz zwischen den Blöcken eindeutig bestimmen.

| Mic | Lage | SD (Daten) an | L/R an |
|---|---|---|---|
| 1 | 45° (Pfeil) | GPIO 6 | GND |
| 3 | 225° (gegenüber) | GPIO 6 | 3V3 |
| 2 | 135° | GPIO 7 | GND |
| 4 | 315° (gegenüber) | GPIO 7 | 3V3 |

Alle vier: SCK → GPIO 4, WS → GPIO 5, VDD → 3V3, GND → GND. Drahtbrücken wie bisher: GPIO 4 ↔ GPIO 15 und GPIO 5 ↔ GPIO 16.
Gegenüber dem Schaltplan (3 Mics) ändert sich nur: Mic 3 wechselt auf GPIO 6 mit L/R an 3V3, Mic 2 auf GPIO 7, und Mic 4 kommt neu dazu.
Im Audio sind die Kanäle trotzdem Mic 1, 2, 3, 4 in dieser Reihenfolge.

## Was die Firmware macht

| Ereignis | Verhalten |
|---|---|
| **Doppeltipp** auf das Gehäuse (Gerät schläft) | wacht auf, **startet sofort die Aufnahme** |
| **Ladegerät einstecken** (untere Buchse, Gerät schläft) | wacht auf, ist bereit (Aufnahme per Doppeltipp, Web-Interface oder Befehl; mit der Einstellung „Aufnahme starten, wenn das Ladegerät das Gerät weckt“ startet sie gleich) |
| Rechner an der oberen Buchse (Gerät schläft) | weckt nicht – kurz doppeltippen, dann meldet es sich am Rechner an |
| **Touchfläche berühren und halten**, bis die LEDs angehen (Gerät schläft) | wacht auf, **startet sofort die Aufnahme** (nur wenn die Fläche schon einmal berührt wurde – sonst weiß das Gerät nicht, dass sie angeschlossen ist) |
| Doppeltipp, Touchfläche oder BOOT-Taste kurz (im Betrieb) | Aufnahme an/aus |
| **Gerät 3 s auf den Kopf legen**, Touchfläche oder BOOT-Taste **3 s halten** | Einrichtungs-WLAN öffnet sich (blaue LED blinkt) |
| Einschalten (Akku anstecken, RESET) | Einrichtungs-WLAN ist 5 min offen |
| Gespeichertes WLAN 1 min nicht erreichbar | Einrichtungs-WLAN öffnet sich von selbst; das gespeicherte WLAN wird dann nur alle 30 s gesucht und nie, solange ein Handy im Einrichtungs-WLAN ist (sonst bricht dessen Verbindung ab) |
| **x min Stille und keine Bewegung** (Standard 5, im Web-Interface einstellbar) | Aufnahme sauber abschließen → Tiefschlaf |
| Akku unter 3,45 V (ohne Ladegerät/Rechner, 3 Messungen in Folge) | Aufnahme abschließen → Tiefschlaf (nur mit brauchbarer Akkumessung, nie im Modus *Prüfplatz*) |
| Ein Bauteil fehlt oder versagt | das Gerät läuft ohne es weiter; die Diagnose sagt, was fehlt. Ohne BMI160 und ohne (schon einmal berührte) Touchfläche schläft es nie ein (ließe sich nicht wecken) |
| Touchfläche weckt 3-mal in Folge ohne Finger (Feuchte, Störung) | sie weckt nicht mehr, bis sie wieder berührt wird – keine Schleife aus Wecken und Schlafen |
| Absturz beim Start eines Bauteils | beim nächsten Start wird dieses Bauteil übersprungen (**Startwächter**, siehe unten) |

**LEDs** (von links, Beschriftung ON · REC · CLOUD): **blau** = WLAN: **an** = verbunden · **blitzt alle 2 s** = sucht das gespeicherte WLAN · **blinkt** = Einrichtungs-WLAN offen · **schwach** = ohne WLAN (Gerät läuft) · **rot pulsiert** = Aufnahme läuft, wartet auf den Kalibrier-Klatscher (nur bei eingeschalteter Klatsch-Kalibrierung; aufgenommen wird trotzdem schon) · **rot dauerhaft** = Aufnahme läuft (kalibriert oder Kalibrierung aus) · **grün** = Verbindung zum Server (Cloud). **Gerät finden** im Web-Interface lässt alle LEDs weiß blinken.

**Eingebaute RGB-LED des ESP-Boards** (zum Prototyping): zeigt dieselben drei Zustände gemischt auf einer LED – **Rot** = Aufnahme, **Grün** = Cloud, **Blau** = WLAN wie oben (Blau + Grün = türkis, Blau + Rot = violett, alles = weiß). An/aus und Helligkeit im Web-Interface. Pin 48 (DevKitC-1 v1.0 und Nachbauten mit 2× USB-C), beim DevKitC-1 v1.1 in `pins.h` auf 38 ändern. Bleibt sie dunkel: Lötbrücke **„RGB“** auf dem Board schließen.

**Aufnahme** (4 Kanäle, 16 bit, 16 kHz), gleichzeitig an alle verfügbaren Ziele:

- **WLAN → WebSocket** (Hauptweg, es ist keine SD-Karte verbaut): Binärpakete an die eingestellte Server-Adresse, solange aufgenommen wird. **Reißt das WLAN ab**, puffert das Gerät bis zu **45 s** im PSRAM und schickt die Lücke nach dem Wiederverbinden nach; der Empfänger schreibt in dieselbe Datei weiter. Länger als 45 s ohne WLAN heißt: dieser Teil fehlt (als Stille in der Datei).
- **microSD** (optional, `SD_ENABLE 1` in `config.h`, Modul an GPIO39–42): zusätzlich `/rec/…wav` auf der Karte (~460 MB pro Stunde) als lokale Sicherung, Herunterladen im Web-Interface. Sinnvoll, wenn das WLAN im Besprechungsraum unzuverlässig ist – ein 3,3-V-microSD-Modul kostet 1–2 €.
- **USB**: Live-Audio, sobald der PC `STREAM ON` schickt.
- **Bluetooth LE**: komprimiert (IMA-ADPCM, ~34 kB/s), solange aufgenommen wird und ein Empfänger abonniert ist. **Ab 2.4.3 ab Werk aus.** Bluetooth belegt fast den ganzen internen Arbeitsspeicher (gemessen: mit Bluetooth 0 kB frei, ohne 82 kB) – dann kommt das Handy nicht ins Einrichtungs-WLAN („Verbindungsfehler“) und WLAN-Verbindungen brechen ab. Nur unter *Einstellungen* einschalten, wenn du es wirklich brauchst (das Gerät startet dabei neu). Die frühere Einstellung „automatisch“ wird beim Update zu *aus*. Mit 4 Kanälen braucht der Empfänger eine große MTU (Rechner mit `empfaenger.py ble` passt, ältere Handys evtl. nicht).

Der Puffer im PSRAM (45 s, `AUDIO_LOG_SECONDS`) überbrückt WLAN- und BLE-Aussetzer.

**Kurzaufnahmen im Gerät (ab 2.5, ohne SD-Karte):** Auf der Status-Seite **„● Aufnehmen“** (bis Stopp, höchstens 30 s) oder **„Letzte 15 s sichern“** – die Mics hören immer mit, gesichert wird, was gerade eben zu hören war. Die Aufnahmen liegen komprimiert im Flash des ESP (9 MB, ~1 MB je 30 s). In der Liste: **▶** anhören (alle Mics gemischt oder ein einzelnes, zum Anhören lauter gemacht), **⬇** als WAV-Datei laden (16 bit, 4 Kanäle, unverändert), **✕** löschen. Wird der Platz knapp, ersetzt die neue Aufnahme die älteste; **768 kB Flash und 512 kB PSRAM bleiben immer frei**, damit der Rest des Geräts nie wegen voller Speicher hängt. Beim allerersten Start wird der Flash einmal eingerichtet (dauert etwas). Geht der Strom während einer Aufnahme weg, wird sie beim nächsten Start repariert. Die Datei im Gerät heißt `.ima` (komprimiert, gängige Programme lesen das mit 4 Kanälen nicht) – deshalb immer über die Seite laden, die macht daraus eine normale WAV.

**Lokalisierung (ab 2.5):** Eigener Reiter. Der ESP rechnet viermal pro Sekunde aus, aus welcher Richtung der Schall kommt; die Seite zeigt es als Strahl in einer Draufsicht (Mic 1 rechts oben, gegen den Uhrzeigersinn). Bei Stille oder Hall von überall zeigt sie nichts. **Einmal prüfen:** neben Mic 1 sprechen – der Strahl muss dorthin zeigen.

## Einstellungen: Web-Interface

Alles, was man im Betrieb ändern will, steht im Web-Interface und wird im Flash gespeichert: Name, WLAN, Server-Adresse (`ws://…` oder `wss://…`) mit optionalem Token, SD/Kalibrierung an/aus, Bluetooth (aus/an, ab Werk aus), Touchfläche, Abschaltzeit, Doppeltipp-Empfindlichkeit, LED-Helligkeit, Board-LED, Admin-Passwort, Zeitzone.
Dazu: Status (Akku, Pegel, Verbindungen, Kalibrierung), Aufnahme starten/stoppen, neu kalibrieren, Aufnahmen herunterladen/löschen, Firmware-Update, Einrichtungs-Etikett mit QR-Code.

**Vier Wege zur Seite:**

0. **Web-Tool im Browser** (empfohlen zum Flashen und Einrichten; der Knopf oben rechts zeigt immer, womit die Seite verbunden ist – **ESP-USB**, **COM** oder **WLAN** – samt Firmware und einem Punkt: grün = antwortet. Aufgeklappt: Name, Anschluss, USB-ID, Firmware, WLAN, letzte Antwort; mehrere Geräte wechseln, hinzufügen, trennen. Den Namen des Anschlusses wie *COM3* verrät der Browser nicht – unter Windows steht er im Geräte-Manager unter „Anschlüsse (COM & LPT)“): eine Webseite auf GitHub Pages, die über das USB-Kabel mit dem Gerät spricht – Firmware installieren, Diagnose und alle Einstellungen, ohne Treiber, ohne Arduino IDE, ohne Python. Chrome, Edge oder Brave – am Computer (Web Serial) und auf Android-Handys (WebUSB, USB-C-Kabel), mit demselben Ablauf; ein bekanntes Gerät verbindet sich von selbst, beim Installieren bleibt der Bildschirm an. Nicht auf iPhone/iPad. Einrichtung siehe `webtool/LIESMICH.md`.

1. **Erster Start / Einrichtungs-WLAN**: Ist kein WLAN eingetragen, öffnet das Gerät ein eigenes WLAN **„MicArray-XXXX“**. Passwort ist der 8-stellige **Einrichtungscode** (zufällig, beim ersten Start des WLANs einmal erzeugt; steht auf dem Etikett, im Web-Tool, im seriellen Monitor und per USB-Befehl `CODE`; bleibt auch bei Werkseinstellungen). **Update auf 2.4.4:** Der Code ändert sich einmal – bis 2.4.3 ließ er sich aus der Gerätekennung ausrechnen, die das Einrichtungs-WLAN offen sendet. Neuen Code über USB ablesen und das Etikett neu drucken. Handy verbinden → die Seite öffnet sich von selbst (sonst `http://192.168.4.1`). WLAN und Server eintragen, speichern, fertig. Danach öffnet es sich von selbst **5 min nach dem Einschalten** und wenn das gespeicherte WLAN **1 min nicht erreichbar** ist. Von Hand: **Gerät 3 s auf den Kopf legen**, **Touchfläche oder BOOT-Taste 3 s halten**, USB-Befehl `SETUP` oder Knopf im Web-Interface. Von Hand geöffnet schließt es sich nach 15 min ohne Zugriff, von selbst geöffnet, sobald es nicht mehr nötig ist und 2 min niemand drin war.
2. **Im WLAN**: `http://micarray-xxxx.local` (die Adresse steht im Status; Android-Browser finden `.local` nicht immer, dann die IP nehmen). Benutzer **admin**, Passwort = Einrichtungscode, bis du ein eigenes setzt.
3. **Über USB, ohne WLAN**: `python empfaenger/einstellungen.py` startet die Seite auf `http://localhost:8088`, dann **„Mit Gerät verbinden“** und den USB-Port wählen. Funktioniert in **Chrome, Edge und Brave** am Computer und auf Android (nicht Safari/Firefox, nicht iPhone). Kein Passwort – wer das Kabel steckt, darf einstellen. Aufnahmen herunterladen und Firmware-Update gehen nur über WLAN.

**Firmware-Update (ab 2.5):** Im Web-Tool lässt sich die Version wählen (die letzten 5; ältere mit Warnhinweis), „Was ist neu?“ zeigt den Changelog und markiert, was für das verbundene Gerät neu ist. Auf der Seite des Geräts (im WLAN, unter *System*) holt **„Installieren“** die Firmware direkt von protofox.at und spielt sie übers WLAN ein; danach prüft die Seite, ob sie läuft. Dafür braucht das Handy bzw. der Rechner Internet – im Einrichtungs-WLAN geht das nicht, dann per USB im Web-Tool oder eine eigene `.bin` hochladen.

**Status (ab 2.5):** Die Startseite warnt, wenn kein Mikrofon Ton liefert oder eine Aufnahme nirgends hingeht (kein Server verbunden, keine SD-Karte – dann hält das Gerät nur die letzten 45 s). Der Pegel steht auch ohne Aufnahme da.

**Einrichtungs-WLAN-Karte** (unter *System*, ab 2.5): eine Zeile sagt, ob es offen ist, warum, wie viele Handys drin sind und wann es sich schließt bzw. öffnet (mit Countdown); ein Schalter öffnet und schließt es; daneben QR-Code, Name und Code zum Kopieren. Die Regeln stehen eingeklappt unter „Wann öffnet und schließt es sich?“.

**Etikett**: Unter *System* steht ein QR-Code für das Einrichtungs-WLAN mit Gerätename und Code – ausdrucken und unter das Gerät kleben. Handy-Kamera drauf = verbunden. Derselbe Inhalt lässt sich auf einen NFC-Sticker (NTAG213/215, Eintrag „WLAN“, z. B. mit der App *NFC Tools*) schreiben – Android verbindet sich dann per Antippen.

**Per USB-Terminal** (z. B. Arduino Serial Monitor, Zeilenende „Neue Zeile“):

```
CODE                                   Einrichtungs-WLAN, Code und Adresse anzeigen
GET                                    alle Einstellungen
SET wifi_ssid Mein WLAN                Werte mit Leerzeichen gehen
SET wifi_pass geheim123
SET ws_url ws://192.168.1.50:8765/audio
SET idle_min 10                        weitere Schlüssel: name ws_enable ws_token ble sd cal rec_on_usb tap led onboard_led onboard_bright tz admin_pass
RESTART
```

## Klatsch-Kalibrierung

Bei der ersten Aufnahme nach dem Aufwachen **pulsiert die rote LED**: Das Gerät wartet auf einen Klatscher.

1. Einmal kräftig klatschen, **ungefähr über der Mitte**, etwa eine Unterarmlänge (≈ 40 cm) darüber. Bis ~10 cm daneben ist mit 4 Mics kein Problem: Die Schräglage wird aus den Diagonalen herausgerechnet.
2. Gelingt die Messung, geht die rote LED **weich ins Dauerlicht** über.
3. **Flackert** sie kurz, war der Klatscher nicht brauchbar (zu weit daneben, zu leise, Echo). Dann nochmal klatschen.

Ausgeglichen werden der **Zeitversatz zwischen den beiden I2S-Blöcken** (Mic 1/3 gegen Mic 2/4) und die **Empfindlichkeit** der vier Mics (bis ±6 dB, korrigiert um den Abstand zur Hand). Dazu misst das Gerät das Grundrauschen des Raums.
Simulation mit Tischreflexion, Raumechos und ±3 dB Streuung: Hand bis 10 cm neben der Mitte → 100 % richtig erkannt, 0 % falsch, Pegelfehler < 0,7 dB. Weiter daneben wird eher abgelehnt als falsch gemessen.
Weicht der Versatz von der gespeicherten Kalibrierung ab, braucht es einen zweiten Klatscher zur Bestätigung. Ohne Klatscher nimmt das Gerät nach 20 s die gespeicherte Kalibrierung (alte 3-Mic-Werte werden nicht übernommen).
Ergebnis: `/rec/<datei>.json` neben der Aufnahme, `{"type":"calibration",…}` an den Server, Anzeige im Web-Interface. Neu kalibrieren geht jederzeit über das Web-Interface.

## Einrichten (Arduino IDE 2)

1. **Boardverwalter**: „esp32 by Espressif Systems“ **Version 3.x** installieren.
2. **Bibliotheken**: „Adafruit NeoPixel“ und „WebSockets“ von Markus Sattler (links2004), Version ≥ 2.6. WebServer, DNSServer, mDNS und Update sind beim ESP32-Paket dabei.
3. Ordner `MicArray` öffnen. In `config.h` musst du nichts mehr eintragen – WLAN und Server stellst du nach dem Flashen im Web-Interface ein. (Wer will, kann `WIFI_SSID`, `WIFI_PASS` und `WS_URL` dort als Voreinstellung setzen.)
4. **Werkzeuge**:
   - Board: **ESP32S3 Dev Module**
   - USB Mode: **Hardware CDC and JTAG** · USB CDC On Boot: **Enabled** · Upload Mode: **UART0 / Hardware CDC**
   - Flash Size: **16MB** · PSRAM: **OPI PSRAM**
   - Partition Scheme: **16M Flash (3MB APP/9.9MB FATFS)**
5. **Flashen** über die obere USB-C-Buchse (DATEN) – ab 2.3 ohne Knöpfe, auch wenn die Firmware hängt. Kommt das Gerät von Firmware bis 2.2 (TinyUSB) oder ist die Platine leer: einmalig BOOT halten, RESET drücken, BOOT loslassen (das Web-Tool erledigt das bei Firmware bis 2.2 selbst). Außerdem per WLAN aus der IDE (Port „micarray-xxxx“, Passwort = Admin-Passwort) oder als `.bin` im Web-Interface (*Sketch → Kompilierte Binärdatei exportieren*).

Wer `web/ui.html` ändert, erzeugt danach mit `python tools/build_ui.py` die Datei `MicArray/web_ui.h` und die USB-Seite neu.

## Startwächter: jedes Bauteil ist optional (ab 2.3)

Fehlt ein Bauteil (Mics, BMI160, LEDs, Akku-Messleitung) oder startet es nicht (Bluetooth, WLAN, PSRAM), läuft das Gerät
ohne es weiter. Damit ein Absturz nie zur Neustart-Schleife wird:

- Vor jedem Bauteil-Start merkt sich das Gerät in einem Speicher, der Neustarts übersteht (RTC), was gerade startet.
  Stürzt es dabei ab – auch durch den Watchdog (hängt > 5 s) oder Unterspannung –, wird **genau dieses Bauteil beim
  nächsten Start übersprungen**. Nach Unterspannung bleibt zusätzlich der Funk (WLAN, Bluetooth) einmal aus.
- Nach **3 Abstürzen ohne 10 min stabilen Betrieb** dazwischen startet der **Sicherheitsmodus**: nur USB/COM,
  Einstellungen und Diagnose.
- Aufgehoben wird alles durch Strom weg, die RESET-Taste, neue Firmware, *Diagnose → Gesperrte Bauteile freigeben*
  oder den USB-Befehl `GUARD_CLEAR`.
- Schlafen nur, wenn das Gerät wieder aufwachen kann (BMI160 da), nie am *Prüfplatz* und nie im Sicherheitsmodus.
  Wegen leerem Akku nur abschalten, wenn die Messung brauchbar ist (Teiler da, Wert plausibel, 3× in Folge).

## Tests (laufen auf GitHub vor jedem Bauen)

`test/run_all.sh` und `test/webserial/run.py` – scheitert einer, wird nichts veröffentlicht:

- **Start-Simulator** (`test/hostsim/`): die ganze Firmware läuft auf dem PC (mit Address- und UB-Sanitizer), die
  Bauteile sind nachgebaut und lassen sich abschalten oder versagen: ohne BMI160, Mics, PSRAM, Akku-Messleitung;
  Bluetooth/WLAN scheitern, hängen oder stürzen ab; Unterspannung; hängender I²C-Bus; Absturz zur Laufzeit. Geprüft wird über
  mehrere Starts: kein Absturz, keine Neustart-Schleife, Sperren und Sicherheitsmodus greifen, Schlafen nur mit
  Weckquelle, Diagnose und Befehle antworten in jedem Zustand mit gültigem JSON. (Firmware 2.2 fällt hier mit genau dem
  Bluetooth-Absturz durch, der auf dem Gerät die Schleife auslöste.)
  Ab 2.5 auch die Kurzaufnahmen (älteste wird ersetzt, Reserve im Flash nie angetastet, Stromausfall, Schlafen, kein Flash/
  kein PSRAM, Zugriff über USB und WLAN – jede Datei wird mit einem eigenen Dekoder gelesen und auf Pegel und Laufzeit
  zwischen den Mics geprüft) und die Richtung gegen eine nachgebaute Schallquelle.
- **Einheiten**: Diagnose-Auswertung, Einstellungen, Klatsch-Kalibrierung (synthetische Klatscher).
- **Web-Tool im Browser**: Verbinden, Installieren über denselben Port, Neu-Verbinden und Versionsprüfung,
  Umstieg von TinyUSB-Firmware, Anzeige von Sperren und Sicherheitsmodus – am Computer (Web Serial) und als
  Android-Handy (WebUSB), dazu iPhone-Hinweis und Seitenbreite am Handy. Gerät und Installer sind nachgebaut;
  zusätzlich wird geprüft, dass das echte ESP Web Tools (npm, 10.x) das übergebene Gerät annimmt.
- Der ESP32-S3-Emulator von Espressif (QEMU) taugt dafür nicht: Er bildet den ADC nicht nach, und jede Arduino-Firmware
  hängt dort schon in der ADC-Selbstkalibrierung von ESP-IDF, bevor der Sketch startet.

## Empfänger (PC, Raspberry Pi oder Server)

```bash
pip install websockets pyserial bleak
python empfaenger.py ws  --port 8765                 # WLAN: Server starten, Gerät verbindet sich selbst
python empfaenger.py ws  --port 8765 --auto-start    # … und Aufnahme beim Verbinden starten
python empfaenger.py ws  --port 8765 --token geheim  # nur Geräte mit diesem Token
python empfaenger.py usb --port COM5                 # USB (Linux: /dev/ttyACM0)
python empfaenger.py ble                             # Bluetooth LE
python einstellungen.py                              # Einstellungsseite über USB
```

Jede Aufnahme wird eine eigene WAV-Datei im Ordner `aufnahmen/`, im Dateinamen steht die Geräte-ID (z. B. `MicArray-3F2A`). Daneben liegt eine gleichnamige `.json` mit Gerät, Mic-Anordnung, Kalibrierung (und ab welchem Sample sie gilt), Start-Frame und allen Lücken. Lücken bis 10 min füllt der Empfänger mit Stille, damit die Zeitachse stimmt, und meldet sie. Mehrere Geräte im Raum senden gleichzeitig an denselben Server. Kanal 1–4 = Mic 1–4 (45°, 135°, 225°, 315°). Audio nimmt der Server erst nach der Anmeldung des Geräts an (mit `--token` nur mit dem richtigen Token); `--host 192.168.1.10` lauscht nur auf dieser Adresse.

## Protokoll (für eigene Server)

Alle Audiopakete beginnen mit demselben 16-Byte-Kopf (little endian):

| Byte | Feld |
|---|---|
| 0–3 | `"MA3A"` (Formatkennung, gilt auch für 4 Kanäle) |
| 4–7 | Paketnummer (beginnt bei jeder Aufnahme mit 0) |
| 8–11 | Index des ersten Frames (Lücken erkennen) |
| 12–13 | Anzahl Frames |
| 14 | Kanäle (4) |
| 15 | Format: 0 = PCM 16 bit interleaved · 1 = IMA-ADPCM (je Kanal: s16 Startwert, u8 Index, u8 0, dann 4-bit-Werte) |

**WebSocket**: Zuerst `{"type":"hello","device","name","token","fw","rate","channels","mic_angles","mic_radius_mm","session","rec","boot"}`, bei Aufnahmebeginn bzw. nach dem Wiederverbinden `{"type":"rec","rec":true,"session","boot","start_frame"}`, am Ende `{"type":"rec","rec":false,…}`, nach jeder Kalibrierung `{"type":"calibration",…}`, alle 10 s `{"type":"status",…}`. Nach einem Abriss sendet das Gerät ab 3 s vor der Abrissstelle erneut – doppelte Frames (gleicher `frameIndex`) verwerfen. Mit Token zusätzlich der Header `Authorization: Bearer <token>`.
Der Server kann `{"cmd":"start"}`, `{"cmd":"stop"}`, `{"cmd":"sleep"}`, `{"cmd":"status"}`, `{"cmd":"identify"}` schicken.

**HTTP** (Web-Interface, Basic Auth `admin`): `GET /api/status`, `GET /api/info`, `GET|POST /api/settings`, `POST /api/cmd?c=rec_on|rec_off|recal|forget_cal|identify|sleep|restart|setup_on|setup_off|factory|clip_start|clip_last|clip_stop`, `GET /api/scan`, `GET /api/files`, `GET /dl?f=<datei>`, `POST /api/del?f=<datei>`, `POST /update`; ab 2.5 `GET /api/lvl` (Pegel je Mic + Richtung), `GET /api/clips`, `GET /api/clip?f=<clip>`, `POST /api/clipdel?f=<clip>`. Jedes `POST` braucht ab 2.4.4 den Kopf `X-MicArray: 1`.

**USB** (Textzeilen, an der USB-Buchse des ESP **und ab 2.2 auch an der COM-Buchse**, 115200 Baud): `STREAM ON`, `STREAM OFF` (Audio-Strom nur an der USB-Buchse), `REC ON`, `REC OFF`, `SLEEP`, `RESTART`, `STATUS`, `SETUP`, `CODE`, `GET`, `SET <schlüssel> <wert>`, `BOOTLOADER` (Neustart in den Flash-Modus), `DIAG` (Selbsttest als Text), `LEDTEST`, `GUARD_CLEAR` (gesperrte Bauteile freigeben, Neustart), `HILFE`; für die Einstellungsseite `@status`, `@info`, `@settings`, `@set k=v&…`, `@cmd <befehl>`, `@scan`, `@diag [full]`, ab 2.5 `@lvl`, `@clips`, `@clipget <clip> <ab Byte> <Länge>` (bis 2048 Byte als Base64), `@clipdel <clip>` → Antwort `@<tag> <json>`. Im WLAN: `GET /api/diag[?full=1]`.

**Selbsttest (Tab „Diagnose“ bzw. `DIAG`):** Zustand jedes Bauteils (ok / fehlt / Fehler / gesperrt / aus, mit Grund), Startwächter (letzter Absturz, gesperrte Bauteile, Sicherheitsmodus), Firmware-Kennung, Pegel jedes Mics live (Balken, ab 2.5 viermal pro Sekunde), Zustand je Mic (ok / stumm / klemmt / übersteuert / sehr leise / unplausibel / kein Takt), beide I2S-Busse, BMI160 mit Beschleunigung, I²C-Bus, Touchfläche (Wert, Ruhewert, Änderung in %), BOOT-Taste, Chip-Temperatur, was die blaue LED gerade zeigt, LED-Test (jede LED rot/grün/blau, dann die Board-LED), Akku-/Ladegerät-Pins, PSRAM, Arbeitsspeicher (frei, größter Block, Minimum), freier Stack je Task, verlorene Audioblöcke je I2S-Bus, Grund des letzten Starts – und Hinweise, was zu prüfen ist (z. B. „Mic 3 liefert nur Nullen, Mic 1 am selben Datenpin läuft: L/R von Mic 3 muss an 3V3“). Fehlt der Takt an I2S1 (Drahtbrücken GPIO4↔15, 5↔16), läuft die Aufnahme mit Mic 1/3 weiter.

**BLE**: Service `8e7f0001-4d41-4b45-9b51-4d4943415252` · Audio `…0002` (notify) · Befehl `…0003` (write: `REC ON`, `REC OFF`, `SLEEP`, `STATUS`) · Status `…0004` (read/notify, JSON). Der ESP32-S3 kann nur Bluetooth LE, kein klassisches Bluetooth-Audio.

## Feinabstimmung (`config.h`)

- `GAIN_SHIFT` – feste Verstärkung. 13 = +18 dB, 0 dBFS entspricht 102 dB SPL. Sprache aus 1 m liegt bei etwa −42 dBFS RMS. Normalisiert wird auf dem Server.
- `HPF_HZ` – Hochpass (Standard 100 Hz) gegen Lüftung, Brummen und Tischklopfen.
- `MIC_TRIM_DB` – fester Pegelabgleich je Mic zusätzlich zur Kalibrierung (normalerweise 0).
- `MIC_ANGLES_DEG`, `MIC_RADIUS_M`, `MIC_BUS`, `MIC_SLOT` – Lage und Verdrahtung, passend zu Gehäuse v4/v5.
- `VAD_MARGIN_DB` / `VAD_MIN_DBFS` – ab wann etwas als „nicht still“ zählt.
- `SAMPLE_RATE` – 16000 reicht für Transkription. 48000 macht die Richtung genauer, dreifache Datenmenge (BLE schafft das nicht).

## Sicherheit

- Das Einrichtungs-WLAN ist mit dem Einrichtungscode (WPA2) geschützt, die Seite im Heimnetz mit Benutzer/Passwort. Setz im Web-Interface ein eigenes Admin-Passwort – der Code steht ja auf dem Etikett. Ab 2.4.4 nimmt das Gerät Änderungen nur von seiner eigenen Seite an (Kopf `X-MicArray`): eine fremde Webseite im selben Browser kann keine Einstellungen ändern und keine Firmware hochladen, auch wenn der Browser das Passwort gespeichert hat.
- Die Seite läuft über HTTP, nicht HTTPS: Im eigenen Firmen-WLAN in Ordnung, in offenen Netzen nicht. Wer das Admin-Passwort kennt, kann die Server-Adresse ändern und damit das Audio umleiten.
- Zurücksetzen ohne Passwort: per USB `SET admin_pass …` oder Werkseinstellungen (Web-Interface/USB). Die Kalibrierung bleibt dabei erhalten.

## Bekannte Grenzen

- **Synchronität**: Die beiden I2S-Blöcke laufen mit demselben Takt. Ein möglicher fester Versatz wird per Klatscher gemessen und ausgeglichen. Vor dem Klatscher aufgenommenes Audio ist noch nicht ausgerichtet; ab welchem Sample die Korrektur gilt, steht in der JSON-Datei.
- **BLE** mit 4 Kanälen: ~270 kbit/s. Bei kleiner MTU werden die Pakete kleiner, bei sehr kleiner MTU reicht es nicht mehr.
- **Schlafen mit USB-Strom**: Steckt beim Einschlafen USB, wacht das Gerät alle 30 s kurz auf und prüft, ob abgesteckt wurde. Ein Doppeltipp geht immer.
- **Mehrere Geräte**: Jedes Gerät kalibriert und sendet für sich. Zusammengeführt (Automix, Sprecher-Position aus mehreren Geräten) wird auf dem Server.
