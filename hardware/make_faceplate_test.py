# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "manifold3d", "trimesh", "networkx", "lxml", "matplotlib"]
# ///
"""Small test print of the faceplate: the full plate (make_faceplate.py) scaled down
so the window is about 2 in wide, to try the window chamfer and the rounded corners
and edges before committing to the real thing.

    uv run hardware/make_faceplate_test.py   # writes hardware/model/faceplate_test.{stl,3mf,png}

Only the outline scales. The thickness, chamfer and edge rounding stay full size,
since how they look and feel is what's being tested.

Print it face up, back on the bed: the front face comes out as the smooth top
surface, and the chamfer and front rounding lean outward, so no supports.

Coordinates: origin at the plate centre on its back face, +z toward the viewer,
y up (the window sits nearer the top, as on the real plate).
"""
from math import sqrt
from pathlib import Path

import numpy as np
import trimesh
from manifold3d import CrossSection, Manifold

OUT = Path(__file__).parent / "model"

# ---- full-size plate (make_faceplate.py)
FULL_W, FULL_H = 150.0, 100.0
FULL_WIN_W, FULL_WIN_H = 98.04, 56.36  # viewing area + 1 mm a side
FULL_WIN_TOP = 20.0                    # plate top edge to window top

# ---- test piece
WIN_TARGET = 50.8   # window width, mm (2 in)
SCALE = WIN_TARGET / FULL_WIN_W
THICK = 4.0         # plate thickness (not scaled)
CORNER_R = 4.0      # outer corners, seen from the front
EDGE_R = 1.5        # rounding along the front edge of the outline
BACK_CHAMFER = 0.4  # small chamfer on the back edge, against elephant's foot
WIN_R = 1.5         # window corners
CHAMFER = 1.5       # 45-degree chamfer into the window from the front face

PLATE_W, PLATE_H = FULL_W * SCALE, FULL_H * SCALE
WIN_W, WIN_H = FULL_WIN_W * SCALE, FULL_WIN_H * SCALE
WIN_CY = PLATE_H / 2 - FULL_WIN_TOP * SCALE - WIN_H / 2  # window centre, y up from plate centre
SEG = 64            # circle segments


def rrect(w, h, r):
    """Rounded rectangle centred on the origin."""
    r = max(min(r, w / 2 - 0.01, h / 2 - 0.01), 0.01)
    dx, dy = w / 2 - r, h / 2 - r
    return CrossSection.batch_hull([CrossSection.circle(r, SEG).translate([sx * dx, sy * dy])
                                    for sx in (-1, 1) for sy in (-1, 1)])


def slab(w, h, r, z0, z1):
    return Manifold.extrude(rrect(w, h, r), z1 - z0).translate([0, 0, z0])


def build(back_chamfer=BACK_CHAMFER):
    """The plate, back face on z=0. make_faceplate_mold.py uses it with no back chamfer."""
    # Body: convex, so it's the hull of a stack of thin rounded-rectangle slices
    # that trace the back chamfer and the front edge rounding.
    eps = 0.01
    slices = [slab(PLATE_W - 2 * back_chamfer, PLATE_H - 2 * back_chamfer, CORNER_R - back_chamfer, 0, eps),
              slab(PLATE_W, PLATE_H, CORNER_R, back_chamfer, THICK - EDGE_R)]
    steps = 16
    for i in range(1, steps + 1):
        z = THICK - EDGE_R + EDGE_R * i / steps
        inset = EDGE_R - sqrt(max(EDGE_R**2 - (z - (THICK - EDGE_R)) ** 2, 0))
        slices.append(slab(PLATE_W - 2 * inset, PLATE_H - 2 * inset, CORNER_R - inset, z - eps, z))
    body = Manifold.batch_hull(slices)

    # Window: straight through, then a 45-degree chamfer opening toward the front.
    window = slab(WIN_W, WIN_H, WIN_R, -1, THICK + 1)
    flare = Manifold.batch_hull([
        slab(WIN_W, WIN_H, WIN_R, THICK - CHAMFER, THICK - CHAMFER + eps),
        slab(WIN_W + 2 * (CHAMFER + 1), WIN_H + 2 * (CHAMFER + 1), WIN_R + CHAMFER + 1, THICK + 1 - eps, THICK + 1),
    ])
    return body - (window + flare).translate([0, WIN_CY, 0])


def save(m):
    OUT.mkdir(exist_ok=True)
    mesh = m.to_mesh()
    verts = np.array(mesh.vert_properties[:, :3], dtype=np.float64)
    remap = np.arange(len(verts))
    remap[np.array(mesh.merge_from_vert, dtype=int)] = np.array(mesh.merge_to_vert, dtype=int)
    tm = trimesh.Trimesh(vertices=verts, faces=remap[np.array(mesh.tri_verts)], process=True)
    tm.export(OUT / "faceplate_test.stl")
    tm.export(OUT / "faceplate_test.3mf")
    lo, hi = tm.bounds
    print(f"faceplate_test: {hi[0]-lo[0]:.1f} x {hi[1]-lo[1]:.1f} x {hi[2]-lo[2]:.1f} mm, "
          f"window {WIN_W:.1f} x {WIN_H:.1f} (front opening {WIN_W + 2*CHAMFER:.1f} x {WIN_H + 2*CHAMFER:.1f}), "
          f"scale {SCALE:.3f}, {tm.volume/1000:.1f} cm3, watertight={tm.is_watertight}")
    return tm


def render(tm):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from mpl_toolkits.mplot3d.art3d import Poly3DCollection

    fig = plt.figure(figsize=(12, 5), dpi=120)
    c = tm.bounds.mean(axis=0)
    span = max(tm.extents) / 2 + 2
    for i, (elev, azim, title) in enumerate([(35, -60, "3/4 front"), (90, -90, "front"), (8, -90, "bottom edge")]):
        ax = fig.add_subplot(1, 3, i + 1, projection="3d")
        ax.add_collection3d(Poly3DCollection(tm.vertices[tm.faces], facecolors="#d8d4cc", shade=True,
                                             lightsource=matplotlib.colors.LightSource(315, 45)))
        for k, f in enumerate((ax.set_xlim, ax.set_ylim, ax.set_zlim)):
            f(c[k] - span, c[k] + span)
        ax.view_init(elev, azim)
        ax.set_axis_off()
        ax.set_title(title)
    fig.tight_layout()
    fig.savefig(OUT / "faceplate_test.png")


if __name__ == "__main__":
    render(save(build()))
