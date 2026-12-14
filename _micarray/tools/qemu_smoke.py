#!/usr/bin/env python3
"""Start-Test der echten Firmware im ESP32-S3-Emulator (Espressif QEMU).

Im Emulator fehlen Mikrofone, BMI160, LEDs und Akku; WLAN und Bluetooth gibt es dort nicht. Genau das soll die
Firmware aushalten: Sie muss starten ("… gestartet") und danach ruhig laufen. Stürzt ein Bauteil beim Start ab,
darf es ein paar Neustarts geben (der Startwächter sperrt es) – aber keine Neustart-Schleife.
Aufruf: qemu_smoke.py <qemu-system-xtensa> <flash.bin> [Sekunden]"""
import os, subprocess, sys, time, tempfile
qemu, flash = sys.argv[1], sys.argv[2]
limit = float(sys.argv[3]) if len(sys.argv) > 3 else 120
STABLE = 25                                   # so lange ohne neuen Start nach "gestartet"
log = os.path.join(tempfile.mkdtemp(), "uart0.log")
# UART0 (= COM-Buchse) in eine Datei: auf stdio gibt der Emulator ohne Terminal nichts aus
p = subprocess.Popen([qemu, "-machine", "esp32s3", "-drive", f"file={flash},if=mtd,format=raw", "-display", "none",
                      "-serial", f"file:{log}", "-monitor", "none"], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
t0 = time.time(); seen = {}
def lines():
    try: txt = open(log, encoding="utf-8", errors="replace").read()
    except FileNotFoundError: return []
    out = []
    for i, l in enumerate(txt.splitlines()):
        seen.setdefault(i, time.time() - t0)          # Zeitpunkt, zu dem die Zeile zuerst da war
        out.append((seen[i], l))
    return out
verdict = None
while time.time() - t0 < limit and verdict is None:
    time.sleep(0.5)
    lines_ = lines()
    boots = [t for t, l in lines_ if l.startswith("ESP-ROM:")]
    started = [t for t, l in lines_ if "gestartet" in l and "Firmware" in l]
    if len(boots) > 6: verdict = "Neustart-Schleife"
    elif started and started[-1] > (boots[-1] if boots else 0) and time.time() - t0 - started[-1] > STABLE:
        verdict = "ok"
    elif p.poll() is not None: verdict = "Emulator beendet"
p.kill()
for t, l in lines(): print(f"{t:7.2f}  {l}")
boots = sum(1 for _, l in lines() if l.startswith("ESP-ROM:"))
print(f"\nStarts: {boots}, Ergebnis: {verdict or 'Zeit abgelaufen'}")
sys.exit(0 if verdict == "ok" else 1)
