#!/usr/bin/env python3
"""Grey 3D reference renders of each airframe, from the proxy geometry in fleet.json.

  uv run --with pillow --with numpy python tools/sprites/proxy.py [TYPE ...]

Writes anchors/<TYPE>_PROXY.png: the plane's massing built from simple solids
(lofted fuselage with any upper-deck hump, tapered swept wings with winglets,
nacelles or propellers, fin and tailplane), shaded, from one fixed camera, on
flat magenta. generate.py gives it to the image model as a layout guide: pose,
camera, size in the frame and where the parts go come from here; the details of
the real aircraft come from the model. --details adds windows (for checking).

Model space: fuselage lengths, nose at y = 0, tail at y = 1, x to starboard, z up.
"""
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
OUT = 1024        # output square
SS = 2            # supersampling
HEADING = 47      # degrees: the nose points this far below screen-right (toward the camera)
ELEVATION = 12    # degrees the camera looks down
LIGHT = np.array([-0.55, -0.35, 0.76])  # from the upper left, toward the camera
LIGHT = LIGHT / np.linalg.norm(LIGHT)

BODY, WING, NACELLE, INLET, WINDOW, PROP = (0.88,) * 3, (0.82,) * 3, (0.74,) * 3, (0.22,) * 3, (0.20, 0.23, 0.28), (0.55,) * 3


def smooth(t):
    t = min(1.0, max(0.0, t))
    return t * t * (3 - 2 * t)


class Mesh:
    def __init__(self):
        self.faces = []  # (points (n, 3) model space, colour, flat: no shading, outward normal, part)
        self.wins = []   # windows: (centre, along, up (unit, on the skin), half length, half height, colour)

    def quad(self, pts, col, flat=False, out=None, part="other"):
        """out: the outward normal in model space, for a closed surface (faces turned
        away from the camera are dropped, so nothing behind can show through)."""
        self.faces.append((np.array(pts, float), col, flat, None if out is None else np.array(out, float), part))


def fuselage(m, p):
    """Lofted elliptical sections; returns a function giving (centre z, half width, top, bottom) at y."""
    R, nose, tail = p["r"], p["nose"], p["tail"]
    hump = p.get("hump")

    def section(y):
        if y < nose:  # rounded nose, a little low
            # "taper" (default 0.5, a plain round cap): higher is more pointed; "droop": how
            # far the tip sits below the centreline, so the crown slopes and the chin stays flat.
            k = max(0.0, 1 - (1 - y / nose) ** 2) ** p.get("taper", 0.5)
            zc = -p.get("droop", 0.18) * R * (1 - y / nose) ** (1 if "droop" not in p else 1.6)
        elif y > 1 - tail:  # tapering, upswept tail
            t = (y - (1 - tail)) / tail
            k = 1 - 0.82 * smooth(t) if t < 1 else 0.18
            zc = 0.55 * R * smooth(t)
        else:
            k, zc = 1.0, 0.0
        w = top = bot = R * k
        if hump:  # upper deck: the crown rises, then fairs back down
            y0, y1, h = hump
            fair = 0.2  # the long, gentle slope back down behind the upper deck
            if y0 <= y <= y1 + fair:
                rise = smooth((y - y0) / 0.15) ** 0.8  # a long, soft climb from the nose
                if y > y1 - fair * 0.4:
                    t = (y - (y1 - fair * 0.4)) / fair
                    rise *= 0.5 + 0.5 * math.cos(math.pi * min(1.0, t))
                top += h * rise
        return zc, w, top, bot

    ys = np.concatenate([np.linspace(0, nose, 14)[:-1], np.linspace(nose, 1 - tail, 90)[:-1], np.linspace(1 - tail, 1, 22)])
    ring = 48
    secs = []
    for y in ys:
        zc, w, top, bot = section(y)
        pts = []
        for i in range(ring):
            a = 2 * math.pi * i / ring
            pts.append((w * math.cos(a), y, zc + (top if math.sin(a) > 0 else bot) * math.sin(a)))
        secs.append(pts)
    for j in range(len(secs) - 1):
        for i in range(ring):
            a, b = secs[j][i], secs[j][(i + 1) % ring]
            c, d = secs[j + 1][(i + 1) % ring], secs[j + 1][i]
            ang = 2 * math.pi * (i + 0.5) / ring
            m.quad([a, b, c, d], BODY, out=(math.cos(ang), 0, math.sin(ang)), part="body")
    # Close the tail.
    end = secs[-1]
    cy = np.mean([q[1] for q in end]); cz = np.mean([q[2] for q in end])
    for i in range(ring):
        m.quad([end[i], end[(i + 1) % ring], (0, cy, cz)], BODY)
    return section


