#!/usr/bin/env python3
"""
Empfänger für das MicArray – speichert das 4-Kanal-Audio (Mic 1..4) als WAV-Dateien.

  WLAN:  python empfaenger.py ws  [--port 8765] [--out aufnahmen] [--auto-start] [--token …]
  USB:   python empfaenger.py usb --port COM5            (Linux/macOS: /dev/ttyACM0 bzw. /dev/cu.usbmodem…)
  BLE:   python empfaenger.py ble [--name MicArray]

Installation:  pip install websockets pyserial bleak

Jede Aufnahme landet als eigene WAV-Datei (4 Kanäle, 16 bit) im Ordner --out.
Kanal 1..4 = Mic 1..4 bei 45°, 135°, 225°, 315° (Quadrat, 50 mm von der Mitte; Pfeil oben zeigt auf Mic 1).

Einstellungen ohne WLAN (über USB):  python einstellungen.py
"""
import argparse
import asyncio
import datetime
import json
import os
import struct
import sys
import wave
from array import array

HDR = struct.Struct("<4sIIHBB")      # magic, seq, frameIndex, frames, channels, format
MAGIC = b"MA3A"
AUDIO_UUID = "8e7f0002-4d41-4b45-9b51-4d4943415252"
CMD_UUID = "8e7f0003-4d41-4b45-9b51-4d4943415252"


# ------------------------------------------------------------------ WAV
class WavSink:
    def __init__(self, outdir, rate, channels, tag):
        os.makedirs(outdir, exist_ok=True)
        ts = datetime.datetime.now().strftime("%Y-%m-%d_%H-%M-%S")
        self.path = os.path.join(outdir, f"{ts}_{tag}.wav")
        self.rate, self.ch = rate, channels
        self.w = wave.open(self.path, "wb")
        self.w.setnchannels(channels)
        self.w.setsampwidth(2)
        self.w.setframerate(rate)
        self.next_frame = None
        self.frames = 0
        self.last = datetime.datetime.now()
        print(f"→ schreibe {self.path}")

    def write(self, frame_index, pcm: bytes):
        n = len(pcm) // (2 * self.ch)
        if self.next_frame is not None:
            d = (frame_index - self.next_frame) & 0xFFFFFFFF
            if d >= 0x80000000:                              # liegt vor dem Bisherigen: doppelt gesendet
                overlap = 0x100000000 - d
                if overlap >= n:
                    return
                pcm = pcm[overlap * 2 * self.ch:]
                frame_index = self.next_frame
                n -= overlap
            elif 0 < d < self.rate * 60:                     # Lücke (verlorene Pakete) mit Stille füllen
                self.w.writeframes(b"\0" * d * 2 * self.ch)
                self.frames += d
        self.w.writeframes(pcm)
        self.next_frame = (frame_index + n) & 0xFFFFFFFF
        self.frames += n
        self.last = datetime.datetime.now()

    def close(self):
        self.w.close()
        print(f"✓ gespeichert: {self.path}  ({self.frames / self.rate:.1f} s)")


# ------------------------------------------------------------------ IMA-ADPCM (für BLE)
STEP = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
        107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
        876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
        5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
        27086, 29794, 32767]
IDX_ADJ = [-1, -1, -1, -1, 2, 4, 6, 8] * 2


