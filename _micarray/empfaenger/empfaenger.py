#!/usr/bin/env python3
"""
Empfänger für das MicArray – speichert das 4-Kanal-Audio (Mic 1..4) als WAV-Dateien.

  WLAN:  python empfaenger.py ws  [--port 8765] [--out aufnahmen] [--auto-start] [--token …]
  USB:   python empfaenger.py usb --port COM5            (Linux/macOS: /dev/ttyACM0 bzw. /dev/cu.usbmodem…)
  BLE:   python empfaenger.py ble [--name MicArray]

Installation:  pip install websockets pyserial bleak

Jede Aufnahme landet als eigene WAV-Datei (4 Kanäle, 16 bit) im Ordner --out, daneben <name>.json mit Gerät,
Mic-Anordnung, Kalibrierung (ab welchem Sample sie gilt), Start-Frame und Lücken.
Kanal 1..4 = Mic 1..4 bei 45°, 135°, 225°, 315° (Quadrat, 50 mm von der Mitte; Pfeil oben zeigt auf Mic 1).

Einstellungen ohne WLAN (über USB):  python einstellungen.py
"""
import argparse
import asyncio
import datetime
import json
import os
import struct
import wave
from array import array

HDR = struct.Struct("<4sIIHBB")      # magic, seq, frameIndex, frames, channels, format
MAGIC = b"MA3A"
AUDIO_UUID = "8e7f0002-4d41-4b45-9b51-4d4943415252"
CMD_UUID = "8e7f0003-4d41-4b45-9b51-4d4943415252"


# ------------------------------------------------------------------ WAV + Begleitdatei
MAX_FILL_S = 600          # Lücken bis 10 min mit Stille füllen (die Zeitachse bleibt stimmig); längere nur vermerken


def now_iso():
    return datetime.datetime.now().astimezone().isoformat(timespec="milliseconds")


