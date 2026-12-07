#!/usr/bin/env python3
"""Draws the printed protofox fox and wordmark as SVG: one wall around every colour,
Hilbert-curve top layer inside it, layer lines on the sides and a hard shadow.

Run from the repo root:   python3 _tools/printed.py
Needs:                    pip install shapely fonttools brotli
Writes:                   assets/protofox-lockup.svg  (fox + wordmark, for the green header)
                          assets/protofox-lockup-fine.svg  (same, finer filament: big screens)
                          assets/fox.svg              (flat fox: favicon and small spots)
                          _tools/out/avatar.svg       (square profile picture on green)
Folders starting with _ are not published by GitHub Pages.
"""
import math, os
from shapely.geometry import Polygon
from shapely.ops import unary_union
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont
from fontTools.pens.basePen import BasePen

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT = os.path.join(ROOT, "assets", "fonts", "archivo-latin-var.woff2")

GREEN = "#587246"          # RAL 6011, same as --pf-paint
ORANGE = "#f59c00"         # Emco Compact 5
ORANGE_DARK = "#c47200"
WHITE = "#ffffff"
INK = "#1a1a1a"
WORD_SIDE = "#c9c9c1"
WALLS = 1
FINE = 2.2                 # how much finer the big-screen lockup is printed

# ---------------------------------------------------------------- fox (left half; mirrored at x=500)
P = {
    "T": (185, 95), "EO": (168, 318), "EB": (352, 345), "F": (500, 335),
    "IE1": (212, 175), "IE2": (213, 306), "IE3": (305, 318),
    "E1": (318, 462), "E2": (436, 515), "E3": (343, 542),
    "CK": (140, 588), "WV": (396, 640), "CH": (500, 915), "N1": (455, 842),
}
BOX = (140, 95, 860, 915)
def m(n): x, y = P[n]; return (1000 - x, y)
OUTLINE = [P["T"], P["EB"], P["F"], m("EB"), m("T"), m("EO"), m("CK"), P["CH"], P["CK"], P["EO"]]
WHITES = [[P["CK"], P["WV"], P["CH"]], [m("CK"), m("WV"), P["CH"]]]
EARS = [[P["IE1"], P["IE2"], P["IE3"]], [m("IE1"), m("IE2"), m("IE3")]]
EYES = [[P["E1"], P["E2"], P["E3"]], [m("E1"), m("E2"), m("E3")]]
NOSE = [P["N1"], m("N1"), P["CH"]]
FOX_RATIO = (BOX[2] - BOX[0]) / (BOX[3] - BOX[1])

def placer(cx, cy, h):
    s = h / (BOX[3] - BOX[1]); mx, my = (BOX[0] + BOX[2]) / 2, (BOX[1] + BOX[3]) / 2
    return lambda pts: [(cx + (x - mx) * s, cy + (y - my) * s) for x, y in pts]

def fox_regions(tf):
    poly = lambda q: Polygon(tf(q))
    nose = poly(NOSE)
    eyes = unary_union([poly(e) for e in EYES])
    ears = unary_union([poly(e) for e in EARS])
    whites = unary_union([poly(w) for w in WHITES]).difference(nose)
    outline = poly(OUTLINE)
    body = outline.difference(unary_union([whites, nose, eyes, ears]))
    return [(body, ORANGE), (whites, WHITE), (ears, ORANGE_DARK), (eyes, INK), (nose, INK)], outline

# ---------------------------------------------------------------- colour helpers
def rgb(h): return tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))
def hexc(c): return "#%02x%02x%02x" % tuple(max(0, min(255, round(v))) for v in c)
def shade(h, k):
    c = rgb(h)
    return hexc([v + (255 - v) * k for v in c] if k >= 0 else [v * (1 + k) for v in c])

