# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "manifold3d", "trimesh", "networkx", "lxml", "matplotlib"]
# ///
"""Desk stand for the dev rig (make_dev_mount.py): holds the screen landscape,
leaning back STAND_ANGLE degrees from vertical.

    uv run hardware/make_dev_stand.py      # writes hardware/model/dev_stand.{stl,3mf,png}

Two braced side legs just inboard of the mount's corner posts, joined by one
square bar along the desk at the rear feet. Each leg reaches both of that end's screen posts
with a 4 mm pad on a short tab, and nothing sits behind any pad, so a driver
goes straight in from the back. An M2x8 goes in from behind through the pad (2.4 mm clearance)
and into the bottom of the post's through-pilot, so it shares the hole with the
screen screw coming from the front. The rear bar sits REAR_CLEAR behind the
Feather, and the legs stay outside its USB end.

Printed in its standing pose: the desk-contact faces are flat cuts and go on
the bed; no supports needed.

Coordinates while building: the mount's frame (origin at its centre, z=0 its
back face, +z toward the screen, x across the short side, y along the long).
"""
from math import cos, radians, sin
from pathlib import Path

import numpy as np
import trimesh
from manifold3d import CrossSection, Manifold

OUT = Path(__file__).parent / "model"

# ---- from make_dev_mount.py
TFT_HOLE_DX, TFT_HOLE_DY = 60.96, 91.44
POST_D = 5.5
FEATHER_DEPTH = 8.0     # Feather PCB + module/USB, behind the mount's back face

# ---- stand
STAND_ANGLE = 20.0      # lean back from vertical, degrees; 15-30 all work
REAR_CLEAR = 15.0       # rear bar this far behind the Feather
PAD_D, PAD_T = 7.0, 4.0  # screw pads on the posts' back ends (<= 5 mm to screw through)
SCREW_CLEAR_D = 2.4     # M2 clearance
LEG_T = 4.0             # leg plate thickness (along y)
BAR_R = 2.5             # bar half-width in the leg plane / cross-bar radius
LEG_GAP = 0.5           # between the pad's edge and the leg plate
FOOT_FLAT = 1.0         # how far the desk cut bites into the front pad, for a flat foot
SEG = 48


def bar2d(p, q, r=BAR_R):
    return (CrossSection.circle(r, SEG).translate(p) + CrossSection.circle(r, SEG).translate(q)).hull()


def teardrop(r, h):
    """Hole along z, pointed toward +x: +x is "up" once the stand is in its print
    pose, so the hole's roof prints at 45 degrees and needs no support."""
    tip = CrossSection.circle(0.01, 8).translate([r * 2 ** 0.5, 0])
    return (CrossSection.circle(r, 32) + tip).hull().extrude(h)


def leg_plate(cs, y):
    """2D shape in (x, z) -> plate of LEG_T centred on y."""
    return cs.extrude(LEG_T).rotate([90, 0, 0]).translate([0, y + LEG_T / 2, 0])


