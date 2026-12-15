# Änderungen

Neueste zuerst. Je Version eine Überschrift „## x.y.z“ und darunter Punkte – daraus baut der Workflow den Changelog
im Web-Tool und auf der Update-Seite des Geräts (tools/fw_archive.py).

## 2.5.0
- Kurzaufnahmen im Gerät, ohne SD-Karte: aufnehmen bis Stopp (höchstens 30 s) oder „Letzte 15 s sichern“; anhören, als WAV-Datei laden, löschen. Wird der Platz knapp, ersetzt die neue die älteste – Flash und PSRAM laufen nie voll.
- Neuer Reiter „Lokalisierung“: zeigt, aus welcher Richtung der Schall kommt (der ESP rechnet es aus).
- Diagnose: Pegel je Mikrofon viermal pro Sekunde.
- Einrichtungs-WLAN: eine Zeile mit Zustand, Grund und Countdown, ein Schalter, QR-Code und Code kompakt.
- Geräte-Knopf oben zeigt Anschluss und Firmware, aufgeklappt alle Details.
- Firmware-Update: Changelog, ältere Versionen wählbar, Update übers WLAN direkt aus dem Internet.
- Status passt zu den Einstellungen: kein „wartet auf Klatscher“ bei ausgeschalteter Kalibrierung; Hinweis, wenn kein Mikrofon Ton liefert oder die Aufnahme nirgends hingeht; ein gespeichertes, gerade nicht erreichbares WLAN gilt als eingetragen.
- Pegel auf der Startseite auch ohne Aufnahme.
- Behoben: Beim Stoppen des Audios konnte der Audio-Task in seltenen Fällen aus einem schon gelöschten Kanal lesen.

## 2.4.4
- Sicherheit: zufälliger Einrichtungscode statt eines aus der Gerätekennung berechenbaren (ändert sich beim Update einmal – Etikett neu drucken).
- Änderungen nimmt das Gerät nur noch von seiner eigenen Seite an (Schutz vor fremden Webseiten im selben Browser).
- Empfänger: Audio erst nach der Anmeldung des Geräts, eine JSON-Datei zu jeder Aufnahme, Lücken bis 10 min mit Stille aufgefüllt.

## 2.4.3
- Bluetooth ab Werk aus: es belegte fast den ganzen Arbeitsspeicher, Handys kamen dann nicht ins Einrichtungs-WLAN.
- Rund 38 kB mehr freier Arbeitsspeicher; die Diagnose zeigt Speicher je Task und verlorene Audioblöcke.

## 2.4.2
- Web-Tool: mehrere Geräte – wechseln, hinzufügen, trennen; das zuletzt benutzte verbindet sich zuerst.

## 2.4.1
- Web-Tool fragt ein startendes Gerät weiter, Konsole immer erreichbar, „ESP neu starten“ über USB, erkennt Flash-Modus und Absturzschleifen.

## 2.4.0
- Touchfläche, BOOT-Taste und Chip-Temperatur; das Einrichtungs-WLAN öffnet sich nach dem Einschalten und wenn das WLAN weg ist; die blaue LED zeigt das WLAN.
