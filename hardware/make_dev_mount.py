# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "manifold3d", "trimesh", "networkx", "lxml", "matplotlib"]
# ///
"""Minimal back-to-back frame for the dev rig: Adafruit 3.5" HX8357 breakout (#2050)
on posts on one side, Feather ESP32 V2 on standoffs on the other.

    uv run hardware/make_dev_mount.py      # writes hardware/model/dev_mount.{stl,3mf,png}

Prints flat with no supports: the back (z=0) is the Feather side and sits on
the bed; the screen posts rise from the top. The Feather lies flat against the
back and screws up into thickened pads (M2x5), with bars only across its short
ends so the header solder joints along its long edges don't touch the frame.
Screen: M2x6 down through its 3.0 mm holes (meant for M3) into the post tops.

Frame: origin at the plate centre, +Z toward the screen. Units mm.
"""
from pathlib import Path

import numpy as np
import trimesh
from manifold3d import Manifold

OUT = Path(__file__).parent / "model"

# ---- boards (from Adafruit's Eagle files)
TFT_W, TFT_H = 66.04, 96.52            # 2.6 x 3.8 in
TFT_HOLE_DX, TFT_HOLE_DY = 60.96, 91.44  # 3.0 mm plated holes, meant for M3; M2 goes through
FTH_W, FTH_H = 22.86, 50.8             # Feather, long axis along Y here
FTH_HOLE_DX, FTH_HOLE_DY = 17.78, 45.72  # 2.5 mm holes

# ---- screws: same spec as the Headlands lamp (fit-tested there)
M2_PILOT_D = 1.9      # threads into PLA; 1.7 was too tight
POST_D = 5.5          # screen posts
STANDOFF_D = 5.0      # Feather standoffs
# Pilots run the full height of every column (through to the bed).

# ---- antenna tab: flat plate inside the frame, beside the Feather's long edge, for
# the Airgain flex antenna's adhesive. Runs from just clear of the Feather out to
# the side bar's outer edge (fused to it).
ANT_W, ANT_L, ANT_T = 20.0, 40.0, 1.2   # x, y, thickness
ANT_GAP = 1.0                           # clear of the Feather's edge

# ---- frame
PLATE_T = 2.4         # frame bar thickness
BAR_W = 4.0
TFT_POST_H = 8.0      # above the plate: clears the display's back (FPC, header pins)
FTH_PAD_H = 4.0       # Feather pads: total height from the bed, pilot runs from the back
SEG = 48


def bar(x0, y0, x1, y1, w=BAR_W, t=PLATE_T):
    """Flat bar between two points. Joints sit under posts/pads, which round them off."""
    v = np.array([x1 - x0, y1 - y0])
    L = float(np.linalg.norm(v))
    ang = np.degrees(np.arctan2(v[1], v[0]))
    body = Manifold.cube([L, w, t]).translate([0, -w / 2, 0]).rotate([0, 0, ang]).translate([x0, y0, 0])
    return body


def post(x, y, d, h):
    """Screen post rising from the plate top, M2 pilot from its free end."""
    p = Manifold.cylinder(h, d / 2, circular_segments=SEG).translate([x, y, PLATE_T])
    pilot = Manifold.cylinder(PLATE_T + h + 0.02, M2_PILOT_D / 2, circular_segments=24).translate([x, y, -0.01])
    return p, pilot


def pad(x, y):
    """Feather pad from the bed up; pilot runs all the way through."""
    p = Manifold.cylinder(FTH_PAD_H, STANDOFF_D / 2, circular_segments=SEG).translate([x, y, 0])
    pilot = Manifold.cylinder(FTH_PAD_H + 0.02, M2_PILOT_D / 2, circular_segments=24).translate([x, y, -0.01])
    return p, pilot


def build():
    tx, ty = TFT_HOLE_DX / 2, TFT_HOLE_DY / 2
    fx, fy = FTH_HOLE_DX / 2, FTH_HOLE_DY / 2
    corners = [(-tx, -ty), (tx, -ty), (tx, ty), (-tx, ty)]
    fcorners = [(-fx, -fy), (fx, -fy), (fx, fy), (-fx, fy)]

    frame = Manifold()
    for x, y in corners:  # plate-thickness discs under the screen posts tie the bar ends together
        frame += Manifold.cylinder(PLATE_T, POST_D / 2, circular_segments=SEG).translate([x, y, 0])
    for (a, b) in zip(corners, corners[1:] + corners[:1]):  # outer ring through the screen holes
        frame += bar(*a, *b)
    for y in (-fy, fy):  # Feather: short ends only, clear of the header rows
        frame += bar(-fx, y, fx, y)
    for (cx, cy), (fx_, fy_) in zip(corners, fcorners):  # diagonals tie the two rings
        frame += bar(cx, cy, fx_, fy_)

    holes = Manifold()
    for x, y in corners:
        p, h = post(x, y, POST_D, TFT_POST_H)
        frame += p
        holes += h
    for x, y in fcorners:
        p, h = pad(x, y)
        frame += p
        holes += h
    # Antenna tab, flush with the back so it prints flat.
    ax0 = FTH_W / 2 + ANT_GAP
    frame += Manifold.cube([ANT_W, ANT_L, ANT_T]).translate([ax0, -ANT_L / 2, 0])
    return frame - holes


def save(m):
    OUT.mkdir(exist_ok=True)
    mesh = m.to_mesh()
    # Manifold keeps seam duplicates as separate verts; weld them via its merge vectors.
    verts = np.array(mesh.vert_properties[:, :3], dtype=np.float64)
    tris = np.array(mesh.tri_verts)
    remap = np.arange(len(verts))
    remap[np.array(mesh.merge_from_vert, dtype=int)] = np.array(mesh.merge_to_vert, dtype=int)
    tm = trimesh.Trimesh(vertices=verts, faces=remap[tris], process=True)
    tm.export(OUT / "dev_mount.stl")
    tm.export(OUT / "dev_mount.3mf")
    lo, hi = tm.bounds
    print(f"dev_mount: {hi[0]-lo[0]:.1f} x {hi[1]-lo[1]:.1f} x {hi[2]-lo[2]:.1f} mm, "
          f"{tm.volume/1000:.1f} cm3, watertight={tm.is_watertight}")
    return tm


def render(tm):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from mpl_toolkits.mplot3d.art3d import Poly3DCollection

    fig = plt.figure(figsize=(10, 5), dpi=130)
    for i, (elev, azim, title) in enumerate([(35, -60, "screen side"), (-35, -60, "Feather side")]):
        ax = fig.add_subplot(1, 2, i + 1, projection="3d")
        ax.add_collection3d(Poly3DCollection(tm.vertices[tm.faces], facecolors="#d8d4cc",
                                             shade=True, lightsource=matplotlib.colors.LightSource(315, 45)))
        # ghost boards
        for z, w, h, c in [(PLATE_T + TFT_POST_H, TFT_W, TFT_H, "#3060a0"), (-1.6, FTH_W, FTH_H, "#202020")]:
            xs, ys = [-w / 2, w / 2, w / 2, -w / 2], [-h / 2, -h / 2, h / 2, h / 2]
            ax.add_collection3d(Poly3DCollection([list(zip(xs, ys, [z] * 4))], facecolor=c, alpha=0.18, edgecolor=c))
        ax.set_xlim(-50, 50); ax.set_ylim(-50, 50); ax.set_zlim(-50, 50)
        ax.view_init(elev, azim); ax.set_axis_off(); ax.set_title(title)
    fig.tight_layout()
    fig.savefig(OUT / "dev_mount.png")


if __name__ == "__main__":
    render(save(build()))
