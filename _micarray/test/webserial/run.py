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

async def scenario(b, name, fake, steps, expect, ua=None, mobile=False, real=False, init=None):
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
            [("wait", 900), ("click", "nav button[data-t=settings]"), ("wait", 400), ("select", "select[name=ble]", "0"), ("wait", 300),
             ("js", "window.__bleVal = document.querySelector('select[name=ble]').value")],
            lambda r: [(not sets(r), "trotz Abbrechen gesendet: " + str(sets(r))), (r["bleVal"] == "1", f"Auswahl nicht zurückgesetzt: {r['bleVal']!r}")])
        # ---------- Bluetooth ab 2.4.3: aus (0) / an (2), Einschalten nur nach der Speicher-Warnung ----------
        opts = ("js", "window.__mid = { opts: [...document.querySelector('select[name=ble]').options].map(o => o.value + '=' + o.text).join(' | '), "
                      "val: document.querySelector('select[name=ble]').value }")
        new_fw = {"ids": ESP, "fw": "2.4.3", "elf": "ccccccccc", "granted": True, "replies": {"settings": dict(settings, ble=0)}}
        await scenario(b, "bluetooth_einschalten_warnt", new_fw,
            [("wait", 900), ("click", "nav button[data-t=settings]"), ("wait", 400), opts, ("select", "select[name=ble]", "2"), ("wait", 300)],
            lambda r: [(r["mid"]["opts"].startswith("0=aus") and "2=an" in r["mid"]["opts"] and "1=" not in r["mid"]["opts"], "Auswahl falsch: " + r["mid"]["opts"]),
                       (r["mid"]["val"] == "0", f"ab Werk nicht aus: {r['mid']['val']!r}"),
                       (sets(r) == ['> main @set ble=2'], "gesendet wurde: " + str(sets(r))),
                       ("Arbeitsspeicher" in "".join(r.get("confirms", [])), "keine Warnung vor dem Einschalten: " + str(r.get("confirms")))],
            init="window.__confirms = []; window.confirm = m => (window.__confirms.push(m), true)")
        await scenario(b, "bluetooth_automatisch_alt", dict(new_fw, fw="2.4.2", replies={"settings": dict(settings, ble=1)}),
            [("wait", 900), ("click", "nav button[data-t=settings]"), ("wait", 400), opts],
            lambda r: [("1=automatisch" in r["mid"]["opts"] and r["mid"]["val"] == "1", "'automatisch' der Firmware 2.4.2 nicht angezeigt: " + str(r["mid"]))])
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
