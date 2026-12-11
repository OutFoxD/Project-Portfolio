#pragma once
// Bluetooth Low Energy (der ESP32-S3 kann kein klassisches Bluetooth-Audio).
//  Service   8e7f0001-4d41-4b45-9b51-4d4943415252
//  Audio     ...0002  notify  – Pakete mit 16-Byte-Kopf "MA3A", format 1 = IMA-ADPCM (4 Kanäle, ~270 kbit/s)
//  Befehl    ...0003  write   – "REC ON" | "REC OFF" | "SLEEP" | "STATUS"
//  Status    ...0004  read/notify – JSON
void bleLinkBegin();