# ---------------------------------------------------------------- Hilbert curve
def hilbert_cells(order):
    n = 1 << order
    out = []
    for d in range(n * n):
        x = y = 0; t = d; s = 1
        while s < n:
            rx = 1 & (t // 2); ry = 1 & (t ^ rx)
            if ry == 0:
                if rx == 1: x, y = s - 1 - x, s - 1 - y
                x, y = y, x
            x += s * rx; y += s * ry; t //= 4; s *= 2
        out.append((x, n - 1 - y))   # starts and ends on the bottom row, so tiles side by side join up
    return out

def hilbert_d(order, pitch, x0, y0, tiles):
    n = 1 << order
    cells = hilbert_cells(order)
    seq = [(cx + k * n, cy) for k in range(tiles) for cx, cy in cells]
    sx, sy = seq[0]
    d = ["M%.2f %.2f" % (x0 + (sx + .5) * pitch, y0 + (sy + .5) * pitch)]
    for (ax, ay), (bx, by) in zip(seq, seq[1:]):
        d.append("h%.2f" % ((bx - ax) * pitch) if bx != ax else "v%.2f" % ((by - ay) * pitch))
    return "".join(d)

# ---------------------------------------------------------------- geometry to SVG
def d_of(geom):
    polys = [geom] if geom.geom_type == "Polygon" else list(getattr(geom, "geoms", []))
    out = []
    for g in polys:
        if g.is_empty or g.geom_type != "Polygon": continue
        for ring in [g.exterior] + list(g.interiors):
            c = list(ring.coords)
            out.append("M" + "L".join("%.1f %.1f" % p for p in c[:-1]) + "Z")
    return "".join(out)

class Sheet:
    def __init__(self, pitch):
        self.p = pitch; self.lw = pitch * .62
        self.defs = []; self.body = []; self.n = 0
    def _def(self, d):
        self.n += 1; i = "g%d" % self.n
        self.defs.append('<path id="%s" d="%s" fill-rule="evenodd"/>' % (i, d)); return i
    def raw(self, s): self.body.append(s)

    def extrude(self, items, depth, step, d=(.42, .91), shadow=None):
        """Side walls with layer lines under each shape, plus a hard shadow. items: (geom, side colour)."""
        ids = [(self._def(d_of(g)), c) for g, c in items]
        if shadow:
            ox, oy = d[0] * (depth + step * 4), d[1] * (depth + step * 4)
            for i, _ in ids:
                self.raw('<use href="#%s" fill="%s" transform="translate(%.1f %.1f)"/>' % (i, shadow, ox, oy))
        for k in range(int(depth / step), 0, -1):
            for i, c in ids:
                self.raw('<use href="#%s" fill="%s" transform="translate(%.1f %.1f)"/>'
                         % (i, shade(c, -.10) if k % 2 else c, d[0] * k * step, d[1] * k * step))

    def region(self, geom, base):
        """One colour as a printed top layer: a wall along its edge, Hilbert infill inside."""
        if geom.is_empty: return
        p, lw = self.p, self.lw
        gap, hi = shade(base, -.16), shade(base, .28)
        if base == WHITE: gap, hi = shade(base, -.085), WHITE
        if base == INK: gap, hi = shade(base, -.4), "#4a4a4a"
        hl = 'opacity=".55" transform="translate(%.2f %.2f)"' % (-p * .14, -p * .14)
        self.raw('<use href="#%s" fill="%s"/>' % (self._def(d_of(geom)), gap))
        for k in range(WALLS):
            ring = geom.buffer(-(lw / 2 + k * p), join_style=1)
            if ring.is_empty: break
            w = self._def(d_of(ring))
            self.raw('<use href="#%s" fill="none" stroke="%s" stroke-width="%.2f" stroke-linejoin="round"/>' % (w, base, lw))
            self.raw('<use href="#%s" fill="none" stroke="%s" stroke-width="%.2f" stroke-linejoin="round" %s/>' % (w, hi, p * .16, hl))
        inner = geom.buffer(-(WALLS * p), join_style=1)
        if inner.is_empty or inner.area < p * p * 2: return
        self.n += 1; cid = "c%d" % self.n
        self.defs.append('<clipPath id="%s"><path d="%s" clip-rule="evenodd"/></clipPath>' % (cid, d_of(inner)))
        self.raw('<g clip-path="url(#%s)" fill="none" stroke-linecap="round" stroke-linejoin="round">'
                 '<use href="#h" stroke="%s" stroke-width="%.2f"/><use href="#h" stroke="%s" stroke-width="%.2f" %s/></g>'
                 % (cid, base, lw, hi, p * .16, hl))

    def svg(self, vb, curve, label, w=None, h=None):
        size = ' width="%s" height="%s"' % (w, h) if w else ""
        return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="%s"%s role="img" aria-label="%s">'
                '<defs><path id="h" d="%s"/>%s</defs>%s</svg>\n'
                % (vb, size, label, curve, "".join(self.defs), "".join(self.body)))

# ---------------------------------------------------------------- wordmark outlines
class FlatPen(BasePen):
    def __init__(self, gs, tf, steps=10):
        super().__init__(gs); self.tf = tf; self.steps = steps; self.contours = []; self.cur = None
    def _moveTo(self, p): self.cur = [self.tf(p)]; self.contours.append(self.cur)
    def _lineTo(self, p): self.cur.append(self.tf(p))
    def _curveToOne(self, p1, p2, p3):
        p0 = self._getCurrentPoint()
        for i in range(1, self.steps + 1):
            t = i / self.steps; u = 1 - t
            self.cur.append(self.tf((u**3*p0[0] + 3*u*u*t*p1[0] + 3*u*t*t*p2[0] + t**3*p3[0],
                                     u**3*p0[1] + 3*u*u*t*p1[1] + 3*u*t*t*p2[1] + t**3*p3[1])))
    def _qCurveToOne(self, p1, p2):
        p0 = self._getCurrentPoint()
        for i in range(1, self.steps + 1):
            t = i / self.steps; u = 1 - t
            self.cur.append(self.tf((u*u*p0[0] + 2*u*t*p1[0] + t*t*p2[0], u*u*p0[1] + 2*u*t*p1[1] + t*t*p2[1])))
    def _closePath(self): pass
    def _endPath(self): pass

