# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "shapely", "scipy", "matplotlib"]
# ///
"""Small marks for the faceplate's back, raised on the casting lid and debossed in the stone.

    uv run hardware/glyphs.py      # hardware/model/glyphs.png, every option pressed into stone

Each is a shapely shape in mm as you read it on the stone, centred on the origin, about
18 x 9 mm at most. A 0.4 mm nozzle prints the raised mark, so strokes stay >= 0.7 mm wide;
gaps stay >= 0.5 mm where they can, or the stone between strokes would crumble.
"""
from math import cos, pi, radians, sin
from pathlib import Path

import numpy as np
from shapely import affinity
from shapely.geometry import LineString, MultiPoint, Point, Polygon
from shapely.ops import unary_union


def stroke(pts, r0, r1=None):
    """A round-ended stroke whose radius runs from r0 to r1."""
    r1 = r0 if r1 is None else r1
    n = len(pts)
    c = [Point(p).buffer(r0 + (r1 - r0) * k / max(n - 1, 1), 16) for k, p in enumerate(pts)]
    return unary_union([a.union(b).convex_hull for a, b in zip(c, c[1:])])


def arc(p0, p1, bulge, n=24):
    p0, p1 = np.array(p0, float), np.array(p1, float)
    d = p1 - p0
    nrm = np.array([-d[1], d[0]])
    return [tuple(p0 + d * s + nrm * bulge * 4 * s * (1 - s)) for s in np.linspace(0, 1, n)]


def centred(g):
    x0, y0, x1, y1 = g.bounds
    return affinity.translate(g, -(x0 + x1) / 2, -(y0 + y1) / 2)


def fern(length=18.5, pitch=2.15, reach=4.3, bulge=0.09):
    stem = np.array(arc((0, 0), (length, 0), bulge, 200))
    seg = np.r_[0, np.cumsum(np.linalg.norm(np.diff(stem, axis=0), axis=1))]
    at = lambda s: np.array([np.interp(s, seg, stem[:, k]) for k in (0, 1)])
    L = seg[-1]
    parts = [stroke([tuple(p) for p in stem[::8]], 0.5, 0.36)]
    s = 2.6
    while s < L - 1.0:
        u = s / L
        ln = reach * (min(u / 0.28, 1) ** 0.6) * (1 - max(u - 0.28, 0) / 0.72) ** 0.8 + 0.5
        p, q = at(s), at(min(s + 0.2, L))
        th = np.arctan2(*(q - p)[::-1])
        for side in (-1, 1):
            a0, a1 = th + side * radians(66), th + side * radians(40)     # leaflets curve toward the tip
            pts, c = [tuple(p)], p.copy()
            for k in range(8):
                a = a0 + (a1 - a0) * k / 7
                c = c + ln / 8 * np.array([cos(a), sin(a)])
                pts.append(tuple(c))
            parts.append(stroke(pts, 0.48, 0.36))
        s += pitch * (1 - 0.18 * u)
    return unary_union(parts)


def fiddlehead():
    """A fern just uncurling: a spiral on a leaning stem, with a small second one."""
    def one(r, turns, stem):
        th = np.linspace(0, 2 * pi * turns, 90)
        rad = r * (1 - th / th[-1] * 0.82)
        sp = [(rad[k] * cos(th[k]), rad[k] * sin(th[k])) for k in range(len(th))]
        tail = arc((r - stem * 0.18, -stem), (r, 0), -0.06, 16)
        return stroke(tail + sp[1:], 0.62, 0.42)
    big = one(2.9, 1.65, 6.0)
    small = affinity.translate(affinity.scale(one(1.75, 1.25, 3.4), -1, 1, origin=(0, 0)), 6.6, -2.6)
    return affinity.scale(big.union(small), 0.86, 0.86, origin=(0, 0))


def conifers():
    def tree(h, w, x):
        tiers, parts = 3, [Polygon([(x - 0.4, 0), (x + 0.4, 0), (x + 0.4, 1.4), (x - 0.4, 1.4)])]
        for k in range(tiers):
            y0 = 1.1 + (h - 1.1) * k / tiers * 0.86
            y1 = min(y0 + (h - 1.1) * 0.46, h)
            ww = w * (1 - 0.27 * k)
            parts.append(Polygon([(x - ww / 2, y0), (x + ww / 2, y0), (x, y1)]))
        return unary_union(parts).buffer(0.15, 8)
    return unary_union([tree(6.2, 3.4, -4.4), tree(8.0, 4.2, 0), tree(5.2, 3.0, 4.2)]).buffer(0)


def rainier(widen=0.0):
    """Mount Rainier from Seattle: Little Tahoma on the left shoulder, a broad summit, the snow line below."""
    ridge = [(-9.5, 0), (-7.4, 1.0), (-5.9, 2.1), (-5.1, 2.95), (-4.4, 2.75), (-2.7, 4.5), (-1.4, 5.65), (-0.1, 6.05),
             (1.0, 5.85), (2.0, 5.2), (3.5, 3.75), (5.3, 2.25), (7.3, 1.0), (9.5, 0)]
    snow = [(-2.3, 1.55), (-1.4, 2.85), (-0.5, 1.75), (0.45, 3.1), (1.35, 1.7), (2.0, 2.4), (2.7, 1.4)]
    return stroke(ridge, 0.48 + widen).union(stroke(snow, 0.42 + widen))


