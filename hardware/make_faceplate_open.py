# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "manifold3d<4", "trimesh", "networkx", "shapely", "lxml", "matplotlib", "scipy"]
# ///
"""Open-face mold for the thick faceplate, cast face UP in Jesmonite: no lid, no vents.

    uv run hardware/make_faceplate_open.py      # model/faceplate_open_*.{stl,png}

Same plate as make_faceplate_cast.py (pocket, window, screw holes, mark); only the way it is cast differs.

  mold (TPU)  its floor makes the plate's back: the pocket, the mark, and four holes the nut stacks stand over
              on M2x8 screws from below. Stops at the back of the lip.
  plug (PLA)  the window: its bevel and square edge, closed on top, level with the face. Drops into the mold and
              is taped from below. The bevel widens toward the open face, so it lifts out upward, before the
              mold is peeled off the back. In one piece with the mold, the bevel would have locked it in.
              A straight edge on the mold's rim and the plug strikes the face off.
  tray (PLA)  a flat frame that lifts the mold so the screw heads hang free; they sit in its rings and locate it.
              The plug fits inside it on the bed: model/faceplate_open_pla.stl is the two together.

Coordinates: as make_faceplate_cast.py, face on z=0 and back at z=THICK. Both parts print, and the mold is
poured, the other way up.
"""
from math import cos, pi, radians, sin

import make_faceplate_cast as fc
import numpy as np
import trimesh
from manifold3d import Manifold

T, W, H, eps = fc.THICK, fc.W, fc.H, fc.eps
OUT, NAME = fc.OUT, "faceplate_open"
FLOOR, WALL = 2.4, 2.4          # floor + one washer leaves 5.3 mm of an M2x8 in the stone; the stand's screws need 4.8
SHOULDER = 1.5                  # the plug rests on the mold by this much, all round: the seam is at the lip's back edge
PLUG_FIT = 0.2                  # collar to mold, each side: snug, TPU gives
PLUG_T, PLUG_TOP = 1.2, 1.0     # its walls and its closed top
PLUG_RIB = 1.2, 4.0             # width, height: stiffen the top, and somewhere to push
LAND_DRAFT = 0.1                # over the window's square edge, so it pulls out cleanly
SCREW_D = 2.1
TRAY_T = 3.0                    # screw head + washer hang 2.3 below the mold
TRAY_OUT, TRAY_IN, TRAY_RIB = 4.0, 3.0, 4.0     # rings under the walls and round the window, ribs between
NEST = 2.5                      # plug to tray on the bed
HEAD_D = 7.0                    # screw head, washer and driver


def outline():
    """Square walls; the front edge rounds over only as far as 45 degrees (the full round would end in a flat
    overhang that traps air and can't be printed). Sanding the face eases the corner that is left."""
    E, sl = fc.EDGE_R, []
    for i in range(13):
        a = radians(45 * i / 12)
        inset, z = E * (1 - cos(a)), E * (sin(pi / 4) - sin(a))
        sl.append(fc.slab(W - 2 * inset, H - 2 * inset, fc.CORNER_R - inset, z, z + eps))
    sl.append(fc.slab(W, H, fc.CORNER_R, T - eps, T))
    return Manifold.batch_hull(sl)


def win(grow, z):
    return fc.slab(fc.WIN_W + 2 * grow, fc.WIN_H + 2 * grow, max(fc.WIN_R + grow, 0.3), z, z + eps)


def window():
    """Bevel from the face to the land, then nearly straight back to the lip."""
    c = fc.CHAMFER
    return fc.pos(0, fc.WIN_CY, Manifold.batch_hull([win(c + LAND_DRAFT, 0), win(LAND_DRAFT, c)])
                  + Manifold.batch_hull([win(LAND_DRAFT, c), win(0, fc.LIP - eps)]))


def opening(grow=0.0, z0=0.0, z1=50.0):
    """Straight hole through the mold that the plug's collar drops into."""
    g = grow - SHOULDER
    return fc.pos(0, fc.WIN_CY, Manifold.batch_hull([win(g, z0), win(g, z1 - eps)]))


def plug():
    """Hollow from below, so it can be pushed out from there. Prints face down."""
    end = T + FLOOR - 0.3
    m = window() + opening(-PLUG_FIT, fc.LIP - 0.5, end)
    m = m - opening(-PLUG_FIT - PLUG_T, PLUG_TOP, end + 1)
    w, h = PLUG_RIB
    ribs = Manifold.cube([fc.WIN_W - 4, w, h]).translate([2 - fc.WIN_W / 2, -w / 2, 0])
    for x in (-fc.WIN_W / 6, fc.WIN_W / 6):
        ribs = ribs + Manifold.cube([w, fc.WIN_H - 4, h]).translate([x - w / 2, 2 - fc.WIN_H / 2, 0])
    return m + fc.pos(0, fc.WIN_CY, ribs.translate([0, 0, PLUG_TOP - 0.1]))


