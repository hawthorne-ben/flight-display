# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "manifold3d<4", "trimesh", "networkx", "shapely", "lxml", "matplotlib"]
# ///
"""Closed two-part mold for the thick faceplate, cast face down in Jesmonite.

    uv run hardware/make_faceplate_cast.py            # full size: model/faceplate_cast_*.{stl,png}
    uv run hardware/make_faceplate_cast.py --scale=0.5   # half-size trial of the pour and release

The plate is THICK overall, but only LIP thick around the screen: its back has a
pocket the glass module nests in loosely, so the screen sits just over LIP behind the
face. Spacers (GAP high) hold the back off the PCB and set the glass clearance. Four
M2 brass inserts sit in the thick band at the board's mounting holes, flush with
the back: screws come from behind, through the stand and the board.

Two printed parts:
  face mold (TPU)  the face, the front edge rounding, the window and its chamfer;
                   walls up to the back plane, with draft.
  lid (PLA)        the whole back: the pocket plug, open in the middle
                   the window island keys into, four holes the inserts hang from on
                   M2 screws, a small raised mark that debosses into the back, pour
                   holes (the funnels are separate push-in pieces) and vents, along the
                   edges and up through the plug from the brim round the screen. A skirt round its edge locates it on the mold.

Pour through both funnels at once until mix shows in every vent, tap. While it is still crumbly,
clear the brim vents down to the plug's floor, so they leave no stubs to grip the lid. Once set, unscrew
the inserts' screws, lift the lid, peel the mold. Trim the sprue and vent nubs; they
sit in the margin outside the board, so nothing has to be flush against the PCB.

Coordinates: the casting frame, face on z=0 and back at z=THICK; y is the front
view's y turned over (face down), so the window sits below centre here.
"""
import sys
from math import radians, sqrt, tan
from pathlib import Path

import glyphs
import make_faceplate_test as fp
import numpy as np
import trimesh
from manifold3d import CrossSection, Manifold

OUT = Path(__file__).parent / "model"
S = float(next((x.split("=")[1] for x in sys.argv if x.startswith("--scale=")), "1"))
NAME = "faceplate_cast" if S == 1 else f"faceplate_cast_{round(S * 100)}pct"

# ---- the plate (outline scales; thicknesses don't)
W, H = fp.FULL_W * S, fp.FULL_H * S
WIN_W, WIN_H = fp.FULL_WIN_W * S, fp.FULL_WIN_H * S
WIN_CY = H / 2 - fp.FULL_WIN_TOP * S - WIN_H / 2        # front view, y up from the plate centre
CORNER_R, EDGE_R, WIN_R = fp.CORNER_R, fp.EDGE_R, fp.WIN_R
LIP = 3.0                      # plate in front of the glass
LAND = 0.5                     # square edge left at the window's back; a knife edge would chip
CHAMFER = LIP - LAND           # the window slopes at 45 degrees nearly all the way to the screen
GLASS_TO_PCB = 6.27            # glass front to PCB front: drawing; "just over 6" with calipers
GAP = 2.0                      # plate's back to the PCB: spacers, so the glass clearance isn't cast in stone. Was 3; the first
                               # full cast (6.7 thick) cracked across the bottom on demolding, so 1 mm of it went into the plate
GLASS_GAP = 0.43               # glass front to the lip, with GAP-high spacers
POCKET_D = round(GLASS_TO_PCB + GLASS_GAP - GAP, 2)
THICK = LIP + POCKET_D