def slab(m, root_le, root_te, tip_le, tip_te, thick, col, n=8):
    """A thin lifting surface split into strips (so painter's sorting holds)."""
    root_le, root_te, tip_le, tip_te = map(np.array, (root_le, root_te, tip_le, tip_te))
    up = np.array([0, 0, thick / 2])
    # Surfaces that stand vertically (the fin) are thickened sideways instead.
    if abs(tip_le[2] - root_le[2]) > abs(tip_le[0] - root_le[0]):
        up = np.array([thick / 2, 0, 0])
    for k in range(n):
        t0, t1 = k / n, (k + 1) / n
        le0, le1 = root_le + (tip_le - root_le) * t0, root_le + (tip_le - root_le) * t1
        te0, te1 = root_te + (tip_te - root_te) * t0, root_te + (tip_te - root_te) * t1
        for mid in (0.0, 0.5):  # two chordwise strips
            a0, a1 = le0 + (te0 - le0) * mid, le1 + (te1 - le1) * mid
            b0, b1 = le0 + (te0 - le0) * (mid + 0.5), le1 + (te1 - le1) * (mid + 0.5)
            m.quad([a0 + up, a1 + up, b1 + up, b0 + up], col)
            m.quad([a0 - up, b0 - up, b1 - up, a1 - up], col)
        m.quad([le0 + up, le1 + up, le1 - up, le0 - up], col)
        m.quad([te0 + up, te1 + up, te1 - up, te0 - up], col)


def cylinder(m, centre, length, r, col, inlet=True, seg=18):
    cx, cy, cz = centre
    y0, y1 = cy - length / 2, cy + length / 2
    for i in range(seg):
        a0, a1 = 2 * math.pi * i / seg, 2 * math.pi * (i + 1) / seg
        p = lambda a, y, rr: (cx + rr * math.cos(a), y, cz + rr * math.sin(a))
        am = (a0 + a1) / 2
        m.quad([p(a0, y0, r), p(a1, y0, r), p(a1, y1, r * 0.8), p(a0, y1, r * 0.8)], col, out=(math.cos(am), 0, math.sin(am)))
        m.quad([p(a0, y0, r * 0.98), p(a1, y0, r * 0.98), (cx, y0 + 0.001, cz)], INLET if inlet else col)
        m.quad([p(a0, y1, r * 0.8), p(a1, y1, r * 0.8), (cx, y1, cz)], col)


def prop(m, centre, radius, blades):
    cx, cy, cz = centre
    for b in range(blades):
        a = 2 * math.pi * b / blades + 0.3
        da = 0.06
        tip0 = (cx + radius * math.cos(a - da), cy, cz + radius * math.sin(a - da))
        tip1 = (cx + radius * math.cos(a + da), cy, cz + radius * math.sin(a + da))
        m.quad([(cx, cy, cz), tip0, tip1], PROP)


DETAILS = False  # windows on the guide: --details
WIN_H = 0.0  # set per airframe: window height, from the fuselage radius


