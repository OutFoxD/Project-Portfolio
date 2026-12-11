#!/usr/bin/env python3
"""Einstellungsseite über USB (ohne WLAN).
Startet einen kleinen Webserver nur auf diesem Rechner und öffnet die Seite im Browser.
Dann "Mit Gerät verbinden" klicken und den USB-Port des MicArray wählen (Chrome oder Edge).
Web Serial braucht eine sichere Adresse – http://localhost zählt dazu, eine Datei per Doppelklick nicht immer."""
import http.server, functools, pathlib, threading, webbrowser
PORT = 8088
here = pathlib.Path(__file__).resolve().parent
handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=str(here))
srv = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), handler)
url = f"http://localhost:{PORT}/einstellungen.html"
print(f"Einstellungsseite: {url}   (Beenden mit Strg+C)")
threading.Timer(0.8, lambda: webbrowser.open(url)).start()
try:
    srv.serve_forever()
except KeyboardInterrupt:
    pass
