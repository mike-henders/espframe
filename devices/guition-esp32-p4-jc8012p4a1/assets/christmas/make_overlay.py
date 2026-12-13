#!/usr/bin/env python3
"""Generate the Christmas overlay PNGs (demo build): a pine garland with holly
and baubles along the bottom, and holly sprigs for the top corners (the top
stays clear so faces aren't covered).

Run from the repo root with the project venv (Pillow comes with ESPHome):
  .venv/bin/python devices/guition-esp32-p4-jc8012p4a1/assets/christmas/make_overlay.py

Output (RGBA, beside this script): garland_bottom.png (1280x150),
corner_top_left.png and corner_top_right.png (230x210).
Deterministic: a fixed seed, so re-running gives identical files.
"""
import math
import os
import random

from PIL import Image, ImageDraw, ImageFilter

OUT = os.path.dirname(os.path.abspath(__file__))
SS = 3  # supersampling factor
rng = random.Random(1225)

NEEDLE_GREENS = [(16, 58, 30), (22, 74, 38), (28, 92, 46), (36, 110, 56), (50, 128, 66)]
LEAF = (22, 96, 42)
LEAF_DARK = (10, 52, 22)
LEAF_LIGHT = (96, 160, 92)
BERRY = (196, 18, 32)
BERRY_DARK = (110, 8, 16)
# One light for everything: upper left (unit vector toward it, y down), which
# is also why the drop shadow falls down and to the right.
LIGHT = (-math.sqrt(0.5), -math.sqrt(0.5))
BAUBLES = [(200, 24, 36), (214, 168, 52), (200, 24, 36), (190, 196, 204)]


def s(v):
    return v * SS


def rot(px, py, ang):
    c, si = math.cos(ang), math.sin(ang)
    return px * c - py * si, px * si + py * c


