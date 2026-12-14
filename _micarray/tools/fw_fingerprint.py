#!/usr/bin/env python3
"""Firmware-Kennung (Anfang der ELF-SHA256, wie "ELF file SHA256:" im Startprotokoll) aus dem Programmteil lesen
und in manifest.json eintragen. Das Web-Tool vergleicht sie nach dem Installieren mit dem, was das Gerät meldet.
Aufruf: fw_fingerprint.py MicArray.ino.bin manifest.json [weitere manifest.json …]"""
import json, struct, sys
d = open(sys.argv[1], "rb").read()
o = 32                                    # esp_app_desc_t: nach Image-Kopf (24) und Segment-Kopf (8)
if struct.unpack_from("<I", d, o)[0] != 0xABCD5432:
    sys.exit("kein ESP-Programm (esp_app_desc fehlt)")
elf = d[o + 144:o + 176].hex()[:9]
for m in sys.argv[2:]:
    j = json.load(open(m, encoding="utf-8")); j["micarray_elf"] = elf
    open(m, "w", encoding="utf-8").write(json.dumps(j, indent=2, ensure_ascii=False) + "\n")
print(elf)
