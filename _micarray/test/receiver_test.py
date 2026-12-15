#!/usr/bin/env python3
"""Test des Empfängers (empfaenger/empfaenger.py) ohne Gerät:
  • Audio zählt erst nach dem hello, mit --token nur mit dem richtigen Token
  • WAV + JSON daneben: Gerät, Mic-Anordnung, Kalibrierung mit "ab Sample", Start-Frame, Lücken
  • Lücken bis 10 min mit Stille gefüllt, längere nur vermerkt; Doppeltes (nach Wiederverbinden) verworfen
  • zwei Aufnahmen in derselben Sekunde überschreiben sich nicht
  • mit installiertem websockets zusätzlich über eine echte WebSocket-Verbindung (wie auf GitHub)
Aufruf: python3 test/receiver_test.py"""
import asyncio, json, os, sys, tempfile, wave
from array import array

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "empfaenger"))
import empfaenger as E   # noqa: E402

RATE, CH = 16000, 4
fails = []


def check(cond, msg):
    if not cond:
        fails.append(msg)
        print("FEHLER", msg)


def pkt(seq, fi, n, value=100):
    pcm = array("h", [value] * (n * CH)).tobytes()
    return E.HDR.pack(E.MAGIC, seq, fi & 0xFFFFFFFF, n, CH, 0) + pcm


HELLO = {"type": "hello", "device": "MicArray-3F2A", "name": "Tisch", "token": "geheim", "fw": "2.4.4", "rate": RATE,
         "channels": CH, "bits": 16, "mic_angles": [45, 135, 225, 315], "mic_radius_mm": 50, "session": 0, "rec": False, "boot": 77}


def files(d):
    return sorted(f for f in os.listdir(d) if not f.endswith(".tmp"))


def quiet(*a):
    pass


def session(out, token=""):
    recs = E.Recordings(out, log=quiet)
    return recs, E.WsSession(recs, token, log=quiet)


def test_hello_and_token():
    out = tempfile.mkdtemp()
    recs, s = session(out, token="geheim")
    s.binary(pkt(0, 0, 320))                                   # ohne hello
    check(not files(out) and s.dropped == 1, "Audio ohne hello angenommen")
    bad = dict(HELLO, token="falsch")
    check(s.text(json.dumps(bad)) == "close", "falsches Token nicht abgelehnt")
    s.binary(pkt(1, 320, 320))
    check(not files(out), "Audio nach falschem Token angenommen")
    recs2, s2 = session(out, token="geheim")
    check(s2.text(json.dumps(HELLO)) is None and s2.accepted, "richtiges Token abgelehnt")
    s2.text(json.dumps({"type": "rec", "rec": True, "session": 1, "boot": 77, "start_frame": 0}))
    s2.binary(pkt(0, 0, 320))
    check(len([f for f in files(out) if f.endswith(".wav")]) == 1, "Audio nach richtigem hello nicht geschrieben")
    recs2.close_all()


def test_recording_json_gaps():
    out = tempfile.mkdtemp()
    recs, s = session(out)
    s.text(json.dumps(dict(HELLO, token="")))
    f0 = 4_294_960_000                                           # kurz vor dem Überlauf der 32-bit-Frame-Nummer
    cal = {"type": "calibration", "device": "MicArray-3F2A", "source": "klatscher", "i2s_offset_samples": 1,
           "trim_db": [0.1, -0.2, 0.0, 0.1], "tilt": 0.05, "room_noise_dbfs": -62.0, "applied_from_frame": f0 + 3 * RATE}
    s.text(json.dumps({"type": "rec", "rec": True, "session": 5, "boot": 77, "start_frame": f0 & 0xFFFFFFFF}))
    fi, seq = f0, 0
    for _ in range(50):                                          # 1 s
        s.binary(pkt(seq, fi, 320)); fi += 320; seq += 1
    s.text(json.dumps(cal))                                      # Kalibrierung kommt während der Aufnahme
    fi += 2 * RATE                                               # 2 s fehlen
    for _ in range(50):
        s.binary(pkt(seq, fi, 320)); fi += 320; seq += 1
    s.binary(pkt(seq, fi - 3 * 320, 320))                        # nach Wiederverbinden doppelt gesendet
    fi += 11 * 60 * RATE                                         # 11 min fehlen: zu lang zum Füllen
    for _ in range(50):
        s.binary(pkt(seq, fi, 320)); fi += 320; seq += 1
    s.text(json.dumps({"type": "rec", "rec": False, "session": 5, "boot": 77}))
    wavs = [f for f in files(out) if f.endswith(".wav")]
    check(len(wavs) == 1 and not recs.sinks, f"Dateien: {files(out)}")
    w = wave.open(os.path.join(out, wavs[0]))
    check(w.getnchannels() == CH and w.getframerate() == RATE, "WAV-Format")
    check(w.getnframes() == 3 * RATE + 2 * RATE, f"Länge {w.getnframes()} statt {5 * RATE} (1 s + 2 s Stille + 1 s + 1 s)")
    w.setpos(RATE + 10); gap = array("h", w.readframes(1)); w.setpos(4 * RATE - 10); after = array("h", w.readframes(1))
    check(list(gap) == [0] * CH and list(after) == [100] * CH, "Lücke nicht mit Stille gefüllt")
    m = json.load(open(os.path.join(out, wavs[0][:-4] + ".json"), encoding="utf-8"))
    check(m["device"] == "MicArray-3F2A" and m["name"] == "Tisch" and m["fw"] == "2.4.4" and m["source"] == "wlan", f"Gerät: {m}")
    check(m["mic_angles_deg"] == [45, 135, 225, 315] and m["mic_radius_mm"] == 50 and m["boot"] == 77 and m["session"] == 5, f"Anordnung: {m}")
    check(m["file_start_frame"] == f0 and m["frames"] == 5 * RATE and "started" in m and "ended" in m, f"Kopfdaten: {m}")
    g = m["gaps"]
    check(len(g) == 2 and g[0] == {"at_s": 1.0, "missing_s": 2.0, "filled": True} and g[1]["filled"] is False
          and g[1]["missing_s"] == 660.0 and g[1]["at_s"] == 4.0, f"Lücken: {g}")
    c = m["calibration"]
    check(len(c) == 1 and c[0]["applied_from_sample_in_file"] == 3 * RATE and c[0]["i2s_offset_samples"] == 1, f"Kalibrierung: {c}")