def rainier_line(widen=0.0):
    """The same skyline as one bold line, for casting: nothing enclosed under it to hold a bubble."""
    ridge = [(-9.5, 0), (-7.3, 1.0), (-5.2, 2.75), (-4.1, 2.85), (-2.5, 4.6), (-1.3, 5.7), (-0.1, 6.05),
             (1.0, 5.85), (2.0, 5.2), (3.5, 3.75), (5.3, 2.25), (7.3, 1.0), (9.5, 0)]
    return stroke(ridge, 0.75 + widen)


def jet():
    """A little airliner climbing away from its trail."""
    body = stroke([(-3.0, 0), (2.6, 0)], 0.5, 0.5).union(stroke([(2.6, 0), (3.4, 0)], 0.5, 0.36))
    wing = Polygon([(0.9, 0), (-0.5, 0), (-2.1, 3.0), (-1.2, 3.0)]).buffer(0.12)
    tail = Polygon([(-2.0, 0), (-2.9, 0), (-3.7, 1.6), (-3.0, 1.6)]).buffer(0.12)
    flip = lambda g: affinity.scale(g, 1, -1, origin=(0, 0))
    plane = unary_union([body, wing, flip(wing), tail, flip(tail)])
    trail = arc((-11.0, -2.0), (-0.6, 0.4), -0.06, 30)
    d = np.subtract(trail[-1], trail[-2])
    plane = affinity.translate(affinity.rotate(plane, np.degrees(np.arctan2(d[1], d[0])), origin=(0, 0)), 4.2, 1.9)
    return plane.union(stroke(trail[:-3], 0.36, 0.42))


GLYPHS = {"fern": fern, "fiddlehead": fiddlehead, "conifers": conifers, "rainier": rainier, "rainier_line": rainier_line, "jet": jet}


def get(name):
    return centred(GLYPHS[name]())


def check(name, g):
    x0, y0, x1, y1 = g.bounds
    thin = g.difference(g.buffer(-0.34).buffer(0.345)).area / g.area
    gaps = g.buffer(0.25).buffer(-0.25).difference(g).area
    print(f"{name}: {x1 - x0:.1f} x {y1 - y0:.1f} mm, {thin * 100:.0f}% thinner than 0.7 mm, "
          f"{gaps:.2f} mm2 of gaps under 0.5 mm, pieces {len(getattr(g, 'geoms', [g]))}")


def pressed(g, half=(12.0, 6.5), px=0.025, depth=0.6):
    """Shaded picture of the glyph debossed in stone, lit from the upper left."""
    import matplotlib.path as mp
    from scipy.ndimage import gaussian_filter, shift
    xs, ys = np.arange(-half[0], half[0], px), np.arange(half[1], -half[1], -px)
    X, Y = np.meshgrid(xs, ys)
    inside = np.zeros(X.size, bool)
    for poly in getattr(g, "geoms", [g]):
        for k, ring in enumerate([poly.exterior, *poly.interiors]):
            inside ^= mp.Path(np.asarray(ring.coords)).contains_points(np.c_[X.ravel(), Y.ravel()])
    inside = inside.reshape(X.shape).astype(float)
    h = -depth * gaussian_filter(inside, 0.06 / px)
    gy, gx = np.gradient(h, px)
    n = np.dstack([-gx, gy, np.ones_like(h)])
    n /= np.linalg.norm(n, axis=2, keepdims=True)
    light = np.array([-0.5, 0.55, 0.67])
    shade = np.clip(n @ light, 0, 1) / light[2]
    lit = np.zeros_like(h)                                  # shadow thrown by the upper-left walls
    for k in range(1, 22):
        d = k * px
        up = shift(h, (d / px * 0.74, d / px * 0.67), order=0, mode="nearest")
        lit = np.maximum(lit, (up - h - d * 0.9) > 0.02)
    shade *= 1 - 0.42 * gaussian_filter(lit, 2)
    rng = np.random.default_rng(3)
    speck = gaussian_filter(rng.normal(size=h.shape), 2.2)
    stone = 1 + 0.010 * speck / speck.std() - 0.16 * (gaussian_filter(rng.random(h.shape), 2.6) > 0.5 + 0.083)
    col = np.array([0.80, 0.745, 0.65])
    return np.clip(col * (shade * stone)[..., None], 0, 1)


if __name__ == "__main__":
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    fig, ax = plt.subplots(2, 3, figsize=(15, 6.6), facecolor="#efeeec")
    for a in ax.flat:
        a.axis("off")
    for a, (k, name) in zip(ax.flat, enumerate(GLYPHS)):
        g = get(name)
        check(name, g)
        x0, y0, x1, y1 = g.bounds
        a.imshow(pressed(g))
        a.set_title(f"{k + 1}. {name}  ({x1 - x0:.0f} x {y1 - y0:.0f} mm)", loc="left", fontsize=13)
    fig.tight_layout()
    fig.savefig(Path(__file__).parent / "model" / "glyphs.png", dpi=110)