def holes():
    return [(x + fc.PCB_C[0], y + fc.PCB_C[1]) for x, y in fc.HOLES]


def plate():
    return outline() - window() - fc.plug(z1=T + eps) - fc.mark()


def mold():
    box = fc.slab(W + 2 * WALL, H + 2 * WALL, fc.CORNER_R + WALL, 0, T + FLOOR)
    m = box - plate() - window() - opening(z0=-1)
    for h in holes():
        m = m - fc.pos(*h, Manifold.cylinder(FLOOR + 2, SCREW_D / 2, SCREW_D / 2, 32).translate([0, 0, T - 1]))
    return m


def tray():
    z = T + FLOOR
    ow, oh, r = W + 2 * WALL, H + 2 * WALL, fc.CORNER_R + WALL
    clear = plug().project().offset(NEST)
    outer = fc.slab(ow, oh, r, 0, 1).project()
    m = outer - fc.slab(ow - 2 * TRAY_OUT, oh - 2 * TRAY_OUT, r - TRAY_OUT, 0, 1).project()
    m = m + clear.offset(TRAY_IN)
    ribs = [((x, 0), (TRAY_RIB, 300)) for x in (-30, 30)] + [((0, 0), (400, TRAY_RIB))]
    for (x, y), (w, h) in ribs:
        m = m + (Manifold.cube((w, h, 1), True).translate([x, y, 0]).project() ^ outer)
    for h in holes():
        m = m + fc.pos(*h, Manifold.cylinder(1, HEAD_D / 2 + 2, HEAD_D / 2 + 2, 48)).project()
    m = m - clear
    for h in holes():
        m = m - fc.pos(*h, Manifold.cylinder(1, HEAD_D / 2, HEAD_D / 2, 48)).project()
    return m.extrude(TRAY_T).translate([0, 0, z])


def stacks():
    """Nut, 5 mm washer, nut, standing on the floor, and the casting screw (M2x8 with a washer under its head)."""
    m = Manifold()
    for h in holes():
        s = (Manifold.cylinder(3.5, 2.31, 2.31, 6).translate([0, 0, T - 3.5])
             + Manifold.cylinder(0.3, 2.5, 2.5, 32).translate([0, 0, T - 1.9])
             + Manifold.cylinder(8, 1, 1, 24).translate([0, 0, T + FLOOR + 0.3 - 8])
             + Manifold.cylinder(2.3, 2.5, 2.5, 32).translate([0, 0, T + FLOOR]))
        m = m + fc.pos(*h, s)
    return m


def render(p):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from mpl_toolkits.mplot3d.art3d import Poly3DCollection
    from trimesh.intersections import mesh_plane
    col = {"mold": "#5d7386", "tray": "#e8e2d6", "plate": "#cdbfa6", "plug": "#b5654a", "stacks": "#c9a24a"}
    ls = matplotlib.colors.LightSource(300, 50)
    flip = trimesh.transformations.rotation_matrix(np.pi, [1, 0, 0])

    def draw(ax, items, elev, azim, title):
        vs = []
        for k, dz in items:
            m = p[k].copy().apply_transform(flip).apply_translation([0, 0, dz])
            v, f = trimesh.remesh.subdivide_to_size(m.vertices, m.faces, max_edge=4.0)
            ax.add_collection3d(Poly3DCollection(v[f], facecolors=col[k], shade=True, lightsource=ls, linewidths=0))
            vs.append(v)
        v = np.vstack(vs)
        c, s = (v.min(0) + v.max(0)) / 2, (v.max(0) - v.min(0)).max() / 2 * 0.8
        for k, f in enumerate((ax.set_xlim, ax.set_ylim, ax.set_zlim)):
            f(c[k] - s, c[k] + s)
        ax.set_box_aspect((1, 1, 1)); ax.view_init(elev, azim); ax.set_axis_off(); ax.set_title(title, fontsize=12)

    fig = plt.figure(figsize=(17, 8), dpi=110)
    draw(fig.add_subplot(1, 2, 1, projection="3d"), [("mold", 0), ("plug", 22)], 40, -62, "TPU mold, window plug above it")
    draw(fig.add_subplot(1, 2, 2, projection="3d"), [("tray", -45), ("stacks", -18), ("mold", 0), ("plate", 40), ("plug", 75)], 24, -60,
         "tray, screws and nuts, mold, plate, plug")
    fig.tight_layout(); fig.savefig(OUT / f"{NAME}_parts.png"); plt.close(fig)

    fig, axs = plt.subplots(2, 1, figsize=(17, 8), dpi=110)
    hx, hy = holes()[2]
    for ax, n, o, i, lim, what in (
            (axs[0], [1, 0, 0], [8.0, 0, 0], 1, None, "full width, front to back through the window"),
            (axs[1], [0, 1, 0], [0, fc.cy(hy), 0], 0, (40, 82), "one side, through a nut and screw")):
        for k in ("tray", "mold", "plug", "plate", "stacks"):
            sec = p[k].section(plane_origin=o, plane_normal=n)
            if sec is None:
                continue
            from shapely.geometry import Polygon
            from shapely.ops import unary_union
            polys = [Polygon(np.c_[d[:, i], -d[:, 2]]).buffer(0) for d in sec.discrete if len(d) > 3]
            shape = Polygon()
            for q in sorted(polys, key=lambda q: -q.area):
                shape = shape.symmetric_difference(q)
            for q in getattr(shape, "geoms", [shape]):
                ax.fill(*q.exterior.xy, color=col[k], ec="#333", lw=0.8)
                for r in q.interiors:
                    ax.fill(*r.xy, color="white", ec="#333", lw=0.8)
        ax.set_aspect("equal"); ax.grid(alpha=0.25); ax.set_title(what, fontsize=12)
        if lim:
            ax.set_xlim(*lim)
    fig.tight_layout(); fig.savefig(OUT / f"{NAME}_section.png"); plt.close(fig)


