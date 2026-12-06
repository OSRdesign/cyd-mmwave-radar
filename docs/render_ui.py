#!/usr/bin/env python3
"""Renders the four CYD screens (320x240) from sample data, mirroring src/ui.cpp.

These are simulated renders, not photos: same geometry, palette and layout as the
firmware, drawn with Pillow. Usage: python docs/render_ui.py  (needs `pip install pillow`)
"""
import math
import os
from PIL import Image, ImageDraw, ImageFont

W, H, TAB_H = 320, 240, 26
AREA_H = H - TAB_H
SCALE = 3


def c565(v):
    return ((v >> 11 & 31) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31)


BG, GRID, TXT, DIM = c565(0x0841), c565(0x2965), c565(0xDEFB), c565(0x7BEF)
ACC, OK, WARN = c565(0x2DFF), c565(0x3E8A), c565(0xFD20)
TCOL = [c565(0x3D7F), c565(0xFD20), c565(0xBDF7)]
BTN = c565(0x2104)
F1 = ImageFont.load_default(8)
F2 = ImageFont.load_default(14)

# sample scene: x, y (mm), speed (cm/s), held?
TARGETS = [
    dict(x=600, y=1800, v=-38, held=False, trail=[(380 + 22 * k, 1250 + 29 * k) for k in range(20)]),
    dict(x=-900, y=2600, v=22, held=False, trail=[(-1250 + 17 * k, 2450 + 8 * k) for k in range(20)]),
    dict(x=1200, y=3400, v=0, held=True, trail=[]),
]
for t in TARGETS:
    t["dist"] = math.hypot(t["x"], t["y"])
    t["ang"] = math.degrees(math.atan2(t["x"], t["y"]))


def txt(d, xy, s, fill, font=F2, anchor="la"):
    d.text(xy, s, fill=fill, font=font, anchor=anchor)


