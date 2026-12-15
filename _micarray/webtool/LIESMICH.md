# MicArray Web-Tool – Flashen und Einstellen im Browser

Eine einzige Webseite, die direkt über das USB-Kabel mit dem MicArray spricht – ohne Treiber, ohne Arduino IDE, ohne Python.
Wie bei Bootloader-Unlocks im Browser: Am Computer nutzt die Seite **Web Serial**, am Android-Handy **WebUSB** (dort listet Web Serial nur Bluetooth-Geräte). Bedienung und Ablauf sind auf beiden gleich. Geht in Chrome, Edge und Brave; nicht auf iPhone/iPad (Safari kann kein USB) – dort das WLAN des Geräts nutzen.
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

1. Seite in Chrome, Edge oder Brave öffnen, Gerät an der **oberen** USB-C-Buchse (DATEN) anstecken – am Handy mit einem USB-C-Kabel (OTG). Schläft es, kurz doppeltippen. Ein schon einmal verbundenes Gerät verbindet sich von selbst (auch beim Anstecken und nach einem Neustart).
2. **Einstellen:** *Mit Gerät verbinden* → Port wählen (heißt meist „USB Serial Device“, „MicArray“ oder ähnlich, Hersteller Espressif).
3. **Flashen:** *Installieren* klicken. Bist du schon verbunden, nimmt der Installer genau diesen Port – kein zweites
   Auswahlfenster; sonst einmal den Port wählen. Beim ersten Mal „Gerät löschen“ ankreuzen. Danach verbindet sich die
   Seite von selbst wieder und prüft an der Firmware-Kennung (wie „ELF file SHA256“ im Startprotokoll), ob wirklich die
   neue Firmware läuft – sonst sagt sie es (z. B. wenn ein Cache noch die alte Datei geliefert hat).
   - Ab Firmware 2.3 ist die obere Buchse dieselbe für Firmware und Flashen: Das Web-Tool startet den Flash-Modus selbst,
     auch wenn die Firmware hängt oder ständig neu startet. Knöpfe drücken ist nicht nötig.
   - Von Firmware bis 2.2 an der oberen Buchse: einmalig meldet sich der ESP im Flash-Modus als neuer Port
     **„USB JTAG/serial debug unit“** – den im Fenster wählen. An der COM-Buchse geht es immer ohne Rückfrage.
   - Leere Platine an der oberen Buchse und es klappt nicht: am ESP-Board **BOOT** halten, **RESET** kurz drücken, BOOT loslassen.

Startet das Board nach dem Flashen nicht: in der Arduino IDE *Werkzeuge → Flash Mode: DIO* einstellen, neu exportieren (bzw. im Workflow `FlashMode=dio` an die FQBN hängen).

Ohne GitHub geht es lokal: `python empfaenger/einstellungen.py` (dann aber doch mit Python), oder die Seite auf einen eigenen Server mit https legen.

## Keine Antwort?

Die Seite zeigt oben, mit welchem Port sie verbunden ist, und unter **Diagnose → Konsole**, was vom Gerät ankommt.

- **„USB-Buchse des ESP“, keine Antwort**: Firmware hängt, ist älter als 2.3 oder der ESP ist im Flash-Modus. *Installieren* geht trotzdem; sonst RESET drücken und neu verbinden.
- **„COM-Buchse“**: Firmware ab 2.2 antwortet auch dort. Nach RESET erscheinen in der Konsole die Startmeldungen.
- **Gar nichts kommt an**: Läuft eine Firmware? Beim ersten Start blinkt die Board-LED blau, und das WLAN „MicArray-…“ taucht auf.
- **Roter Hinweis „übersprungen wird …“ oder „Sicherheitsmodus“**: Der Startwächter hat ein Bauteil übersprungen, das
  beim letzten Start abstürzte (bzw. nach 3 Abstürzen alles außer USB). Ursache in *Diagnose → Konsole*, dann
  *Diagnose → Gesperrte Bauteile freigeben* (oder Strom kurz weg).
- **Ohne Akku oder Sensor am Prüfplatz**: *Einstellungen → Prüfplatz* einschalten – dann schläft das Gerät nie und schaltet
  nie wegen Akku ab. (Ab 2.3 erkennt die Firmware eine offene Akku-Messleitung auch selbst und schaltet dann nicht ab.)