# ---- the board, front view, from display-dimensions.md: the viewing area centres in
# the window, so the PCB centre sits this far from the plate centre.
VA_C = (13.53 + 96.04 / 2 - 61.5, 37 - 7.47 - 54.36 / 2)   # VA centre from the PCB centre
PCB_C = (0.0, WIN_CY - VA_C[1] * S)
GLASS_W, GLASS_H = 106.3 * S, 68.0 * S     # measured
CLEAR_X, CLEAR_Y = 1.2, 1.5    # loose around the glass: the cast comes out up to ~1% small (x is limited by the inserts)
INSERT_D, INSERT_L = 3.5, 3.0  # M2 brass threaded insert
# The board's holes; a scaled-down trial moves them out so the pocket wall stays 2.5 mm.
HOLE_X = 58.0 if S == 1 else max(58.0 * S, GLASS_W / 2 + CLEAR_X + 2.0 + INSERT_D / 2)
HOLES = [(sx * HOLE_X, sy * 33.5 * S) for sx in (-1, 1) for sy in (-1, 1)]
SCREW_D = 2.3

# USB-C: on the PCB's back at the left edge, so the plug's body runs out along the plate's back.
USB_Y = 3.28                    # connector centre, up from the PCB centre (display-dimensions.md)
USB_W, USB_D = 14.0, 1.4        # scoop in the plate's back, for a usual plug body (12.4 x 6.5, up to 8 thick)
USB_IN, USB_R = 57.3, 4.0       # full width out to the PCB's edge (61.5), where the plug is widest; rounds off under the board

# ---- molds
DRAFT = 2.0
PLUG_DRAFT = 4.0                # the pocket: PLA grips the stone here, so it gets more. Short sides: the nuts leave no room for more
PLUG_DRAFT_LONG = 10.0          # long sides: most of the grip, and nothing beside them
PLUG_FLOOR, PLUG_WALL = 1.6, 1.4   # the plug is a thin tray, open to the outside, so it flexes off the stone
FLOOR, WALL, ISLAND_WALL = 1.6, 2.4, 1.6   # TPU face mold
KEY = 1.0                       # window island rises this far into the plug's socket
LID_T, SKIRT, SKIRT_W, FIT = 2.0, 3.0, 1.2, 0.3   # thin, so the lid flexes and peels off
NOTCH, NOTCH_LIP = 14.0, 1.0      # mid-way on the short sides the skirt dips to this height, to get a blade under the lid
MARK_W, MARK_D = (24.0, 0.8) if S >= 0.8 else (11.0, 0.6)
POUR_D, VENT_D = (13.0 if S >= 0.8 else 6.0), (8.0 if S >= 0.8 else 2.5)   # half circles on the edge at full size
CORNER_VENT_R = 7.5
EDGE_VENT_STEP = 25.0           # along the long sides, the same step on to the corners
BRIM_VENT_D = 3.0               # up through the plug from the brim: the narrow sides of the plug are 4.7 wide
BRIM_VENT_TAPER = 0.65          # off the radius, bottom to top: the ten stubs helped hold the lid on
FUNNEL_H, FUNNEL_R = (25.0, 13.0) if S >= 0.8 else (10.0, POUR_D / 2 + 5.1)   # tall: the head pushes the mix round
FUNNEL_WALL = 0.9                # two nozzle lines; thicker only at the foot, which sits on the lid
SNAP, SNAP_FIT, GROOVE = 0.30, 0.15, 0.30      # three bumps on the funnel's spigot click into a groove round the pour hole;
                                 # the firmest of the three printed in snap_test(): clicks in and holds (0.25 went untested, 0.20 barely held)

t = tan(radians(DRAFT))
eps = 0.01


def cy(y):
    """Front-view y to the casting frame (turned over about x)."""
    return -y


def pos(x, y, m):
    return m.translate([x, cy(y), 0])


def slab(w, h, r, z0, z1):
    return fp.slab(w, h, r, z0, z1)


def cavity(top):
    """The plate's outline as a cavity: the front rounding, then walls flaring by the draft."""
    E = EDGE_R
    sl = []
    for i in range(17):
        z = E * i / 16
        inset = E - sqrt(max(E**2 - (E - z) ** 2, 0))
        sl.append(slab(W - 2 * inset, H - 2 * inset, CORNER_R - inset, z, z + eps))
    g = (top - E) * t
    sl.append(slab(W + 2 * g, H + 2 * g, CORNER_R + g, top - eps, top))
    return Manifold.batch_hull(sl)


