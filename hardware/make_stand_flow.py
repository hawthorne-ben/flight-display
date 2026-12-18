# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "scipy", "scikit-image", "manifold3d<4", "trimesh", "networkx", "lxml", "shapely", "matplotlib", "pyvista"]
# ///
"""Desk stand for the stepped cast faceplate: one grown, branching frame.

    uv run hardware/make_stand_flow.py    # hardware/model/stand_flow.{stl,png}

A closed loop lies on the desk, its front tucked under the faceplate. On each side a
limb rises from the loop past the bottom screw, bows inboard (clear of the Wi-Fi
antenna and the USB plug) and out again to the top screw; a rear leg leaves it at the
waist and runs back down into the loop, with a thinner branch splitting off it. One more
line grows from the middle of the loop's front and forks across the board to both limbs.
Limbs are splines with a varying radius, blended where they meet.

Screws: M2x16 from behind, through the limb, the board's hole and a spacer into the
brass inserts in the faceplate's back.

Printing: one piece, standing, loop on the bed, no supports.

World: X right, Y backward (away from the viewer), Z up, desk at Z = 0. Board frame as
in make_board_model.py (origin at the PCB centre on its back face, z toward the viewer).
"""
import importlib.util
from math import cos, radians, sin
from pathlib import Path

import numpy as np
import trimesh
from manifold3d import Manifold, Mesh
from scipy.interpolate import CubicSpline
from skimage.measure import marching_cubes

HERE = Path(__file__).parent
OUT = HERE / "model"
NAME = "stand_flow"

PCB_T, HOLE_X, HOLE_Y, BACK_MAX = 1.6, 58.0, 33.5, 3.4
PLATE_T, PLATE_GAP, PLATE_BOTTOM = 7.7, 2.0, -49.47   # cast plate, held PLATE_GAP off the PCB; its bottom edge in board y
STAND_ANGLE = 25.0
PLATE_CLEAR = 7.5                        # plate's lowest edge above the desk
FRAME_Z = -6.4                           # limb centres behind the PCB's back face
SEAT = 8.8                               # screw heads sit on a small flat here: M2x16 then goes 3.6 mm into the plate, through nut, washer and nut (3.5 mm).
                                         # The casting screw leaves a 5.3 mm hole (4.4 in older casts). At 7.6 the tip hit stone and pushed a nut out
SCREW_D, HEAD_D, POST_D = 2.4, 4.4, 5.0
BLEND = 3.0                              # fillet size where limbs meet
VOX = 0.4

S, C = sin(radians(STAND_ANGLE)), cos(radians(STAND_ANGLE))
Z0 = PLATE_CLEAR - (PLATE_BOTTOM * C + PCB_T * S)


def w(x, y, z):
    """Board frame to world."""
    return np.array([x, y * S - z * C, y * C + z * S + Z0])


def limbs(sx):
    """(points, radii) of one side's limbs; sx = 1 is the right side seen from the front. The two sides are
    siblings, not mirror images: same screws, but the right one forks higher and stands wider at the back."""
    f = FRAME_Z
    bot, top = w(HOLE_X, -HOLE_Y, f - 0.6), w(HOLE_X, HOLE_Y, f - 0.6)   # a little further back, for a full flat under the head
    if sx > 0:
        front = [((56.8, -17.5, 1.6), 1.6), (w(58.0, -42, f), 2.5), (bot, 2.95), (w(51.6, -14, f), 2.4),
                 (w(41.8, 6.5, f - 0.5), 2.6), (w(45.6, 18.5, f), 2.4), (w(52.3, 26.5, f), 2.4), (top, 2.95)]
        # Rear leg and branch start thin, buried in the limb they leave, so the joint doesn't bulge.
        rear = [(w(45.4, 16.5, f), 0.6), (w(41.8, 7.5, f - 0.7), 1.5), ((38.3, 18.2, 37.5), 2.4), ((34.0, 26.5, 20.0), 2.4),
                (foot(28.0), 2.5)]
        branch = [((37.9, 19.2, 35.0), 0.5), ((38.6, 20.4, 28.0), 1.2), ((43.6, 17.6, 14.5), 1.6), (foot(49.6), 2.0)]
    else:
        front = [((56.8, -17.5, 1.6), 1.6), (w(58.0, -42, f), 2.5), (bot, 2.95), (w(49.6, -16.5, f), 2.4),
                 (w(39.6, 1.5, f - 0.5), 2.6), (w(44.0, 15.5, f), 2.4), (w(52.0, 25.5, f), 2.4), (top, 2.95)]
        rear = [(w(43.0, 12.5, f), 0.6), (w(39.7, 2.5, f - 0.7), 1.5), ((34.4, 18.0, 33.5), 2.4), ((28.6, 28.6, 16.5), 2.4),
                (foot(21.0), 2.5)]
        branch = [((34.0, 18.9, 32.0), 0.5), ((34.2, 21.4, 24.5), 1.2), ((38.6, 20.6, 12.5), 1.6), (foot(45.2), 2.0)]
    # No separate bosses: the front limb swells a little at each screw, and ends at the top one.
    return [[((sx * p[0], p[1], p[2]), r) for p, r in l] for l in (front, rear, branch)]


