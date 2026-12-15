# Änderungen

Neueste zuerst. Je Version eine Überschrift „## x.y.z“ und darunter Punkte – daraus baut der Workflow den Changelog
im Web-Tool und auf der Update-Seite des Geräts (tools/fw_archive.py).

## 2.6.1
- Klatsch-Kalibrierung klappt im echten Zimmer: Ein lauter Klatscher mit Nachhall wurde bisher meist gar nicht erkannt oder als „kein sauberer Klatscher“ abgelehnt. Ausgewertet wird jetzt nur der Direktschall (die ersten 3 ms), auch für den Pegelabgleich.
- Wird ein Klatscher nicht genommen, steht der Grund auf der Status-Seite unter „Wartet auf den Kalibrier-Klatscher“.
- Kein Knacken mehr im Takt des WLANs (alle ~100 ms): der Funk schläft nicht mehr zwischen den Beacons und sendet mit weniger Leistung (11 statt 19,5 dBm). Mit Bluetooth bleibt der Modem-Schlaf an, das verlangt die Funk-Koexistenz.
- Der Pegel auf der Status-Seite läuft 4× pro Sekunde mit (lautestes Mic, Strich = Spitze, Hinweis bei Übersteuerung) statt alle 2 s.

## 2.6.0
- Jede Aufnahme wird jetzt auch im Gerät gespeichert, in Teilen zu 30 s; ist der Speicher voll, weichen die ältesten. Neuer Reiter „Aufnahmen“: Gerät und SD-Karte an einem Ort, die Teile einer Aufnahme werden zum Anhören und Laden zusammengesetzt.
- Unter dem Aufnahme-Knopf steht, wohin gespeichert wird; „Letzte 15 s sichern“ gleich daneben.
- WLAN: Die Karte zeigt zuerst den Zustand – verbunden (Signal, Kanal, seit wann), sucht, Fehler mit Grund (z. B. „Passwort falsch?“, „Netz nicht gefunden“) und Fehlversuchen. Die Diagnose meldet wiederholte Fehlversuche.
- Neuer Schalter „Mit WLAN verbinden“: WLAN aus, ohne die Zugangsdaten zu vergessen.
- Alle An/Aus-Einstellungen sind Schalter (auch Bluetooth); Touchfläche und automatisches Ausschalten haben einen Schalter und einen Regler, der nur sichtbar ist, wenn sie an sind. Was zu einem Schalter gehört, erscheint erst, wenn er an ist.
- Gerätemenü: Geräte mit 🗑 vergessen.
- Fällt ein Ausgang (Server, SD-Karte, Gerät …) über 45 s zurück, meldet die Status-Seite und die Diagnose die Lücke.
- Server-Befehle werden genau gelesen: nur noch `{"cmd":"start"}` startet eine Aufnahme, nicht jede Nachricht mit „start“ darin.
- Einstellungen gleichzeitig über WLAN und USB ändern: keine Seite macht die andere mehr rückgängig.
- Seltene Abstürze an verschiedenen Tagen führen nicht mehr in den Sicherheitsmodus.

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