def island(grow=0.0, top=None):
    """The window: its chamfered front opening on the floor, tapering in by the draft up to `top`."""
    top = LIP + KEY if top is None else top
    neck = slab(WIN_W + 2 * grow, WIN_H + 2 * grow, WIN_R + grow, CHAMFER - eps, CHAMFER)
    cham = Manifold.batch_hull([
        slab(WIN_W + 2 * (CHAMFER + grow), WIN_H + 2 * (CHAMFER + grow), WIN_R + CHAMFER + grow, -1, eps), neck])
    s = (top - CHAMFER) * t
    taper = Manifold.batch_hull([neck, slab(WIN_W - 2 * s + 2 * grow, WIN_H - 2 * s + 2 * grow, WIN_R + grow, top - eps, top)])
    return pos(0, WIN_CY, cham + taper)


def plug(shrink=0.0, z0=LIP, z1=THICK + LID_T):
    """The pocket: glass + clearance at the lip, widening by the draft toward the back."""
    w0, h0 = GLASS_W + 2 * CLEAR_X - 2 * shrink, GLASS_H + 2 * CLEAR_Y - 2 * shrink
    g, gy = ((z1 - z0) * tan(radians(d)) for d in (PLUG_DRAFT, PLUG_DRAFT_LONG))
    m = Manifold.batch_hull([slab(w0, h0, 1.0, z0, z0 + eps), slab(w0 + 2 * g, h0 + 2 * gy, 1.0 + g, z1 - eps, z1)])
    return pos(*PCB_C, m)


def mark():
    """Mount Rainier (glyphs.py), raised on the lid: debossed at the bottom centre of the plate's back."""
    def section(widen):
        g = glyphs.affinity.scale(glyphs.rainier_line(widen), MARK_W / 20.5, MARK_W / 20.5, origin=(0, 0))
        g = glyphs.affinity.rotate(glyphs.affinity.translate(g, 0, -3.0 * MARK_W / 20.5), 180, origin=(0, 0))
        rings = []                                   # turned half round: it reads upright from behind
        for poly in getattr(g, "geoms", [g]):
            for k, r in enumerate([poly.exterior, *poly.interiors]):
                c = list(r.coords)[:-1]
                rings.append(c if r.is_ccw == (k == 0) else c[::-1])
        return CrossSection(rings)
    # Stepped sides, 0.15 mm wider at the lid than at the tip, so it pulls out of the stone.
    n = 6
    m = Manifold()
    for k in range(n):
        z = MARK_D * k / n
        m = m + Manifold.extrude(section(0.15 * k / (n - 1)), MARK_D - z + 0.05).translate([0, 0, THICK - MARK_D + z])
    return pos(0, -H / 2 + 0.068 * H, m)


def usb_relief(gap=0.0):
    """Channel in the plate's back for the USB plug: a raised block on the lid. `gap` stops it short of the mold wall."""
    if S < 0.8 or GAP >= 1.0:                # with the plate held off the board, the plug clears it anyway
        return Manifold()
    x0 = -(W / 2 + (THICK - USB_D) * t - gap) if gap else -(W / 2 + 5)
    y = USB_Y - VA_C[1] + WIN_CY
    far = 40.0                               # run well past the side, then cut square at x0
    layers = []
    for k in range(13):                      # quarter-ellipse sides: a soft scoop that releases easily
        u = k / 12
        inset = 2.6 * (1 - sqrt(1 - (1 - u) ** 2))
        x1, w2 = -USB_IN - inset, USB_W - 2 * inset
        layers.append(slab(far, w2, USB_R, THICK - USB_D + USB_D * u, THICK - USB_D + USB_D * u + 0.02)
                      .translate([x1 - far / 2, cy(y), 0]))
    m = Manifold.batch_hull(layers)
    return m ^ Manifold.cube((100, 100, 50)).translate((x0, -50, 0))


