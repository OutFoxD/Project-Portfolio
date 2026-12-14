#!/usr/bin/env python3
"""Start-Test der echten Firmware im ESP32-S3-Emulator (Espressif QEMU).

Im Emulator fehlen Mikrofone, BMI160, LEDs und Akku; WLAN und Bluetooth gibt es dort nicht. Genau das soll die
Firmware aushalten: Sie muss starten ("… gestartet") und danach ruhig laufen. Stürzt ein Bauteil beim Start ab,
darf es ein paar Neustarts geben (der Startwächter sperrt es) – aber keine Neustart-Schleife.
Aufruf: qemu_smoke.py <qemu-system-xtensa> <flash.bin> [Sekunden]"""
import subprocess, sys, time, threading, re
qemu, flash = sys.argv[1], sys.argv[2]
limit = float(sys.argv[3]) if len(sys.argv) > 3 else 120
STABLE = 25                                   # so lange ohne neuen Start nach "gestartet"
p = subprocess.Popen([qemu, "-nographic", "-machine", "esp32s3", "-drive", f"file={flash},if=mtd,format=raw",
                      "-serial", "stdio", "-monitor", "none"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
lines = []; t0 = time.time()
def reader():
    for raw in iter(p.stdout.readline, b""):
        lines.append((time.time() - t0, raw.decode("utf-8", "replace").rstrip()))
threading.Thread(target=reader, daemon=True).start()
verdict = None
while time.time() - t0 < limit and verdict is None:
    time.sleep(0.5)
    boots = [t for t, l in lines if l.startswith("ESP-ROM:") or "rst:0x" in l]
    started = [t for t, l in lines if "gestartet" in l and "Firmware" in l]
    if len(boots) > 6: verdict = "Neustart-Schleife"
    elif started and started[-1] > (boots[-1] if boots else 0) and time.time() - t0 - started[-1] > STABLE:
        verdict = "ok"
    elif p.poll() is not None: verdict = "Emulator beendet"
p.kill()
for t, l in lines: print(f"{t:7.2f}  {l}")
boots = sum(1 for _, l in lines if l.startswith("ESP-ROM:"))
print(f"\nStarts: {boots}, Ergebnis: {verdict or 'Zeit abgelaufen'}")
sys.exit(0 if verdict == "ok" else 1)