if __name__ == "__main__":
    s = {"mold": mold(), "tray": tray(), "plate": plate(), "plug": plug(), "stacks": stacks()}
    flip = trimesh.transformations.rotation_matrix(np.pi, [1, 0, 0])
    p = {k: fc.mesh(m) for k, m in s.items()}
    for k in ("mold", "tray", "plug"):
        m = p[k].copy()
        if k != "plug":                                          # the plug prints face down, as modelled
            m.apply_transform(flip)
        m.apply_translation([0, 0, -m.bounds[0][2]]).export(OUT / f"{NAME}_{k}.stl")
        d = m.bounds[1] - m.bounds[0]
        print(f"{k}: {d.round(2)} mm, {m.volume / 1000:.1f} cm3, watertight={m.is_watertight}, "
              f"pieces={len([x for x in s[k].decompose() if x.volume() > 0.01])}")
        a = m.area_faces[(m.face_normals[:, 2] < -0.72) & (m.triangles_center[:, 2] > 0.05)]
        print(f"   faces steeper than 46 deg overhang, off the bed: {a.sum():.1f} mm2")
    # Both PLA parts as they go on the bed. The tray is flat, so it can lie either way up; the plug is face down.
    pla = trimesh.util.concatenate([p["plug"].copy().apply_translation([0, 0, -p["plug"].bounds[0][2]]),
                                    p["tray"].copy().apply_translation([0, 0, -p["tray"].bounds[0][2]])])
    pla.export(OUT / f"{NAME}_pla.stl")
    print(f"pla plate: {(pla.bounds[1] - pla.bounds[0]).round(1)} mm, {pla.volume / 1000:.1f} cm3, bodies={pla.body_count}, gap on the bed "
          f"{s['plug'].translate([0, 0, -s['plug'].bounding_box()[2]]).min_gap(s['tray'].translate([0, 0, -s['tray'].bounding_box()[2]]), 10):.2f} mm")
    for a, b in (("mold", "tray"), ("mold", "plate"), ("tray", "stacks"), ("mold", "stacks"), ("plug", "mold"), ("plug", "plate"), ("plug", "tray")):
        print(f"overlap {a}/{b}: {(s[a] ^ s[b]).volume():.2f} mm3")
    old = fc.plate()
    print("same back as the closed mold's plate: pocket+mark differ by",
          round(((s['plate'] - old) ^ fc.slab(W - 4, H - 4, 1, fc.LIP, T)).volume(), 1), "mm3 (the old one leaves out the insert holes)")
    lift = [0.1, 0.3, 1, 2, 3, 5, 8, 12]
    print("plug lifting out, worst overlap:", round(max((s["plug"].translate([0, 0, -d]) ^ (s["plate"] + s["mold"])).volume() for d in lift), 2), "mm3")
    inner = fc.slab(W - 4, H - 4, 1, -50, 50)
    print("mold peeling off the back, worst overlap inside the rim:",
          round(max((s["mold"].translate([0, 0, d]) ^ s["plate"] ^ inner).volume() for d in lift), 2), "mm3")
    print("front edge leans in", round(fc.EDGE_R * (1 - cos(pi / 4)), 2), "mm")
    print("brim x", round(fc.GLASS_W / 2 + fc.CLEAR_X - fc.WIN_W / 2, 2), "plug..nut gap",
          round(fc.HOLE_X - 2.5 - fc.GLASS_W / 2 - fc.CLEAR_X - (T - fc.LIP) * np.tan(radians(4)), 2))
    v = s["plate"].volume() / 1000
    print(f"pour {v:.1f} ml, {v * 1.9:.0f} g")
    render(p)
