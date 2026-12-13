# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "manifold3d", "trimesh", "networkx", "lxml", "matplotlib"]
# ///
"""Pour mold for casting the test faceplate (make_faceplate_test.py) in Jesmonite.

    uv run hardware/make_faceplate_mold.py          # 2/3 size: hardware/model/faceplate_mold_67pct.{stl,3mf,png}
    uv run hardware/make_faceplate_mold.py --scale=1   # the real plate: faceplate_mold_100pct.*
    uv run hardware/make_faceplate_mold.py --test   # the 2 in test piece: faceplate_mold.{stl,3mf,png}
    uv run hardware/make_faceplate_mold.py --tpu --scale=0.5   # TPU mold: faceplate_mold_tpu_50pct.*
    uv run hardware/make_faceplate_mold.py --tpu --scale=1 --thick=3   # thin full-size colour test

TPU (--tpu): PLA molds crack when flexed off the casting. A TPU one (95A) peels off
instead, so it can be sturdier: 2.4 mm walls, a 1.6 mm floor, a hollow window island
with 1.6 mm walls that folds inward. Print at 0.2 mm,
floor on the bed, 2 walls / 100% infill isn't needed: 3 perimeters and 30% gyroid.
For the full-size plate, sit it in a snug box (or anything flat) when pouring so the
floor doesn't sag under the mix.

Two-thirds size by default (--scale=1 for the real 150 x 100 mm plate). The mold is deliberately thin
(WALL, FLOOR) and the window island is a hollow tube (ISLAND_WALL), open top and
bottom, so the whole thing flexes and peels off the casting.

The plate is cast face down: the mold floor forms the front (the window chamfer and
the rounded front edge), and the open top levels under gravity into the flat back.
The window is an island rising from the floor past the fill line.

Above the front rounding and the window chamfer, the cavity walls flare out and the
island tapers in at DRAFT degrees, so the casting lets go once it starts to move.
At 2 degrees that's under 0.1 mm a side over the plate's 2.5 mm of straight edge.

    FLOOR   mold material under the cavity
    THICK   the plate; its back is the fill line
    EXCESS  wall above the fill line, so a full pour doesn't slop over

The plate (make_faceplate_test.py) is rebuilt here face down, without its 0.4 mm
back-edge chamfer: upside down that would be a lip at the fill line, locking the
casting in.

Print it as it stands, floor on the bed. Nothing overhangs: the edge rounding and
the window chamfer both rest on the floor. The cavity floor is a top surface, so
ironing it gives a smoother front face, and fine layers (0.08-0.12 mm) keep the
chamfer and rounding from stepping. A groove round the outside marks the fill line.
"""
from math import radians, sqrt, tan
from pathlib import Path

import make_faceplate_test as fp
import numpy as np
import trimesh

OUT = Path(__file__).parent / "model"

import sys

TEST = "--test" in sys.argv
TPU = "--tpu" in sys.argv
# Plate scale for the flexible mold: 1.0 is the real 150 x 100 mm plate.
SIZE = float(next((x.split("=")[1] for x in sys.argv if x.startswith("--scale=")), "0.67"))
if not TEST:
    fp.PLATE_W, fp.PLATE_H = fp.FULL_W * SIZE, fp.FULL_H * SIZE
    fp.WIN_W, fp.WIN_H = fp.FULL_WIN_W * SIZE, fp.FULL_WIN_H * SIZE
    fp.WIN_CY = fp.PLATE_H / 2 - fp.FULL_WIN_TOP * SIZE - fp.WIN_H / 2
NAME = "faceplate_mold" if TEST else f"faceplate_mold{'_tpu' if TPU else ''}_{round(SIZE * 100)}pct"

# Flexible mold: as thin as a 0.4 mm nozzle prints reliably. Two perimeters for
# walls, three 0.2 mm layers for the floor, and barely any rim above the fill
# line (a tall rim stiffens the top edge). The rim itself is the fill reference.
FLOOR = 1.0 if TEST else 0.6   # under the cavity
EXCESS = 5.0 if TEST else 1.0  # wall above the fill line
WALL = 2.0 if TEST else 0.8    # side walls
ISLAND_WALL = None if TEST else 0.8  # window island as a tube this thick (None: solid)
TAB = None
if TPU:  # flexible material: sturdier walls, a rim to grip, pull tabs
    FLOOR, EXCESS, WALL, ISLAND_WALL = 1.6, 1.0, 2.4, 1.6
    TAB = None  # no pull tabs: TPU peels from the rim fine
MARK_W, MARK_D = 0.6, 0.4  # fill-line groove on the outside walls
DRAFT = 2.0       # degrees, on the cavity walls and the window island

THICK = float(next((x.split("=")[1] for x in sys.argv if x.startswith("--thick=")), fp.THICK))
if THICK != fp.THICK:
    NAME += f"_{THICK:g}mm"


