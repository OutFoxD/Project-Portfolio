**Servus! Ich bin Christoph und tüftle für mein Leben gern – willkommen in meinem Portfolio!  
Hier findest du einen Überblick über meine Embedded-, Hardware- und Software-Projekte.**

*Mir liegt alles, woran ich arbeite, wirklich am Herzen – deshalb gibt es zu jedem Projekt eine kurze Beschreibung, die Ziele, die wichtigsten Technologien und Links zu Repositories oder Bildern.*

## 🚀 Projekt im Fokus

### **Mobiles Labornetzteil mit Akku**
- **Beschreibung:** Dieses Netzteil versorgt alles bis 55 Volt und 6 Ampere – und ist dabei komplett mobil.  
Es kombiniert einen punktgeschweißten 14s2p-Akku aus recycelten 18650-Zellen mit einem einstellbaren DC-DC-Wandler in einem 3D-gedruckten Gehäuse.  
Insgesamt wiegt es unter 2 kg und liefert rund eine Stunde lang volle Leistung (ca. 300 Wh Energie).
- **Ziele:** Meinen E-Scooter unterwegs in 2 Stunden von 0 auf 100 % SoC laden
- **Eingesetzte Technologien:** Punktschweißen, 3D-Druck, DC-DC-Abwärtswandlung, Löten, CAD
- **Repository:** [Mobile-Battery-supplied-Lab-Power-Supply](https://github.com/OutFoxD/Mobile-Battery-supplied-Lab-Power-Supply)

![Punktgeschweißter 14s2p-Akku neben dem einstellbaren DC-DC-Wandler mit Farbdisplay](docs/ScooterBatt3.jpg)

## 🛠️ Hardware-Projekte

### **Restaurierung und Umbau einer Emco Unimat 3 Drehbank**
- **Beschreibung:** Ich habe die Maschine günstig bekommen – und ich liebe es, alte, solide gebaute Hardware zu restaurieren und zu verbessern.
- **Ziele:** Die Maschine reinigen und wieder zum Laufen bringen.  
Sie so verbessern, dass Teile reproduzierbar auf ±10 µm genau werden.  
Digitalanzeigen an beiden Achsen nachrüsten und die Maschine insgesamt angenehm zum Arbeiten machen.
- **Eingesetzte Technologien:** 3D-Druck, CAD, konventionelles Drehen, CNC-Servo- und Drehzahlsteuerung, Pulverbeschichten, Holzbearbeitung, Schaben

**Nachher**  
![Die restaurierte Unimat 3 mit Digitalanzeigen und neuem Steuerkasten](docs/EmcoUnimat3After.jpg)

**Vorher**  
![Die Unimat 3, wie ich sie bekommen habe, auf einer vollgeräumten Werkbank](docs/EmcoUnimat3Before.jpg)

### **Alte Bosch-Akkus wiederbeleben**
- **Beschreibung:** Meine Akkus lieferten nicht mehr genug Leistung für den Turbo-Modus meines Staubsaugers.  
Also mussten die Zellen raus – ersetzt durch Molycel-28R-Zellen, verbunden mit Stahl-Kupfer-Sandwich-Schweißungen für einen geringeren Innenwiderstand.
- **Ziele:** Mehr Kapazität und weniger Innenwiderstand für meine Bosch-Akkus.  
Erfahrung mit Punktschweißen, speziell mit Stahl-Kupfer-Sandwich-Schweißungen.  
Gebrauchte Zellen für Projekte mit geringerem Bedarf aufbereiten.
- **Eingesetzte Technologien:** Punktschweißen

![Geöffneter Bosch-Akku in meiner Hand, mit neuen Zellen und Kupfer-Stahl-Schweißungen](docs/BoschBatt2.jpg)

## 🔋📟🤖🔌 Embedded-Projekte

### **Elektronische Last, umgebaut**
- **Beschreibung:** Die Bedienung dieser elektronischen Last war mühsam, also habe ich einen Drehgeber ergänzt und das Ganze in zwei Teile aufgeteilt.  
Die Leistungselektronik wanderte unter den Tisch, Bedienteil und Anschlüsse saßen oben.  
Am Ende lief es nicht so gut wie erhofft, und die Last wurde trotzdem ersetzt.
- **Ziele:** Bessere Bedienbarkeit mit separater Bedienplatine und Drehgeber
- **Eingesetzte Technologien:** Raspberry Pi Pico, Drehgeber, 3D-Druck, CAD, Löten

![Separates 3D-gedrucktes Bedienteil für die elektronische Last, verdrahtet mit einem Raspberry Pi Pico](docs/ElectronicLoad.jpg)

### **Luftbefeuchter mit aktiver Regelung**
- **Beschreibung:** Meine Freundin wollte, dass ihre Pflanzen besser wachsen – also habe ich dafür gesorgt.
- **Ziele:** Betrieb im optimalen Feuchtebereich (60–80 % rF) für das Wachstum tropischer Pflanzen
- **Eingesetzte Technologien:** Raspberry Pi Pico, OLED-Display, 3D-Druck, Temperatur- und Feuchtemessung

![Raspberry Pi Pico und kleines OLED-Display auf einem Steckbrett, verdrahtet mit dem Luftbefeuchter](docs/HumidityControl.jpg)

### **Elektrolumineszenz-Messungen an PV-Modulen**
- **Beschreibung:** Die Fehleranalyse von PV-Modulen und -Anlagen war eines meiner Themen in der Arbeit, und ich habe privat weitergeforscht.  
Speist man Strom zurück in ein PV-Modul, lassen sich Fehler und Mikrorisse mit Nahinfrarot-Aufnahmen sichtbar machen.
- **Ziele:** Erkenntnisse zur Elektrolumineszenz für die Fehleranalyse an PV-Modulen.  
Erkenntnisse zu optischen Systemen und optischer Filterung.
- **Eingesetzte Technologien:** Nahinfrarot-Bildgebung, Raspberry Pi Zero W, Raspberry Pi NoIR Cam, umgebaute CMOS-Digicam

![Nahinfrarot-Aufnahme eines leuchtenden PV-Moduls, dunkle Zellen und Mikrorisse zeigen die Fehler](docs/ElectroLuminesence.JPG)

## 💻 Software-Projekte

### **Temperatur- und Feuchte-Logging mit Tado-Thermostaten**
- **Beschreibung:** Ein einfaches Logging von Temperatur und Luftfeuchte mit den Daten der Tado-Heizkörperthermostate.  
Die Daten hole ich über die TadoAPI – eine lokale Möglichkeit gab es noch nicht, als ich das Projekt umgesetzt habe.  
Danach landen sie in einer InfluxDB und werden in Grafana visualisiert.  
Grafana rechnet auch die relative in die absolute Luftfeuchte um.
- **Ziele:** Verstehen, wie sich meine Wohnung im Sommer aufheizt und wann die Wäsche wirklich trocken ist
- **Eingesetzte Technologien:** Raspberry Pi 4, Docker, NodeRed, Grafana, InfluxDB, TadoAPI

![Grafana-Dashboard mit Temperaturkurven für mehrere Räume](docs/GrafanaTemperatures.jpg)

### **Spotbroo – App für Strom-Spotpreise mit Widget**
- **Beschreibung:** Aus Frust über die verfügbaren Spotpreis-Apps hat mir ein Freund angeboten, eine App für mich zu programmieren.  
Ich habe bei einigen Teilen mitgeholfen, aber die schwere Arbeit hat er gemacht ^^.
Ich bin ihm unglaublich dankbar für alles, was er mir dabei beigebracht hat – darauf baut mein Portfolio heute auf. ❤️ dich, Gatzi
- **Ziele:** Eine einfache App, die Spotpreise zuverlässig anzeigt – mit Widget
- **Eingesetzte Technologien:** Expo, React, GitHub, Copilot, entso-e API
- **GitHub-Repo:** [github.com/MrGatzi/Spotbroo](https://github.com/MrGatzi/SpotBroo)

## 📫 Kontakt & Links
- **E-Mail:** chrifuchs@proton.me
- **GitHub:** [github.com/OutFoxD](https://github.com/outfoxd)
- **Printables:** [printables.com/@OutFoxD/models](https://www.printables.com/@OutFoxD/models)
- **Thingiverse:** [thingiverse.com/outfoxd/designs](https://www.thingiverse.com/outfoxd/designs)
- **LinkedIn:** [linkedin.com/in/christoph-fuchs](https://www.linkedin.com/in/christoph-fuchs-5b9b18214/)

*Woran ich [gerade](https://protofox.at/now/) arbeite*

## ✨ Wo die Magie passiert
- In meinem Home-Lab
![Mein Home-Lab: weißer Schreibtisch, Lochwand voller Werkzeug, 3D-Drucker und Labornetzteile](docs/HomeLab.jpg)
- in der [Grand Garage](https://grandgarage.eu/) – meinem Makerspace in Linz
![Ich mit Daumen hoch an einer Fräsmaschine in der Grand Garage](docs/MeGG.jpg)
- oder in der Werkstatt meines Papas
![Orange Emco Compact 5 Drehbank in der Werkstatt meines Papas](docs/EmcoCompact5.jpg)
