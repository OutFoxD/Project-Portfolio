#!/usr/bin/env python3
"""Web-Tool im Browser: Verbinden, Installieren über denselben Port, Neu-Verbinden und Versionsprüfung,
Diagnose mit Startwächter. Das Gerät und ESP Web Tools sind nachgebaut (fake_port.js, fake_ewt.js)."""
import asyncio, json, os, sys, shutil, tempfile, threading, http.server, functools
from playwright.async_api import async_playwright
HERE = os.path.dirname(os.path.abspath(__file__)); FW = os.path.join(HERE, "..", "..")
site = tempfile.mkdtemp()
shutil.copy(os.path.join(FW, "webtool", "index.html"), site); shutil.copy(os.path.join(FW, "webtool", "qr.js"), site)
os.makedirs(os.path.join(site, "firmware")); open(os.path.join(site, "firmware", "MicArray.ino.bin"), "wb").write(b"x")
json.dump({"name": "MicArray", "version": "2.3 (abc1234)", "micarray_elf": "d27002980", "builds": []}, open(os.path.join(site, "manifest.json"), "w"))
class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a): pass
srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory=site))
threading.Thread(target=srv.serve_forever, daemon=True).start()
URL = f"http://127.0.0.1:{srv.server_port}/index.html"
SAMPLES = os.path.join(HERE, "..", "hostsim", "build")      # vom Start-Simulator (run_all.sh) erzeugt
diag_blocked = json.load(open(os.path.join(SAMPLES, "diag_blocked.json")))
diag_safe = json.load(open(os.path.join(SAMPLES, "diag_safe.json")))
COM = {"usbVendorId": 0x1A86, "usbProductId": 0x55D3}; TINY = {"usbVendorId": 0x303A, "usbProductId": 0x0002}; ESP = {"usbVendorId": 0x303A, "usbProductId": 0x1001}
info = {"device": "MicArray-3F2A", "name": "", "ap_ssid": "MicArray-3F2A", "setup_code": "41815528"}
status = {"device": "MicArray-3F2A", "fw": "x", "uptime": 5, "batt_mv": 3900, "rec": False, "level": -60, "cal": {"ok": False, "src": "", "offset": 0, "trim": [0, 0, 0, 0], "tilt": 0, "noise": -60},
          "wifi": {"up": False, "ssid": "", "rssi": 0, "ip": "", "host": "x"}, "sd": {"ok": False, "on": False, "fitted": False, "free_mb": 0, "total_mb": 0}}
settings = {"name": "", "wifi_ssid": "", "ble": True, "idle_min": 5, "tap": 8, "led": 60, "onboard_led": True, "onboard_bright": 40, "tz": "CET", "bench": False}
fails = []

ANDROID_UA = "Mozilla/5.0 (Linux; Android 15; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/143.0.0.0 Mobile Safari/537.36"
IPHONE_UA = "Mozilla/5.0 (iPhone; CPU iPhone OS 18_1 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.1 Mobile/15E148 Safari/604.1"

# Echtes ESP Web Tools (npm-Paket) für die Prüfung, ob die Übergabe an den echten Installer passt
REAL_EWT = None
def real_ewt():
    global REAL_EWT
    if REAL_EWT is None:
        import urllib.request, tarfile, io
        # dieselbe Hauptversion wie die Seite (esp-web-tools@10): die höchste 10.x
        allv = json.load(urllib.request.urlopen("https://registry.npmjs.org/esp-web-tools"))["versions"]
        ver = max((v for v in allv if v.startswith("10.") and "-" not in v), key=lambda v: tuple(int(x) for x in v.split(".")))
        meta = allv[ver]
        d = tempfile.mkdtemp()
        tarfile.open(fileobj=io.BytesIO(urllib.request.urlopen(meta["dist"]["tarball"]).read())).extractall(d)
        REAL_EWT = (os.path.join(d, "package", "dist", "web"), meta["version"])
    return REAL_EWT

async def scenario(b, name, fake, steps, expect, ua=None, mobile=False, real=False, init=None, files=None):
    fake = dict(fake)
    fake["replies"] = {"info": info, "status": status, "settings": settings, "set": {"ok": True, "restart": False}, **fake.get("replies", {})}
    if "diag" in fake: fake["replies"]["diag"] = fake.pop("diag")
    opts = {"viewport": {"width": 412, "height": 915}, "is_mobile": True, "has_touch": True} if mobile else {"viewport": {"width": 820, "height": 1400}}
    ctx = await b.new_context(user_agent=ua, **opts) if ua else await b.new_context(**opts)
    if real:
        dist, _ = real_ewt()
        async def route(r):
            f = r.request.url.split("/dist/web/")[-1].split("?")[0]
            await r.fulfill(path=os.path.join(dist, f), content_type="text/javascript")
        await ctx.route("https://unpkg.com/**", route)
    else:
        await ctx.route("https://unpkg.com/**", lambda r: r.fulfill(path=os.path.join(HERE, "fake_ewt.js"), content_type="text/javascript"))
    if init: await ctx.add_init_script(init)
    for pat, body in (files or {}).items():       # zusätzliche Dateien nur für dieses Szenario (z. B. versions.json)
        await ctx.route(pat, lambda r, *_, body=body: r.fulfill(status=200, content_type="application/json", body=body,
                                                            headers={"Access-Control-Allow-Origin": "*"}))
    await ctx.add_init_script("window.__FAKE=" + json.dumps(fake) + ";")
    if fake.get("ids"): await ctx.add_init_script(path=os.path.join(HERE, "fake_port.js"))
    pg = await ctx.new_page(); errs = []
    pg.on("pageerror", lambda e: errs.append(str(e)))
    await pg.goto(URL); await pg.wait_for_timeout(700)
    for s in steps:
        if s[0] == "click": await pg.click(s[1])
        elif s[0] == "wait": await pg.wait_for_timeout(s[1])
        elif s[0] == "js": await pg.evaluate(s[1])
        elif s[0] == "fill": await pg.fill(s[1], s[2])
        elif s[0] == "press": await pg.press(s[1], s[2])
        elif s[0] == "select": await pg.select_option(s[1], s[2])
    shot = os.path.join(tempfile.gettempdir(), f"webserial_{name}.png")
    await pg.screenshot(path=shot, full_page=True)
    res = await pg.evaluate("""() => ({ check: document.querySelector('#fwCheck').innerText, checkCls: document.querySelector('#fwCheck').className,
        fwRows: document.querySelector('#fwRows').innerText, picks: window.__picks, log: window.__log || [], inst: document.querySelector('#instBtn').innerText,
        safe: document.querySelector('#safeBanner').classList.contains('hide') ? '' : document.querySelector('#safeBanner').innerText,
        mods: document.querySelector('#parts') ? document.querySelector('#parts').innerText : '',
        connected: document.querySelector('#serialCard').classList.contains('hide'),
        serHint: document.querySelector('#serHint').innerText, serLog: document.querySelector('#serLog').innerText, serDisabled: document.querySelector('#serBtn').disabled,
        con: document.querySelector('#con').innerText, cardInSystem: !!window.__cardInSystem, cardTop: !!window.__cardTop,
        wideX: document.documentElement.scrollWidth - document.documentElement.clientWidth,
        guardBtn: !document.querySelector('#guardBtn').classList.contains('hide'),
        banner: document.querySelector('#connBanner').classList.contains('hide') ? '' : document.querySelector('#connBanner').innerText,
        mid: window.__mid || {}, bleVal: window.__bleVal, confirms: window.__confirms || [], dev: document.querySelector('#dev').innerText, menu: window.__menu || '' })""")
    await ctx.close()
    problems = [f"Seitenfehler: {e}" for e in errs] + [m for ok, m in expect(res) if not ok]
    if mobile and res["wideX"] > 0: problems.append(f"Seite breiter als das Handy ({res['wideX']} px seitlich)")
    print(("ok    " if not problems else "FEHLER ") + name + f"  ({shot})")
    for p in problems: print("       -", p)
    if problems: print("       Protokoll:", res["log"][-16:], "\n       Banner:", res["check"]); fails.append(name)

