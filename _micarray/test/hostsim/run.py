#!/usr/bin/env python3
"""Start-Test der ganzen Firmware auf dem PC (siehe sim.cpp).

Jeder Ablauf startet das Gerät ein- oder mehrmals – mit fehlenden oder versagenden Bauteilen – und prüft:
  • kein Absturz, wo keiner sein darf (Address-/UB-Sanitizer laufen mit)
  • keine Neustart-Schleife: nach einem Absturz beim Start wird das Bauteil übersprungen,
    nach 3 Abständen in Folge startet der Sicherheitsmodus
  • Schlafen nur mit Weckquelle, Abschalten wegen Akku nur mit brauchbarer Messung
  • Diagnose und Befehle über USB funktionieren in jedem Zustand (gültiges JSON)
Aufruf: python3 run.py [Name-Teil]     (baut vorher mit build.sh)
"""
import json, os, subprocess, sys, tempfile, re

HERE = os.path.dirname(os.path.abspath(__file__))
SIM = os.path.join(HERE, "build", "sim")
ONLY = sys.argv[1] if len(sys.argv) > 1 else ""
failed = []

class Dev:
    """Ein Gerät über mehrere Starts: RTC-Speicher und Einstellungen bleiben erhalten."""
    def __init__(self, nvs=None):
        self.dir = tempfile.mkdtemp(prefix="hostsim-")
        self.rtc = os.path.join(self.dir, "rtc"); self.nvs = os.path.join(self.dir, "nvs")
        if nvs:
            open(self.nvs, "w").write("".join(f"{k}={v}\n" for k, v in nvs.items()))
        self.next_reset, self.next_wake = "poweron", "none"
        self.n = 0

    def boot(self, fail="", run_ms=4000, cmds="", reset=None, wake=None, fw=None, speed=50, seed=None):
        self.n += 1
        env = dict(os.environ, SIM_FAIL=fail, SIM_RUN_MS=str(run_ms), SIM_CMDS=cmds, SIM_RTC=self.rtc, SIM_NVS=self.nvs,
                   SIM_RESET=reset or self.next_reset, SIM_WAKE=wake or self.next_wake, SIM_SPEED=str(speed),
                   SIM_SEED=str(seed if seed is not None else self.n),
                   ASAN_OPTIONS=f"detect_leaks=0:abort_on_error=1:log_path={self.dir}/san",
                   UBSAN_OPTIONS=f"print_stacktrace=1:halt_on_error=1:log_path={self.dir}/san")
        if fw: env["SIM_FW"] = fw
        p = subprocess.run([SIM], env=env, capture_output=True, text=True, timeout=180)
        out = p.stdout + p.stderr
        # Sanitizer-Berichte landen in Dateien – auch wenn der Lauf danach noch "normal" endete
        reports = [f for f in os.listdir(self.dir) if f.startswith("san.")]
        if reports:
            txt = "".join(open(os.path.join(self.dir, f)).read() for f in reports)
            raise AssertionError(f"Sanitizer-Fund (Speicherfehler / undefiniertes Verhalten):\n{txt[:4000]}\n--- Ausgabe ---\n{out[-1500:]}")
        m = re.search(r"SIM-RESULT: (\S+)(.*)", out)
        if p.returncode != 0 or not m:
            raise AssertionError(f"Simulator abgebrochen (Code {p.returncode}) – Sanitizer-Fund?\n{out[-4000:]}")
        r = Boot(out, m.group(1), m.group(2))
        # Grund des nächsten Starts
        if r.kind == "crash": self.next_reset, self.next_wake = r.detail.split()[0], "none"
        elif r.kind == "restart": self.next_reset, self.next_wake = "sw", "none"
        elif r.kind == "sleep": self.next_reset, self.next_wake = "deepsleep", "none"
        else: self.next_reset, self.next_wake = "sw", "none"
        return r