def margin_spots():
    """Pour holes and vents, in the margin near the plate's edges."""
    # Vents sit on the cavity's wall, where the mix pushes the air. Full size: see edge_vent().
    g = (THICK - EDGE_R) * t
    vx, vy = W / 2 + g, H / 2 + g
    if S < 0.8:  # one pour hole mid-edge, and a vent opposite, where the two streams meet
        c = VENT_D / 2 + 1.0
        return [(0, H / 2 - 0.07 * H)], [(sx * (vx - c), sy * (vy - c)) for sx in (-1, 1) for sy in (-1, 1)] + [(0.14 * W, -vy + c)]
    # Full size: a pour hole in each short side's wide band, so no stream runs further than a quarter
    # of the way round. They meet somewhere along the long sides, depending on which funnel runs ahead, so
    # vents run evenly from corner to corner. With one in the middle of the mark's side, that side caught
    # two large bubbles.
    return [(-67.0, 0), (67.0, 0)], ([(sx * vx, sy * vy) for sx in (-1, 1) for sy in (-1, 1)]
                                    + [(k * EDGE_VENT_STEP, sy * vy) for sy in (-1, 1) for k in (-2, -1, 0, 1, 2)])


def edge_vent(v):
    """A disc centred on the cavity's edge, cut off by it: a half circle along a side, a quarter in a
    corner. Narrower toward the outside, so the lid lifts off the stub."""
    if S < 0.8:
        return pos(*v, Manifold.cylinder(LID_T + 2, VENT_D / 2, VENT_D / 2, 16).translate([0, 0, THICK - 1]))
    corner = abs(v[0]) > W / 2
    r, g = (CORNER_VENT_R if corner else VENT_D / 2), (THICK - EDGE_R) * t
    def sec(inset, z):
        edge = slab(W + 2 * (g - inset), H + 2 * (g - inset), CORNER_R + g - inset, z, z + eps)
        return edge ^ pos(*v, Manifold.cylinder(2, r - inset, r - inset, 96).translate([0, 0, z - 1]))
    return Manifold.batch_hull([sec(0, THICK - eps), sec(0.25, THICK + LID_T)])


def brim_vents():
    """Vents from the brim round the screen up through the plug, whose flat underside is a roof air can't
    leave. Front view. The stubs end up behind the glass: file them flush."""
    if S < 0.8:
        return []
    x = (GLASS_W / 2 + CLEAR_X + WIN_W / 2 + FIT) / 2
    top = (PCB_C[1] + GLASS_H / 2 + CLEAR_Y + WIN_CY + WIN_H / 2 + FIT) / 2
    bot = (PCB_C[1] - GLASS_H / 2 - CLEAR_Y + WIN_CY - WIN_H / 2 - FIT) / 2
    return [(k, y) for y in (top, bot) for k in (-x, -16, 0, 16, x)]


def vent_bore(d, z0, z1, taper=0.3):
    """Narrower toward the outside, so the lid lifts off the stub."""
    return Manifold.cylinder(z1 - z0 + 2 * eps, d / 2, d / 2 - taper, 48).translate([0, 0, z0 - eps])


def face_mold():
    outer_w, outer_h, outer_r = W + 2 * WALL, H + 2 * WALL, CORNER_R + WALL
    box = slab(outer_w + 2 * (THICK * t), outer_h + 2 * (THICK * t), outer_r, -FLOOR, THICK)
    m = box - (cavity(THICK + 1) - island())
    # Hollow island, open top and bottom, so it folds in as the casting comes off.
    w = ISLAND_WALL
    m = m - island(grow=-w, top=LIP + KEY + 1) - pos(0, WIN_CY, slab(
        WIN_W + 2 * (CHAMFER - w), WIN_H + 2 * (CHAMFER - w), WIN_R, -FLOOR - 1, eps))
    return m  # casting frame; exported floor-down on the bed