def needle_cluster(d, cx, cy, tangent, spread, count, length=(12, 24)):
    """Pine needles around (cx, cy), dark layers first for depth."""
    for layer, col in enumerate(NEEDLE_GREENS):
        for _ in range(count // len(NEEDLE_GREENS) + 1):
            scale = 1.0 - layer * 0.12
            ox = rng.uniform(-spread, spread) * scale
            oy = rng.uniform(-spread, spread) * scale
            ang = tangent + rng.uniform(-1.9, 1.9)
            ln = rng.uniform(*length)
            x0, y0 = cx + ox, cy + oy
            x1, y1 = x0 + math.cos(ang) * ln, y0 + math.sin(ang) * ln
            d.line([(s(x0), s(y0)), (s(x1), s(y1))], fill=col + (255,), width=s(2))


def holly_leaf(d, cx, cy, length, width, ang, spikes=5):
    """Spiky holly leaf from its stem at (cx, cy) pointing along ang."""
    pts_l, pts_r = [], []
    n = spikes * 2
    for i in range(n + 1):
        u = i / n
        w = (width / 2) * math.sin(math.pi * min(max(u, 0.04), 0.96)) ** 0.75
        r = w * (1.22 if i % 2 == 0 else 0.58)
        if i in (0, n):
            r = 0
        pts_l.append((u * length, -r))
        pts_r.append((u * length, r))
    outline = pts_l + [(length * 1.06, 0)] + list(reversed(pts_r))
    poly = [(s(cx + x), s(cy + y)) for x, y in (rot(px, py, ang) for px, py in outline)]
    d.polygon(poly, fill=LEAF + (255,), outline=LEAF_DARK + (255,), width=s(1))
    # glossy highlight on the half that faces the light (pts_l is the -y side)
    nx, ny = rot(0, -1, ang)
    lit = pts_l if nx * LIGHT[0] + ny * LIGHT[1] >= 0 else pts_r
    hl = [(px * 0.9 + length * 0.05, py * 0.3) for px, py in lit[1:-1]]
    hl_poly = [(s(cx + x), s(cy + y)) for x, y in (rot(px, py, ang) for px, py in hl)]
    if len(hl_poly) > 2:
        d.polygon(hl_poly, fill=(40, 118, 58, 255))
    # midrib
    a = rot(length * 0.02, 0, ang)
    b = rot(length * 0.95, 0, ang)
    d.line([(s(cx + a[0]), s(cy + a[1])), (s(cx + b[0]), s(cy + b[1]))], fill=LEAF_LIGHT + (255,), width=s(1))


def berry(d, cx, cy, r):
    d.ellipse([s(cx - r), s(cy - r), s(cx + r), s(cy + r)], fill=BERRY + (255,), outline=BERRY_DARK + (255,), width=s(1))
    hr = r * 0.32
    hx, hy = cx + LIGHT[0] * r * 0.5, cy + LIGHT[1] * r * 0.5
    d.ellipse([s(hx - hr), s(hy - hr), s(hx + hr), s(hy + hr)], fill=(255, 220, 220, 210))


def holly_cluster(d, cx, cy, size, base_ang):
    """Three leaves fanned around base_ang plus a berry bunch at the centre."""
    for k, da in enumerate((-0.75, 0.0, 0.75)):
        holly_leaf(d, cx, cy, size * (0.95 if k != 1 else 1.08), size * 0.42, base_ang + da)
    for bx, by, r in ((-6, -3, 7.5), (5, -5, 7), (0, 6, 7.5), (9, 5, 6.5)):
        berry(d, cx + bx * size / 60, cy + by * size / 60, r * size / 60)


def bauble(d, cx, top, r, col, string):
    d.line([(s(cx), s(top)), (s(cx), s(top + string))], fill=(170, 150, 90, 255), width=s(1))
    cy = top + string + r
    cap_w = r * 0.55
    d.rectangle([s(cx - cap_w / 2), s(cy - r - 4), s(cx + cap_w / 2), s(cy - r + 2)], fill=(200, 190, 150, 255))
    d.ellipse([s(cx - r), s(cy - r), s(cx + r), s(cy + r)], fill=col + (255,))
    shade = tuple(int(c * 0.6) for c in col)
    # shade on the side away from the light (PIL arc angles: clockwise from east)
    away = math.degrees(math.atan2(-LIGHT[1], -LIGHT[0]))
    d.arc([s(cx - r), s(cy - r), s(cx + r), s(cy + r)], away - 70, away + 70, fill=shade + (255,), width=s(3))
    hr = r * 0.3
    hx, hy = cx + LIGHT[0] * r * 0.54, cy + LIGHT[1] * r * 0.54
    d.ellipse([s(hx - hr), s(hy - hr * 0.8), s(hx + hr), s(hy + hr * 0.8)], fill=(255, 255, 255, 190))


def with_shadow(img, offset=(3, 4), blur=4, opacity=0.45):
    """Composite a soft drop shadow under img (sizes in 1x pixels)."""
    alpha = img.getchannel("A")
    sh_alpha = alpha.filter(ImageFilter.GaussianBlur(s(blur))).point(lambda a: int(a * opacity))
    shadow = Image.new("RGBA", img.size, (0, 0, 0, 0))
    shadow.putalpha(sh_alpha)
    out = Image.new("RGBA", img.size, (0, 0, 0, 0))
    out.alpha_composite(shadow, (s(offset[0]), s(offset[1])))
    out.alpha_composite(img)
    return out


def finish(img, w, h, name):
    img = with_shadow(img).resize((w, h), Image.LANCZOS)
    img.save(os.path.join(OUT, name), optimize=True)
    print("wrote", name, img.size)


def garland():
    """Bottom border: swags dip toward the bottom edge between raised anchor
    points, holly where they meet, baubles nestled in the greenery (no strings:
    nothing hangs at the bottom of the screen)."""
    W, H = 1280, 150
    img = Image.new("RGBA", (s(W), s(H)), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    anchors = [0, 320, 640, 960, 1280]
    high, dip = H - 64, 36  # anchor height, how far each swag dips toward the edge

    def curve(x):
        seg = min(int(x // 320), 3)
        t = (x - anchors[seg]) / 320
        return high + dip * (1 - (2 * t - 1) ** 2)

    x = -10.0
    while x <= W + 10:
        y = curve(min(max(x, 0), W - 0.01))
        dy = curve(min(max(x + 1, 0), W - 0.01)) - y
        needle_cluster(d, x, y, math.atan2(dy, 1), 15, 9)
        x += 3

    # baubles resting in the low point of each swag, small ones either side
    for i, mid in enumerate((160, 480, 800, 1120)):
        r = 16
        bauble(d, mid, curve(mid) - 2 * r + 4, r, BAUBLES[i % len(BAUBLES)], 0)
        for off, col in ((-78, BAUBLES[(i + 1) % 4]), (78, BAUBLES[(i + 2) % 4])):
            bx = mid + off
            bauble(d, bx, curve(bx) - 18 + 2, 9, col, 0)

    # holly clusters at the raised anchors, leaves fanning upward
    for ax in (34, 320, 640, 960, 1246):
        holly_cluster(d, ax, high - 6, 56, -math.pi / 2 + rng.uniform(-0.2, 0.2))

    finish(img, W, H, "garland_bottom.png")


def corner(name, right):
    """Holly sprig for a top corner, drawn in place rather than mirrored, so its
    highlights come from the same light as the garland's."""
    W, H = 230, 210
    img = Image.new("RGBA", (s(W), s(H)), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    # Laid out as a bottom-left sprig (x right, y up from the bottom edge);
    # P and A map points and angles into this corner.
    def P(x, y):
        return (W - x if right else x, H - y)

    def A(a):
        a = -a  # top corner: mirror vertically
        return math.pi - a if right else a

    # a short pine sprig hugging the corner
    for k in range(40):
        t = k / 39
        needle_cluster(d, *P(8 + t * 150, H - 10 - t * 40), A(-0.25), 10, 6, (10, 20))
    for k in range(26):
        t = k / 25
        needle_cluster(d, *P(10 + t * 28, H - 12 - t * 120), A(-1.3), 9, 5, (10, 18))
    # holly fanned out from the corner, berries on top
    cx, cy = 38, H - 40
    for ang, ln in ((-0.15, 120), (-0.75, 128), (-1.35, 112), (-0.45, 96)):
        holly_leaf(d, *P(cx, cy), ln, ln * 0.42, A(ang))
    for bx, by, r in ((0, 0, 11), (16, -6, 10), (6, 15, 10.5), (-12, 10, 9.5), (22, 10, 9)):
        berry(d, *P(cx + 14 + bx, cy - 14 + by), r)
    finish(img, W, H, name)


if __name__ == "__main__":
    garland()
    corner("corner_top_left.png", right=False)
    corner("corner_top_right.png", right=True)