class WavSink:
    """Eine Aufnahme: WAV-Datei (16 bit, alle Kanäle) und daneben <name>.json mit allem, was die Auswertung braucht:
    Gerät, Mic-Anordnung, Kalibrierung (ab welchem Sample sie gilt), Start-Frame des Geräts, Lücken."""

    def __init__(self, outdir, rate, channels, tag, meta=None, log=print):
        os.makedirs(outdir, exist_ok=True)
        ts = datetime.datetime.now().strftime("%Y-%m-%d_%H-%M-%S")
        base = os.path.join(outdir, f"{ts}_{tag}")
        path, k = base + ".wav", 2
        while os.path.exists(path):                          # zwei Aufnahmen in derselben Sekunde: nichts überschreiben
            path, k = f"{base}_{k}.wav", k + 1
        self.path, self.json_path = path, path[:-4] + ".json"
        self.rate, self.ch, self.log = rate, channels, log
        self.w = wave.open(self.path, "wb")
        self.w.setnchannels(channels)
        self.w.setsampwidth(2)
        self.w.setframerate(rate)
        self.next_frame = None
        self.first_frame = None
        self.frames = 0
        self.gaps = []
        self.calibrations = []
        self.meta = {"file": os.path.basename(self.path), "rate": rate, "channels": channels, "bits": 16}
        self.meta.update(meta or {})
        self.last = datetime.datetime.now()
        self.log(f"→ schreibe {self.path}")

    def add_calibration(self, cal):
        """Kalibrierung des Geräts (I2S-Versatz, Pegel). Das Gerät wendet sie ab applied_from_frame selbst an –
        davor sind Mic 2/4 gegenüber Mic 1/3 noch nicht zeitlich ausgeglichen."""
        cal = {k: v for k, v in cal.items() if k != "type"}
        if cal not in self.calibrations:
            self.calibrations.append(cal)
            self.save_meta()

    def write(self, frame_index, pcm: bytes):
        n = len(pcm) // (2 * self.ch)
        if self.first_frame is None:
            self.first_frame = frame_index
            self.meta["started"] = now_iso()
        if self.next_frame is not None:
            d = (frame_index - self.next_frame) & 0xFFFFFFFF
            if d >= 0x80000000:                              # liegt vor dem Bisherigen: doppelt gesendet
                overlap = 0x100000000 - d
                if overlap >= n:
                    return
                pcm = pcm[overlap * 2 * self.ch:]
                frame_index = self.next_frame
                n -= overlap
            elif d > 0:                                      # Lücke: Pakete fehlen (WLAN weg, Puffer übergelaufen)
                filled = d <= self.rate * MAX_FILL_S
                self.gaps.append({"at_s": round(self.frames / self.rate, 3), "missing_s": round(d / self.rate, 3),
                                  "filled": filled})
                if filled:
                    self.w.writeframes(b"\0" * d * 2 * self.ch)
                    self.frames += d
                    self.log(f"  Lücke {d / self.rate:.2f} s bei {self.gaps[-1]['at_s']:.1f} s – mit Stille gefüllt")
                else:
                    self.log(f"  Lücke {d / self.rate / 60:.1f} min bei {self.gaps[-1]['at_s']:.1f} s – zu lang zum Füllen, "
                             "steht in der JSON-Datei")
                self.save_meta()
        self.w.writeframes(pcm)
        self.next_frame = (frame_index + n) & 0xFFFFFFFF
        self.frames += n
        self.last = datetime.datetime.now()

    def save_meta(self, ended=False):
        m = dict(self.meta)
        if ended:
            m["ended"] = now_iso()
        m["frames"] = self.frames
        m["duration_s"] = round(self.frames / self.rate, 3)
        if self.first_frame is not None:
            m["file_start_frame"] = self.first_frame        # Frame-Nummer des Geräts für das erste Sample
        cals = []
        for c in self.calibrations:
            c = dict(c)
            f = c.get("applied_from_frame")
            if f is not None and self.first_frame is not None:
                rel = (int(f) - self.first_frame) & 0xFFFFFFFF
                c["applied_from_sample_in_file"] = 0 if rel >= 0x80000000 else rel   # davor angewendet: gilt ab Sample 0
            cals.append(c)
        m["calibration"] = cals
        m["gaps"] = self.gaps
        tmp = self.json_path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(m, f, ensure_ascii=False, indent=2)
        os.replace(tmp, self.json_path)

    def close(self):
        self.w.close()
        self.save_meta(ended=True)
        lost = sum(g["missing_s"] for g in self.gaps)
        self.log(f"✓ gespeichert: {self.path}  ({self.frames / self.rate:.1f} s" +
                 (f", {len(self.gaps)} Lücken mit {lost:.1f} s" if self.gaps else "") + ")")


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
class Recordings:
    """Offene Aufnahmen je (Gerät, Start-ID, Aufnahme-Nr.). Reißt das WLAN ab, bleibt die Datei offen; verbindet sich
    das Gerät wieder, schreibt es in dieselbe Datei weiter (Doppeltes wird verworfen)."""

    def __init__(self, outdir, log=print):
        self.out, self.log, self.sinks = outdir, log, {}

    def close(self, key):
        sink = self.sinks.pop(key, None)
        if sink:
            sink.close()

    def close_idle(self, max_s=300):                          # verwaiste Aufnahmen schließen
        now = datetime.datetime.now()
        for key in [k for k, v in self.sinks.items() if (now - v.last).total_seconds() > max_s]:
            self.log(f"  {key[0]}: keine Daten mehr – Datei wird geschlossen")
            self.close(key)

    def close_all(self):
        for k in list(self.sinks):
            self.close(k)