def riser(old=6.7):
    """Sits on the rim of a face mold made for an `old` mm plate and raises it to THICK, walls carrying on at
    the same draft: the lip and window don't depend on THICK, so the mold itself is still good."""
    g = old * t
    ring = slab(W + 2 * WALL + 2 * g, H + 2 * WALL + 2 * g, CORNER_R + WALL, old, THICK) - cavity(THICK + 1)
    return ring.translate([0, 0, -old])


def pour_bore():
    r = POUR_D / 2
    return Manifold.cylinder(LID_T + 2, r, r, 96).translate([0, 0, THICK - 1]) + bead(r, GROOVE, 0.7)


def lid():
    mold_w = W + 2 * WALL + 2 * (THICK * t)
    mold_h = H + 2 * WALL + 2 * (THICK * t)
    R = CORNER_R + WALL
    top = slab(mold_w + 2 * (FIT + SKIRT_W), mold_h + 2 * (FIT + SKIRT_W), R + FIT + SKIRT_W, THICK, THICK + LID_T)
    skirt = (slab(mold_w + 2 * (FIT + SKIRT_W), mold_h + 2 * (FIT + SKIRT_W), R + FIT + SKIRT_W, THICK - SKIRT, THICK)
             - slab(mold_w + 2 * FIT, mold_h + 2 * FIT, R + FIT, THICK - SKIRT - 1, THICK + 1))
    # Short sides only: a gap in the long sides' skirt let the lid bow up in the middle.
    skirt = skirt - Manifold.cube((500, NOTCH, SKIRT), True).translate([0, 0, THICK - NOTCH_LIP - SKIRT / 2])
    m = top + skirt + plug(z1=THICK + eps)
    # Open middle: the window island keys into it, and its seam can be sealed and watched from above.
    opening = island(grow=FIT, top=LIP + KEY + FIT).slice(LIP)
    m = m - Manifold.extrude(opening, THICK + LID_T + 2).translate([0, 0, LIP - 1])
    if S >= 0.8:   # hollow the plug from outside; its floor prints as a ledge and needs support from the bed
        m = m - plug(shrink=PLUG_WALL, z1=THICK + LID_T + 1).trim_by_plane([0, 0, 1], LIP + PLUG_FLOOR)
        # Chimneys carry the brim's vents up to the lid's top: any lower and they would drain the mold.
        room = plug(z1=THICK + LID_T) - Manifold.extrude(opening, THICK + LID_T + 2).translate([0, 0, LIP - 1])
        for v in brim_vents():
            r = BRIM_VENT_D / 2 + 1.2
            post = Manifold.cylinder(THICK + LID_T - LIP, r, r, 48).translate([0, 0, LIP])
            # A web to the plug's wall, full height: printed upside down, the post would start loose on the bed.
            web = Manifold.cube([3.0, 6.0, THICK + LID_T - LIP]).translate([-1.5, 0 if cy(v[1]) > 0 else -6.0, LIP])
            m = m + (pos(*v, post + web) ^ room)
    m = m + mark() + usb_relief(gap=0.2)
    for hx, hy in HOLES:
        m = m - pos(hx + PCB_C[0], hy + PCB_C[1], Manifold.cylinder(LID_T + 2, SCREW_D / 2, SCREW_D / 2, 24).translate([0, 0, THICK - 1]))
    pours, vents = margin_spots()
    bore = pour_bore()
    for q in pours:
        m = m - pos(*q, bore)
    for v in vents:
        m = m - edge_vent(v)
    for v in brim_vents():
        m = m - pos(*v, vent_bore(BRIM_VENT_D, LIP, THICK + LID_T, taper=BRIM_VENT_TAPER))
    # Prints top face down, flat on the bed; only the plug's floor needs support, inside the window.
    return m


def bead(r, h, half):
    """A ring of radius r with a V-shaped ridge h high on it, centred half way through the lid."""
    z = THICK + LID_T / 2
    return (Manifold.cylinder(half, r, r + h, 96).translate([0, 0, z - half])
            + Manifold.cylinder(half, r + h, r, 96).translate([0, 0, z]))