def adpcm_decode(block: bytes, n: int):
    pred = struct.unpack_from("<h", block, 0)[0]
    idx = block[2]
    out = array("h")
    for i in range(n):
        b = block[4 + i // 2]
        code = (b >> 4) if (i & 1) else (b & 0x0F)
        step = STEP[idx]
        diff = step >> 3
        if code & 4: diff += step
        if code & 2: diff += step >> 1
        if code & 1: diff += step >> 2
        pred = pred - diff if (code & 8) else pred + diff
        pred = -32768 if pred < -32768 else (32767 if pred > 32767 else pred)
        idx = min(88, max(0, idx + IDX_ADJ[code]))
        out.append(pred)
    return out


def decode_packet(data: bytes):
    """-> (seq, frameIndex, channels, pcm_bytes) oder None"""
    if len(data) < HDR.size:
        return None
    magic, seq, fi, n, ch, fmt = HDR.unpack_from(data, 0)
    if magic != MAGIC:
        return None
    if fmt == 0:
        return seq, fi, ch, bytes(data[HDR.size:HDR.size + n * ch * 2])
    if fmt == 1:
        blk = 4 + (n + 1) // 2
        chans = [adpcm_decode(data[HDR.size + k * blk: HDR.size + (k + 1) * blk], n) for k in range(ch)]
        pcm = array("h", bytes(2 * n * ch))
        for c in range(ch):
            pcm[c::ch] = chans[c]
        return seq, fi, ch, pcm.tobytes()
    return None


# ------------------------------------------------------------------ WLAN / WebSocket-Server
async def run_ws(args):
    import websockets
    # Offene Aufnahmen je (Gerät, Start-ID, Aufnahme-Nr.). Reißt das WLAN ab, bleibt die Datei offen;
    # verbindet sich das Gerät wieder, schreibt es in dieselbe Datei weiter (Doppeltes wird verworfen).
    sinks = {}

    def close(key):
        sink = sinks.pop(key, None)
        if sink:
            sink.close()

    async def reaper():                                   # verwaiste Aufnahmen nach 5 min schließen
        while True:
            await asyncio.sleep(30)
            now = datetime.datetime.now()
            for key in [k for k, v in sinks.items() if (now - v.last).total_seconds() > 300]:
                print(f"  {key[0]}: keine Daten mehr – Datei wird geschlossen")
                close(key)

    async def handler(ws, path=None):
        info = {"rate": 16000, "channels": 4}
        key = None
        print(f"Gerät verbunden: {ws.remote_address}")
        if args.auto_start:
            await ws.send(json.dumps({"cmd": "start"}))
        try:
            async for msg in ws:
                if isinstance(msg, str):
                    d = json.loads(msg)
                    t = d.get("type")
                    if t == "hello":
                        if args.token and d.get("token") != args.token:
                            print(f"  {d.get('device')}: falsches Token – Verbindung abgelehnt")
                            await ws.close(code=4001, reason="token")
                            return
                        info.update(d)
                        name = f" „{d['name']}“" if d.get("name") else ""
                        print(f"  {d.get('device')}{name}: {d.get('rate')} Hz, {d.get('channels')} Kanäle, Firmware {d.get('fw', '?')}")
                    elif t == "rec":
                        dev = info.get("device", "MicArray")
                        k = (dev, d.get("boot"), d.get("session"))
                        if d.get("rec"):
                            for other in [x for x in sinks if x[0] == dev and x != k]:
                                close(other)                       # neue Aufnahme: alte desselben Geräts zu
                            if k in sinks:
                                print(f"  {dev}: Aufnahme {d.get('session')} wird fortgesetzt")
                            key = k
                        else:
                            close(k)
                            key = None
                    elif t == "calibration":
                        print(f"  Kalibrierung ({d.get('source')}): I2S-Versatz {d.get('i2s_offset_samples')}, Pegel {d.get('trim_db')} dB")
                    elif t == "status":
                        print(f"  Status: Aufnahme={d.get('rec')} Akku={d.get('batt_mv')} mV Pegel={d.get('level_dbfs')} dBFS")
                    continue
                pkt = decode_packet(msg)
                if not pkt:
                    continue
                seq, fi, ch, pcm = pkt
                if key is None:                                     # ältere Firmware ohne "rec"-Meldung
                    key = (info.get("device", "MicArray"), None, id(ws))
                if key not in sinks:
                    sinks[key] = WavSink(args.out, info["rate"], ch, f"wlan_{info.get('device', 'MicArray')}")
                sinks[key].write(fi, pcm)
        except websockets.ConnectionClosed:
            pass
        finally:
            print("Gerät getrennt" + (" – Aufnahme bleibt offen, falls es wiederkommt" if key in sinks else ""))

    asyncio.create_task(reaper())
    try:
        async with websockets.serve(handler, "0.0.0.0", args.port, max_size=None, ping_interval=20):
            print(f"WebSocket-Server läuft: ws://<diese-IP>:{args.port}/audio  (Strg+C beendet)")
            await asyncio.Future()
    finally:
        for k in list(sinks):
            close(k)

# ------------------------------------------------------------------ USB (CDC)
def run_usb(args):
    import serial
    s = serial.Serial(args.port, 115200, timeout=0.3)
    s.write(b"STREAM ON\n")
    if args.rec:
        s.write(b"REC ON\n")
    print("USB verbunden – Strg+C beendet")
    buf = bytearray()
    sink = None
    try:
        while True:
            buf += s.read(8192)
            while True:
                i = buf.find(MAGIC)
                if i < 0:
                    del buf[:-3]
                    break
                if i > 0:
                    text = bytes(buf[:i]).decode("utf-8", "ignore").strip()
                    if text:
                        print(text)
                    del buf[:i]
                if len(buf) < HDR.size:
                    break
                _, seq, fi, n, ch, fmt = HDR.unpack_from(buf, 0)
                size = HDR.size + n * ch * 2
                if len(buf) < size:
                    break
                pkt = decode_packet(bytes(buf[:size]))
                del buf[:size]
                if pkt:
                    if sink is None:
                        sink = WavSink(args.out, args.rate, pkt[2], "usb")
                    sink.write(pkt[1], pkt[3])
    except KeyboardInterrupt:
        pass
    finally:
        s.write(b"STREAM OFF\n")
        if args.rec:
            s.write(b"REC OFF\n")
        s.close()
        if sink:
            sink.close()


# ------------------------------------------------------------------ BLE
async def run_ble(args):
    from bleak import BleakClient, BleakScanner
    print(f"Suche '{args.name}' … (Gerät mit Doppeltipp aufwecken)")
    dev = await BleakScanner.find_device_by_name(args.name, timeout=20)
    if not dev:
        print("nicht gefunden")
        return
    sink = None

    def on_audio(_, data: bytearray):
        nonlocal sink
        pkt = decode_packet(bytes(data))
        if not pkt:
            return
        if sink is None:
            sink = WavSink(args.out, args.rate, pkt[2], "ble")
        sink.write(pkt[1], pkt[3])

    async with BleakClient(dev) as c:
        print(f"verbunden (MTU {c.mtu_size}) – Strg+C beendet")
        await c.start_notify(AUDIO_UUID, on_audio)
        await c.write_gatt_char(CMD_UUID, b"REC ON", response=True)
        try:
            while True:
                await asyncio.sleep(1)
        except (KeyboardInterrupt, asyncio.CancelledError):
            pass
        finally:
            try:
                await c.write_gatt_char(CMD_UUID, b"REC OFF", response=True)
            except Exception:
                pass
            if sink:
                sink.close()


# ------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser(description="MicArray-Empfänger")
    sub = ap.add_subparsers(dest="mode", required=True)
    w = sub.add_parser("ws", help="WebSocket-Server (WLAN)")
    w.add_argument("--port", type=int, default=8765)
    w.add_argument("--auto-start", action="store_true", help="Aufnahme beim Verbinden starten")
    w.add_argument("--token", default="", help="nur Geräte mit diesem Token annehmen (wie im Web-Interface)")
    u = sub.add_parser("usb", help="über USB lesen")
    u.add_argument("--port", required=True)
    u.add_argument("--rec", action="store_true", help="zusätzlich Aufnahme auf SD starten")
    b = sub.add_parser("ble", help="über Bluetooth LE lesen")
    b.add_argument("--name", default="MicArray")
    for p in (w, u, b):
        p.add_argument("--out", default="aufnahmen")
        p.add_argument("--rate", type=int, default=16000)
    args = ap.parse_args()
    try:
        if args.mode == "ws":
            asyncio.run(run_ws(args))
        elif args.mode == "usb":
            run_usb(args)
        else:
            asyncio.run(run_ble(args))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
