#pragma once
// USB (CDC, gleiche Buchse wie Laden):
//  PC sendet Textbefehle, je Zeile:
//    STREAM ON | STREAM OFF | REC ON | REC OFF | SLEEP | RESTART | STATUS | SETUP | CODE | GET
//    SET <schlüssel> <wert>     z. B.  SET wifi_ssid MeinWLAN   SET ws_url ws://192.168.1.50:8765/audio
//  Bei STREAM ON schickt das Gerät Audio-Pakete (16-Byte-Kopf "MA3A" + PCM 16 bit, 4 Kanäle).
//  Einstellungsseite über USB (Web Serial): Zeilen "@status", "@set k=v&…", "@cmd …" -> Antwort "@<tag> <json>"
void usbLinkBegin();