def spigot(snap=SNAP):
    """Fills the pour hole, flush with the lid's underside so it leaves no dent. Only three short
    bumps, so the thin wall flexes as they go in; the groove runs all round, so it still twists off."""
    r = POUR_D / 2 - SNAP_FIT
    m = Manifold.cylinder(LID_T - 0.1 + eps, r, r, 96).translate([0, 0, THICK + 0.1])
    bumps = Manifold()
    for k in range(3):
        bumps = bumps + Manifold.cube([20, 4.0, 20]).translate([0, -2.0, THICK - 5]).rotate([0, 0, 120 * k])
    return m + (bead(r, snap, 0.6) ^ bumps)


def funnel():
    """One per pour hole (two at full size). Separate, so the lid prints flat: it clicks into the pour hole. Prints rim down."""
    z, r = THICK + LID_T, POUR_D / 2
    foot = r + 1.6 + (FUNNEL_R - r - 1.6) * 2.5 / FUNNEL_H - FUNNEL_WALL     # inside, 2.5 mm up
    f = (Manifold.cylinder(FUNNEL_H, r + 1.6, FUNNEL_R, 96).translate([0, 0, z]) + spigot()
         - Manifold.cylinder(2.5 + eps, r - 1.2, foot, 96).translate([0, 0, z - eps])
         - Manifold.cylinder(FUNNEL_H - 2.5 + eps, foot, FUNNEL_R - FUNNEL_WALL, 96).translate([0, 0, z + 2.5 - eps])
         - Manifold.cylinder(LID_T + 1, r - 1.2, r - 1.2, 96).translate([0, 0, z - LID_T]))
    return pos(*margin_spots()[0][0], f)


def snap_test():
    """A chip of lid with one pour hole, and three stub funnels with lighter and firmer bumps
    (one, two and three notches in the rim): print first, keep the one that clicks."""
    r, z = POUR_D / 2, THICK
    chip = Manifold.cube([26, 26, LID_T]).translate([-13, -13, z]) - pour_bore()
    out = chip.rotate([180, 0, 0]).translate([0, 0, z + LID_T])
    for k, sn in enumerate((SNAP - 0.10, SNAP - 0.05, SNAP)):
        m = (Manifold.cylinder(5, r + 1.6, r + 1.6, 96).translate([0, 0, z + LID_T]) + spigot(sn)
             - Manifold.cylinder(20, r - 1.2, r - 1.2, 96).translate([0, 0, z - 1]))
        for j in range(k + 1):
            m = m - Manifold.cube([6, 1.2, 1.2]).translate([r - 3, -0.6, z + LID_T + 4]).rotate([0, 0, 25 * j])
        out = out + m.rotate([180, 0, 0]).translate([25 + 20 * k, 0, z + LID_T + 5])
    return out


def inserts():
    m = Manifold()
    for hx, hy in HOLES:
        m = m + pos(hx + PCB_C[0], hy + PCB_C[1],
                    Manifold.cylinder(INSERT_L, INSERT_D / 2, INSERT_D / 2, 24).translate([0, 0, THICK - INSERT_L]))
    return m


def spacers():
    """Four each of three heights, to set the glass clearance on the real parts. Prints as is."""
    m = Manifold()
    for r, h in enumerate((GAP - 0.4, GAP, GAP + 0.4)):
        for k in range(4):
            c = Manifold.cylinder(h, 2.75, 2.75, 48) - Manifold.cylinder(h + 2, 1.15, 1.15, 32).translate([0, 0, -1])
            m = m + c.translate([k * 9, r * 12, 0])
    return m


def plate():
    body = cavity(THICK) ^ slab(1000, 1000, 1, 0, THICK)
    return body - island() - plug(z1=THICK + 1) - mark() - inserts() - usb_relief()