class WsSession:
    """Eine WebSocket-Verbindung eines Geräts. Audio zählt erst nach dem hello – mit --token nur mit dem richtigen
    Token. Sonst könnte jeder im Netz Dateien schreiben, und das Token ließe sich umgehen, indem man hello weglässt."""

    def __init__(self, recs, token="", log=print):
        self.recs, self.token, self.log = recs, token, log
        self.info = {"rate": 16000, "channels": 4}
        self.key = None
        self.accepted = False
        self.dropped = 0
        self.calibration = None

    def _meta(self):
        i = self.info
        m = {"source": "wlan", "device": i.get("device", "MicArray"), "name": i.get("name", ""), "fw": i.get("fw", ""),
             "mic_angles_deg": i.get("mic_angles"), "mic_radius_mm": i.get("mic_radius_mm"), "boot": i.get("boot")}
        if self.key:
            m["session"] = self.key[2]
        return {k: v for k, v in m.items() if v is not None}

    def text(self, msg):
        """Textnachricht. Gibt "close" zurück, wenn die Verbindung beendet werden soll."""
        try:
            d = json.loads(msg)
        except ValueError:
            return None
        t = d.get("type")
        if t == "hello":
            if self.token and d.get("token") != self.token:
                self.log(f"  {d.get('device')}: falsches Token – Verbindung abgelehnt")
                return "close"
            self.info.update(d)
            self.accepted = True
            name = f" „{d['name']}“" if d.get("name") else ""
            self.log(f"  {d.get('device')}{name}: {d.get('rate')} Hz, {d.get('channels')} Kanäle, Firmware {d.get('fw', '?')}")
            return None
        if not self.accepted:
            return None
        if t == "rec":
            dev = self.info.get("device", "MicArray")
            k = (dev, d.get("boot"), d.get("session"))
            if d.get("rec"):
                for other in [x for x in self.recs.sinks if x[0] == dev and x != k]:
                    self.recs.close(other)                    # neue Aufnahme: alte desselben Geräts zu
                if k in self.recs.sinks:
                    self.log(f"  {dev}: Aufnahme {d.get('session')} wird fortgesetzt")
                self.key = k
            else:
                self.recs.close(k)
                self.key = None
        elif t == "calibration":
            self.calibration = d
            self.log(f"  Kalibrierung ({d.get('source')}): I2S-Versatz {d.get('i2s_offset_samples')}, Pegel {d.get('trim_db')} dB")
            if self.key in self.recs.sinks:
                self.recs.sinks[self.key].add_calibration(d)
        elif t == "status":
            self.log(f"  Status: Aufnahme={d.get('rec')} Akku={d.get('batt_mv')} mV Pegel={d.get('level_dbfs')} dBFS")
        return None

    def binary(self, msg):
        if not self.accepted:
            if not self.dropped:
                self.log("  Audio ohne vorheriges hello – verworfen" + (" (Token nötig)" if self.token else ""))
            self.dropped += 1
            return
        pkt = decode_packet(msg)
        if not pkt:
            return
        seq, fi, ch, pcm = pkt
        if self.key is None:                                   # ältere Firmware ohne "rec"-Meldung
            self.key = (self.info.get("device", "MicArray"), None, id(self))
        sinks = self.recs.sinks
        if self.key not in sinks:
            sinks[self.key] = WavSink(self.recs.out, self.info["rate"], ch, f"wlan_{self.info.get('device', 'MicArray')}",
                                      self._meta(), self.log)
            if self.calibration:
                sinks[self.key].add_calibration(self.calibration)
        sinks[self.key].write(fi, pcm)


async def run_ws(args):
    import websockets
    recs = Recordings(args.out)

    async def reaper():
        while True:
            await asyncio.sleep(30)
            recs.close_idle(300)

    async def handler(ws, path=None):
        sess = WsSession(recs, args.token)
        print(f"Gerät verbunden: {ws.remote_address}")
        if args.auto_start:
            await ws.send(json.dumps({"cmd": "start"}))
        try:
            async for msg in ws:
                if isinstance(msg, str):
                    if sess.text(msg) == "close":
                        await ws.close(code=4001, reason="token")
                        return
                else:
                    sess.binary(msg)
        except websockets.ConnectionClosed:
            pass
        finally:
            print("Gerät getrennt" + (" – Aufnahme bleibt offen, falls es wiederkommt" if sess.key in recs.sinks else ""))

    asyncio.create_task(reaper())
    try:
        async with websockets.serve(handler, args.host, args.port, max_size=None, ping_interval=20):
            print(f"WebSocket-Server läuft: ws://<diese-IP>:{args.port}/audio  (Strg+C beendet)")
            await asyncio.Future()
    finally:
        recs.close_all()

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
                        sink = WavSink(args.out, args.rate, pkt[2], "usb", {"source": "usb"})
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
            sink = WavSink(args.out, args.rate, pkt[2], "ble", {"source": "ble", "device": args.name})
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
    w.add_argument("--host", default="0.0.0.0", help="nur auf dieser Adresse lauschen (Voreinstellung: alle)")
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