def build(pose=True):
    th = radians(STAND_ANGLE)
    U = np.array([cos(th), sin(th)])          # world "up" in the mount's (x, z)
    tx, ty = TFT_HOLE_DX / 2, TFT_HOLE_DY / 2
    bottom, top = -tx, tx                      # screen's bottom edge is -x

    # Desk: U.p = c, set so it just bites into the front pad.
    c = cos(th) * (bottom - PAD_D / 2) + sin(th) * (-PAD_T) + FOOT_FLAT

    def on_desk(z):
        """Point on the desk at depth z, lifted by BAR_R*0.8 so the cut flattens the bar."""
        x = (c - sin(th) * z) / cos(th)
        return tuple(np.array([x, z]) + U * BAR_R * 0.8)

    rear_z = -(FEATHER_DEPTH + REAR_CLEAR)
    foot_r = on_desk(rear_z)
    foot_f = on_desk(-PAD_T / 2)
    padA, padB = (bottom, -PAD_T / 2), (top, -PAD_T / 2)

    # Diagonal from the front foot to halfway up the rear upright stiffens the L. (A bar straight
    # from padA to padB would be stiffer, but it would run past the Feather's USB plug.)
    mid = tuple((np.array(padB) + np.array(foot_r)) / 2)
    leg2d = (bar2d(padA, foot_r) + bar2d(padB, foot_r) + bar2d(padA, foot_f) + bar2d(foot_f, foot_r)
             + bar2d(foot_f, mid, BAR_R * 0.9))
    # Legs sit just inboard of the posts so nothing is behind any screw: a driver
    # comes straight in from the back at all four pads. Each pad reaches its leg
    # with a short tab along y.
    leg_y = ty - PAD_D / 2 - LEG_T / 2 - LEG_GAP
    m = Manifold()
    for side in (-1, 1):
        m += leg_plate(leg2d, side * leg_y)
        for x in (bottom, top):
            m += Manifold.cylinder(PAD_T, PAD_D / 2, circular_segments=SEG).translate([x, side * ty, -PAD_T])
            y0, y1 = sorted((side * ty, side * leg_y))
            m += Manifold.cube([PAD_D, y1 - y0, PAD_T]).translate([x - PAD_D / 2, y0, -PAD_T])
    # One cross bar, at the rear feet: square section, its sides along the desk so
    # it sits flat on the bed. (The mid-height one needed a forest of supports.)
    side = 2 * BAR_R
    sq = CrossSection.square([side, side], center=True).rotate(STAND_ANGLE).translate(foot_r)
    span = 2 * leg_y + LEG_T * 0.6
    m += sq.extrude(span).rotate([90, 0, 0]).translate([0, span / 2, 0])

    # Nothing in front of the mount's back face; nothing below the desk.
    big = 1000
    m = m - Manifold.cube([big, big, big]).translate([-big / 2, -big / 2, 0])
    n = np.array([U[0], 0, U[1]])
    m = m.trim_by_plane(n.tolist(), float(c))

    for y in (-ty, ty):
        for x in (bottom, top):
            m -= teardrop(SCREW_CLEAR_D / 2, PAD_T + 2).translate([x, y, -PAD_T - 1])

    if not pose:
        return m
    # Print pose: desk plane onto the bed.
    m = m.rotate([0, STAND_ANGLE - 90, 0])
    lo = m.bounding_box()
    return m.translate([0, 0, -lo[2]])


def save(m):
    OUT.mkdir(exist_ok=True)
    mesh = m.to_mesh()
    verts = np.array(mesh.vert_properties[:, :3], dtype=np.float64)
    remap = np.arange(len(verts))
    remap[np.array(mesh.merge_from_vert, dtype=int)] = np.array(mesh.merge_to_vert, dtype=int)
    tm = trimesh.Trimesh(vertices=verts, faces=remap[np.array(mesh.tri_verts)], process=True)
    tm.export(OUT / "dev_stand.stl")
    tm.export(OUT / "dev_stand.3mf")
    lo, hi = tm.bounds
    print(f"dev_stand: {hi[0]-lo[0]:.1f} x {hi[1]-lo[1]:.1f} x {hi[2]-lo[2]:.1f} mm, "
          f"{tm.volume/1000:.1f} cm3, watertight={tm.is_watertight}")
    return tm


def render(tm):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from mpl_toolkits.mplot3d.art3d import Poly3DCollection

    fig = plt.figure(figsize=(12, 5), dpi=120)
    c = tm.bounds.mean(axis=0)
    for i, (elev, azim, title) in enumerate([(20, -50, "3/4"), (0, -90, "side (screen faces right)"), (60, 30, "from above/behind")]):
        ax = fig.add_subplot(1, 3, i + 1, projection="3d")
        ax.add_collection3d(Poly3DCollection(tm.vertices[tm.faces], facecolors="#d8d4cc", shade=True,
                                             lightsource=matplotlib.colors.LightSource(315, 45)))
        for a, f in zip("xyz", (ax.set_xlim, ax.set_ylim, ax.set_zlim)):
            k = "xyz".index(a)
            f(c[k] - 55, c[k] + 55)
        ax.view_init(elev, azim)
        ax.set_axis_off()
        ax.set_title(title)
    fig.tight_layout()
    fig.savefig(OUT / "dev_stand.png")


if __name__ == "__main__":
    render(save(build()))
