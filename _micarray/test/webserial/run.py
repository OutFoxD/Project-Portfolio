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

async def scenario(b, name, fake, steps, expect):
    fake = dict(fake); fake.setdefault("replies", {})
    fake["replies"].update({"info": info, "status": status, "settings": settings})
    if "diag" in fake: fake["replies"]["diag"] = fake.pop("diag")
    ctx = await b.new_context(viewport={"width": 820, "height": 1400})
    await ctx.route("https://unpkg.com/**", lambda r: r.fulfill(path=os.path.join(HERE, "fake_ewt.js"), content_type="text/javascript"))
    await ctx.add_init_script("window.__FAKE=" + json.dumps(fake) + ";")
    await ctx.add_init_script(path=os.path.join(HERE, "fake_port.js"))
    pg = await ctx.new_page(); errs = []
    pg.on("pageerror", lambda e: errs.append(str(e)))
    await pg.goto(URL); await pg.wait_for_timeout(500)
    for s in steps:
        if s[0] == "click": await pg.click(s[1])
        elif s[0] == "wait": await pg.wait_for_timeout(s[1])
    shot = os.path.join(tempfile.gettempdir(), f"webserial_{name}.png")
    await pg.screenshot(path=shot, full_page=True)
    res = await pg.evaluate("""() => ({ check: document.querySelector('#fwCheck').innerText, checkCls: document.querySelector('#fwCheck').className,
        fwRows: document.querySelector('#fwRows').innerText, picks: window.__picks, log: window.__log, inst: document.querySelector('#instBtn').innerText,
        safe: document.querySelector('#safeBanner').classList.contains('hide') ? '' : document.querySelector('#safeBanner').innerText,
        mods: document.querySelector('#mods') ? document.querySelector('#mods').innerText : '',
        guardBtn: !document.querySelector('#guardBtn').classList.contains('hide') })""")
    await ctx.close()
    problems = [f"Seitenfehler: {e}" for e in errs] + [m for ok, m in expect(res) if not ok]
    print(("ok    " if not problems else "FEHLER ") + name + f"  ({shot})")
    for p in problems: print("       -", p)
    if problems: print("       Protokoll:", res["log"][-14:], "\n       Banner:", res["check"]); fails.append(name)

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
        await scenario(b, "tinyusb_flashport_bekannt", {"ids": TINY, "fw": "2.2.1", "elf": "", "newFw": "2.3", "newElf": "d27002980", "afterIds": True, "romGranted": True, "granted": True},
            conn_install, lambda r: [(r["picks"] == 1, f"Port-Auswahl {r['picks']}x statt 1x"), ("✓" in r["check"], "nicht geprüft")])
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
        await b.close()
    print(f"\n{len(fails)} Fehler"); sys.exit(1 if fails else 0)
asyncio.run(main())