def foot(x):
    """Where a back leg meets the base loop, x out from the middle."""
    c = sample(LOOP)
    c = c[c[:, 1] > 0]
    q = c[np.argmin(np.abs(c[:, 0] - x))]
    return q[0], q[1], 1.6


def middle():
    """One stem from the middle of the base's front, flat against the board's back (it passes between the
    microSD slot and the JST beside it), forking to the two side limbs, the right arm a little higher."""
    f = FRAME_Z

    def land(z, sx):                         # on the side limb's own centre line, thin, so it doesn't make a knuckle
        c = sample(limbs(sx)[0])
        p = c[np.argmin(np.abs(c[:, 2] - z))]
        return tuple(p[:3]), 1.2

    stem = [((-1.5, -24.0, 1.8), 1.6), (w(-2.0, -43, f + 2.0), 2.3), (w(-1.2, -30, f), 2.4), (w(5.0, -17, f), 2.3),
            (w(17.5, -3, f), 2.2), (w(33.5, 11, f), 2.1), land(71, 1)]
    branch = [(w(-1.6, -33, f), 0.6), (w(-3.4, -24.5, f), 1.5), (w(-11.5, -13, f), 2.0), (w(-25.0, -1.5, f), 2.0),
              land(57, -1)]
    return [stem, branch]


CREST = 3.8     # the base's top is dead level, on a whole layer, so its layer lines run even; only its width varies
LOOP = [((x, y, CREST - r), r) for x, y, r in
        [(0, -24.0, 2.4), (32, -24.6, 2.4), (51, -23.5, 2.5), (58.0, -15, 2.6), (55, 0, 2.4), (46, 17, 2.4),
         (30, 33, 2.4), (13, 39, 2.4), (0, 40, 2.4)]]


def sample(pts, closed=False, step=0.3):
    p = np.array([np.r_[q, r] for q, r in pts], float)
    if closed:
        p = np.vstack([p, p[:1]])
    d = np.r_[0, np.cumsum(np.sqrt(np.linalg.norm(np.diff(p[:, :3], axis=0), axis=1)))]   # centripetal
    cs = CubicSpline(d, p, bc_type="periodic" if closed else "natural")
    n = max(int(np.linalg.norm(np.diff(p[:, :3], axis=0), axis=1).sum() / step), 4)
    return cs(np.linspace(0, d[-1], n))


def curves():
    out = [sample(l) for sx in (1, -1) for l in limbs(sx)]
    out += [sample(l) for l in middle()]
    loop = LOOP + [((-q[0], q[1], q[2]), r) for q, r in LOOP[-2:0:-1]]
    return out + [sample(loop, closed=True)]


def field(cvs):
    """Signed distance of each limb on a grid, blended together with a smooth minimum."""
    pts = np.vstack(cvs)
    lo, hi = pts[:, :3].min(0) - 8, pts[:, :3].max(0) + 8
    ax = [np.arange(a, b, VOX, dtype=np.float32) for a, b in zip(lo, hi)]
    F = np.full([len(a) for a in ax], 30.0, np.float32)
    for c in cvs:
        D = np.full_like(F, 30.0)
        for x, y, z, r in c:
            sl = tuple(slice(*np.searchsorted(a, (v - r - 7, v + r + 7))) for a, v in zip(ax, (x, y, z)))
            X, Y, Z = np.ix_(*(a[s] for a, s in zip(ax, sl)))
            D[sl] = np.minimum(D[sl], np.sqrt((X - x) ** 2 + (Y - y) ** 2 + (Z - z) ** 2) - r)
        h = np.maximum(BLEND - np.abs(F - D), 0) / BLEND
        F = np.minimum(F, D) - h * h * BLEND / 4
    return F, lo