def windows(m, section, y0, y1, spacing, theta_deg, size, col=WINDOW):
    """A row of evenly spaced windows on the side toward the camera. They're stamped
    on after the plane is drawn, all the same shape, wherever the fuselage shows."""
    th = math.radians(theta_deg)
    n = max(1, int(round((y1 - y0) / spacing)) + 1)
    for k in range(n):
        y = y0 + k * spacing
        zc, w, top, bot = section(y)
        r = top if th > 0 else bot
        centre = (w * math.cos(th), y, zc + r * math.sin(th))
        up = np.array([-w * math.sin(th), 0, r * math.cos(th)])
        up = up / np.linalg.norm(up)
        m.wins.append((np.array(centre), np.array([0.0, 1.0, 0.0]), up, spacing * size * 0.5, WIN_H, col))


def build(p):
    m = Mesh()
    if p.get("heli"):
        return heli(m, p)
    section = fuselage(m, p)
    R = p["r"]
    global WIN_H
    WIN_H = R * 0.15
    w = p["wing"]
    wz = -0.55 * R if w["z"] == "low" else 0.95 * R
    dih = math.tan(math.radians(w["dihedral"]))
    for side in (1, -1):
        rx, tx = side * R * 0.6, side * w["half"]
        tz = wz + (w["half"] - R) * dih
        root_le, root_te = (rx, w["y"], wz), (rx, w["y"] + w["root"], wz)
        tip_le = (tx, w["y"] + w["sweep"], tz)
        tip_te = (tx, w["y"] + w["sweep"] + w["tip"], tz)
        slab(m, root_le, root_te, tip_le, tip_te, R * 0.16, WING, n=10)
        if w.get("tip_up"):
            h = w["tip_up"]
            slab(m, tip_le, tip_te, (tx + side * h * 0.15, tip_le[1] + w["tip"] * 0.7, tz + h),
                 (tx + side * h * 0.15, tip_te[1], tz + h), R * 0.08, WING, n=3)
        if w.get("struts"):
            s = w["struts"] * w["half"]
            a = (side * R * 0.8, w["y"] + w["root"] * 0.3, -0.7 * R)
            b = (side * s, w["y"] + w["root"] * 0.3, wz + (s - R) * dih)
            m.quad([a, b, (b[0], b[1] + 0.012, b[2]), (a[0], a[1] + 0.012, a[2])], NACELLE)
        e = p["engines"]
        for at in e["at"]:
            x = side * at * w["half"]
            frac = (abs(x) - R * 0.6) / (w["half"] - R * 0.6)
            le_y = w["y"] + w["sweep"] * frac
            ez = wz + (abs(x) - R) * dih
            if e.get("prop"):
                cz = ez - e["r"] * 0.3 if w["z"] == "high" else ez
                cylinder(m, (x, le_y + e["len"] * 0.3, cz), e["len"], e["r"], NACELLE, inlet=False)
                prop(m, (x, le_y + e["len"] * 0.3 - e["len"] / 2 - 0.005, cz), e["prop"], e.get("blades", 4))
            else:
                cylinder(m, (x, le_y - e["len"] * 0.25, ez - e["r"] * 1.25), e["len"], e["r"], NACELLE)
    if p["engines"].get("rear"):  # engines on pylons beside the rear fuselage (CRJ)
        e = p["engines"]
        zc, _, top, _ = section(e["rear"] + e["len"] * 0.5)
        for side in (1, -1):
            cylinder(m, (side * (R + e["r"] * 1.4), e["rear"], zc + top * 0.35), e["len"], e["r"], NACELLE)
    if p["engines"].get("nose_prop"):
        prop(m, (0, -0.004, -0.1 * R), p["engines"]["nose_prop"], p["engines"].get("blades", 2))
    # Fin, then the tailplane (on the fin's tip for a T-tail).
    f = p["fin"]
    zc, _, top, _ = section(f["y"] + f["root"] * 0.5)
    fz = zc + top * 0.7
    fin_tip_le = (0, f["y"] + f["sweep"], fz + f["h"])
    slab(m, (0, f["y"], fz), (0, f["y"] + f["root"], fz), fin_tip_le, (0, f["y"] + f["sweep"] + f["tip"], fz + f["h"]), R * 0.14, WING, n=6)
    s = p["stab"]
    if s.get("ttail"):
        sy, sz = fin_tip_le[1] - 0.01, fz + f["h"]
    else:
        zc, _, _, _ = section(s["y"] + s["root"] * 0.5)
        sy, sz = s["y"], zc
    for side in (1, -1):
        slab(m, (0, sy, sz), (0, sy + s["root"], sz), (side * s["half"], sy + s["sweep"], sz + s["half"] * 0.06),
             (side * s["half"], sy + s["sweep"] + s["tip"], sz + s["half"] * 0.06), R * 0.1, WING, n=5)
    # Windows (--details only): the guide is massing, not detail, or the model
    # copies its approximations (a window row that follows the tail's upsweep,
    # cockpit panes at the wrong angle) instead of drawing the real aircraft.
    if not DETAILS:
        return m
    nose = p["nose"]
    windows(m, section, nose * 0.62, nose * 0.95, nose * 0.11, 38, 0.8)
    if p.get("windows"):
        windows(m, section, nose * 1.6, 1 - p["tail"] * 0.95, p["windows"], 18, 0.5)
    if p.get("hump"):
        y0, y1, h = p["hump"]
        windows(m, section, nose * 1.7, y1 - 0.1, p["windows"], 62, 0.5)
    if p.get("cabin"):
        a, b = p["cabin"]
        windows(m, section, (a + b) / 2, (a + b) / 2, 1, 30, (b - a) * 0.9)
    return m


