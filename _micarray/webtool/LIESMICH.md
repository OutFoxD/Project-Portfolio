# MicArray Web-Tool – Flashen und Einstellen im Browser

Eine einzige Webseite, die direkt über das USB-Kabel mit dem MicArray spricht – ohne Treiber, ohne Arduino IDE, ohne Python.
Wie bei Bootloader-Unlocks im Browser: Die Seite nutzt **Web Serial** (Chrome/Edge am Computer, Chrome auf Android ab Version 148).
Der ESP32-S3 meldet sich über seine eigene USB-Buchse als normales serielles USB-Gerät (CDC), das Windows, macOS, Linux und Android ohne Treiber kennen.

**Was die Seite kann**
- **Firmware installieren / aktualisieren** (mit ESP Web Tools, dasselbe Werkzeug wie bei ESPHome und WLED)
- **Alle Einstellungen** wie im Web-Interface: WLAN, Server, LEDs, Abschalten, Kalibrierung, Etikett mit QR-Code
- **Status live**: Akku, Pegel, Verbindungen, Kalibrierung

## Online stellen (einmalig, kostenlos, nur im Browser)

Web Serial läuft nur auf Seiten mit **https**. Am einfachsten mit GitHub Pages:

**Variante A – Firmware wird automatisch gebaut (empfohlen)**
1. Auf github.com ein neues Repository anlegen (z. B. `micarray`, privat oder öffentlich).
2. Den Inhalt von `MicArray_Firmware.zip` hochladen: *Add file → Upload files*, alle Ordner hineinziehen (inkl. `.github`), *Commit*.
   Den Ordner `.github` zeigt der Explorer/Finder evtl. nicht an – dann die Datei `.github/workflows/webtool.yml` über *Add file → Create new file* mit genau diesem Pfad anlegen und den Inhalt hineinkopieren.
3. *Settings → Pages → Build and deployment → Source:* **GitHub Actions**.
4. Unter *Actions* läuft „Firmware bauen und Web-Tool veröffentlichen“ (ca. 5–8 min). Danach steht die Adresse dort, z. B. `https://<name>.github.io/micarray/`.
   Jede Änderung an der Firmware, die du hochlädst, landet automatisch als neue Version im Web-Tool.

**Variante B – Firmware selbst kompilieren**
1. Arduino IDE: *Sketch → Kompilierte Binärdatei exportieren*. Im Sketch-Ordner unter `build/esp32.esp32.esp32s3/` liegen danach `MicArray.ino.bin`, `MicArray.ino.bootloader.bin` und `MicArray.ino.partitions.bin`.
2. Diese drei Dateien plus `boot_app0.bin` (aus dem ESP32-Paket, Unterordner `tools/partitions/`) in `webtool/firmware/` legen und nur den Ordner `webtool` als GitHub-Pages-Seite veröffentlichen (Repository anlegen, Inhalt von `webtool` hochladen, *Settings → Pages → Source: Deploy from a branch, main, / (root)*).

> Private Repositories brauchen für GitHub Pages ein bezahltes Konto. Kostenlos geht es mit einem öffentlichen Repository – dann ist auch die Firmware öffentlich (Zugangsdaten stehen nicht darin, die trägst du erst im Gerät ein).

## Benutzen

1. Seite in Chrome oder Edge öffnen, Gerät an der **oberen** USB-C-Buchse (DATEN) anstecken. Schläft es, kurz doppeltippen.
2. **Einstellen:** *Mit Gerät verbinden* → Port wählen (heißt meist „USB Serial Device“, „MicArray“ oder ähnlich, Hersteller Espressif).
3. **Flashen:**
   - Läuft schon MicArray-Firmware: *Flash-Modus starten* → Port wählen. Das Gerät startet neu im Flash-Modus.
   - Erstes Mal (leere Platine oder andere Firmware): am ESP-Board **BOOT** halten, **RESET** kurz drücken, BOOT loslassen.
   - Dann *Installieren* → Port **„USB JTAG/serial debug unit“** wählen → beim ersten Mal „Gerät löschen“ ankreuzen. Nach dem Flashen startet es neu (sonst RESET drücken).

Startet das Board nach dem Flashen nicht: in der Arduino IDE *Werkzeuge → Flash Mode: DIO* einstellen, neu exportieren (bzw. im Workflow `FlashMode=dio` an die FQBN hängen).

Ohne GitHub geht es lokal: `python empfaenger/einstellungen.py` (dann aber doch mit Python), oder die Seite auf einen eigenen Server mit https legen.

## Keine Antwort?

Die Seite zeigt oben, mit welchem Port sie verbunden ist, und unter **Diagnose → Konsole**, was vom Gerät ankommt.

- **„ESP im Flash-Modus (Bootloader)“**: RESET drücken, Seite neu laden, beim Verbinden den neuen Port wählen.
- **„COM-Buchse“**: Firmware ab 2.2 antwortet auch dort. Nach RESET erscheinen in der Konsole die Startmeldungen.
- **Gar nichts kommt an**: Läuft eine Firmware? Beim ersten Start blinkt die Board-LED blau, und das WLAN „MicArray-…“ taucht auf.
- **Ohne Akku am Prüfplatz**: GPIO1 an GND legen, sonst kann die Firmware „Akku leer“ lesen und einschlafen (die Konsole zeigt dann „Akku leer … schlafe“).