def to_manifold(v, f):
    return Manifold(Mesh(np.asarray(v, np.float32), np.asarray(f, np.uint32)))


def pose(m):
    """Board frame to the standing pose."""
    return m.rotate((90 - STAND_ANGLE, 0, 0)).translate((0, 0, Z0))


def cyl(x, y, z0, z1, d):
    return Manifold.cylinder(z1 - z0, d / 2, d / 2, 48).translate((x, y, z0))


def build():
    F, lo = field(curves())
    v, f, _, _ = marching_cubes(F, 0.00137, spacing=(VOX,) * 3)
    tm = trimesh.Trimesh(v + lo, f)
    tm.fix_normals()
    m = to_manifold(tm.vertices, tm.faces)
    deep = -(BACK_MAX + 0.3)
    cut = Manifold()
    for sx in (-1, 1):
        for sy in (-1, 1):
            x, y = sx * HOLE_X, sy * HOLE_Y
            cut += cyl(x, y, -30, 1, SCREW_D) + cyl(x, y, -60, -SEAT, HEAD_D)
    # Nothing but the posts inside the space behind the board.
    keep = Manifold.cube((125.0, 76.0, BACK_MAX + 0.3)).translate((-62.5, -38.0, deep))
    posts = Manifold()
    for sx in (-1, 1):
        for sy in (-1, 1):
            posts += cyl(sx * HOLE_X, sy * HOLE_Y, deep - 2, 0, POST_D)
    m = (m - pose(keep) + pose(posts)) - pose(cut)
    return m - Manifold.cube((1000, 1000, 1000)).translate((-500, -500, -1000))


