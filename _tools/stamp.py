#!/usr/bin/env python3
"""Puts a version on every link to a file in assets/ (?v= plus the start of the file's hash),
so a browser that still has an old protofox.css or menu.js cached loads the new one after a deploy.

Run from the repo root after changing anything in assets/, before pushing:   python3 _tools/stamp.py
Only touches the pages listed below. BamLan and shroomzn are generated elsewhere and left alone.
"""
import hashlib, os, re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAGES = ["_layouts/default.html", "now/index.html", "bench/index.html", "community/index.html",
         "brompton/index.html", "brompton-colours/index.html", "skitour/index.html", "sds/index.html",
         "_micarray/site_head.html"]   # MicArray: the workflow builds micarray/index.html from this
REF = re.compile(r'((?:\.\./)?assets/)([\w.-]+\.(?:css|js|svg|png|jpg|webp))(?:\?v=[0-9a-f]+)?(?=["\'])')

def version(name, cache={}):
    if name not in cache:
        path = os.path.join(ROOT, "assets", name)
        cache[name] = hashlib.sha1(open(path, "rb").read()).hexdigest()[:8] if os.path.isfile(path) else None
    return cache[name]

def stamp(m):
    v = version(m.group(2))
    return m.group(1) + m.group(2) + ("?v=" + v if v else "")

for page in PAGES:
    path = os.path.join(ROOT, page)
    src = open(path, encoding="utf-8").read()
    out = REF.sub(stamp, src)
    if out != src:
        open(path, "w", encoding="utf-8").write(out)
        print("stamped", page)
