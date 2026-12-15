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
        self.ffat = os.path.join(self.dir, "ffat")           # Flash-Dateisystem (Kurzaufnahmen), bleibt über Starts
        if nvs:
            open(self.nvs, "w").write("".join(f"{k}={v}\n" for k, v in nvs.items()))
        self.next_reset, self.next_wake = "poweron", "none"
        self.n = 0

    def boot(self, fail="", run_ms=4000, cmds="", reset=None, wake=None, fw=None, speed=50, seed=None):
        self.n += 1
        env = dict(os.environ, SIM_FAIL=fail, SIM_RUN_MS=str(run_ms), SIM_CMDS=cmds, SIM_RTC=self.rtc, SIM_NVS=self.nvs, SIM_FFAT=self.ffat,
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
BT = {"cfg/blemode": "2"}               # Bluetooth eingeschaltet (ab 2.4.3 ab Werk aus)

@scenario
def alles_da():
    b = Dev(nvs=BT).boot(cmds=DIAG)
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
    b = Dev(nvs=BT).boot("no_imu,no_mics,ble_fail,wifi_fail,adc_float,bus1_noclk,no_touchpad", run_ms=5000, cmds=DIAG + "|3000:REC ON|3500:SLEEP")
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
    d = Dev(nvs=BT)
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
    b = Dev(nvs=BT).boot("ble_noserver", cmds=DIAG)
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
    d = Dev(nvs=BT)
    b = d.boot("ble_hang", run_ms=60000); check(b.kind == "crash" and "task_wdt" in b.detail, "Watchdog greift nicht", b)
    b = d.boot("ble_hang"); check(b.kind == "ran", "BLE nicht gesperrt", b)

@scenario
def wlan_haengt():
    b = Dev().boot("wifi_hang", run_ms=26000, speed=200, cmds="25000:@diag")
    check(b.kind == "ran" and b.mod("wifi")["state"] == "Fehler" and "hängt" in b.mod("wifi")["note"], "WLAN-Hänger", b)

@scenario
def unterspannung_beim_wlan_start():
    d = Dev(nvs=BT)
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
    b = d.boot("", cmds="1000:@settings|1100:@diag")
    check(b.kind == "ran" and b.replies["settings"][0]["name"] == "Gatz", "Einstellungen nach Neustart weg", b)
    b = d.boot("", run_ms=3000, cmds="1000:@set ble=2")
    check(b.kind == "restart" and b.replies["set"][0]["restart"], "Bluetooth an: Neustart erwartet", b)
    b = d.boot("", cmds="1100:@diag")
    check(b.mod("ble")["state"] == "ok", "Bluetooth an: läuft nicht", b)
    b = d.boot("", run_ms=3000, cmds="1000:@set ble=0")
    check(b.kind == "restart" and b.replies["set"][0]["restart"], "Bluetooth aus: Neustart erwartet", b)
    b = d.boot("", cmds="1100:@diag")
    check(b.mod("ble")["state"] == "aus" and "Einstellungen" in b.mod("ble")["note"], "Bluetooth nach dem Abschalten nicht aus", b)

@scenario
def bluetooth_ab_werk_aus():
    # Mit Bluetooth blieb am Gerät 0 kB Arbeitsspeicher frei (ohne: 82 kB) – das Handy kam nicht ins Einrichtungs-WLAN.
    # Ab 2.4.3: ab Werk aus, auch ohne eingetragenes WLAN. "Automatisch" (2.4.1–2.4.2) und der alte Schalter werden zu aus.
    b = Dev().boot("", cmds="500:@diag|1000:@settings")
    check(b.kind == "ran" and b.mod("ble")["state"] == "aus" and b.replies["settings"][0]["ble"] == 0, "ab Werk: Bluetooth läuft", b)
    check(b.has("Einrichtungs-WLAN") and not any(t["task"] == "ble" for t in b.diag()["stacks"]), "Einrichtungs-WLAN fehlt oder BLE-Task läuft", b)
    b = Dev(nvs={"cfg/blemode": "1"}).boot("", cmds="1000:@settings|1100:@diag")
    check(b.replies["settings"][0]["ble"] == 0 and b.mod("ble")["state"] == "aus", "'automatisch' aus 2.4.1 nicht zu aus geworden", b)
    b = Dev(nvs={"cfg/ble": "1"}).boot("", cmds="1000:@settings|1100:@diag")
    check(b.replies["settings"][0]["ble"] == 0 and b.mod("ble")["state"] == "aus", "alter Schalter (bis 2.4.0) nicht zu aus geworden", b)
    b = Dev(nvs=BT).boot("", cmds="1000:@settings|1100:@diag")
    check(b.replies["settings"][0]["ble"] == 2 and b.mod("ble")["state"] == "ok", "eingeschaltetes Bluetooth nicht übernommen", b)

@scenario
def speicher_knapp():
    # Wenig interner Arbeitsspeicher: Hinweis in der Diagnose – mit Bluetooth an der Rat, es auszuschalten
    b = Dev(nvs=BT).boot("heap:6000", cmds="1500:@diag|1600:DIAG")
    hints = " ".join(b.diag()["hints"])
    check("Arbeitsspeicher" in hints and "Bluetooth" in hints, "kein Hinweis bei knappem Speicher: " + hints, b)
    b = Dev().boot("heap:6000", cmds="1500:@diag")
    hints = " ".join(b.diag()["hints"])
    check("Arbeitsspeicher" in hints and "Bluetooth" not in hints, "Hinweis ohne Bluetooth falsch: " + hints, b)
    b = Dev().boot("", cmds="1500:@diag|1600:DIAG")
    d = b.diag()
    check(not any("Arbeitsspeicher" in h for h in d["hints"]), "Speicher-Hinweis trotz genug Speicher", b)
    check(d["sys"]["heap_block_kb"] > 0, "größter Block fehlt", b)
    names = {s["task"] for s in d["stacks"]}
    check({"loopTask", "capture", "net", "web", "usb", "leds", "calib"} <= names and "ble" not in names,
          f"Stack-Liste falsch: {sorted(names)}", b)
    check(all(0 < s["free"] < s["size"] for s in d["stacks"]), "Stack-Werte unplausibel", b)
    check(b.has("# Stack frei (Minimum):") and b.has("größter Block"), "Speicher fehlt im Diagnose-Text", b)

@scenario
def audio_task_haengt_kurz():
    # Audio-Task wartet 300 ms (z. B. Flash wird geschrieben): der DMA-Puffer (I2S_DMA_BLOCKS x 20 ms) läuft über.
    # Die verlorenen Blöcke stehen in der Diagnose – so lässt sich am Gerät prüfen, ob die kleineren Puffer reichen.
    b = Dev().boot("i2s_stall_at:1200,i2s_stall_ms:300", cmds="2500:@diag|2600:DIAG")
    bus = b.diag()["audio"]["bus"]
    check(bus[0]["overruns"] > 0, f"Überlauf nicht gezählt: {bus}", b)
    check(any("verloren" in h for h in b.diag()["hints"]) and b.has("verloren)"), "kein Hinweis auf verlorene Blöcke", b)
    # langsam vorgespult: 100 ms Reserve wären bei 50-fach nur 2 ms echte Zeit – so lange pausiert ein ausgelasteter
    # Rechner den Audio-Thread schon mal (auf dem ESP läuft er mit höchster Priorität)
    b = Dev().boot("", cmds="2500:@diag", speed=2)
    check(all(x["overruns"] == 0 for x in b.diag()["audio"]["bus"]), "Überlauf ohne Grund", b)

@scenario
def einrichtungscode_zufaellig():
    # Bis 2.4.3 aus der MAC berechnet (im Simulator 41815528) – die sendet das Einrichtungs-WLAN offen. Jetzt zufällig,
    # erzeugt beim ersten Start des Funks, danach fest – auch über Werkseinstellungen hinweg.
    d = Dev()
    b = d.boot("", cmds="1500:@info|1600:CODE")
    code = b.replies["info"][0]["setup_code"]
    check(re.fullmatch(r"\d{8}", code) and code != "41815528", f"Code nicht zufällig: {code!r}", b)
    check(b.has("Neuer Einrichtungscode: " + code) and b.has(f"offen, Code {code}") and b.has(f"Code: {code}"), "Code nicht überall derselbe", b)
    b = d.boot("", run_ms=3000, cmds="1500:@cmd factory")
    check(b.kind == "restart", "Werkseinstellungen starten nicht neu", b)
    b = d.boot("", cmds="1500:@info")
    check(b.replies["info"][0]["setup_code"] == code and not b.has("Neuer Einrichtungscode"), "Code nicht dauerhaft", b)
    other = Dev().boot("", seed=4242, cmds="1500:@info").replies["info"][0]["setup_code"]
    check(other != code, "zwei Geräte mit demselben Code", b)
    b = Dev().boot("wifi_fail", cmds="1500:@info|1600:CODE")       # ohne Funk kein echter Zufall: noch keinen erzeugen
    check(b.replies["info"][0]["setup_code"] == "" and b.has("noch keiner"), "Code ohne laufenden Funk erzeugt", b)

@scenario
def web_schutz_gegen_fremde_seiten():
    # CSRF: ändernde Anfragen nur mit dem Kopf X-MicArray (die Seite des Geräts setzt ihn, ein fremdes Formular kann es nicht)
    b = Dev().boot("", run_ms=6000, cmds="1500:HTTP POST /api/cmd?c=identify lan|1600:HTTP POST /api/cmd?c=identify lan hdr"
                   "|1700:HTTP POST /api/settings?name=Fremd lan|1800:HTTP POST /api/settings?name=Eigen&led=40 lan hdr"
                   "|1900:HTTP POST /api/cmd?c=identify ap|2000:HTTP POST /api/cmd?c=identify lan hdr noauth"
                   "|2100:HTTP GET /api/status lan|2150:HTTP GET /api/status lan noauth|2200:HTTP GET /api/status ap noauth"
                   "|2300:HTTP POST /api/del?f=x.wav lan|2400:@settings|2500:HTTP POST /update upload lan"
                   "|2600:HTTP POST /update upload lan hdr")
    h = b.replies.get("http", [])
    want = [403, 200, 403, 200, 403, 401, 200, 401, 200, 403, 403, 200]
    got = [x["code"] for x in h]
    check(got == want, f"Antworten {got}, erwartet {want}", b)
    check("X-MicArray" in h[0]["body"] and json.loads(h[1]["body"])["ok"], "Antworttexte falsch: " + str(h[:2]), b)
    c = b.replies["settings"][0]
    check(c["name"] == "Eigen" and c["led"] == 40, f"Einstellungen: {c}", b)
    check(b.has("Firmware-Update") and b.kind == "restart", "Update mit Kopf nicht angenommen", b)

@scenario
def befehle_und_diagnose_text():
    b = Dev().boot("no_imu", cmds="1500:DIAG|1600:HILFE|1700:STATUS|1800:@diag")
    check(b.kind == "ran" and b.has("MicArray Diagnose") and b.has("GUARD_CLEAR"), "Befehle", b)

@scenario
def i2c_aus_mehreren_tasks():
    # Hauptschleife (Tipps, Lage) und USB-Task (Diagnose mit Bus-Suchlauf) greifen gleichzeitig auf den Bus zu.
    # Der Mock stürzt ab, sobald sich zwei Zugriffe überlappen – das passiert nur, wenn die Sperre fehlt.
    cmds = "|".join(f"{1000 + i * 60}:@diag full" for i in range(60))
    b = Dev().boot("", run_ms=6000, cmds=cmds, speed=5)     # 100 ms Sperr-Wartezeit = 20 ms echte Zeit
    check(b.kind == "ran", "Absturz bei gleichzeitigem I2C-Zugriff", b)
    d = b.replies["diag"]
    check(len(d) >= 50, f"nur {len(d)} von 60 Antworten", b)
    check(all(x["imu"]["found"] and abs(x["imu"]["acc"][2] - 1) < 0.05 for x in d), "Diagnose las falsche BMI160-Werte", b)

# ---------------- Einrichtungs-WLAN, blaue LED ----------------
def ap_events(b):
    return [l for l in b.out.splitlines() if "Einrichtungs-WLAN" in l and ("auf (" in l or "zu (" in l or "offen, Code" in l or "geschlossen" in l)]

@scenario
def einrichtungs_wlan_nach_dem_einschalten():
    # WLAN eingetragen und erreichbar: nach dem Einschalten 5 min offen, dann zu (niemand drin). Nach dem Aufwachen nicht.
    d = Dev(nvs={"cfg/ssid": "Heim", "cfg/idle": "0"})
    b = d.boot("net:Heim", run_ms=400000, speed=400, cmds="30000:@diag|390000:@diag")
    check(b.kind == "ran", "läuft nicht durch", b)
    d1, d2 = b.replies["diag"]
    check(d1["sys"]["ap"] and "verbunden" in d1["sys"]["wifi"] and d1["led_blue"] == "blinkt", f"nach 30 s: {d1['sys']} {d1['led_blue']}", b)
    check(not d2["sys"]["ap"] and d2["led_blue"] == "an", f"nach 6,5 min noch offen: {d2['sys']} {d2['led_blue']}", b)
    check(b.has("Einrichtungs-WLAN zu (WLAN verbunden"), "schließt nicht", b)
    b = d.boot("net:Heim", reset="deepsleep", wake="tap", run_ms=20000, speed=200, cmds="15000:@diag")
    check(not b.replies["diag"][0]["sys"]["ap"] and b.replies["diag"][0]["led_blue"] == "an",
          "nach dem Aufwachen darf es nicht von selbst aufgehen: " + str(b.replies["diag"][0]["sys"]), b)

@scenario
def wlan_weg_oeffnet_einrichtungs_wlan():
    # Nach dem Aufwachen: WLAN da, verschwindet nach 20 s für 200 s. Nach 1 min öffnet sich das Einrichtungs-WLAN,
    # die Suche nach dem WLAN läuft nur alle 30 s und nie, während ein Handy drin ist (120–160 s).
    # Kommt das WLAN zurück, verbindet es sich und das Einrichtungs-WLAN schließt, sobald 2 min niemand drin war.
    d = Dev(nvs={"cfg/ssid": "Heim", "cfg/idle": "0"})
    b = d.boot("net:Heim,net_gone:20000+200000,phone:120000+40000", reset="deepsleep", wake="tap", run_ms=420000, speed=400,
               cmds="10000:@diag|50000:@diag|100000:@diag|140000:@diag|410000:@diag")
    check(b.kind == "ran", "läuft nicht durch", b)
    dg = b.replies["diag"]
    check(dg[0]["led_blue"] == "an" and not dg[0]["sys"]["ap"], f"0: {dg[0]['sys']} {dg[0]['led_blue']}", b)
    check(dg[1]["led_blue"] == "blitzt" and "sucht" in dg[1]["sys"]["wifi"] and not dg[1]["sys"]["ap"], f"50 s: {dg[1]['sys']} {dg[1]['led_blue']}", b)
    check(dg[2]["sys"]["ap"] and dg[2]["led_blue"] == "blinkt", f"100 s: kein Einrichtungs-WLAN: {dg[2]['sys']}", b)
    check(dg[3]["sys"]["ap_clients"] == 1, f"140 s: Handy nicht gezählt: {dg[3]['sys']}", b)
    check(not dg[4]["sys"]["ap"] and dg[4]["led_blue"] == "an", f"410 s: {dg[4]['sys']} {dg[4]['led_blue']}", b)
    check(not b.has("STÖRT das Handy"), "WLAN-Suche, während ein Handy im Einrichtungs-WLAN ist", b)
    check(b.has("Einrichtungs-WLAN auf (gespeichertes WLAN nicht erreichbar)"), "Grund fehlt im Protokoll", b)
    # Suchen, solange das Einrichtungs-WLAN offen ist: höchstens alle 30 s (sonst würde der Funk dauernd springen)
    seg = b.out[b.out.index("offen, Code"):b.out.index("Einrichtungs-WLAN zu")]
    n = seg.count("[sim] WLAN-Suche")
    check(n <= 6, f"{n} Suchläufe bei offenem Einrichtungs-WLAN (erwartet höchstens 6 in ~150 s)", b)
    # von Hand schließen: bleibt zu, obwohl das WLAN fehlt
    b = d.boot("net:Heim,net_gone:0+999999", reset="deepsleep", wake="tap", run_ms=200000, speed=400,
               cmds="90000:@cmd setup_off|190000:@diag")
    check(not b.replies["diag"][0]["sys"]["ap"], "von Hand geschlossen, aber wieder aufgegangen", b)

@scenario
def handy_kommt_waehrend_der_suche():
    # Gespeichertes WLAN fehlt (wie bei 2.3.3 gemeldet): das Handy kommt ins Einrichtungs-WLAN, während der ESP gerade
    # sucht. Die Suche muss sofort aufhören, sonst bricht die Seite ab ("network changed", "connection aborted").
    d = Dev(nvs={"cfg/ssid": "Weg", "cfg/idle": "0"})
    b = d.boot("phone:31000+60000", run_ms=100000, speed=100, cmds="60000:@diag")
    check(b.kind == "ran", "läuft nicht durch", b)
    check(b.diag()["sys"]["ap"] and b.diag()["sys"]["ap_clients"] == 1, "Handy nicht im Einrichtungs-WLAN: " + str(b.diag()["sys"]), b)
    check(not b.has("STÖRT das Handy"), "Suche läuft weiter, obwohl ein Handy im Einrichtungs-WLAN ist", b)

@scenario
def blaue_led_ohne_wlan():
    b = Dev().boot("", cmds="1500:@diag")                    # nichts eingetragen: Einrichtungs-WLAN offen
    check(b.replies["diag"][0]["led_blue"] == "blinkt", "ohne WLAN-Daten: " + b.replies["diag"][0]["led_blue"], b)
    b = Dev(nvs={"cfg/ssid": "Heim"}).boot("wifi_fail", cmds="1500:@diag")
    check(b.replies["diag"][0]["led_blue"] == "schwach", "WLAN kaputt: " + b.replies["diag"][0]["led_blue"], b)

# ---------------- Touchfläche, BOOT-Taste, Temperatur ----------------
@scenario
def touch_bedienen():
    d = Dev()
    # Tipp 0,5 s, Halten 4,5 s, langsam vorgespult: kurze Fenster rutscht ein ausgelasteter CI-Rechner sonst durch
    b = d.boot("touch:2500+500/5000+4500/12000+500", run_ms=14000, speed=10, cmds="1000:@diag|13500:@diag")
    check(b.kind == "ran", "läuft nicht durch", b)
    check(b.replies["diag"][0]["sensors"]["touch"]["running"] and b.mod("touch")["state"] == "ok", "Touch nicht ok: " + str(b.mod("touch")), b)
    check(b.has("Touchfläche: Aufnahme an") and b.has("Touchfläche: Aufnahme aus"), "Tippen schaltet die Aufnahme nicht", b)
    check(b.has("Einrichtungs-WLAN auf (Touchfläche gehalten)"), "Halten öffnet das Einrichtungs-WLAN nicht", b)
    check(b.diag()["sensors"]["touch"]["seen"] and b.diag()["sensors"]["touch"]["wake"], "berührt, aber nicht gemerkt", b)
    b = d.boot("", cmds="1000:@diag")
    check(b.diag()["sensors"]["touch"]["seen"], "nach Neustart vergessen, dass die Fläche angeschlossen ist", b)
    b = Dev().boot("no_touchpad,touch:2500+500", run_ms=5000, speed=10, cmds="4000:@diag")
    check(not b.has("Touchfläche: Aufnahme") and b.mod("touch")["state"] == "ungeprüft", "ohne Fläche: " + str(b.mod("touch")), b)
    b = Dev().boot("touch:2500+500", run_ms=5000, speed=10, cmds="1000:@set touch=0|4000:@diag")
    check(not b.has("Touchfläche: Aufnahme") and b.mod("touch")["state"] == "aus", "abgeschaltet, reagiert aber: " + str(b.mod("touch")), b)

@scenario
def touch_als_einzige_weckquelle():
    # Ohne BMI160 schläft das Gerät nur, wenn die Touchfläche schon einmal berührt wurde – und wacht per Touch auf.
    d = Dev(nvs={"cfg/idle": "1"})
    b = d.boot("no_imu", run_ms=90000, speed=400)
    check(b.kind == "ran", "ohne BMI160 und unberührte Fläche eingeschlafen", b)
    b = d.boot("no_imu,touch:2500+500", run_ms=5000, speed=10)              # einmal berühren (langsam: sicher erkannt)
    check(b.has("Touchfläche: Aufnahme an"), "Berührung nicht erkannt", b)
    b = d.boot("no_imu", run_ms=150000, speed=400)
    check(b.kind == "sleep" and "touch=1" in b.detail, "berührt: sollte mit Touch-Wecken schlafen", b)
    b = d.boot("no_imu,touch:-99+400", reset="deepsleep", wake="touch", run_ms=4000, cmds="3000:@status")
    check(b.has("Per Touch geweckt") and b.replies["status"][0]["rec"], "Touch-Wecken startet keine Aufnahme", b)
    # Fehlalarme: zweimal weiterschlafen, beim dritten Mal bleibt es wach (sonst gäbe es keine Weckquelle mehr)
    for i in range(2):
        b = d.boot("no_imu", reset="deepsleep", wake="touch", run_ms=4000)
        check(b.kind == "sleep" and "touch=1" in b.detail, f"Fehlalarm {i + 1}: schläft nicht weiter", b)
    b = d.boot("no_imu", reset="deepsleep", wake="touch", run_ms=4000, cmds="3000:@diag|3100:@status")
    check(b.kind == "ran" and not b.replies["status"][0]["rec"], "nach 3 Fehlalarmen: wach bleiben, keine Aufnahme", b)
    check(any("weckt deshalb nicht mehr" in h for h in b.diag()["hints"]), "Hinweis fehlt", b)
    b = d.boot("no_imu,touch:2500+500", run_ms=5000, speed=10, cmds="4500:@diag")
    check(b.diag()["sensors"]["touch"]["wake"], "Berühren schaltet das Touch-Wecken nicht wieder ein", b)

@scenario
def touch_nass():
    # Wasser auf dem Deckel: dauernd "berührt". Nach 20 s neuer Ruhewert, danach geht Tippen wieder.
    b = Dev().boot("touch_wet:2500,touch:30000+500", run_ms=32000, speed=20, cmds="31000:@diag")
    check(b.kind == "ran", "läuft nicht durch", b)
    check(not b.has("Touchfläche: Aufnahme an\n# Touchfläche: Aufnahme aus"), "Nässe schaltet die Aufnahme", b)
    check(any("dauernd" in h for h in b.diag()["hints"]), "kein Hinweis auf Dauerberührung", b)
    check(b.has("Touchfläche: Aufnahme an"), "nach dem neuen Ruhewert geht Tippen nicht", b)

@scenario
def touch_peripherie_versagt():
    b = Dev().boot("touch_fail", cmds="1500:@diag")
    check(b.kind == "ran" and b.mod("touch")["state"] == "Fehler", "touch_fail: " + str(b.mod("touch")), b)
    d = Dev()
    b = d.boot("touch_hang", run_ms=60000); check(b.kind == "crash" and "task_wdt" in b.detail, "Watchdog greift nicht", b)
    b = d.boot("touch_hang", cmds=DIAG); check(b.kind == "ran" and b.mod("touch")["state"] == "gesperrt", "Touch nicht gesperrt", b)

@scenario
def boot_taste():
    b = Dev().boot("boot:2500+500/5000+4500", run_ms=11000, speed=10, cmds="10000:@diag")
    check(b.has("BOOT-Taste: Aufnahme an") and b.has("Einrichtungs-WLAN auf (BOOT-Taste gehalten)"), "BOOT-Taste ohne Wirkung", b)
    b = Dev().boot("boot_stuck", run_ms=25000, speed=200, cmds="24000:@diag")
    check(b.kind == "ran" and b.mod("boot")["state"] == "Fehler" and not b.has("BOOT-Taste: Aufnahme") and not b.has("BOOT-Taste gehalten"),
          "klemmende BOOT-Taste: " + str(b.mod("boot")), b)

@scenario
def chip_temperatur():
    b = Dev().boot("temp:82", run_ms=7000, cmds="6500:@diag")
    check(b.diag()["sensors"]["temp_c"] >= 82 and any("sehr warm" in h for h in b.diag()["hints"]), "keine Warnung bei 82 °C", b)
    b = Dev().boot("temp_fail", cmds="1500:@diag")
    check(b.kind == "ran" and b.mod("temp")["state"] == "Fehler" and b.diag()["sensors"]["temp_c"] is None, "temp_fail", b)
    d = Dev()
    b = d.boot("temp_hang", run_ms=60000); check(b.kind == "crash" and "task_wdt" in b.detail, "Watchdog greift nicht", b)
    b = d.boot("temp_hang", cmds=DIAG); check(b.kind == "ran" and b.mod("temp")["state"] == "gesperrt", "Temperatur nicht gesperrt", b)

# ---------------- Kurzaufnahmen im Flash ----------------
import ima, math

def clip_file(d, name):
    return open(os.path.join(d.ffat, "clips", name), "rb").read()

def lag_of(a, b, maxlag=6):
    """Versatz von b gegenüber a in Samples (+ = b später), wie die Firmware ihn misst"""
    n = len(a); best, bl = -1e30, 0
    for l in range(-maxlag, maxlag + 1):
        s = sum(a[i] * b[i + l] for i in range(maxlag, n - maxlag, 3))
        if s > best: best, bl = s, l
    return bl

@scenario
def kurzaufnahme_start_stopp_und_inhalt():
    # Quelle aus 60°, -26 dBFS: Die Datei muss sich mit einem unabhängigen Dekoder lesen lassen, 4 Kanäle mit dem
    # richtigen Pegel und dem richtigen Laufzeitunterschied zwischen den Mics enthalten.
    d = Dev()
    b = d.boot("src_deg:60,src_db:-26", run_ms=10500, speed=10, cmds="5500:@cmd clip_start|8500:@cmd clip_stop|10000:@clips")
    check(b.kind == "ran" and b.has("Kurzaufnahme clip_0001.ima fertig"), "keine Kurzaufnahme", b)
    lst = b.replies["clips"][0]
    check(lst["ready"] and len(lst["clips"]) == 1 and abs(lst["clips"][0]["secs"] - 3.0) < 0.3, f"Liste: {lst}", b)
    fmt, n, ch = ima.decode(clip_file(d, "clip_0001.ima"))
    check(fmt["channels"] == 4 and fmt["rate"] == 16000 and abs(n / 16000 - 3.0) < 0.3, f"Format {fmt}, {n} Frames", b)
    for c in range(4):
        x = ch[c][1600:]; m = sum(x) / len(x)
        rms = 20 * math.log10(math.sqrt(sum((v - m) ** 2 for v in x) / len(x)) / 32768)
        check(abs(rms - (-26)) < 2.5, f"Mic {c + 1}: {rms:.1f} dBFS statt -26 (Kodierung kaputt?)", b)
    # 60°: Mic 1 (45°) ist der Quelle am nächsten, Mic 3 (225°) am weitesten -> Mic 3 hört ~4,6 Samples später
    l13 = lag_of(ch[0][2000:6000], ch[2][2000:6000])
    check(4 <= l13 <= 5, f"Versatz Mic 1 -> Mic 3: {l13} Samples statt ~4,6 (Kanäle vertauscht?)", b)

@scenario
def kurzaufnahme_letzte_sekunden():
    d = Dev()
    # Im Simulator kostet das Kodieren (ASan) virtuelle Zeit – deshalb langsamer laufen lassen und lange warten
    b = d.boot("", run_ms=40000, speed=10, cmds="20000:@cmd clip_last|39000:@clips")
    check(not b.has("übersprungen"), "Frames übersprungen", b)
    lst = b.replies["clips"][0]
    check(lst["clips"] and abs(lst["clips"][0]["secs"] - 15) < 0.3, f"letzte 15 s: {lst}", b)
    b = Dev().boot("", run_ms=9000, speed=10, cmds="7000:@cmd clip_start|7100:@cmd clip_last|7200:@cmd clip_stop")
    r = b.replies["cmd"]
    check(r[0]["ok"] and r[1]["ok"] is False and "Läuft schon" in r[1].get("error", ""), f"zweite Kurzaufnahme während der ersten: {r[:2]}", b)

@scenario
def kurzaufnahmen_ueberschreiben_aelteste():
    # 2,5 MB Flash, Reserve 768 kB, eine Aufnahme hält 30 s (960 kB) frei: Nach vier 5-s-Clips muss für den fünften
    # der älteste weichen. Die neuesten bleiben, die Reserve wird nie angetastet.
    d = Dev()
    cmds = "|".join(f"{5000 + i * 7000}:@cmd clip_start|{10000 + i * 7000}:@cmd clip_stop|{11500 + i * 7000}:@clips" for i in range(6))
    b = d.boot("ffat_kb:2560", run_ms=48000, speed=10, cmds=cmds)
    check(b.kind == "ran", "läuft nicht durch", b)
    lists = b.replies["clips"]
    check(all(l["free_kb"] >= 768 for l in lists), "Reserve unterschritten: " + str([l["free_kb"] for l in lists]), b)
    names = [c["name"] for c in lists[-1]["clips"]]
    check(names and names[0] == "clip_0006.ima" and "clip_0001.ima" not in names, f"älteste nicht gelöscht: {names}", b)
    check(b.has("clip_0001.ima gelöscht (Platz für die neue)"), "kein Hinweis beim Löschen", b)

@scenario
def kurzaufnahme_stromausfall_wird_repariert():
    d = Dev()
    b = d.boot("crash_at:12500", run_ms=15000, speed=10, cmds="6000:@cmd clip_start")   # beim 1. Start wird erst formatiert
    check(b.kind == "crash", "Absturz fehlt", b)
    b = d.boot("", run_ms=5000, cmds="4000:@clips")
    check(b.has("nach Stromausfall repariert"), "Dateikopf nicht repariert", b)
    lst = b.replies["clips"][0]["clips"]
    check(lst and lst[0]["secs"] > 4, f"Clip nach Absturz: {lst}", b)
    fmt, n, ch = ima.decode(clip_file(d, lst[0]["name"]))
    check(n > 4 * 16000 and len(ch[3]) == n, f"reparierter Clip nicht lesbar: {n} Frames", b)

@scenario
def kurzaufnahme_vor_dem_schlafen_abgeschlossen():
    d = Dev()
    b = d.boot("", run_ms=11000, speed=10, cmds="6000:@cmd clip_start|8000:SLEEP")
    check(b.kind == "sleep" and b.has("Kurzaufnahme clip_0001.ima fertig"), "vor dem Schlafen nicht abgeschlossen", b)
    fmt, n, ch = ima.decode(clip_file(d, "clip_0001.ima"))
    check(abs(n / 16000 - 2.0) < 0.3, f"{n / 16000:.1f} s statt 2", b)

@scenario
def kurzaufnahme_endet_nach_hoechstens_30s():
    # ohne Stopp: Schluss nach CLIP_MAX_S – auch der letzte, kurze Block wird geschrieben (sonst hinge der Task)
    d = Dev()
    b = d.boot("", run_ms=46000, speed=10, cmds="6000:@cmd clip_start|45000:@clips")
    lst = b.replies["clips"][0]
    check(not lst["busy"] and lst["clips"] and abs(lst["clips"][0]["secs"] - 30) < 0.2, f"nach 30 s: {lst}", b)
    fmt, n, ch = ima.decode(clip_file(d, lst["clips"][0]["name"]))
    check(n == 30 * 16000, f"{n} Frames statt {30 * 16000}", b)

@scenario
def kurzaufnahmen_bei_fremdem_absturz_nicht_gesperrt():
    # CI-Fund zu 2.5.0: Das Einbinden (erstes Formatieren dauert) lief neben dem Bluetooth-Start; stürzte Bluetooth ab,
    # sperrte der Startwächter beide. Jetzt bindet der Task erst ein, wenn kein anderes Bauteil mehr startet.
    d = Dev(nvs=BT)
    b = d.boot("ble_crash,ble_init_ms:600,ffat_format_ms:6000"); check(b.kind == "crash", "kein Absturz nachgestellt", b)
    b = d.boot("ble_crash,ffat_format_ms:6000", run_ms=12000, speed=20, cmds="11000:@diag")
    g = b.diag()["guard"]
    check(b.kind == "ran" and g["last_crash_during"] == "Bluetooth", f"Absturzort: {g.get('last_crash_during')}", b)
    check(b.mod("clips")["state"] != "gesperrt" and b.mod("ble")["state"] == "gesperrt", f"gesperrt: clips={b.mod('clips')}", b)

@scenario
def kurzaufnahme_waehrend_formatieren_abgelehnt():
    b = Dev().boot("", run_ms=7500, speed=10, cmds="1500:@cmd clip_start|6500:@cmd clip_start|6700:@cmd clip_stop")
    r = b.replies["cmd"]
    check(r[0]["ok"] is False and "bereit" in r[0]["error"].lower() and r[1]["ok"], f"Start beim Formatieren: {r}", b)

@scenario
def kurzaufnahmen_ohne_flash_oder_psram():
    b = Dev().boot("ffat_fail", run_ms=6500, cmds="5000:@cmd clip_start|5500:@diag")
    check(b.kind == "ran" and b.mod("clips")["state"] == "Fehler" and b.replies["cmd"][0]["ok"] is False, "ffat_fail: " + str(b.mod("clips")), b)
    b = Dev().boot("psram_free_kb:400", run_ms=7500, cmds="6500:@diag")
    check(b.mod("clips")["state"] == "Fehler" and "PSRAM" in b.mod("clips")["note"], "PSRAM knapp: " + str(b.mod("clips")), b)
    b = Dev().boot("ffat_hang", run_ms=230000, speed=400, cmds="225000:@diag|225500:@cmd clip_start")   # 180 s Grenze + bis zu 20 s Warten aufs Einbinden
    check(b.kind == "ran" and b.mod("clips")["note"] == "Start hängt", "Hänger beim Einbinden: " + str(b.mod("clips")), b)
    b = Dev().boot("ffat_write_fail", run_ms=8000, cmds="6000:@cmd clip_start|7500:@clips")
    check(b.kind == "ran" and not b.replies["clips"][0]["busy"], "Schreibfehler: Aufnahme läuft weiter", b)

@scenario
def kurzaufnahmen_ueber_usb_und_http():
    d = Dev()
    b = d.boot("", run_ms=12000, speed=10, cmds="6000:@cmd clip_start|8000:@cmd clip_stop|9000:@clips|9100:@clipget clip_0001.ima 0 2048"
               "|9200:@clipget clip_0001.ima 2048 2048|9300:@clipget ../nvs 0 10|9400:HTTP GET /api/clip?f=clip_0001.ima lan"
               "|9500:HTTP GET /api/clips lan|9600:HTTP POST /api/clipdel?f=clip_0001.ima lan|9700:HTTP POST /api/clipdel?f=clip_0001.ima lan hdr|9800:@clips")
    import base64
    g = b.replies["clipget"]
    check(g[0]["ok"] and g[0]["total"] > 4096 and len(base64.b64decode(g[0]["b64"])) == 2048, "USB-Stück: " + str(g[0])[:120], b)
    check(g[2]["ok"] is False, "Pfad außerhalb der Clips gelesen", b)
    h = b.replies.get("http", [])
    check(h and h[0]["code"] == 200 and json.loads(h[0]["body"])["stream_bytes"] == g[0]["total"], f"HTTP-Download: {h[:1]}", b)
    check(h[2]["code"] == 403 and h[3]["code"] == 200, f"Löschen ohne/mit X-MicArray: {[x['code'] for x in h]}", b)
    check(json.loads(h[1]["body"])["clips"][0]["name"] == "clip_0001.ima", "HTTP-Liste: " + h[1]["body"][:200], b)
    check(b.replies["clips"][-1]["clips"] == [], "nicht gelöscht", b)
    check(not os.path.exists(os.path.join(d.ffat, "clips", "clip_0001.ima")), "Datei liegt noch im Flash", b)

# ---------------- Lokalisierung ----------------
@scenario
def lokalisierung_richtung():
    def dirs(b): return [l.get("dir") for l in b.replies["lvl"] if l.get("ok")]
    for deg in (0, 120, 250):
        b = Dev().boot(f"src_deg:{deg},src_db:-30", run_ms=4000, speed=20, cmds="3000:@lvl|3300:@lvl|3600:@lvl")
        ds = dirs(b)
        check(len(ds) >= 2 and all(x and min(abs(x["deg"] - deg), 360 - abs(x["deg"] - deg)) <= 5 and x["conf"] > 0.5 for x in ds),
              f"Quelle {deg}°: {ds}", b)
    b = Dev().boot("", run_ms=4000, speed=20, cmds="3000:@lvl|3500:@lvl")
    check(dirs(b) and all(x is None for x in dirs(b)), "Richtung ohne Quelle gemeldet: " + str(b.replies["lvl"]), b)
    b = Dev().boot("src_deg:90,src_db:-64", run_ms=4000, speed=20, cmds="3000:@lvl|3500:@lvl")
    check(dirs(b) and all(x is None for x in dirs(b)), "Richtung bei Quelle im Rauschen: " + str(b.replies["lvl"]), b)
    b = Dev().boot("src_deg:90,src_db:-30,src_on:2000+1500", run_ms=6000, speed=20, cmds="1500:@lvl|3000:@lvl|5500:@lvl")
    ds = [l.get("dir") for l in b.replies["lvl"]]
    check(len(ds) == 3 and ds[0] is None and ds[1] and ds[2] is None, f"Quelle an/aus: {ds}", b)

# ---------------- Status passt zu den Einstellungen ----------------
@scenario
def status_kalibrierung_und_mics():
    # Klatsch-Kalibrierung aus: die Aufnahme wartet auf keinen Klatscher (Seite und REC-LED dürfen nicht „wartet“ zeigen)
    b = Dev(nvs={"cfg/cal": "0"}).boot("", run_ms=4000, speed=20, cmds="2500:@cmd rec_on|3000:@status")
    c = b.replies["status"][0]["cal"]
    check(b.replies["status"][0]["rec"] and c["on"] is False and c["waiting"] is False, f"Kalibrierung aus: {c}", b)
    # an (Voreinstellung): wartet, bis die Aufnahme endet
    b = Dev().boot("", run_ms=5000, speed=20, cmds="2500:@cmd rec_on|3000:@status|3500:@cmd rec_off|4000:@status")
    c1, c2 = b.replies["status"][0]["cal"], b.replies["status"][1]["cal"]
    check(c1["on"] and c1["waiting"] and not c2["waiting"], f"Kalibrierung an: {c1} / nach dem Stopp {c2}", b)
    # Mics: alle liefern / keiner liefert
    m = Dev().boot("", run_ms=4000, speed=20, cmds="3000:@status").replies["status"][0]["mics"]
    check(m == {"good": 4, "alive": 4, "of": 4}, f"Mics: {m}", b)
    b = Dev().boot("no_mics", run_ms=4000, speed=20, cmds="3000:@status")
    m = b.replies["status"][0]["mics"]
    check(m["alive"] == 0 and b.replies["status"][0]["level"] < -140, f"ohne Mics: {m}", b)
    # gespeichertes WLAN, nicht erreichbar: "saved" statt leer (die Seite sagt sonst „WLAN eintragen“)
    w = Dev(nvs={"cfg/ssid": "Heim"}).boot("", run_ms=4000, speed=20, cmds="3000:@status").replies["status"][0]["wifi"]
    check(w["saved"] == "Heim" and not w["up"], f"WLAN: {w}", b)

# ---------------- Einrichtungs-WLAN: Anzeige ----------------
@scenario
def einrichtungs_wlan_status_anzeige():
    d = Dev(nvs={"cfg/ssid": "Heim", "cfg/idle": "0"})
    b = d.boot("net:Heim", run_ms=30000, speed=50, cmds="20000:@status")
    ai = b.replies["status"][0]["ap_info"]
    check(b.replies["status"][0]["setup"] and ai["why"] == 3 and 250 <= ai["closes_s"] <= 300, f"nach dem Einschalten: {ai}", b)
    b = d.boot("net:Heim,net_gone:5000+999999", reset="deepsleep", wake="tap", run_ms=90000, speed=100, cmds="30000:@status|80000:@status")
    a1, a2 = b.replies["status"][0]["ap_info"], b.replies["status"][1]["ap_info"]
    check(not b.replies["status"][0]["setup"] and 25 <= a1["opens_s"] <= 40, f"zu, öffnet bald: {a1}", b)
    check(b.replies["status"][1]["setup"] and a2["why"] == 4 and a2["closes_s"] == -1, f"WLAN fehlt: {a2}", b)
    b = d.boot("net:Heim", reset="deepsleep", wake="tap", run_ms=8000, cmds="2000:@cmd setup_on|3000:@status")
    a3 = b.replies["status"][0]["ap_info"]
    check(a3["why"] == 2 and 880 <= a3["closes_s"] <= 900, f"von Hand: {a3}", b)

for f in SCEN:
    if ONLY and not any(o in f.__name__ for o in ONLY.split(",")): continue   # mehrere mit Komma
    try:
        f(); print(f"ok    {f.__name__}")
    except AssertionError as e:
        failed.append(f.__name__); print(f"FEHLER {f.__name__}: {e}")
print(f"\n{len(SCEN) - len(failed) if not ONLY else '…'} ok, {len(failed)} Fehler")
sys.exit(1 if failed else 0)