def test_calibration_before_and_same_second():
    out = tempfile.mkdtemp()
    recs, s = session(out)
    s.text(json.dumps(dict(HELLO, token="")))
    s.text(json.dumps({"type": "calibration", "source": "gespeichert", "i2s_offset_samples": 0, "trim_db": [0, 0, 0, 0],
                       "applied_from_frame": 100}))           # nach dem Verbinden: gilt schon vor der Aufnahme
    for sess in (1, 2):                                        # zwei Aufnahmen direkt nacheinander (gleiche Sekunde)
        s.text(json.dumps({"type": "rec", "rec": True, "session": sess, "boot": 77}))
        s.binary(pkt(0, 16000 * sess, 320))
        s.text(json.dumps({"type": "rec", "rec": False, "session": sess, "boot": 77}))
    wavs = [f for f in files(out) if f.endswith(".wav")]
    check(len(wavs) == 2, f"zweite Aufnahme hat die erste überschrieben: {files(out)}")
    for f in wavs:
        m = json.load(open(os.path.join(out, f[:-4] + ".json"), encoding="utf-8"))
        check(m["calibration"] and m["calibration"][0]["applied_from_sample_in_file"] == 0, f"Kalibrierung davor: {m['calibration']}")


def test_websocket():
    try:
        import websockets
    except ImportError:
        print("  (websockets nicht installiert – WebSocket-Test übersprungen)")
        return

    async def run():
        out = tempfile.mkdtemp()
        args = type("A", (), {"out": out, "token": "geheim", "auto_start": False, "host": "127.0.0.1", "port": 0})()
        # Server wie run_ws, aber auf einem freien Port
        recs = E.Recordings(out, log=quiet)

        async def handler(ws, path=None):
            sess = E.WsSession(recs, args.token, log=quiet)
            async for msg in ws:
                if isinstance(msg, str):
                    if sess.text(msg) == "close":
                        await ws.close(code=4001, reason="token"); return
                else:
                    sess.binary(msg)
        async with websockets.serve(handler, "127.0.0.1", 0) as srv:
            port = list(srv.sockets)[0].getsockname()[1]
            async with websockets.connect(f"ws://127.0.0.1:{port}/audio") as c:
                await c.send(pkt(0, 0, 320))                   # vor dem hello: verworfen
                await c.send(json.dumps(HELLO))
                await c.send(json.dumps({"type": "rec", "rec": True, "session": 1, "boot": 77}))
                for i in range(10):
                    await c.send(pkt(i, i * 320, 320))
                await c.send(json.dumps({"type": "rec", "rec": False, "session": 1, "boot": 77}))
                await asyncio.sleep(0.2)
            async with websockets.connect(f"ws://127.0.0.1:{port}/audio") as c:
                await c.send(json.dumps(dict(HELLO, token="x")))
                try:
                    await asyncio.wait_for(c.recv(), 2)
                except websockets.ConnectionClosed as e:
                    check(e.rcvd and e.rcvd.code == 4001, f"falsches Token: Code {e.rcvd and e.rcvd.code}")
        wavs = [f for f in files(out) if f.endswith(".wav")]
        check(len(wavs) == 1 and wave.open(os.path.join(out, wavs[0])).getnframes() == 3200, f"über WebSocket: {files(out)}")
    asyncio.run(run())
    print("  WebSocket-Test gelaufen")


for t in (test_hello_and_token, test_recording_json_gaps, test_calibration_before_and_same_second, test_websocket):
    t()
print("ALLES OK" if not fails else f"{len(fails)} Fehler")
sys.exit(1 if fails else 0)