def heli(m, p):
    R = p["r"]
    global WIN_H
    WIN_H = R * 0.3

    def section(y):
        if y < 0.45:
            k = math.sqrt(max(0.0, 1 - ((y - 0.24) / 0.25) ** 2))
            return 0.0, R * k, R * k * 1.1, R * k * 0.9
        return 0.25 * R, R * 0.28 * (1 - 0.4 * (y - 0.45) / 0.55), R * 0.3, R * 0.25

    ys = np.linspace(0, 1, 50)
    ring = 24
    secs = [[(section(y)[1] * math.cos(2 * math.pi * i / ring), y,
              section(y)[0] + (section(y)[2] if math.sin(2 * math.pi * i / ring) > 0 else section(y)[3]) * math.sin(2 * math.pi * i / ring))
             for i in range(ring)] for y in ys]
    for j in range(len(secs) - 1):
        for i in range(ring):
            m.quad([secs[j][i], secs[j][(i + 1) % ring], secs[j + 1][(i + 1) % ring], secs[j + 1][i]], BODY)
    slab(m, (0, 0.86, 0.3 * R), (0, 0.98, 0.3 * R), (0, 0.92, 0.3 * R + 0.12), (0, 0.99, 0.3 * R + 0.12), R * 0.15, WING, n=4)
    for side in (1, -1):  # skids
        m.quad([(side * R * 0.8, 0.05, -1.25 * R), (side * R * 0.8, 0.5, -1.25 * R), (side * R * 0.8, 0.5, -1.18 * R), (side * R * 0.8, 0.05, -1.18 * R)], NACELLE)
    hub = (0, 0.28, 1.25 * R)
    for b in range(p["blades"]):
        a = 2 * math.pi * b / p["blades"] + 0.4
        d = (math.cos(a), math.sin(a))
        n = (-d[1] * 0.025, d[0] * 0.025)
        tip = (hub[0] + d[0] * p["rotor"], hub[1] + d[1] * p["rotor"], hub[2])
        m.quad([(hub[0] + n[0], hub[1] + n[1], hub[2]), (tip[0] + n[0], tip[1] + n[1], tip[2]),
                (tip[0] - n[0], tip[1] - n[1], tip[2]), (hub[0] - n[0], hub[1] - n[1], hub[2])], PROP)
    if DETAILS:
        windows(m, section, 0.08, 0.2, 0.06, 35, 1.4)
    return m