class Boot:
    def __init__(self, out, kind, rest):
        self.out, self.kind, self.detail = out, kind, rest.strip()
        self.replies = {}
        for tag, js in re.findall(r"^@(\w+) (.*)$", out, re.M):
            try: self.replies.setdefault(tag, []).append(json.loads(js))
            except json.JSONDecodeError as e: raise AssertionError(f"@{tag}: ungültiges JSON ({e}): {js[:300]}")
    def has(self, s): return s in self.out
    def diag(self):
        if "diag" not in self.replies: raise AssertionError("keine @diag-Antwort\n" + self.out[-2000:])
        return self.replies["diag"][-1]
    def mod(self, key): return next(m for m in self.diag()["modules"] if m["key"] == key)

def save(name, data):                   # Beispiele für den Browser-Test (test/webserial)
    os.makedirs(os.path.join(HERE, "build"), exist_ok=True)
    json.dump(data, open(os.path.join(HERE, "build", name + ".json"), "w"), ensure_ascii=False)

def check(cond, msg, b=None):
    if not cond:
        raise AssertionError(msg + ("\n--- Ausgabe ---\n" + b.out[-3000:] if b else ""))

SCEN = []
def scenario(f): SCEN.append(f); return f

DIAG = "1500:@diag full|1600:@status|1700:@info|1800:@settings"

@scenario
def alles_da():
    b = Dev().boot(cmds=DIAG)
    check(b.kind == "ran", "läuft nicht durch", b)
    check(b.has("Firmware 2.") and b.has("gestartet"), "keine Startmeldung", b)
    for k in ("audio", "imu", "ble", "batt"): check(b.mod(k)["state"] == "ok", f"{k} nicht ok: {b.mod(k)}", b)
    check(b.mod("leds")["state"] == "ungeprüft", "LEDs melden nichts zurück – dürfen nicht 'ok' heißen", b)
    check(b.mod("wifi")["state"] == "ok", "WLAN nicht gestartet", b)
    check(not b.diag()["guard"]["safe"] and b.diag()["guard"]["blocked"] == "", "Wächter meldet etwas", b)
    check(all(m["state"] == "ok" for m in b.diag()["audio"]["mics"]), "Mics nicht ok", b)
    check(b.replies["info"][0]["elf"] == "5e1f00c0f", "Firmware-Kennung fehlt in @info", b)

@scenario
def nichts_angeschlossen():
    b = Dev().boot("no_imu,no_mics,ble_fail,wifi_fail,adc_float,bus1_noclk", run_ms=5000, cmds=DIAG + "|3000:REC ON|3500:SLEEP")
    check(b.kind == "ran", "Absturz oder Schlaf ohne Weckquelle", b)
    check(b.mod("imu")["state"] == "fehlt" and b.mod("ble")["state"] == "Fehler", "Zustände falsch", b)
    check(b.mod("audio")["state"] == "fehlt" and "kein Mikrofon" in b.mod("audio")["note"], "ohne Mics: Mikrofone nicht als fehlend gemeldet: " + str(b.mod("audio")), b)
    check(b.mod("wifi")["state"] == "Fehler", "WLAN-Fehler nicht gemeldet", b)
    check(b.mod("batt")["state"] == "fehlt" and "offen" in b.mod("batt")["note"], "offene Akkumessung nicht erkannt", b)
    check(b.has("Schlafen aus: ohne BMI160"), "Schlafen nicht abgeschaltet", b)
    check(b.has("Schlafen abgelehnt"), "SLEEP ohne Weckquelle nicht abgelehnt", b)
    hints = " ".join(b.diag()["hints"])
    check("Drahtbrücken" in hints and "BMI160" in hints and "Bluetooth" in hints, "Hinweise fehlen: " + hints, b)

@scenario
def ohne_psram():
    b = Dev().boot("no_psram", cmds=DIAG + "|2500:REC ON")
    check(b.kind == "ran", "läuft nicht durch", b)
    check(b.mod("audio")["state"] == "Fehler" and "PSRAM" in b.mod("audio")["note"], "PSRAM-Fehler nicht gemeldet", b)
    check(b.has("Aufnahme nicht möglich"), "Aufnahme ohne Audio nicht abgelehnt", b)