_FONT = None
def word_geom(text, size, x0, baseline, tracking=-0.03):
    global _FONT
    if _FONT is None: _FONT = instantiateVariableFont(TTFont(FONT), {"wght": 900, "wdth": 125})
    f = _FONT; gs = f.getGlyphSet(); cmap = f.getBestCmap(); sc = size / f["head"].unitsPerEm
    x = 0.0; glyphs = []
    for ch in text:
        g = cmap[ord(ch)]; ox = x0 + x
        pen = FlatPen(gs, lambda p, ox=ox: (ox + p[0] * sc, baseline - p[1] * sc))
        gs[g].draw(pen)
        geom = Polygon()
        for c in pen.contours:
            if len(c) >= 3: geom = geom.symmetric_difference(Polygon(c).buffer(0))
        glyphs.append(geom)
        x += f["hmtx"][g][0] * sc + tracking * size
    return unary_union(glyphs), x - tracking * size

# ---------------------------------------------------------------- the pieces
def lockup(fs=176, fine=1.0):
    """Fox badge and wordmark side by side, as in the site header. Transparent, meant for the green.
    fine > 1 prints it with a thinner line and lower layers, for screens where it shows large."""
    fox_h = fs * 1.5 / 1.3 * 1.05
    fox_w = fox_h * FOX_RATIO
    gap = fs * .4 / 1.3
    mid = 0
    tf = placer(fox_w / 2, mid, fox_h)
    regions, outline = fox_regions(tf)
    word, _ = word_geom("protofox", fs, fox_w + gap, mid + fs * .27)
    depth = fs * .091; step = depth / round(8 * fine ** .6)
    sh_off = (.42 * (depth + step * 4), .91 * (depth + step * 4))
    x0, y0, x1, y1 = unary_union([outline, word]).bounds
    pad = fs * .03
    vx, vy = x0 - pad, y0 - pad
    vw, vh = (x1 + sh_off[0] + pad) - vx, (y1 + sh_off[1] + pad) - vy
    pitch = fs * .068 / fine
    order = max(5, math.ceil(math.log2(vh / pitch)))   # one row of tiles covers the full height
    tile = pitch * (1 << order)
    curve = hilbert_d(order, pitch, vx, vy, math.ceil(vw / tile) + 1)
    sh = Sheet(pitch)
    sh.extrude([(outline, ORANGE_DARK), (word, WORD_SIDE)], depth, step, shadow=shade(GREEN, -.28))
    for g, c in regions: sh.region(g, c)
    sh.region(word, WHITE)
    return sh.svg("%.1f %.1f %.1f %.1f" % (vx, vy, vw, vh), curve, "protofox"), (vw, vh)

def avatar(size=1080):
    pitch = size / 64
    sh = Sheet(pitch)
    sh.raw('<rect width="%d" height="%d" fill="%s"/>' % (size, size, GREEN))
    tf = placer(size / 2 - 12, size / 2 - 22, size * .64)
    regions, outline = fox_regions(tf)
    sh.extrude([(outline, ORANGE_DARK)], size * .05, size * .0055, shadow=shade(GREEN, -.28))
    for g, c in regions: sh.region(g, c)
    return sh.svg("0 0 %d %d" % (size, size), hilbert_d(6, pitch, 0, 0, 1),
                  "protofox: the fox as a 3D-printed badge on green", size, size)

def flat_fox():
    """Favicon and other small spots: the same fox in flat colours with a printed side."""
    h = 28; tf = placer(15.2, 14.4, h)
    regions, outline = fox_regions(tf)
    parts = []
    for k in (3, 2, 1):
        parts.append('<path d="%s" fill="%s" transform="translate(%.2f %.2f)"/>'
                     % (d_of(outline), shade(ORANGE_DARK, -.1) if k % 2 else ORANGE_DARK, .42 * k * .6, .91 * k * .6))
    for g, c in regions:
        parts.append('<path d="%s" fill="%s" fill-rule="evenodd"/>' % (d_of(g), c))
    return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32">%s</svg>\n' % "".join(parts)

if __name__ == "__main__":
    out = os.path.join(ROOT, "_tools", "out"); os.makedirs(out, exist_ok=True)
    svg, (w, h) = lockup()
    open(os.path.join(ROOT, "assets", "protofox-lockup.svg"), "w").write(svg)
    open(os.path.join(ROOT, "assets", "protofox-lockup-fine.svg"), "w").write(lockup(fine=FINE)[0])
    open(os.path.join(ROOT, "assets", "fox.svg"), "w").write(flat_fox())
    open(os.path.join(out, "avatar.svg"), "w").write(avatar())
    print("lockup %.0f x %.0f, ratio %.3f" % (w, h, w / h))