def tabs(d, page):
    names = ["Radar", "Table", "Graph", "Sensor"]
    w = W // 4
    for i, n in enumerate(names):
        a = i == page
        d.rectangle([i * w, AREA_H, i * w + w - 1, H], fill=c565(0x1A6F) if a else c565(0x1082))
        d.line([i * w, AREA_H, i * w, H], fill=BG)
        txt(d, (i * w + w // 2, AREA_H + TAB_H // 2), n, (255, 255, 255) if a else DIM, anchor="mm")


def radar(d, rng=4.0, cx=160, oy=AREA_H - 8, rpx=168):
    fov = math.radians(60)

    def arc(r, col):
        pts = [(cx + r * math.sin(-fov + 2 * fov * i / 20), oy - r * math.cos(-fov + 2 * fov * i / 20)) for i in range(21)]
        d.line(pts, fill=col)

    for m in range(1, int(rng) + 1):
        r = rpx * m / rng
        arc(r, GRID)
        txt(d, (cx + 3, oy - r), f"{m}m", DIM, F1)
    for s in (-1, 1):
        d.line([cx, oy, cx + rpx * math.sin(s * fov), oy - rpx * math.cos(s * fov)], fill=GRID)
    d.line([cx, oy, cx, oy - rpx], fill=GRID)
    d.polygon([(cx - 5, oy), (cx + 5, oy), (cx, oy - 6)], fill=DIM)
    sc = rpx / (rng * 1000)
    for i, t in enumerate(TARGETS):
        col = DIM if t["held"] else TCOL[i]
        tp = lambda x, y: (cx + x * sc, oy - y * sc)
        n = len(t["trail"])
        for k in range(1, n):
            d.line([tp(*t["trail"][k - 1]), tp(*t["trail"][k])], fill=col if k > n // 2 else GRID)
        px, py = tp(t["x"], t["y"])
        if t["v"] and not t["held"]:
            ux, uy = t["x"] / t["dist"], t["y"] / t["dist"]
            dr = -1 if t["v"] < 0 else 1
            ln = max(6, min(40, abs(t["v"]) * 0.12 * 3))
            ax, ay = px + ux * dr * ln, py - uy * dr * ln
            d.line([px, py, ax, ay], fill=col)
            d.ellipse([ax - 2, ay - 2, ax + 2, ay + 2], fill=col)
        d.ellipse([px - 6, py - 6, px + 6, py + 6], fill=col)
        d.ellipse([px - 8, py - 8, px + 8, py + 8], outline=col)
        txt(d, (min(px + 11, W - 70), py - 6), f"T{i + 1} {t['dist'] / 1000:.1f}m{' held' if t['held'] else ''}", col, F1)
    txt(d, (4, 3), "Found 19 fps", OK)
    txt(d, (W - 4, 3), "BLE linked", OK, anchor="ra")
    txt(d, (W - 4, AREA_H - 2), "Auto 4m", DIM, F1, "rb")


def table(d):
    for x, s in ((26, "X m"), (86, "Y m"), (146, "Dist"), (206, "Ang"), (256, "cm/s")):
        txt(d, (x, 6), s, DIM)
    for i, t in enumerate(TARGETS):
        y = 32 + i * 56
        d.ellipse([5, y + 3, 15, y + 13], fill=TCOL[i])
        txt(d, (26, y), f"{t['x'] / 1000:+.2f}", TXT)
        txt(d, (86, y), f"{t['y'] / 1000:.2f}", TXT)
        txt(d, (146, y), f"{t['dist'] / 1000:.2f}", TXT)
        txt(d, (206, y), f"{t['ang']:+.0f}", TXT)
        txt(d, (256, y), f"{t['v']:+d}", TXT)
        dirs = "Approach" if t["v"] < 0 else "Recede" if t["v"] > 0 else "Still"
        txt(d, (26, y + 20), dirs + (" (held)" if t["held"] else ""), WARN if t["v"] < 0 else DIM)
        txt(d, (150, y + 20), "res 360mm", DIM)


def graph(d):
    x0, w = 34, W - 38

    def plot(y0, h, title, lo, hi, fmt, series):
        d.rectangle([x0, y0, x0 + w, y0 + h], outline=GRID)
        txt(d, (x0 + 3, y0 + 2), title, DIM, F1)
        txt(d, (x0 - 2, y0), fmt % hi, DIM, F1, "ra")
        txt(d, (x0 - 2, y0 + h), fmt % lo, DIM, F1, "rb")
        if lo < 0:
            d.line([x0, y0 + h * hi / (hi - lo), x0 + w, y0 + h * hi / (hi - lo)], fill=GRID)
        for i, ys in enumerate(series):
            pts = [(x0 + 1 + k * (w - 2) / 119, y0 + h - 1 - (v - lo) / (hi - lo) * (h - 2)) for k, v in enumerate(ys)]
            d.line(pts, fill=TCOL[i])

    k = range(120)
    dist = [[1.0 + 0.8 * math.sin(a / 18) + a / 120 for a in k], [2.6 - 0.5 * math.cos(a / 25) for a in k], [3.4] * 120]
    spd = [[-40 * math.sin(a / 18) ** 2 - 5 for a in k], [20 * math.sin(a / 25) for a in k], [0] * 120]
    plot(4, 96, "Distance (m) - last 30 s", 0, 6, "%.0f", dist)
    plot(108, 100, "Speed (cm/s)", -100, 100, "%.0f", spd)


def sensor(d):
    lines = [(OK, "Link: Found (LD2452/LD2450)"), (TXT, "RX: IO22   Baud: 9600"), (TXT, "Frames/s: 19.2  Age: 41ms"),
             (TXT, "Good:5231 Bad:0 Bytes:156930"), (TXT, "BLE: HLK-LD2451_813E"), (OK, "BLE: client connected, streaming")]
    for i, (c, s) in enumerate(lines):
        txt(d, (6, 4 + 18 * i), s, c)
    boxes = [(6, 128), (164, 128), (6, 170), (164, 170)]
    labels = ["Screen: 0 deg", "Orient: Normal", "Trails: on", "Hide held: off"]
    for (x, y), s in zip(boxes, labels):
        d.rounded_rectangle([x, y, x + 149, y + 35], 6, fill=BTN, outline=ACC)
        txt(d, (x + 75, y + 18), s, TXT, anchor="mm")


def main():
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "img")
    os.makedirs(out, exist_ok=True)
    pages = [("radar", radar), ("table", table), ("graph", graph), ("sensor", sensor)]
    sheet = Image.new("RGB", (W * 2 + 12, H * 2 + 12), (20, 20, 24))
    for i, (name, fn) in enumerate(pages):
        im = Image.new("RGB", (W, H), BG)
        d = ImageDraw.Draw(im)
        fn(d)
        tabs(d, i)
        im.resize((W * SCALE, H * SCALE), Image.NEAREST).save(os.path.join(out, f"screen-{name}.png"))
        sheet.paste(im, (4 + (i % 2) * (W + 4), 4 + (i // 2) * (H + 4)))
    sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST).save(os.path.join(out, "screens-overview.png"))
    print("rendered to", out)


if __name__ == "__main__":
    main()