@scenario
def i2s_startet_nicht():
    b = Dev().boot("i2s_fail", cmds=DIAG)
    check(b.kind == "ran" and b.mod("audio")["state"] == "Fehler", "I2S-Fehler", b)

@scenario
def ble_absturz_beim_start():           # Firmware 2.2: Neustart-Schleife. Jetzt: einmal abstürzen, dann ohne BLE
    d = Dev()
    b = d.boot("ble_crash"); check(b.kind == "crash" and "panic" in b.detail, "kein Absturz nachgestellt", b)
    b = d.boot("ble_crash,no_imu,adc_float", cmds=DIAG); check(b.kind == "ran", "Neustart-Schleife!", b)
    check(b.has("übersprungen wird Bluetooth") and b.mod("ble")["state"] == "gesperrt", "BLE nicht gesperrt", b)
    check(b.diag()["guard"]["last_crash_during"] == "Bluetooth", "Absturzort fehlt", b)
    save("diag_blocked", b.diag())
    b = d.boot("ble_crash", cmds="1500:GUARD_CLEAR"); check(b.kind == "restart", "GUARD_CLEAR startet nicht neu", b)
    b = d.boot("ble_crash"); check(b.kind == "crash", "nach GUARD_CLEAR nicht wieder versucht", b)
    b = d.boot("ble_crash"); check(b.kind == "ran", "zweite Sperre greift nicht", b)
    b = d.boot("ble_crash", fw="0ther0fw1"); check(b.kind == "crash", "neue Firmware hebt Sperre nicht auf", b)
    b = d.boot("ble_crash", reset="poweron"); check(b.kind == "crash", "Einschalten hebt Sperre nicht auf", b)

@scenario
def ble_ohne_server():
    b = Dev().boot("ble_noserver", cmds=DIAG)
    check(b.kind == "ran" and b.mod("ble")["state"] == "Fehler", "createServer()=nullptr nicht abgefangen", b)

@scenario
def absturz_zur_laufzeit_wird_sicherheitsmodus():
    d = Dev()
    for i in range(3):
        b = d.boot("i2s_crash_at:1500"); check(b.kind == "crash", f"Absturz {i+1} fehlt", b)
    b = d.boot("i2s_crash_at:1500", run_ms=6000, cmds=DIAG + "|2500:DIAG|2600:@cmd ledtest|2700:@scan")
    check(b.kind == "ran", "Sicherheitsmodus läuft nicht stabil", b)
    check(b.has("SICHERHEITSMODUS") and b.diag()["guard"]["safe"] and b.replies["info"][0]["safe"], "kein Sicherheitsmodus", b)
    check(b.mod("audio")["state"] == "aus" and b.mod("wifi")["state"] == "aus", "Sicherheitsmodus startet Bauteile", b)
    check(b.replies["scan"][0]["ok"] is False, "Scan startet WLAN im Sicherheitsmodus", b)
    save("diag_safe", b.diag())
    b = d.boot("", cmds="1500:@cmd guard_clear"); check(b.kind == "restart", "guard_clear startet nicht neu", b)
    b = d.boot("", cmds=DIAG); check(b.kind == "ran" and not b.diag()["guard"]["safe"], "Sicherheitsmodus bleibt", b)

@scenario
def i2c_haengt():
    d = Dev()
    b = d.boot("i2c_hang", run_ms=60000); check(b.kind == "crash" and "task_wdt" in b.detail, "Watchdog greift nicht", b)
    b = d.boot("i2c_hang", cmds=DIAG); check(b.kind == "ran" and b.mod("imu")["state"] == "gesperrt", "BMI160 nicht gesperrt", b)

