#!/usr/bin/env python3
"""Packt web/ui.html und web/qr.js (gzip) in MicArray/web_ui.h und baut das Web-Tool (webtool/)
sowie die lokale USB-Seite (empfaenger/). Nach jeder Änderung an web/ui.html ausführen.

Optional:  --site ORDNER [--head DATEI]   schreibt das Web-Tool zusätzlich in ORDNER (z. B. den Ordner einer
Website) und setzt den Inhalt von DATEI (Titel, Icons, Vorschaubild …) in den <head> der Seite."""
import argparse, gzip, json, os, pathlib, shutil
root = pathlib.Path(__file__).resolve().parent.parent
ap = argparse.ArgumentParser()
ap.add_argument("--site"); ap.add_argument("--head")
ap.add_argument("--check", action="store_true", help="nur prüfen, ob die erzeugten Dateien zum Quelltext passen (für CI)")
args = ap.parse_args()
def arr(name, data):
    lines = [", ".join(f"0x{b:02x}" for b in data[i:i + 20]) for i in range(0, len(data), 20)]
    return (f"const uint8_t {name}[] = {{\n  " + ",\n  ".join(lines) + "\n};\n"
            f"const size_t {name}_LEN = {len(data)};\n")
ui = (root / "web/ui.html").read_text(encoding="utf-8")
qr = (root / "web/qr.js").read_bytes()
flag = "const ON_DEVICE = false;"
assert flag in ui
device = ui.replace(flag, "const ON_DEVICE = true;").encode()
out = ["// Automatisch erzeugt von tools/build_ui.py – nicht von Hand ändern.",
       "// Quelle: web/ui.html, web/qr.js (QR Code Generator, (c) Kazuhiko Arase, MIT-Lizenz)",
       "#pragma once", "#include <stdint.h>", "#include <stddef.h>",
       arr("UI_HTML_GZ", gzip.compress(device, 9, mtime=0)), arr("QR_JS_GZ", gzip.compress(qr, 9, mtime=0))]
if args.check:
    # gzip-Bytes hängen von der zlib-Version ab – verglichen wird deshalb der entpackte Inhalt, die Texte direkt
    import re, sys
    h = (root / "MicArray/web_ui.h").read_text()
    def unpack(name):
        m = re.search(r"const uint8_t " + name + r"\[\] = \{(.*?)\};", h, re.S)
        return gzip.decompress(bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", m.group(1)))) if m else None
    bad = [n for n, want in (("UI_HTML_GZ", device), ("QR_JS_GZ", qr)) if unpack(n) != want]
    bad += [f for f in ("empfaenger/einstellungen.html",) if (root / f).read_text(encoding="utf-8") != ui]
    if (root / "webtool/index.html").read_text(encoding="utf-8") != ui.replace("<!--SITE_HEAD-->", ""):
        bad.append("webtool/index.html")
    bad += [f for f in ("empfaenger/qr.js", "webtool/qr.js") if (root / f).read_bytes() != qr]
    if bad:
        print("Veraltet (python3 tools/build_ui.py ausführen und einchecken): " + ", ".join(bad)); sys.exit(1)
    print("Erzeugte Dateien passen zum Quelltext"); sys.exit(0)
(root / "MicArray/web_ui.h").write_text("\n".join(out))
# lokale USB-Seite
(root / "empfaenger/einstellungen.html").write_text(ui, encoding="utf-8")
shutil.copy(root / "web/qr.js", root / "empfaenger/qr.js")
# Web-Tool (statische Seite für GitHub Pages o. ä.)
# Firmware in vier Teilen (die merged.bin der Arduino-IDE ist auf volle 16 MB aufgefüllt – zu groß für eine Website):
# Bootloader 0x0, Partitionstabelle 0x8000, boot_app0 0xE000, Programm 0x10000 (wie die Arduino-IDE beim Hochladen)
fw = (root / "MicArray/config.h").read_text()
ver = fw.split('#define FW_VERSION')[1].split('"')[1]
PARTS = [("MicArray.ino.bootloader.bin", 0x0), ("MicArray.ino.partitions.bin", 0x8000),
         ("boot_app0.bin", 0xE000), ("MicArray.ino.bin", 0x10000)]
# MICARRAY_BUILD (Commit im Workflow): jede Version bekommt eigene Download-Adressen (?v=…), damit weder der
# Browser noch ein CDN eine alte Firmware-Datei ausliefert
build = os.environ.get("MICARRAY_BUILD", "").strip()
q = "?v=" + build if build else ""
manifest = {"name": "MicArray", "version": ver + (f" ({build})" if build else ""), "new_install_prompt_erase": True,
            "builds": [{"chipFamily": "ESP32-S3", "parts": [{"path": "firmware/" + n + q, "offset": o} for n, o in PARTS]}]}
def webtool(wt, head=""):
    (wt / "firmware").mkdir(parents=True, exist_ok=True)
    page = ui.replace("<title>MicArray</title>\n", "") if "<title" in head else ui   # eigener Titel im head
    page = page.replace('manifest="manifest.json"', f'manifest="manifest.json{q}"')
    (wt / "index.html").write_text(page.replace("<!--SITE_HEAD-->", head), encoding="utf-8")
    shutil.copy(root / "web/qr.js", wt / "qr.js")
    (wt / "manifest.json").write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n")
webtool(root / "webtool")
(root / "webtool/.nojekyll").write_text("")
if args.site:
    head = pathlib.Path(args.head).read_text(encoding="utf-8").strip() if args.head else ""
    webtool(pathlib.Path(args.site), head)
print(f"web_ui.h: Seite {len(device)} -> {len(gzip.compress(device, 9))} Byte, QR {len(qr)} -> {len(gzip.compress(qr, 9))} Byte; "
      f"webtool/ und empfaenger/ aktualisiert (Firmware {ver})" + (f", Website-Ordner {args.site}" if args.site else ""))