async def main():
    async with async_playwright() as p:
        b = await p.chromium.launch(executable_path=shutil.which("google-chrome") or None, args=["--no-sandbox", "--disable-background-networking", "--disable-component-update"])
        conn_install = [("click", "#serBtn"), ("wait", 900), ("click", "#instBtn"), ("wait", 4500)]
        await scenario(b, "verbunden_COM_installieren", {"ids": COM, "fw": "2.2.1", "elf": "", "newFw": "2.3", "newElf": "d27002980"}, conn_install,
            lambda r: [(r["picks"] == 1, f"Port-Auswahl {r['picks']}x statt 1x"), ("✓" in r["check"] and "geprüft" in r["check"], "keine Erfolgsmeldung"),
                       ("ok" in r["checkCls"], "Banner nicht grün"), ("EWT flasht main" in r["log"], "Installer bekam nicht den Port"),
                       ("aktuell" in r["fwRows"], "Gerät nicht als aktuell angezeigt")])
        await scenario(b, "nicht_verbunden_installieren", {"ids": COM, "fw": "2.2.1", "elf": "", "newFw": "2.3", "newElf": "d27002980"},
            [("click", "#instBtn"), ("wait", 4500)],
            lambda r: [(r["picks"] == 1, f"Port-Auswahl {r['picks']}x statt 1x"), ("✓" in r["check"], "keine Erfolgsmeldung")])
        await scenario(b, "installation_abgebrochen", {"ids": COM, "fw": "2.2.1", "elf": "", "newFw": "2.3", "newElf": "d27002980", "flashOk": False}, conn_install,
            lambda r: [("alte Firmware" in r["check"] and "err" in r["checkCls"], "abgebrochene Installation nicht erkannt")])
        await scenario(b, "alter_cache_falsche_firmware", {"ids": COM, "fw": "2.2", "elf": "", "newFw": "2.2.1", "newElf": "e0315fbf2"}, conn_install,
            lambda r: [("✗" in r["check"] and "erwartet" in r["check"], "falsche Firmware nach dem Installieren nicht erkannt")])
        await scenario(b, "tinyusb_zu_23_einmal_freigeben", {"ids": TINY, "fw": "2.2.1", "elf": "", "newFw": "2.3", "newElf": "d27002980", "afterIds": True}, conn_install,
            lambda r: [(r["picks"] == 2, f"Port-Auswahl {r['picks']}x – erwartet 1x Verbinden + 1x einmalig Flash-Port"),
                       ("> main BOOTLOADER" in r["log"], "nicht in den Flash-Modus geschickt"), ("EWT flasht rom" in r["log"], "Installer bekam nicht den Flash-Port"),
                       ("✓" in r["check"], "nach dem Umstieg nicht geprüft")])
        await scenario(b, "bekanntes_geraet_verbindet_von_selbst", {"ids": TINY, "fw": "2.2.1", "elf": "", "newFw": "2.3", "newElf": "d27002980", "afterIds": True, "romGranted": True, "granted": True},
            [("wait", 900), ("click", "#instBtn"), ("wait", 4500)],
            lambda r: [(r["picks"] == 0, f"Port-Auswahl {r['picks']}x – bekanntes Gerät braucht keine"), ("✓" in r["check"], "nicht geprüft")])
        await scenario(b, "anstecken_verbindet_von_selbst", {"ids": ESP, "fw": "2.3", "elf": "d27002980", "granted": True, "plugLater": True},
            [("wait", 400), ("js", "window.__plug()"), ("wait", 1500)],
            lambda r: [(r["connected"], "nach dem Anstecken nicht verbunden"), (r["picks"] == 0, "Auswahlfenster beim Anstecken")])
        await scenario(b, "esp_port_23_neu_installieren", {"ids": ESP, "fw": "2.3", "elf": "d27002980", "newFw": "2.3", "newElf": "d27002980"},
            [("click", "#serBtn"), ("wait", 900)], lambda r: [("Neu installieren" in r["inst"], "aktuelles Gerät: Knopf sollte 'Neu installieren' heißen"), ("aktuell" in r["fwRows"], "nicht als aktuell erkannt")])
        await scenario(b, "firmware_haengt_install_trotzdem", {"ids": COM, "fw": "2.2", "elf": "", "newFw": "2.3", "newElf": "d27002980", "mode": "silent"},
            [("click", "#serBtn"), ("wait", 3500), ("click", "#instBtn"), ("wait", 1500)],
            lambda r: [(r["picks"] == 1, f"Port-Auswahl {r['picks']}x statt 1x"), ("EWT flasht main" in r["log"], "Installer bekam den Port nicht")])
        if True:
            await scenario(b, "diagnose_gesperrt", {"ids": ESP, "fw": "2.3", "elf": "5e1f00c0f", "diag": diag_blocked},
                [("click", "#serBtn"), ("wait", 900), ("click", "nav button[data-t=diag]"), ("wait", 1500)],
                lambda r: [("gesperrt" in r["mods"] and "Messleitung GPIO1 offen" in r["mods"], "Bauteile ohne Zustände"),
                           ("Bluetooth" in r["safe"], "Hinweis auf gesperrtes Bauteil fehlt"), (r["guardBtn"], "Freigeben-Knopf fehlt")])
        if True:
            await scenario(b, "diagnose_sicherheitsmodus", {"ids": ESP, "fw": "2.3", "elf": "5e1f00c0f", "diag": diag_safe},
                [("click", "#serBtn"), ("wait", 900), ("click", "nav button[data-t=diag]"), ("wait", 1500)],
                lambda r: [("Sicherheitsmodus" in r["safe"], "Sicherheitsmodus nicht angezeigt"), (r["guardBtn"], "Freigeben-Knopf fehlt")])
        # ---------- Handy (Android): USB über WebUSB, Web Serial dort nur Bluetooth ----------
        A = dict(ua=ANDROID_UA, mobile=True)
        await scenario(b, "handy_verbinden_diagnose_installieren", {"transport": "usb", "ids": ESP, "fw": "2.3", "elf": "d27002980", "newFw": "2.3", "newElf": "d27002980",
                       "afterIds": True, "sameDevice": True, "diag": diag_blocked},
            [("click", "#serBtn"), ("wait", 900), ("click", "nav button[data-t=diag]"), ("wait", 1300),
             ("js", "window.__cardInSystem = !!document.querySelector('#t-system #flashCard')"),
             ("click", "nav button[data-t=system]"), ("click", "#instBtn"), ("wait", 4500)],
            lambda r: [(r["picks"] == 1, f"Geräte-Auswahl {r['picks']}x statt 1x"), ("BLUETOOTH-PICKER" not in r["log"], "Bluetooth-Auswahl statt USB"),
                       ("gesperrt" in r["mods"], "Diagnose am Handy leer"), ("EWT flasht main" in r["log"], "Installer bekam das Gerät nicht"),
                       ("✓" in r["check"], "keine Prüfung nach dem Installieren"),
                       (r["cardInSystem"], "aktuelles Gerät: Firmware-Karte nicht im Reiter System")], **A)
        await scenario(b, "update_verfuegbar_karte_oben", {"ids": ESP, "fw": "2.2.1", "elf": "", "granted": True},
            [("wait", 900), ("click", "nav button[data-t=diag]"), ("wait", 600), ("js", "window.__cardTop = !!document.querySelector('#fwTop #flashCard')")],
            lambda r: [(r["cardTop"], "Update verfügbar: Karte sollte oben stehen"), ("2.3 installieren" in r["inst"], f"Knopf heißt {r['inst']!r}")])
        await scenario(b, "handy_COM_installieren_ohne_verbinden", {"transport": "usb", "ids": COM, "fw": "2.2.1", "elf": "", "newFw": "2.3", "newElf": "d27002980"},
            [("click", "#instBtn"), ("wait", 4500)],
            lambda r: [(r["picks"] == 1, f"Geräte-Auswahl {r['picks']}x statt 1x"), ("✓" in r["check"], "keine Prüfung nach dem Installieren")], **A)
        await scenario(b, "handy_bekanntes_geraet", {"transport": "usb", "ids": COM, "fw": "2.3", "elf": "d27002980", "granted": True},
            [("wait", 900)], lambda r: [(r["connected"], "bekanntes Gerät nicht verbunden"), (r["picks"] == 0, "Auswahlfenster trotz Freigabe")], **A)
        await scenario(b, "handy_tinyusb_zu_23", {"transport": "usb", "ids": TINY, "fw": "2.2.1", "elf": "", "newFw": "2.3", "newElf": "d27002980", "afterIds": True},
            conn_install, lambda r: [(r["picks"] == 2, f"Geräte-Auswahl {r['picks']}x – erwartet Verbinden + einmal Flash-Port"),
                                    ("EWT flasht rom" in r["log"], "Installer bekam nicht den Flash-Port"), ("✓" in r["check"], "nicht geprüft")], **A)
        await scenario(b, "handy_auswahl_dann_sichtbar", {"transport": "usb", "ids": ESP, "fw": "2.3", "elf": "d27002980", "visDuringPick": True},
            [("click", "#serBtn"), ("wait", 1500)],
            lambda r: [(r["connected"], "nach der Auswahl nicht verbunden"), (r["picks"] == 1, f"Auswahl {r['picks']}x"),
                       ("state is in progress" not in r["serLog"], "doppeltes Öffnen")], **A)
        await scenario(b, "handy_oeffnen_haengt", {"transport": "usb", "ids": ESP, "fw": "2.3", "elf": "d27002980", "hangOpen": True},
            [("click", "#serBtn"), ("wait", 1500)],
            lambda r: [(not r["connected"], "verbunden trotz hängendem Öffnen"), ("„Gerät öffnen“ antwortet nicht" in r["serLog"], "kein Hinweis auf den hängenden Schritt: " + r["serLog"]),
                       ("erlauben" in r["serLog"], "kein Tipp zur Android-Freigabe")], init="window.__USB_MS = { open: 600, step: 400 };", **A)
        # ---------- Einstellungen wirken sofort; Texte einmal, WLAN per Knopf ----------
        sets = lambda r: [l for l in r["log"] if " @set " in l]
        await scenario(b, "einstellungen_sofort", {"transport": "usb", "ids": ESP, "fw": "2.3", "elf": "d27002980", "granted": True},
            [("wait", 900), ("click", "nav button[data-t=settings]"), ("wait", 400),
             ("click", "input[name=bench]"), ("wait", 300),
             ("fill", "input[name=name]", "Gatz"), ("wait", 300), ("js", "window.__before = document.querySelectorAll('x').length"),
             ("press", "input[name=name]", "Tab"), ("wait", 300),
             ("fill", "input[name=wifi_ssid]", "Heim"), ("fill", "input[name=wifi_pass]", "geheim12"), ("wait", 300),
             ("click", "#wifiBtn"), ("wait", 300),
             ("js", "const r = document.querySelector('input[name=idle_min]'); for (const v of [6,7,8,9]) { r.value = v; r.dispatchEvent(new Event('input', {bubbles:true})); } r.dispatchEvent(new Event('change', {bubbles:true}))"),
             ("wait", 300), ("press", "input[name=name]", "Tab"), ("wait", 300)],
            lambda r: [(sets(r) == ['> main @set bench=1', '> main @set name=Gatz', '> main @set wifi_ssid=Heim&wifi_pass=geheim12', '> main @set idle_min=9'],
                        "gesendet wurde: " + str(sets(r)))], **dict(ua=ANDROID_UA, mobile=True), )
        await scenario(b, "bluetooth_abbrechen", {"ids": ESP, "fw": "2.3", "elf": "d27002980", "granted": True},
            [("wait", 900), ("click", "nav button[data-t=settings]"), ("wait", 400), ("click", "input[name=ble]"), ("wait", 300),
             ("js", "window.__bleVal = document.querySelector('input[name=ble]').checked")],
            lambda r: [(not sets(r), "trotz Abbrechen gesendet: " + str(sets(r))), (r["bleVal"] is True, f"Schalter nicht zurückgesetzt: {r['bleVal']!r}")])
        # ---------- Bluetooth ab 2.4.3: aus (0) / an (2), Einschalten nur nach der Speicher-Warnung ----------
        opts = ("js", "window.__mid = { on: document.querySelector('input[name=ble]').checked, sw: document.querySelector('input[name=ble]').getAttribute('role'), "
                      "note: !document.querySelector('#bleOld').classList.contains('hide') }")
        new_fw = {"ids": ESP, "fw": "2.4.3", "elf": "ccccccccc", "granted": True, "replies": {"settings": dict(settings, ble=0)}}
        await scenario(b, "bluetooth_einschalten_warnt", new_fw,
            [("wait", 900), ("click", "nav button[data-t=settings]"), ("wait", 400), opts, ("click", "input[name=ble]"), ("wait", 300)],
            lambda r: [(r["mid"]["sw"] == "switch" and not r["mid"]["note"], f"kein Schalter: {r['mid']}"),
                       (r["mid"]["on"] is False, f"ab Werk nicht aus: {r['mid']}"),
                       (sets(r) == ['> main @set ble=2'], "gesendet wurde: " + str(sets(r))),
                       ("Arbeitsspeicher" in "".join(r.get("confirms", [])), "keine Warnung vor dem Einschalten: " + str(r.get("confirms")))],
            init="window.__confirms = []; window.confirm = m => (window.__confirms.push(m), true)")
        await scenario(b, "bluetooth_automatisch_alt", dict(new_fw, fw="2.4.2", replies={"settings": dict(settings, ble=1)}),
            [("wait", 900), ("click", "nav button[data-t=settings]"), ("wait", 400), opts],
            lambda r: [(r["mid"]["on"] is False and r["mid"]["note"], "'automatisch' der Firmware 2.4.2: Schalter aus + Hinweis erwartet: " + str(r["mid"]))])
        # ---------- mehrere Geräte: wechseln, hinzufügen, trennen ----------
        two = {"ids": ESP, "fw": "2.4.1", "elf": "aaaaaaaaa", "granted": True, "second": {"ids": COM, "fw": "2.4.0", "elf": "bbbbbbbbb", "device": "MicArray-BEEF", "granted": True}}
        menu = ("js", "window.__menu = (window.__menu || '') + ' || ' + document.querySelector('#devMenu').innerText")
        for nm, extra in (("mehrere_geraete_wechseln", {}), ("handy_mehrere_geraete_wechseln", A)):
            await scenario(b, nm, dict(two, transport="usb") if extra else two,
                [("wait", 1200), ("click", "#devBtn"), ("wait", 300), menu, ("click", "#devMenu [data-dev='1']"), ("wait", 1500),
                 ("js", "window.__mid = { dev: document.querySelector('#dev').innerText }"),
                 ("click", "#devBtn"), ("wait", 300), menu, ("click", "#devMenu [data-dev='off']"), ("wait", 1800)],
                lambda r: [("MicArray-3F2A" in r["menu"].split("||")[1] and "Gerät" in r["menu"].split("||")[1], "Menü zeigt die Geräte nicht: " + r["menu"]),
                           (r["mid"].get("dev") == "MicArray-BEEF", f"nach dem Wechsel: {r['mid']}"), ("> second @info" in r["log"], "zweites Gerät nicht gefragt"),
                           ("MicArray-BEEF" in r["menu"].split("||")[2] and "MicArray-3F2A" in r["menu"].split("||")[2], "Namen nicht gemerkt: " + r["menu"]),
                           (not r["connected"], "nach Trennen wieder verbunden")], **extra)
        await scenario(b, "zuletzt_benutztes_geraet_zuerst", two, [("wait", 1500)],
            lambda r: [(r["dev"] == "MicArray-BEEF", f"verbunden mit {r['dev']!r} statt dem zuletzt benutzten")],
            init="localStorage.setItem('micarray.last', '6790:21971:')")
        # ---------- Firmware antwortet nicht gleich: weiter fragen, Konsole erreichbar, Neustart ----------
        mid = ("js", "window.__mid = { banner: document.querySelector('#connBanner').innerText, diagDis: document.querySelector('nav button[data-t=diag]').classList.contains('dis'), "
                     "setDis: document.querySelector('nav button[data-t=settings]').classList.contains('dis'), navOff: document.querySelector('#tabs').classList.contains('off') }")
        await scenario(b, "firmware_startet_spaet", {"ids": COM, "fw": "2.4.1", "elf": "aaaaaaaaa", "lateMs": 4500},
            [("click", "#serBtn"), ("wait", 3200), mid, ("click", "nav button[data-t=diag]"), ("wait", 4000)],
            lambda r: [(not r["mid"]["navOff"] and not r["mid"]["diagDis"] and r["mid"]["setDis"], f"ohne Antwort: Diagnose nicht erreichbar {r['mid']}"),
                       ("startet" in r["mid"]["banner"], "Hinweis zeigt nicht, was ankommt: " + r["mid"]["banner"]),
                       ("2.4.1" in r["fwRows"], "nach dem Start nicht verbunden: " + r["fwRows"]), (not r["banner"], "Warnung bleibt stehen: " + r["banner"]),
                       (not [l for l in r["log"] if l.startswith("signals")], "Steuerleitungen an der COM-Buchse bewegt: " + str([l for l in r["log"] if l.startswith("signals")]))])
        await scenario(b, "flash_modus_erkennen_neu_starten", {"ids": COM, "fw": "2.4.1", "elf": "aaaaaaaaa", "mode": "rom"},
            [("click", "#serBtn"), ("wait", 3500), mid, ("click", "#connBanner [data-reset]"), ("wait", 4500)],
            lambda r: [("Flash-Modus" in r["mid"]["banner"], "Flash-Modus nicht erkannt: " + r["mid"]["banner"]),
                       ("RESET normal" in r["log"], "Neustart-Knopf startet nicht normal neu"), ("2.4.1" in r["fwRows"], "nach dem Neustart nicht verbunden: " + r["fwRows"])])
        await scenario(b, "handy_flash_modus_neu_starten", {"transport": "usb", "ids": ESP, "fw": "2.4.1", "elf": "aaaaaaaaa", "mode": "rom"},
            [("click", "#serBtn"), ("wait", 3500), ("click", "#connBanner [data-reset]"), ("wait", 4500)],
            lambda r: [("RESET normal" in r["log"], "Neustart über WebUSB geht nicht"), ("2.4.1" in r["fwRows"], "nach dem Neustart nicht verbunden")], **A)
        await scenario(b, "nach_installieren_spaet_antworten", {"ids": COM, "fw": "2.4.0", "elf": "bbbbbbbbb", "newFw": "2.4.1", "newElf": "d27002980", "lateAfterFlash": 6000},
            [("click", "#serBtn"), ("wait", 900), ("click", "#instBtn"), ("wait", 11000)],
            lambda r: [("✓" in r["check"], "nach spätem Start nicht geprüft: " + r["check"]), (r["picks"] == 1, f"Port-Auswahl {r['picks']}x"),
                       (r["log"].count("open main") <= 3, f"Port {r['log'].count('open main')}x geöffnet – zu und wieder auf statt weiter fragen")])
        await scenario(b, "iphone_ohne_usb", {}, [], lambda r: [("iPhone" in r["serHint"], "kein Hinweis fürs iPhone"), (r["serDisabled"], "Knopf nicht gesperrt")],
            ua=IPHONE_UA, mobile=True, init="delete Navigator.prototype.serial; delete Navigator.prototype.usb;")
        # ---------- ab Firmware 2.5: Pegel 4×/s, Lokalisierung, Kurzaufnahmen, Einrichtungs-WLAN, Gerätemenü ----------
        import random, math, base64, re
        sys.path.insert(0, os.path.join(HERE, "..", "hostsim")); import ima
        rnd = random.Random(7)
        sig = [[int(6000 * math.sin(2 * math.pi * (250 + 130 * c) * i / 16000) + rnd.randint(-400, 400)) for i in range(16000)] for c in range(4)]
        clip = ima.encode(sig); _, nfr, ref = ima.decode(clip)          # Bezug: unabhängiger Dekoder in Python
        chk = sum(ref[c][i] * ((i % 97) + 1) * (c + 1) for c in range(4) for i in range(nfr))
        v25 = {"ids": ESP, "fw": "2.5.0", "elf": "c0ffee123", "granted": True, "diag": diag_blocked,
               "lvl": {"rms": [-40, -42, -38, -45], "dir": {"deg": 120, "conf": 0.9}},
               "clips": {"clip_0001.ima": base64.b64encode(clip).decode(), "clip_0002.ima": base64.b64encode(clip[:60 + 2 * 2048]).decode()}}
        mid = lambda js: ("js", "window.__mid = Object.assign(window.__mid || {}, " + js + ")")
        # Pegel 4×/s auch auf der Status-Seite (Rückmeldung 15.12.: Pegel dort zu träge), nicht in Einstellungen/System
        await scenario(b, "pegel_4x_pro_sekunde", v25,
            [("wait", 1200), mid("{ n0: window.__lvlN, d0: window.__log.filter(l => l.includes('@diag')).length, st: document.querySelector('#lvl').innerText, pk: document.querySelector('#lvlPk').style.left }"),
             ("click", "nav button[data-t=diag]"), ("wait", 2000),
             mid("{ n1: window.__lvlN, d1: window.__log.filter(l => l.includes('@diag')).length, lv: document.querySelector('#mics .mic[data-n=\"3\"] .lv').innerText, rate: document.querySelector('#micRate').innerText }"),
             ("click", "nav button[data-t=settings]"), ("wait", 400), mid("{ n2: window.__lvlN }"), ("wait", 1500), mid("{ n3: window.__lvlN }"),
             ("click", "nav button[data-t=status]"), ("wait", 1000), mid("{ n4: window.__lvlN }")],
            lambda r: [(r["mid"]["n0"] >= 2, f"Status-Seite fragt den Pegel nicht 4×/s ab ({r['mid']['n0']}x in 1,2 s)"),
                       (any(v in r["mid"]["st"] for v in ("-37", "-38", "-39")), "Status zeigt nicht den schnellen Pegel (lautestes Mic): " + r["mid"]["st"]),
                       (r["mid"]["pk"] not in ("", "0%"), "kein Spitzen-Strich am Pegel: " + r["mid"]["pk"]),
                       (6 <= r["mid"]["n1"] - r["mid"]["n0"] <= 10, f"{r['mid']['n1'] - r['mid']['n0']} Pegel in 2 s statt ~8"),
                       (r["mid"]["d1"] - r["mid"]["d0"] <= 2, f"ganze Diagnose {r['mid']['d1'] - r['mid']['d0']}x in 2 s – sollte nur alle 2 s kommen"),
                       ("-38" in r["mid"]["lv"] or "-37" in r["mid"]["lv"] or "-39" in r["mid"]["lv"], "Mic 3 zeigt nicht den schnellen Pegel: " + r["mid"]["lv"]),
                       ("4×" in r["mid"]["rate"], "kein Hinweis auf 4×/s"), (r["mid"]["n3"] == r["mid"]["n2"], "Pegel werden in den Einstellungen weiter abgefragt"),
                       (r["mid"]["n4"] - r["mid"]["n3"] >= 2, "zurück auf Status: Pegel wird nicht mehr abgefragt")])
        # Abgelehnter Klatscher: der Grund steht unter dem Hinweis „Wartet auf den Kalibrier-Klatscher“ (ab 2.6.1: cal.why)
        calw = dict(status, rec=True, cal=dict(status["cal"], on=True, waiting=True, why="kein sauberer Klatscher", rejects=2))
        await scenario(b, "klatscher_abgelehnt_grund", dict(v25, fw="2.6.1", replies={"status": calw}),
            [("wait", 1500), mid("{ h: document.querySelector('#calHint').innerText, hid: document.querySelector('#calHint').classList.contains('hide') }")],
            lambda r: [(not r["mid"]["hid"], "Hinweis auf den Klatscher fehlt"), ("kein sauberer Klatscher" in r["mid"]["h"], "Grund der Ablehnung fehlt: " + r["mid"]["h"])])
        await scenario(b, "alte_firmware_ohne_neue_teile", dict(v25, fw="2.4.4", lvl=None, clips=None),
            [("wait", 1200), ("click", "nav button[data-t=diag]"), ("wait", 1500), ("click", "nav button[data-t=system]"), ("wait", 300),
             mid("{ n: window.__lvlN, loc: !document.querySelector('nav button[data-t=loc]').classList.contains('hide'), clip: !document.querySelector('#clipCard').classList.contains('hide'), ap: document.querySelector('#apState').innerText }")],
            lambda r: [(r["mid"]["n"] == 0, f"@lvl an Firmware 2.4.4 geschickt ({r['mid']['n']}x)"), (not r["mid"]["loc"], "Reiter Lokalisierung bei 2.4.4"),
                       (not r["mid"]["clip"], "Kurzaufnahmen bei 2.4.4"), (r["mid"]["ap"] in ("Offen", "Geschlossen"), "Einrichtungs-WLAN ohne Zustand: " + r["mid"]["ap"])])
        await scenario(b, "lokalisierung_zeigt_richtung", dict(v25, transport="usb"),
            [("wait", 1500), ("click", "nav button[data-t=loc]"), ("wait", 1800), mid("{ a: window.__locShown, t1: document.querySelector('#locTxt').innerText }"),
             ("js", "window.__dir = null"), ("wait", 2800), mid("{ b: window.__locShown, t2: document.querySelector('#locTxt').innerText }"),
             ("js", "window.__dir = {deg: 300, conf: 0.8}"), ("wait", 1800), mid("{ c: window.__locShown }"),
             ("click", "nav button[data-t=system]"), ("wait", 300), mid("{ n0: window.__lvlN }"), ("wait", 1200), mid("{ n1: window.__lvlN }")],
            lambda r: [(r["mid"]["a"] is not None and abs(r["mid"]["a"] - 120) < 8, f"Strahl bei {r['mid']['a']} statt 120°"),
                       ("120°" in r["mid"]["t1"] and "Mic 2" in r["mid"]["t1"], "Text: " + r["mid"]["t1"]),
                       (r["mid"]["b"] is None, f"Strahl bleibt ohne Richtung stehen ({r['mid']['b']})"), ("Kein klares" in r["mid"]["t2"], "Text ohne Richtung: " + r["mid"]["t2"]),
                       (r["mid"]["c"] is not None and min(abs(r["mid"]["c"] - 300), 360 - abs(r["mid"]["c"] - 300)) < 8, f"Strahl dreht nicht auf 300° ({r['mid']['c']})"),
                       (r["mid"]["n1"] == r["mid"]["n0"], "Pegel werden nach dem Verlassen weiter abgefragt")], **A)
        clipinit = ("window.__blobs = []; const _o = URL.createObjectURL; URL.createObjectURL = b => (window.__blobs.push(b), _o.call(URL, b)); "
                    "window.__confirms = []; window.confirm = m => (window.__confirms.push(m), true); HTMLMediaElement.prototype.play = () => Promise.resolve();")
        wavjs = ("async () => { const b = window.__blobs.filter(x => x.size > 100000).pop(); if (!b) { window.__mid = {err: 'kein Download'}; return; } "
                 "const v = new DataView(await b.arrayBuffer()); const ch = v.getUint16(22, true), n = v.getUint32(40, true) / (2 * ch); let s = 0; "
                 "for (let i = 0; i < n; i++) for (let c = 0; c < ch; c++) s += v.getInt16(44 + (i * ch + c) * 2, true) * ((i % 97) + 1) * (c + 1); "
                 "window.__mid = { ch, rate: v.getUint32(24, true), n, s, gets: window.__clipgets, list: document.querySelector('#clipList').innerText, info: document.querySelector('#clipInfo').innerText }; }")
        for nm, extra in (("kurzaufnahme_laden_abspielen_loeschen", {}), ("handy_kurzaufnahme_laden", {"transport": "usb"})):
            await scenario(b, nm, dict(v25, **extra),
                [("wait", 1500), ("click", "nav button[data-t=files]"), ("wait", 400), ("click", '[data-cdl="clip_0001.ima"]'), ("wait", 2500), ("js", wavjs),
                 ("click", '[data-cplay="clip_0001.ima"]'), ("wait", 500), mid("{ play: !document.querySelector('#clipPlay').classList.contains('hide'), now: document.querySelector('#clipNow').innerText, gets2: window.__clipgets }"),
                 ("click", '[data-cplay="clip_0002.ima"]'), ("wait", 900), mid("{ now2: document.querySelector('#clipNow').innerText }"),
                 ("click", '[data-cdel="clip_0001.ima"]'), ("wait", 1500), mid("{ list2: document.querySelector('#clipList').innerText }")],
                lambda r: [(not r["mid"].get("err"), r["mid"].get("err", "")), (r["mid"].get("ch") == 4 and r["mid"].get("rate") == 16000, f"WAV: {r['mid'].get('ch')} Kanäle, {r['mid'].get('rate')} Hz"),
                           (r["mid"].get("n") == nfr, f"{r['mid'].get('n')} Frames statt {nfr}"), (r["mid"].get("s") == chk, "Samples weichen vom Python-Dekoder ab"),
                           (r["mid"].get("gets") == -(-len(clip) // 2048), f"{r['mid'].get('gets')} Stücke geladen statt {-(-len(clip) // 2048)}"),
                           ("clip_0001" in r["mid"].get("list", "") and "1,0 s" in r["mid"].get("list", ""), "Liste: " + r["mid"].get("list", "")),
                           ("2 Aufnahmen" in r["mid"].get("info", "") and "768 kB bleiben immer frei" in r["mid"].get("info", ""), "Info: " + r["mid"].get("info", "")),
                           (r["mid"].get("play") and "clip_0001" in r["mid"].get("now", ""), "Abspielen zeigt nichts"),
                           (r["mid"].get("gets2") == r["mid"].get("gets"), "zum Abspielen nochmal geladen statt aus dem Speicher"),
                           ("clip_0002" in r["mid"].get("now2", ""), "abgeschnittene Aufnahme nicht abspielbar"),
                           (len(r["confirms"]) == 1 and "clip_0001" not in r["mid"].get("list2", "") and "clip_0002" in r["mid"].get("list2", ""), "Löschen: " + r["mid"].get("list2", ""))],
                init=clipinit, **(A if extra else {}))
        apst = lambda **k: dict(status, setup=k.pop("setup"), ap="MicArray-3F2A", wifi=dict(status["wifi"], ssid="Heim"), **k)
        apjs = mid("{ st: document.querySelector('#apState').innerText, sub: document.querySelector('#apSub').innerText, sw: document.querySelector('#apSw').checked, "
                   "code: document.querySelector('#apCode').innerText, qr: !!document.querySelector('#apQr svg'), det: document.querySelector('#apCard details').open }")
        await scenario(b, "einrichtungs_wlan_offen_countdown", dict(v25, transport="usb", replies={"status": apst(setup=True, ap_info={"why": 3, "clients": 0, "closes_s": 283, "opens_s": -1})}),
            [("wait", 1200), ("click", "nav button[data-t=system]"), ("wait", 1300), apjs, ("click", "#apSw"), ("wait", 600)],
            lambda r: [(r["mid"]["st"] == "Offen" and r["mid"]["sw"], f"Zustand: {r['mid']['st']} / Schalter {r['mid']['sw']}"),
                       ("nach dem Einschalten" in r["mid"]["sub"] and re.search(r"schließt in 4:[34]\d", r["mid"]["sub"]), "Zeile: " + r["mid"]["sub"]),
                       (r["mid"]["code"] == "41815528" and r["mid"]["qr"], "Code/QR fehlen"), (not r["mid"]["det"], "Erklärung nicht eingeklappt"),
                       (any("@cmd setup_off" in l for l in r["log"]), "Schalter schickt kein setup_off")], **A)
        await scenario(b, "einrichtungs_wlan_zu_oeffnet_bald", dict(v25, replies={"status": apst(setup=False, ap_info={"why": 0, "clients": 0, "closes_s": -1, "opens_s": 42})}),
            [("wait", 1200), ("click", "nav button[data-t=system]"), ("wait", 1300), apjs, ("click", "#apSw"), ("wait", 600)],
            lambda r: [(r["mid"]["st"] == "Geschlossen" and not r["mid"]["sw"], f"Zustand: {r['mid']['st']}"),
                       (re.search(r"öffnet sich in 0:[34]\d", r["mid"]["sub"]) and "Heim" in r["mid"]["sub"], "Zeile: " + r["mid"]["sub"]),
                       (any("@cmd setup_on" in l for l in r["log"]), "Schalter schickt kein setup_on")])
        devjs = mid("{ btn: document.querySelector('#devBtn').innerText, dot: document.querySelector('#devDot').className }")
        menujs = mid("{ menu: document.querySelector('#devMenu').innerText }")
        await scenario(b, "geraete_knopf_details", v25, [("wait", 1500), devjs, ("click", "#devBtn"), ("wait", 300), menujs],
            lambda r: [("ESP-USB" in r["mid"]["btn"] and "2.5.0" in r["mid"]["btn"], "Knopf: " + r["mid"]["btn"]), ("ok" in r["mid"]["dot"], "Punkt nicht grün"),
                       (all(x in r["mid"]["menu"] for x in ("303A:1001", "Firmware", "c0ffee123", "COM3", "Letzte Antwort")), "Menü: " + r["mid"]["menu"])])
        await scenario(b, "handy_geraete_knopf_details", dict(v25, transport="usb", ids=COM, fw="2.4.4"), [("wait", 1500), devjs, ("click", "#devBtn"), ("wait", 300), menujs],
            lambda r: [("COM" in r["mid"]["btn"] and "2.4.4" in r["mid"]["btn"], "Knopf: " + r["mid"]["btn"]),
                       ("1A86:55D3" in r["mid"]["menu"] and "USB-Gerät" in r["mid"]["menu"] and "COM3" not in r["mid"]["menu"], "Menü: " + r["mid"]["menu"])], **A)
        # ---------- 2.6: Gerät vergessen (🗑 im Gerätemenü) ----------
        forget_init = "window.__confirms = []; window.confirm = m => (window.__confirms.push(m), true); localStorage.setItem('micarray.last', '6790:21971:')"
        for nm, extra in (("geraet_vergessen", {}), ("handy_geraet_vergessen", A)):
            await scenario(b, nm, dict(two, transport="usb") if extra else two,
                [("wait", 1500), ("click", "#devBtn"), ("wait", 300), menu, ("click", "#devMenu [data-forget='0']"), ("wait", 600),
                 mid("{ conn1: document.querySelector('#serialCard').classList.contains('hide'), dev1: document.querySelector('#dev').innerText }"),
                 ("click", "#devBtn"), ("wait", 300), menu, ("click", "#devMenu [data-forget='0']"), ("wait", 1200), ("click", "#devBtn"), ("wait", 300), menu,
                 mid("{ last: localStorage.getItem('micarray.last'), store: localStorage.getItem('micarray.devs') }")],
                lambda r: [("forget main" in r["log"], "erstes Gerät nicht vergessen: " + str(r["log"][-12:])),
                           (r["mid"]["conn1"] and r["mid"]["dev1"] == "MicArray-BEEF", f"Vergessen eines anderen Geräts trennt das verbundene: {r['mid']}"),
                           ("forget second" in r["log"] and not r["connected"], "verbundenes Gerät nicht vergessen/getrennt"),
                           ("MicArray" not in r["menu"].split("||")[3], "Menü zeigt vergessene Geräte: " + r["menu"]),
                           (r["mid"]["last"] is None and "BEEF" not in (r["mid"]["store"] or ""), f"gemerkter Name bleibt: {r['mid']}"),
                           (len(r["confirms"]) == 2, f"{len(r['confirms'])} Rückfragen statt 2")],
                init=forget_init, **extra)
        await scenario(b, "geraet_vergessen_alter_browser", dict(two, noForget=True), [("wait", 1500), ("click", "#devBtn"), ("wait", 300),
             mid("{ n: document.querySelectorAll('#devMenu [data-forget]').length, rows: document.querySelectorAll('#devMenu [data-dev]').length }")],
            lambda r: [(r["mid"]["n"] == 0 and r["mid"]["rows"] >= 2, f"🗑 ohne forget(): {r['mid']}")])
        # ---------- 2.6: Schalter überall, abhängige Einstellungen nur, solange ihr Schalter an ist ----------
        v26set = dict(settings, ble=0, ws_enable=False, ws_url="", onboard_led=False, touch=0, idle_min=0, sd=True, cal=True, rec_on_usb=False, wifi_on=True, wifi_ssid="Heim")
        swjs = mid("{ nosw: [...document.querySelectorAll('#form input[type=checkbox]')].filter(e => !e.classList.contains('swi') || e.getAttribute('role') !== 'switch').map(e => e.name || e.id), "
                   "sel: document.querySelectorAll('#form select').length, "
                   "vis: ['ws_url', 'onboard_bright', 'touch', 'idle_min'].filter(n => document.querySelector('[name=' + n + ']').offsetParent) }")
        await scenario(b, "schalter_ueberall", dict(v25, fw="2.6.0", transport="usb", replies={"settings": v26set}),
            [("wait", 1200), ("click", "nav button[data-t=settings]"), ("wait", 400), swjs, ("js", "window.__mid0 = window.__mid; window.__mid = {}"),
             ("click", "input[name=ws_enable]"), ("click", "input[name=onboard_led]"), ("wait", 300), swjs,
             ("js", "window.__mid = { a: window.__mid0, b: window.__mid }")],
            lambda r: [(not r["mid"]["a"]["nosw"] and r["mid"]["a"]["sel"] == 0, f"nicht alles Schalter: {r['mid']['a']}"),
                       (r["mid"]["a"]["vis"] == [], f"bei ausgeschaltetem Schalter sichtbar: {r['mid']['a']['vis']}"),
                       (r["mid"]["b"]["vis"] == ["ws_url", "onboard_bright"], f"nach dem Einschalten sichtbar: {r['mid']['b']['vis']}"),
                       (sets(r) == ['> main @set ws_enable=1', '> main @set onboard_led=1'], "gesendet: " + str(sets(r)))], **A)
        slide = lambda n, v: ("js", f"const r = document.querySelector('input[name={n}]'); r.value = {v}; r.dispatchEvent(new Event('input', {{bubbles:true}})); r.dispatchEvent(new Event('change', {{bubbles:true}}))")
        await scenario(b, "schalter_mit_regler", dict(v25, fw="2.6.0", replies={"settings": v26set}),
            [("wait", 1200), ("click", "nav button[data-t=settings]"), ("wait", 400),
             mid("{ t0: document.querySelector('#touchSw').checked, i0: document.querySelector('#idleSw').checked }"),
             ("click", "#touchSw"), ("wait", 200), mid("{ tv: !!document.querySelector('input[name=touch]').offsetParent, tval: document.querySelector('input[name=touch]').value }"),
             slide("touch", 7), ("wait", 200), ("click", "#touchSw"), ("wait", 200), mid("{ th: !document.querySelector('input[name=touch]').offsetParent }"),
             ("click", "#touchSw"), ("wait", 200), ("click", "#idleSw"), ("wait", 200), mid("{ iv: document.querySelector('#idleV').innerText }")],
            lambda r: [(r["mid"]["t0"] is False and r["mid"]["i0"] is False, f"0 = aus nicht als Schalter aus: {r['mid']}"),
                       (r["mid"]["tv"] and r["mid"]["tval"] == "3", f"Regler nach dem Einschalten: {r['mid']}"), (r["mid"]["th"], "Regler bleibt beim Ausschalten sichtbar"),
                       (sets(r) == ['> main @set touch=3', '> main @set touch=7', '> main @set touch=0', '> main @set touch=7', '> main @set idle_min=5'], "gesendet: " + str(sets(r))),
                       (r["mid"]["iv"] == "5 min", "Wert: " + r["mid"]["iv"])])
        # ---------- 2.6: WLAN-Karte zeigt die Verbindung; Schalter „Mit WLAN verbinden“ ----------
        wst = lambda f: json.load(open(os.path.join(SAMPLES, f)))
        wjs = mid("{ st: document.querySelector('#wifiState').innerText, row: !document.querySelector('#wifiOnRow').classList.contains('hide'), "
                  "creds: !document.querySelector('#wifiCreds').classList.contains('hide'), net: document.querySelector('#sNet').innerText }")
        for nm, f, want in (("wlan_karte_verbunden", "status_wlan_verbunden.json", ["Verbunden", "Fox \"Büro\"", "−58 dBm (gut)", "Kanal 6", "seit ", "10.0.0.23"]),
                            ("wlan_karte_passwort_falsch", "status_wlan_passwort.json", ["Fehler", "„Heim“: Passwort falsch?", " Versuche"]),
                            ("wlan_karte_netz_weg", "status_wlan_weg.json", ["Sucht", "„Heim“", "getrennt seit ", "Netz nicht gefunden"])):
            await scenario(b, nm, dict(v25, fw="2.6.0", transport="usb", replies={"settings": v26set, "status": wst(f)}),
                [("wait", 1200), ("click", "nav button[data-t=settings]"), ("wait", 400), wjs],
                lambda r, want=want: [(all(w in r["mid"]["st"] for w in want), "Zeile: " + r["mid"]["st"]), (r["mid"]["row"] and r["mid"]["creds"], f"Schalter/Felder: {r['mid']}")], **A)
        await scenario(b, "wlan_ausschalten", dict(v25, fw="2.6.0", replies={"settings": v26set, "status": dict(wst("status_wlan_verbunden.json"), wifi=dict(wst("status_wlan_verbunden.json")["wifi"], on=False, up=False))}),
            [("wait", 1200), ("click", "nav button[data-t=settings]"), ("wait", 400), ("click", "input[name=wifi_on]"), ("wait", 300), wjs],
            lambda r: [(sets(r) == ['> main @set wifi_on=0'], "gesendet: " + str(sets(r))), (not r["mid"]["creds"], "Netz/Passwort bleiben sichtbar"),
                       (r["mid"]["st"].startswith("Aus") and "bleiben gespeichert" in r["mid"]["st"], "Zeile: " + r["mid"]["st"]), ("aus" in r["mid"]["net"], "Status-Seite: " + r["mid"]["net"])])
        await scenario(b, "wlan_karte_firmware_25", dict(v25, replies={"status": dict(status, wifi={"up": True, "ssid": "Heim", "rssi": -71, "ip": "10.0.0.9", "host": "x.local"})}),
            [("wait", 1200), ("click", "nav button[data-t=settings]"), ("wait", 400), wjs],
            lambda r: [(r["mid"]["st"].startswith("Verbunden") and "−71 dBm (schwach)" in r["mid"]["st"] and "seit" not in r["mid"]["st"], "Zeile: " + r["mid"]["st"]),
                       (not r["mid"]["row"] and r["mid"]["creds"], f"2.5 kennt den Schalter nicht: {r['mid']}")])
        # ---------- 2.6: Aufnahmen im Gerät in Teilen – gruppiert, zusammengesetzt geladen, gemeinsam gelöscht ----------
        sig2 = [[int(5000 * math.sin(2 * math.pi * (400 + 90 * c) * i / 16000)) for i in range(8000)] for c in range(4)]
        clip2 = ima.encode(sig2); _, nfr2, ref2 = ima.decode(clip2)
        chk2 = sum((ref[c] + ref2[c])[i] * ((i % 97) + 1) * (c + 1) for c in range(4) for i in range(nfr + nfr2))
        v26c = dict(v25, fw="2.6.0", clips={"clip_0003.ima": base64.b64encode(clip).decode(), "clip_0004.ima": base64.b64encode(clip2).decode(),
                                            "clip_0005.ima": base64.b64encode(clip2).decode()},
                    clipMeta={"clip_0003.ima": {"rec": 3, "part": 2, "secs": 30.0}, "clip_0004.ima": {"rec": 3, "part": 3, "secs": 30.0}, "clip_0005.ima": {"rec": 0, "part": 1, "secs": 15.0}},
                    clipsRec=7)
        recjs = mid("{ dest: document.querySelector('#recDest').innerText, back: document.querySelector('#clipBack').disabled, "
                    "tab: !document.querySelector('nav button[data-t=files]').classList.contains('hide'), status: !!document.querySelector('#t-status #clipCard') }")
        for nm, extra in (("aufnahmen_teile_gruppiert", {}), ("handy_aufnahmen_teile", A)):
            await scenario(b, nm, dict(v26c, transport="usb") if extra else v26c,
                [("wait", 1500), recjs, ("click", "nav button[data-t=files]"), ("wait", 900),
                 mid("{ list: document.querySelector('#clipList').innerText, info: document.querySelector('#clipInfo').innerText, old: !document.querySelector('#clipOld').classList.contains('hide'), "
                     "rows: document.querySelectorAll('#clipList [data-cdl]').length }"),
                 ("click", '[data-cdl="rec3"]'), ("wait", 3500), ("js", wavjs.replace("window.__mid = {", "window.__mid = { ...window.__mid,")),
                 ("click", '[data-cdel="rec3"]'), ("wait", 1500), mid("{ list2: document.querySelector('#clipList').innerText }")],
                lambda r: [(r["mid"]["tab"] and not r["mid"]["status"], "Reiter Aufnahmen fehlt oder Karte noch auf der Status-Seite"),
                           ("Gerät" in r["mid"]["dest"] and "Speichert in" in r["mid"]["dest"], "Ziele: " + r["mid"]["dest"]),
                           (r["mid"]["rows"] == 2 and "Aufnahme 3" in r["mid"]["list"] and "2 Teile" in r["mid"]["list"] and "0:60" not in r["mid"]["list"] and "1:00 min" in r["mid"]["list"],
                            "Liste: " + r["mid"]["list"]),
                           ("Anfang überschrieben" in r["mid"]["list"] and "Aufnahme 7" in r["mid"]["list"] and "läuft" in r["mid"]["list"], "Kennzeichen: " + r["mid"]["list"]),
                           ("2 Aufnahmen" in r["mid"]["info"] and "Teilen zu 30 s" in r["mid"]["info"], "Info: " + r["mid"]["info"]), (not r["mid"]["old"], "alter Aufnehmen-Knopf bei 2.6"),
                           (r["mid"].get("n") == nfr + nfr2 and r["mid"].get("s") == chk2, f"Teile nicht richtig zusammengesetzt: {r['mid'].get('n')} Frames statt {nfr + nfr2}"),
                           (len([l for l in r["log"] if "@clipdel" in l]) == 2 and "2 Teile" in "".join(r["confirms"]), "Löschen: " + str([l for l in r["log"] if "@clipdel" in l])),
                           ("Aufnahme 3" not in r["mid"]["list2"] and "clip_0005" in r["mid"]["list2"], "nach dem Löschen: " + r["mid"]["list2"])],
                init=clipinit, **extra)
        await scenario(b, "letzte_15s_waehrend_aufnahme_gesperrt", dict(v26c, replies={"status": dict(status, rec=True, cloud=True, skip_s=12.34)}),
            [("wait", 1500), recjs, mid("{ hint: document.querySelector('#stHint').innerText }")],
            lambda r: [(r["mid"]["back"], "„Letzte 15 s“ während der Aufnahme nicht gesperrt"), ("Lücken (12,3 s)" in r["mid"]["hint"], "Lücken nicht gemeldet: " + r["mid"]["hint"]),
                                                (r["mid"]["dest"].replace("\n", " ").startswith("Speichert in: Gerät · Server"), "Ziele: " + r["mid"]["dest"])])
        # ---------- Versionsauswahl und Changelog (firmware/versions.json, gebaut von tools/fw_archive.py) ----------
        sys.path.insert(0, os.path.join(FW, "tools")); import fw_archive
        clog = fw_archive.changelog()
        vjson = json.dumps({"latest": "2.5.0", "changelog": clog, "versions": [
            {"version": "2.5.0", "build": "abc1234", "date": "2026-12-15", "elf": "aaa111bbb", "size": 4096,
             "manifest": "firmware/v/2.5.0/manifest.json?v=abc1234", "bin": "firmware/v/2.5.0/MicArray.ino.bin?v=abc1234"},
            {"version": "2.4.4", "build": "076d68f", "date": "2026-12-11", "elf": "c4d786795", "size": 4096,
             "manifest": "firmware/v/2.4.4/manifest.json?v=076d68f", "bin": "firmware/v/2.4.4/MicArray.ino.bin?v=076d68f"}]})
        await scenario(b, "versionsauswahl_aeltere_installieren", {"ids": ESP, "fw": "2.5.0", "elf": "aaa111bbb", "newFw": "2.4.4", "newElf": "c4d786795"},
            [("click", "#serBtn"), ("wait", 1200), mid("{ opts: [...document.querySelectorAll('#fwSel option')].map(o => o.text), log: document.querySelector('#fwLog').innerText, "
                                                         "logHidden: document.querySelector('#fwLog').classList.contains('hide') }"),
             ("js", "document.querySelector('#fwLog').open = true"), mid("{ log: document.querySelector('#fwLog').innerText }"),
             ("select", "#fwSel", "1"), ("wait", 200), mid("{ old: document.querySelector('#fwOld').innerText, rows: document.querySelector('#fwRows').innerText }"),
             ("click", "#instBtn"), ("wait", 4500)],
            lambda r: [(len(r["mid"]["opts"]) == 2 and "neueste" in r["mid"]["opts"][0] and "15.12.2026" in r["mid"]["opts"][0], f"Auswahl: {r['mid']['opts']}"),
                       (not r["mid"]["logHidden"] and "läuft jetzt" in r["mid"]["log"] and "Kurzaufnahmen" in r["mid"]["log"] and "2.4.3" in r["mid"]["log"], "Changelog: " + r["mid"]["log"][:200]),
                       ("Älter als" in r["mid"]["old"], "keine Warnung bei älterer Version: " + r["mid"]["old"]), ("2.4.4 (076d68f)" in r["mid"]["rows"], "Zeile 'Hier zum Installieren': " + r["mid"]["rows"]),
                       (any("EWT manifest firmware/v/2.4.4/manifest.json?v=076d68f" in l for l in r["log"]), "Installer bekam nicht das Manifest der gewählten Version"),
                       ("✓" in r["check"], "nach dem Installieren nicht als gewählte Version geprüft: " + r["check"])],
            files={"**/firmware/versions.json": vjson})
        await scenario(b, "ohne_versionsliste_keine_auswahl", {"ids": ESP, "fw": "2.5.0", "elf": "aaa111bbb"}, [("click", "#serBtn"), ("wait", 1200),
             mid("{ pick: !document.querySelector('#fwPick').classList.contains('hide') }")],
            lambda r: [(not r["mid"]["pick"], "Auswahl ohne versions.json sichtbar")])
        # Gerät (WLAN): Firmware aus dem Internet laden und hochladen; nach dem Neustart prüfen
        binbody = bytes([0xE9]) + bytes(range(256)) * 15 + bytes(255)
        for nm, fwv, after in (("geraeteseite_update_aus_dem_internet", "2.4.4", None), ("geraeteseite_update_geprueft", "2.5.0", "aaa111bbb")):
            ctx = await b.new_context(viewport={"width": 412, "height": 915}, is_mobile=True, has_touch=True); pg = await ctx.new_page(); seen = []; errs = []
            pg.on("pageerror", lambda e: errs.append(str(e)))
            await ctx.add_init_script("window.confirm = () => true; window.__toasts = []; " +
                                      (f"sessionStorage.setItem('micarray.ota', JSON.stringify({{fw: '2.5.0', elf: '{after}'}}));" if after else ""))
            async def api(route, *_, fwv=fwv, after=after):
                rq = route.request; path = rq.url.split("/", 3)[-1].split("?")[0]
                seen.append((rq.method, path, rq.headers.get("x-micarray"), len(rq.post_data_buffer or b"")))
                inf = dict(info, fw=fwv, elf=after or "c4d786795")
                body = {"api/info": inf, "api/status": dict(status, fw=fwv), "api/settings": dict(settings, ble=0)}.get(path, {"ok": True, "msg": "ok"})
                await route.fulfill(status=200, content_type="application/json", body=json.dumps(body))
            await pg.route("**/api/**", api); await pg.route("**/update", api)
            await pg.route("https://protofox.at/micarray/firmware/versions.json", lambda r: r.fulfill(status=200, content_type="application/json", body=vjson, headers={"Access-Control-Allow-Origin": "*"}))
            await pg.route("https://protofox.at/micarray/firmware/v/**", lambda r: r.fulfill(status=200, content_type="application/octet-stream", body=binbody, headers={"Access-Control-Allow-Origin": "*"}))
            await pg.goto(URL + "?http"); await pg.wait_for_timeout(900)
            toast0 = await pg.evaluate("document.querySelector('#toast').innerText")
            await pg.click("nav button[data-t=system]"); await pg.wait_for_timeout(900)
            txt = await pg.evaluate("document.querySelector('#otaNetTxt').innerText + ' | ' + document.querySelector('#otaNetBtn').innerText")
            problems = [f"Seitenfehler: {e}" for e in errs]
            if after:
                if "Update geprüft" not in toast0: problems.append("nach dem Neustart nicht geprüft: " + toast0)
                if "aktuell" not in txt: problems.append("aktuelles Gerät: " + txt)
            else:
                if "Neue Firmware 2.5.0" not in txt or "2.5.0 installieren" not in txt: problems.append("Angebot: " + txt)
                await pg.click("#otaNetBtn"); await pg.wait_for_timeout(1500)
                ups = [x for x in seen if x[1] == "update"]
                if not ups or ups[0][2] != "1" or ups[0][3] < len(binbody): problems.append(f"Upload: {ups}")
                st = await pg.evaluate("sessionStorage.getItem('micarray.ota')")
                if not st or "aaa111bbb" not in st: problems.append("Prüfung nach dem Neustart nicht vorgemerkt: " + str(st))
            wide = await pg.evaluate("document.documentElement.scrollWidth - document.documentElement.clientWidth")
            if wide > 0: problems.append(f"Seite breiter als das Handy ({wide} px)")
            await pg.screenshot(path=os.path.join(tempfile.gettempdir(), f"webserial_{nm}.png"), full_page=True)
            print(("ok    " if not problems else "FEHLER ") + nm)
            for m in problems: print("       -", m)
            if problems: fails.append(nm)
            await ctx.close()
        # ---------- Seite auf dem Gerät (WLAN): ändernde Anfragen tragen X-MicArray (Schutz vor fremden Seiten) ----------
        ctx = await b.new_context(viewport={"width": 820, "height": 1400}); pg = await ctx.new_page(); seen = []; errs = []
        pg.on("pageerror", lambda e: errs.append(str(e)))
        async def api(route):
            rq = route.request; path = rq.url.split("/", 3)[-1].split("?")[0]
            seen.append((rq.method, path, rq.headers.get("x-micarray")))
            body = {"api/info": info, "api/status": status, "api/settings": dict(settings, ble=0)}.get(path, {"ok": True, "msg": "ok"})
            await route.fulfill(status=200, content_type="application/json", body=json.dumps(body))
        await pg.route("**/api/**", api); await pg.route("**/update", api)
        await pg.goto(URL + "?http"); await pg.wait_for_timeout(700)
        await pg.evaluate("async () => { await API.cmd('identify'); await API.save(new URLSearchParams({name: 'x'})); await API.del('a.wav'); }")
        await pg.evaluate("() => { const f = new File([new Uint8Array(8)], 'fw.bin'); const dt = new DataTransfer(); dt.items.add(f); "
                          "const i = document.querySelector('#fwFile'); i.files = dt.files; upload(); }")
        await pg.wait_for_timeout(600)
        posts = [x for x in seen if x[0] == "POST"]; gets = [x for x in seen if x[0] == "GET"]
        problems = [f"Seitenfehler: {e}" for e in errs]
        if sorted(p[1] for p in posts) != ["api/cmd", "api/del", "api/settings", "update"]: problems.append(f"POSTs: {posts}")
        if any(p[2] != "1" for p in posts): problems.append(f"POST ohne X-MicArray: {[p for p in posts if p[2] != '1']}")
        if not gets: problems.append("keine GET-Anfragen")
        print(("ok    " if not problems else "FEHLER ") + "geraeteseite_sendet_x_micarray")
        for m in problems: print("       -", m)
        if problems: fails.append("geraeteseite_sendet_x_micarray")
        await ctx.close()
        # ---------- gegen das echte ESP Web Tools: bekommt der Installer unser Gerät? ----------
        try:
            dist, ver = real_ewt(); print(f"       (echtes ESP Web Tools {ver})")
            await scenario(b, "echter_installer_handy", {"transport": "usb", "ids": ESP, "fw": "2.2.1", "elf": ""},
                [("click", "#serBtn"), ("wait", 900), ("click", "#instBtn"), ("wait", 2500)],
                lambda r: [(r["picks"] == 1, f"Geräte-Auswahl {r['picks']}x statt 1x"), ("BLUETOOTH-PICKER" not in r["log"], "Bluetooth-Auswahl"),
                           (r["log"].count("usb open main") >= 2, "echter Installer hat das Gerät nicht geöffnet")], real=True, **A)
            await scenario(b, "echter_installer_computer", {"ids": COM, "fw": "2.2.1", "elf": ""},
                [("click", "#serBtn"), ("wait", 900), ("click", "#instBtn"), ("wait", 2500)],
                lambda r: [(r["picks"] == 1, f"Port-Auswahl {r['picks']}x statt 1x"), (r["log"].count("open main") >= 2, "echter Installer hat den Port nicht geöffnet")], real=True)
        except OSError as e:
            print(f"       (echtes ESP Web Tools nicht ladbar: {e} – übersprungen)")
        await b.close()
    print(f"\n{len(fails)} Fehler"); sys.exit(1 if fails else 0)
asyncio.run(main())