@scenario
def adc_haengt():
    d = Dev()
    b = d.boot("adc_hang", run_ms=60000); check(b.kind == "crash" and "task_wdt" in b.detail, "Watchdog greift nicht", b)
    b = d.boot("adc_hang", cmds=DIAG); check(b.kind == "ran" and b.mod("batt")["state"] == "gesperrt", "Akkumessung nicht gesperrt", b)

@scenario
def ble_haengt():
    d = Dev()
    b = d.boot("ble_hang", run_ms=60000); check(b.kind == "crash" and "task_wdt" in b.detail, "Watchdog greift nicht", b)
    b = d.boot("ble_hang"); check(b.kind == "ran", "BLE nicht gesperrt", b)

@scenario
def wlan_haengt():
    b = Dev().boot("wifi_hang", run_ms=26000, speed=200, cmds="25000:@diag")
    check(b.kind == "ran" and b.mod("wifi")["state"] == "Fehler" and "hängt" in b.mod("wifi")["note"], "WLAN-Hänger", b)

@scenario
def unterspannung_beim_wlan_start():
    d = Dev()
    b = d.boot("wifi_brownout"); check(b.kind == "crash" and "brownout" in b.detail, "keine Unterspannung", b)
    b = d.boot("wifi_brownout", cmds=DIAG); check(b.kind == "ran", "Schleife nach Unterspannung", b)
    check(b.mod("wifi")["state"] == "gesperrt" and b.mod("ble")["state"] == "gesperrt", "Funk nicht gesperrt", b)

@scenario
def unterspannung_ohne_rtc_speicher():
    b = Dev().boot("wifi_brownout", reset="brownout")      # RTC-Inhalt verloren: Funk trotzdem aus
    check(b.kind == "ran", "Unterspannung ohne RTC-Speicher führt zur Schleife", b)

@scenario
def einstellungsspeicher_stuerzt_ab():
    d = Dev()
    b = d.boot("nvs_crash"); check(b.kind == "crash", "kein Absturz", b)
    b = d.boot("nvs_crash", cmds=DIAG); check(b.kind == "ran" and b.mod("nvs")["state"] == "gesperrt", "NVS nicht gesperrt", b)

@scenario
def akku_leer():
    b = Dev().boot("batt:3300,usbhost:0")
    check(b.kind == "sleep" and "wake_mask=0x4 " in b.detail + " ", "leerer Akku: nicht geschlafen oder falsche Weckquelle", b)

@scenario
def akku_leer_am_pruefplatz():
    b = Dev(nvs={"cfg/bench": "1"}).boot("batt:3300,usbhost:0")
    check(b.kind == "ran" and b.has("Schlafen aus: Prüfplatz"), "Prüfplatz schläft trotzdem", b)

@scenario
def akkumessung_offen():
    b = Dev().boot("adc_float,usbhost:0", run_ms=25000, speed=200)
    check(b.kind == "ran", "offener Akku-Pin schaltet ab", b)

@scenario
def akku_ohne_akku():
    b = Dev().boot("nobatt,usbhost:0", cmds=DIAG)
    check(b.kind == "ran" and b.mod("batt")["note"].startswith("0 V"), "kein Akku", b)

@scenario
def stille_schlafen_und_aufwachen():
    d = Dev(nvs={"cfg/idle": "1"})
    b = d.boot("usbhost:0", run_ms=90000, speed=400)
    check(b.kind == "sleep" and "wake_mask=0x404" in b.detail, "nicht eingeschlafen oder Doppeltipp nicht scharf", b)
    b = d.boot("usbhost:0", wake="tap", cmds="1500:@status")
    check(b.kind == "ran" and b.replies["status"][0]["rec"] is True, "Doppeltipp startet keine Aufnahme", b)

@scenario
def stille_ohne_bmi160_bleibt_wach():
    b = Dev(nvs={"cfg/idle": "1"}).boot("no_imu,usbhost:0", run_ms=90000, speed=400)
    check(b.kind == "ran", "ohne BMI160 eingeschlafen (ließe sich nicht wecken)", b)

