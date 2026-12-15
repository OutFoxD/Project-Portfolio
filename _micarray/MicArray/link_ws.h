#pragma once
// WLAN + WebSocket-Client + Web-Interface
//  Verbindet sich mit der im Web-Interface eingetragenen Adresse (ws://… oder wss://…), schickt zuerst
//  ein JSON "hello" (Gerät, Name, Token, Rate, Kanäle, Mic-Lage), danach während der Aufnahme
//  Binärpakete (16-Byte-Kopf "MA3A" + PCM 16 bit, 4 Kanäle, Mic 1..4).
//  Ist ein Token gesetzt, geht er als "Authorization: Bearer …" und im hello mit.
//  Befehle vom Server (Text): {"cmd":"start"} {"cmd":"stop"} {"cmd":"sleep"} {"cmd":"status"} {"cmd":"identify"}
void wsLinkBegin();
void wsLinkStop();
bool wsLinkBusy();
// Geänderte Einstellungen ohne Neustart übernehmen (Bitmaske)
enum : uint8_t { NET_WIFI = 1, NET_SERVER = 2, NET_TZ = 4 };
void wsLinkReconfigure(uint8_t what);     // true, solange der Rest einer beendeten Aufnahme noch zum Server geht