def cavity_and_island():
    """Face down: front on z=0, back (the fill line) at z=THICK, open to the top.
    Turned over about x (not mirrored), so the window moves to the other half in y."""
    eps = 0.01
    t = tan(radians(DRAFT))
    top = THICK + EXCESS
    W, H, R, E = fp.PLATE_W, fp.PLATE_H, fp.CORNER_R, fp.EDGE_R

    # Cavity: convex, a hull of slices. The front rounding at the bottom, then walls
    # flaring out by the draft up past the rim.
    slices = []
    for i in range(17):
        z = E * i / 16
        inset = E - sqrt(max(E**2 - (E - z) ** 2, 0))
        slices.append(fp.slab(W - 2 * inset, H - 2 * inset, R - inset, z, z + eps))
    grow = (top + 1 - E) * t
    slices.append(fp.slab(W + 2 * grow, H + 2 * grow, R + grow, top + 1 - eps, top + 1))
    cavity = fp.Manifold.batch_hull(slices)

    # Island: the window's front opening at the floor, the chamfer up to the window
    # size, then tapering in by the draft up past the rim.
    C = fp.CHAMFER
    shrink = (top + 2 - C) * t
    # Not convex (45 degrees, then 2): two hulls, joined at the top of the chamfer.
    neck = fp.slab(fp.WIN_W, fp.WIN_H, fp.WIN_R, C - eps, C)
    chamfer = fp.Manifold.batch_hull([fp.slab(fp.WIN_W + 2 * C, fp.WIN_H + 2 * C, fp.WIN_R + C, -1, eps), neck])
    taper = fp.Manifold.batch_hull([
        neck, fp.slab(fp.WIN_W - 2 * shrink, fp.WIN_H - 2 * shrink, fp.WIN_R, top + 2 - eps, top + 2)])
    island = (chamfer + taper).translate([0, -fp.WIN_CY, 0])
    return cavity, island


def build():
    top = THICK + EXCESS
    cavity, island = cavity_and_island()
    outer_w, outer_h, outer_r = fp.PLATE_W + 2 * WALL, fp.PLATE_H + 2 * WALL, fp.CORNER_R + WALL
    box = fp.slab(outer_w, outer_h, outer_r, -FLOOR, top)
    mark = (fp.slab(outer_w + 2, outer_h + 2, outer_r + 1, THICK - MARK_W / 2, THICK + MARK_W / 2)
            - fp.slab(outer_w - 2 * MARK_D, outer_h - 2 * MARK_D, outer_r - MARK_D, THICK - 1, THICK + 1))
    mold = box - (cavity - island) - (mark if TEST or TPU else fp.Manifold())
    if TAB:  # a flat tab off each short end, on the bed (no overhang), to peel the wall away
        w, reach, t = TAB
        length = reach + WALL / 2
        for side in (1, -1):
            tab = fp.slab(length, w, min(w / 2, 4.0), -FLOOR, -FLOOR + t)
            mold = mold + tab.translate([side * (outer_w / 2 - WALL / 2 + length / 2), 0, 0])
    if ISLAND_WALL:  # hollow the island right through, floor included, so it squeezes in
        # The island's own shape, inset by its wall all the way up, chamfer included.
        t, C, w = tan(radians(DRAFT)), fp.CHAMFER, ISLAND_WALL
        r = max(fp.WIN_R - w, 0.3)
        shrink = (top + 3 - C) * t
        neck = fp.slab(fp.WIN_W - 2 * w, fp.WIN_H - 2 * w, r, C - 0.01, C)
        base = fp.slab(fp.WIN_W + 2 * C - 2 * w, fp.WIN_H + 2 * C - 2 * w, r + C, -FLOOR - 1, 0.01)
        bore = (fp.Manifold.batch_hull([base, neck]) + fp.Manifold.batch_hull(
            [neck, fp.slab(fp.WIN_W - 2 * shrink - 2 * w, fp.WIN_H - 2 * shrink - 2 * w, r, top + 3 - 0.01, top + 3)]))
        mold = mold - bore.translate([0, -fp.WIN_CY, 0])
    return mold.translate([0, 0, FLOOR])  # floor on the bed


def save(m):
    OUT.mkdir(exist_ok=True)
    mesh = m.to_mesh()
    verts = np.array(mesh.vert_properties[:, :3], dtype=np.float64)
    remap = np.arange(len(verts))
    remap[np.array(mesh.merge_from_vert, dtype=int)] = np.array(mesh.merge_to_vert, dtype=int)
    tm = trimesh.Trimesh(vertices=verts, faces=remap[np.array(mesh.tri_verts)], process=True)
    tm.export(OUT / f"{NAME}.stl")
    tm.export(OUT / f"{NAME}.3mf")
    lo, hi = tm.bounds
    cavity, island = cavity_and_island()
    pour = ((cavity - island) ^ fp.slab(1000, 1000, 1, -1, THICK)).volume() / 1000
    print(f"{NAME}: {hi[0]-lo[0]:.1f} x {hi[1]-lo[1]:.1f} x {hi[2]-lo[2]:.1f} mm, "
          f"fill line {FLOOR + THICK:.1f} mm above the bed, pour {pour:.1f} ml to the line, "
          f"{tm.volume/1000:.1f} cm3 of plastic, watertight={tm.is_watertight}")
    return tm


def render(tm):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from trimesh.intersections import mesh_plane

    # Cross-sections read better than shaded views for a mold.
    fig, axs = plt.subplots(2, 1, figsize=(10, 5.5), dpi=110)
    cuts = [([1, 0, 0], [0, 0, 0], 1, "cut front to back through the middle"),
            ([0, 1, 0], [0, -fp.WIN_CY, 0], 0, "cut left to right through the window island")]
    for ax, (n, o, k, title) in zip(axs, cuts):
        for seg in mesh_plane(tm, n, o):
            ax.plot(seg[:, k], seg[:, 2], "k-", lw=1.2)
        ax.axhline(FLOOR + THICK, color="tab:blue", lw=0.8, ls="--")
        ax.text(ax.get_xlim()[0] if ax.get_xlim() else 0, FLOOR + THICK + 0.3, " fill line", color="tab:blue", fontsize=8)
        ax.set_aspect("equal")
        ax.set_title(title, fontsize=10)
        ax.grid(alpha=0.3)
        ax.set_ylabel("mm")
    fig.tight_layout()
    fig.savefig(OUT / f"{NAME}.png")


if __name__ == "__main__":
    render(save(build()))