@scenario
def pruefweckruf_mit_ladegeraet():
    d = Dev(nvs={"cfg/idle": "1"})
    b = d.boot("usbhost:0,vbus", run_ms=90000, speed=400)
    check(b.kind == "sleep" and "timer=1" in b.detail, "mit Ladegerät: kein Prüf-Weckruf", b)
    b = d.boot("usbhost:0,vbus", wake="timer")
    check(b.kind == "sleep" and float(re.search(r"t=(\d+)", b.detail).group(1)) < 1500, "Prüf-Weckruf schläft nicht gleich weiter", b)

@scenario
def einstellungen_wirken_ohne_neustart():
    d = Dev()
    b = d.boot("", run_ms=6000, cmds="1000:@set name=Gatz|1300:@set wifi_ssid=Heim&wifi_pass=geheim123|2200:@set wifi_ssid=Buero&wifi_pass=anders456"
                                      "|2600:@set ws_enable=1&ws_url=ws%3A%2F%2F10.0.0.2%3A8765%2Faudio&ws_token=abc|2900:@set tz=CET-1|3200:@set idle_min=7&bench=1"
                                      "|3500:@settings|3700:DIAG")
    check(b.kind == "ran", "Neustart oder Absturz durch Einstellungen", b)
    sets = b.replies["set"]
    check(len(sets) == 6 and all(r["ok"] and not r["restart"] for r in sets), f"Einstellungen brauchten einen Neustart: {sets}", b)
    c = b.replies["settings"][0]
    check(c["name"] == "Gatz" and c["wifi_ssid"] == "Buero" and c["ws_enable"] and c["idle_min"] == 7 and c["bench"], f"nicht übernommen: {c}", b)
    check(b.has('neue Zugangsdaten – verbinde mit "Buero"'), "WLAN-Wechsel nicht übernommen", b)
    b = d.boot("", run_ms=3000, cmds="1000:@set ble=0")
    check(b.kind == "restart" and b.replies["set"][0]["restart"], "Bluetooth aus: Neustart erwartet", b)
    b = d.boot("", cmds="1000:@settings|1100:@diag")
    check(b.kind == "ran" and b.replies["settings"][0]["name"] == "Gatz", "Einstellungen nach Neustart weg", b)
    check(b.mod("ble")["state"] == "aus", "Bluetooth nach dem Abschalten nicht aus", b)

@scenario
def befehle_und_diagnose_text():
    b = Dev().boot("no_imu", cmds="1500:DIAG|1600:HILFE|1700:STATUS|1800:@diag")
    check(b.kind == "ran" and b.has("MicArray Diagnose") and b.has("GUARD_CLEAR"), "Befehle", b)

@scenario
def i2c_aus_mehreren_tasks():
    # Hauptschleife (Tipps, Lage) und USB-Task (Diagnose mit Bus-Suchlauf) greifen gleichzeitig auf den Bus zu.
    # Der Mock stürzt ab, sobald sich zwei Zugriffe überlappen – das passiert nur, wenn die Sperre fehlt.
    cmds = "|".join(f"{1000 + i * 60}:@diag full" for i in range(60))
    b = Dev().boot("", run_ms=6000, cmds=cmds)
    check(b.kind == "ran", "Absturz bei gleichzeitigem I2C-Zugriff", b)
    d = b.replies["diag"]
    check(len(d) == 60 and all(x["imu"]["found"] and abs(x["imu"]["acc"][2] - 1) < 0.05 for x in d),
          "Diagnose las falsche BMI160-Werte", b)

for f in SCEN:
    if ONLY and ONLY not in f.__name__: continue
    try:
        f(); print(f"ok    {f.__name__}")
    except AssertionError as e:
        failed.append(f.__name__); print(f"FEHLER {f.__name__}: {e}")
print(f"\n{len(SCEN) - len(failed) if not ONLY else '…'} ok, {len(failed)} Fehler")
sys.exit(1 if failed else 0)