def mesh(m):
    t_ = m.to_mesh()
    v = np.array(t_.vert_properties[:, :3], dtype=np.float64)
    remap = np.arange(len(v))
    remap[np.array(t_.merge_from_vert, dtype=int)] = np.array(t_.merge_to_vert, dtype=int)
    return trimesh.Trimesh(vertices=v, faces=remap[np.array(t_.tri_verts)], process=True)


def render(parts):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from mpl_toolkits.mplot3d.art3d import Poly3DCollection

    ls = matplotlib.colors.LightSource(300, 50)

    def fine(m):  # matplotlib sorts whole faces by depth: small faces sort right
        v, f = trimesh.remesh.subdivide_to_size(m.vertices, m.faces, max_edge=4.0)
        return trimesh.Trimesh(v, f, process=False)

    def draw(ax, items, elev, azim, title, span=None):
        items = [(fine(m), c) for m, c in items]
        allv = np.vstack([m.vertices for m, _ in items])
        c = (allv.min(0) + allv.max(0)) / 2
        span = span or (allv.max(0) - allv.min(0)).max() / 2 + 2
        for m, col in items:
            ax.add_collection3d(Poly3DCollection(m.vertices[m.faces], facecolors=col, shade=True, lightsource=ls,
                                                 linewidths=0))
        for k, f in enumerate((ax.set_xlim, ax.set_ylim, ax.set_zlim)):
            f(c[k] - span, c[k] + span)
        ax.set_box_aspect((1, 1, 1))
        ax.view_init(elev, azim)
        ax.set_axis_off()
        ax.set_title(title, fontsize=11)

    TPU, PLA, CAST, BRASS = "#3d4b57", "#e8e2d6", "#cdbfa6", "#c9a24a"
    mold, lid_, cast, ins = parts["mold"], parts["lid"], parts["plate"], parts["inserts"]
    up = lambda m, dz: m.copy().apply_translation([0, 0, dz])

    # Assembled and exploded.
    fig = plt.figure(figsize=(16, 8), dpi=110)
    draw(fig.add_subplot(1, 2, 1, projection="3d"), [(mold, TPU), (lid_, PLA)], 28, -55, "assembled, ready to pour")
    draw(fig.add_subplot(1, 2, 2, projection="3d"),
         [(mold, TPU), (up(cast, 25), CAST), (up(ins, 45), BRASS), (up(lid_, 70), PLA)],
         22, -55, "exploded: face mold, casting, inserts, lid")
    fig.tight_layout()
    fig.savefig(OUT / f"{NAME}_assembly.png")

    # The parts on their own.
    flip = lambda m: m.copy().apply_transform(trimesh.transformations.rotation_matrix(np.pi, [1, 0, 0]))
    fig = plt.figure(figsize=(16, 10), dpi=110)
    draw(fig.add_subplot(2, 2, 1, projection="3d"), [(mold, TPU)], 40, -60, "face mold (TPU), as printed")
    draw(fig.add_subplot(2, 2, 2, projection="3d"), [(flip(lid_), PLA)], 35, -60, "lid (PLA), as printed: upside down")
    front = flip(cast)
    draw(fig.add_subplot(2, 2, 3, projection="3d"), [(front, CAST)], 30, -70, "the plate, front")
    draw(fig.add_subplot(2, 2, 4, projection="3d"), [(cast, CAST), (ins, BRASS)], 40, -110, "the plate, back: pocket, inserts, mark")
    fig.tight_layout()
    fig.savefig(OUT / f"{NAME}_parts.png")

    # Section through the window and a pair of inserts.
    from trimesh.intersections import mesh_plane
    fig, axs = plt.subplots(2, 1, figsize=(16, 8), dpi=110)
    x_ins = HOLES[2][0] + PCB_C[0]
    for ax, x0, what in [(axs[0], 0.0, "through the middle: window, pocket, lip"),
                         (axs[1], x_ins, f"through a pair of inserts (x = {x_ins:.0f})")]:
        for mm, col in [(mold, TPU), (cast, "#b08d4f"), (lid_, "#8a8478")]:
            for seg in mesh_plane(mm, [1, 0, 0], [x0, 0, 0]):
                ax.plot(seg[:, 1], seg[:, 2], "-", color=col, lw=1.4)
        ax.set_aspect("equal")
        ax.grid(alpha=0.3)
        ax.set_title(f"cut front to back {what}: TPU mold (blue-grey), casting (tan), lid (grey)", fontsize=11)
        ax.set_ylabel("mm")
    fig.tight_layout()
    fig.savefig(OUT / f"{NAME}_section.png")


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    m_mold, m_lid, m_plate, m_ins = face_mold(), lid(), plate(), inserts()
    parts = {"mold": mesh(m_mold), "lid": mesh(m_lid), "plate": mesh(m_plate.translate([0, 0, 0])), "inserts": mesh(m_ins),
             "funnel": mesh(funnel())}
    parts["mold"].copy().apply_translation([0, 0, FLOOR]).export(OUT / f"{NAME}_mold.stl")
    parts["lid"].copy().apply_transform(trimesh.transformations.rotation_matrix(np.pi, [1, 0, 0])).export(OUT / f"{NAME}_lid.stl")
    parts["plate"].export(OUT / f"{NAME}_plate.stl")
    parts["funnel"].copy().apply_transform(trimesh.transformations.rotation_matrix(np.pi, [1, 0, 0])).export(OUT / f"{NAME}_funnel.stl")
    if S == 1:
        sp = mesh(spacers())
        sp.export(OUT / "faceplate_spacers.stl")
        mesh(riser()).export(OUT / "faceplate_cast_riser.stl")
        # Everything in PLA on one plate: the lid, the spacers behind it, a funnel either side of them.
        both = parts["lid"].copy().apply_transform(trimesh.transformations.rotation_matrix(np.pi, [1, 0, 0]))
        both.apply_translation(-both.bounds[0])
        sp = sp.copy().apply_translation([both.bounds[1][0] / 2 - sp.bounds[:, 0].mean(), both.bounds[1][1] + 5 - sp.bounds[0][1], 0])
        fs = []
        for x in (both.bounds[1][0] * 0.2, both.bounds[1][0] * 0.8):
            f = parts["funnel"].copy().apply_transform(trimesh.transformations.rotation_matrix(np.pi, [1, 0, 0]))
            fs.append(f.apply_translation([x - f.bounds[:, 0].mean(), both.bounds[1][1] + 5 - f.bounds[0][1], -f.bounds[0][2]]))
        trimesh.util.concatenate([both, sp, *fs]).export(OUT / "faceplate_pla_plate.stl")
        mesh(snap_test()).export(OUT / "faceplate_funnel_snap_test.stl")
    solids = {"mold": m_mold, "lid": m_lid, "plate": m_plate, "inserts": m_ins, "funnel": funnel()}
    names = list(solids)
    for a_, b_ in [(a, b) for k, a in enumerate(names) for b in names[k + 1:]]:
        v = (solids[a_] ^ solids[b_]).volume()
        if v > 0.5:
            print(f"WARNING: {a_} and {b_} overlap by {v:.1f} mm3")
    for k, m in solids.items():
        if k != "inserts" and len([x for x in m.decompose() if x.volume() > 0.01]) != 1:
            print(f"WARNING: {k} is in more than one piece")
    pour = m_plate.volume() / 1000
    for k, m in parts.items():
        lo, hi = m.bounds
        print(f"{NAME} {k}: {hi[0]-lo[0]:.1f} x {hi[1]-lo[1]:.1f} x {hi[2]-lo[2]:.1f} mm, "
              f"{m.volume/1000:.1f} cm3, watertight={m.is_watertight}")
    print(f"pour {pour:.0f} ml, about {pour * 1.9:.0f} g mixed ({pour * 1.9 * 0.75:.0f} g powder, {pour * 1.9 * 0.25:.0f} g liquid)")
    render(parts)