def render(mesh, out):
    h, e = math.radians(HEADING), math.radians(ELEVATION)
    fwd = np.array([math.cos(h), -math.sin(h), 0.0])    # where the nose points, in the world
    stbd = np.array([-math.sin(h), -math.cos(h), 0.0])  # the right wing
    up = np.array([0.0, 0.0, 1.0])
    right_c, up_c = np.array([1.0, 0, 0]), np.array([0, math.sin(e), math.cos(e)])
    view = np.array([0, math.cos(e), -math.sin(e)])     # into the screen

    def world(pts):
        return pts[:, :1] * stbd + (-pts[:, 1:2]) * fwd + pts[:, 2:3] * up

    polys = []
    half = LIGHT - view
    half = half / np.linalg.norm(half)
    for pts, col, flat, onorm, part in mesh.faces:
        wp = world(pts)
        depth = wp.mean(0) @ view
        if onorm is not None:
            n = world(onorm[None, :])[0]
            n = n / np.linalg.norm(n)
            if n @ view > 0.02:
                continue  # turned away: hidden behind its own surface
        else:
            n = np.cross(wp[1] - wp[0], wp[2] - wp[0])
            nn = np.linalg.norm(n)
            if nn < 1e-12:
                continue
            n = n / nn
            if n @ view > 0:
                n = -n  # face the camera
        if flat:
            shade = 1.0
        else:
            # Ambient, diffuse and a soft highlight, so round things read round.
            diff = max(0.0, float(n @ LIGHT))
            spec = max(0.0, float(n @ half)) ** 24
            shade = 0.42 + 0.58 * diff + 0.22 * spec
        sx, sy = wp @ right_c, -(wp @ up_c)
        polys.append((depth, np.stack([sx, sy], 1), tuple(min(255, int(min(1.0, c * shade) * 255)) for c in col), part))
    allp = np.concatenate([p[1] for p in polys])
    lo, hi = allp.min(0), allp.max(0)
    W = OUT * SS
    scale = 0.86 * W / (hi - lo).max()
    off = (W - (hi - lo) * scale) / 2 - lo * scale
    img = Image.new("RGB", (W, W), (255, 0, 255))
    ids = Image.new("L", (W, W), 0)  # what's on top at each pixel: 1 the fuselage, 2 anything else
    d, di = ImageDraw.Draw(img), ImageDraw.Draw(ids)
    for depth, pts, col, part in sorted(polys, key=lambda q: -q[0]):
        xy = [tuple(q) for q in pts * scale + off]
        d.polygon(xy, fill=col)
        di.polygon(xy, fill=1 if part == "body" else 2)
    # Windows: clean, identical shapes, only where the fuselage is what shows.
    marks = Image.new("L", (W, W), 0)
    dm = ImageDraw.Draw(marks)
    to_screen = lambda v: np.array([v @ right_c, -(v @ up_c)]) * scale
    for c, along, upv, hl, hh, col in mesh.wins:
        cw = world(c[None, :])[0]
        cs = np.array([cw @ right_c, -(cw @ up_c)]) * scale + off
        a = to_screen(world(along[None, :])[0] - world(np.zeros((1, 3)))[0]) * hl
        u = to_screen(world(upv[None, :])[0] - world(np.zeros((1, 3)))[0]) * hh
        dm.polygon([tuple(cs - a - u), tuple(cs + a - u), tuple(cs + a + u), tuple(cs - a + u)], fill=255)
    body = ids.point(lambda v: 255 if v == 1 else 0)
    from PIL import ImageChops
    img.paste(tuple(int(x * 255) for x in WINDOW), mask=ImageChops.multiply(marks, body))
    img.resize((OUT, OUT), Image.LANCZOS).save(out)


def main():
    fleet = json.loads((HERE / "fleet.json").read_text())["airframes"]
    global DETAILS
    args = [a for a in sys.argv[1:] if a != "--details"]
    DETAILS = len(args) != len(sys.argv) - 1
    types_ = args or list(fleet)
    (HERE / "anchors").mkdir(exist_ok=True)
    for t in types_:
        out = HERE / "anchors" / f"{t}_PROXY.png"
        render(build(fleet[t]["proxy"]), out)
        print(f"{t}: {out.relative_to(HERE)}")


if __name__ == "__main__":
    main()