def load(name):
    spec = importlib.util.spec_from_file_location(name, HERE / f"{name}.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def others():
    parts, keep, _ = load("make_board_model").build()
    board = Manifold()
    for p in parts.values():
        board += p
    plate = load("make_faceplate_cast").plate().rotate((180, 0, 0)).translate((0, PLATE_BOTTOM + 50.0, PCB_T + PLATE_GAP + PLATE_T))
    return {"board": pose(board), "plate": pose(plate), "antenna": pose(keep["keepout_antenna"])}


def to_tm(m):
    g = m.to_mesh()
    return trimesh.Trimesh(np.asarray(g.vert_properties)[:, :3].astype(float), np.asarray(g.tri_verts), process=True)


def checks(m, o):
    tm = to_tm(m)
    for k, g in o.items():
        print(f"  overlap with {k}: {(m ^ g).volume():.2f} mm3")
    drivers = Manifold()
    for sx in (-1, 1):
        for sy in (-1, 1):
            drivers += cyl(sx * HOLE_X, sy * HOLE_Y, -100, -SEAT - 0.1, 4.2)
    print(f"  in the way of a 4 mm screwdriver: {(m ^ pose(drivers)).volume():.2f} mm3")
    n, zc, a = tm.face_normals[:, 2], tm.triangles_center, tm.area_faces
    for lim in (50, 60, 70):
        bad = (n < -sin(radians(lim))) & (zc[:, 2] > 0.4)
        print(f"  faces overhanging more than {lim} deg from vertical: {a[bad].sum():.0f} mm2", end="")
        if bad.any():
            print(f" (z {zc[bad, 2].min():.0f}-{zc[bad, 2].max():.0f})", end="")
        print()
    # Floating starts: every layer's islands must sit on the layer below.
    prev = None
    for z in np.arange(0.1, tm.bounds[1][2], 0.2):
        cs = m.slice(float(z))
        if prev is not None:
            for part in cs.decompose():
                if (part ^ prev).area() < 0.02:
                    b = part.bounds()
                    print(f"  floating start at z={z:.1f}, x {b[0]:.1f}..{b[2]:.1f}, y {b[1]:.1f}..{b[3]:.1f}, {part.area():.2f} mm2")
        prev = cs
    foot = m.slice(0.05).bounds()
    ms = tm.volume / 1000 * 1.24
    plate = to_tm(o["plate"])
    items = [(65, w(0, 0, 3)), (plate.volume / 1000 * 1.9, plate.center_mass), (ms, tm.center_mass)]
    M = sum(k for k, _ in items)
    com = sum(k * p for k, p in items) / M
    top = w(0, PLATE_BOTTOM + 100, PCB_T + PLATE_GAP + PLATE_T)
    tap = w(0, 27, 7.9)
    for label, p in (("plate's top edge", top), ("screen's top", tap)):
        arm = p[2] * C + (p[1] - foot[3]) * S
        print(f"  tips back at {M / 1000 * 9.81 * (foot[3] - com[1]) / arm:.1f} N pushed on the {label}")
    print(f"  balance point y={com[1]:.1f}; contact y {foot[1]:.1f}..{foot[3]:.1f} "
          f"(tilt to tip: {np.degrees(np.arctan2(com[1] - foot[1], com[2])):.0f} deg forward, "
          f"{np.degrees(np.arctan2(foot[3] - com[1], com[2])):.0f} back); plate front edge y={plate.bounds[0][1]:.1f}")
    e = tm.extents
    print(f"{NAME}: {e[0]:.1f} x {e[1]:.1f} x {e[2]:.1f} mm, {tm.volume / 1000:.1f} cm3 (~{ms:.0f} g), "
          f"watertight={tm.is_watertight}, pieces={len([p for p in m.decompose() if p.volume() > 0.01])}")
    return tm


def render(tm, o):
    import pyvista as pv
    g = [(to_tm(o["board"]), "#1f4d3a"), (to_tm(o["plate"]), "#cbbd9f")]
    views = [("from behind", (1.0, 1.3, 0.7), 1), ("side", (1, 0, 0), 1), ("front", (-0.7, -1.3, 0.35), 1),
             ("back", (0, 1, 0.1), 0), ("stand only", (1.0, 1.3, 0.7), 0), ("stand only, front", (-0.8, -1.2, 0.5), 0)]
    pl = pv.Plotter(shape=(2, 3), window_size=(2100, 1300), off_screen=True, border=False)
    for k, (t, d, full) in enumerate(views):
        pl.subplot(k // 3, k % 3)
        pl.set_background("#efeeec")
        for mesh, col in g if full else []:
            pl.add_mesh(pv.wrap(mesh), color=col, ambient=0.25)
        pl.add_mesh(pv.wrap(tm), color="#3b3d42", smooth_shading=True, split_sharp_edges=True, specular=0.5, specular_power=20, ambient=0.2)
        pl.add_mesh(pv.Plane(center=(0, 5, -0.05), direction=(0, 0, 1), i_size=2000, j_size=2000), color="#e2dfd9", lighting=False)
        d = np.array(d, float) / np.linalg.norm(d)
        f = np.array([0, 5, 47.0])
        pl.camera.focal_point, pl.camera.position, pl.camera.view_up = tuple(f), tuple(f + d * 430), (0, 0, 1)
        if t in ("side", "back"):
            pl.enable_parallel_projection()
            pl.camera.parallel_scale = 68
        pl.add_text(t, font_size=11, color="#222222")
    pl.screenshot(OUT / f"{NAME}.png")
    close = [("joints", (0.9, 1.2, 0.5), (44, 8, 38), 150), ("top screw", (0.6, 1, -0.1), (56, 18, 78), 75),
             ("under the plate", (0.9, -1.2, 0.12), (48, -18, 14), 130), ("left side", (-0.9, 1.1, 0.4), (-44, 10, 35), 150)]
    pl = pv.Plotter(shape=(2, 2), window_size=(1600, 1200), off_screen=True, border=False)
    for k, (t, d, f, dist) in enumerate(close):
        pl.subplot(k // 2, k % 2)
        pl.set_background("#efeeec")
        for mesh, col in g:
            pl.add_mesh(pv.wrap(mesh), color=col, ambient=0.25)
        pl.add_mesh(pv.wrap(tm), color="#3b3d42", smooth_shading=True, split_sharp_edges=True, specular=0.5, specular_power=20, ambient=0.2)
        d = np.array(d, float) / np.linalg.norm(d)
        pl.camera.focal_point, pl.camera.position, pl.camera.view_up = f, tuple(np.array(f) + d * dist), (0, 0, 1)
        pl.add_text(t, font_size=11, color="#222222")
    pl.screenshot(OUT / f"{NAME}_close.png")


if __name__ == "__main__":
    stand, o = build(), others()
    tm = checks(stand, o)
    tm.export(OUT / f"{NAME}.stl")
    render(tm, o)
