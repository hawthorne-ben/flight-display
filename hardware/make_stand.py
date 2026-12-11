# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "manifold3d<4", "trimesh", "networkx", "lxml", "pyvista"]
# ///
"""Desk stand for the 4.3" ES3C43P display: a thin open tube truss that screws
to the board's four corner holes and leans it back STAND_ANGLE degrees.

    uv run hardware/make_stand.py      # writes hardware/model/stand.{stl,3mf,png}

Shape, seen from behind: each side is a chevron. The two posts on that side
(top and bottom hole) are joined through a node pushed inboard, away from the
Wi-Fi antenna on the right edge. An upright drops from each bottom post to the
desk and turns forward into a foot that reaches past the faceplate's front edge.
A strut runs from each chevron node back to a rear foot, and one bar joins the
rear feet along the desk. Once the board is screwed on, the board itself ties
the two sides together.

Screws: M2x8 from the front, through the board's 3.2 mm holes (meant for M3)
and into a 1.9 mm pilot in each post. The posts are centred on the drawing's
hole positions (116.0 x 67.0). The heads sit on the PCB under the faceplate,
which bonds to the glass border afterwards.

Printing: one piece, in its standing pose, the desk side on the bed. Every tube
rises at 45 degrees or steeper, the desk tubes lie flat on the bed, and each
post has a 45-degree gusset under it, so it needs no supports. It can't print
face down: the feet reach in front of the board, so they'd be below the bed.

Building frame: the board's (origin at the PCB centre on its back face, x right,
y up the screen, z toward the viewer: see make_board_model.py). World, for the
standing pose: X right, Y backward (away from the viewer), Z up, desk at Z = 0.
"""
from math import atan2, cos, degrees, radians, sin, sqrt
from pathlib import Path

import numpy as np
import trimesh
from manifold3d import Manifold

OUT = Path(__file__).parent / "model"

# ---- board (display-dimensions.md)
PCB_W, PCB_H = 123.0, 74.0
HOLE_X, HOLE_Y = 58.0, 33.5            # hole centres from the PCB centre (116.0 x 67.0)
BACK_MAX = 3.4                          # tallest part behind the PCB
GLASS_FRONT = 7.88                      # PCB back face to glass front
ANTENNA = (116.14 - PCB_W / 2, PCB_W / 2, PCB_H / 2 - 33.97, PCB_H / 2 - 15.05)  # x0, x1, y0, y1
# ---- faceplate (make_faceplate.py): bonds to the glass front
PLATE_W, PLATE_H = 150.0, 100.0
PLATE_BELOW = 12.47                     # plate bottom edge below the PCB's bottom edge
PLATE_T = 10.0                          # cast plate; a metal one is ~1.5 (the feet still reach past it)

# ---- stand
STAND_ANGLE = 25.0      # lean back from vertical, degrees (the dev stand is 20)
R = 2.25                # tube radius: 4.5 mm tubes
POST_D = 5.0            # posts fit the Ø5 hole pads, which are clear of parts
PILOT_D = 1.9           # M2 into PLA (fit-tested on the Headlands lamp)
PILOT_DEPTH = 9.0
FRAME_Z = -(BACK_MAX + 1.6 + R)        # tube centre plane: 1.6 mm clear of the tallest back part
GUSSET = 2.5            # how far each post's 45-degree gusset runs down the frame
CHEVRON_IN = 20.0       # chevron node: this far inboard of the hole column...
CHEVRON_Y = 6.5         # ...at this height (board y): below the antenna's top, above the buttons
PLATE_CLEAR = 8.0       # faceplate's lowest corner above the desk
FOOT_REACH = 6.0        # front foot tip past the faceplate's front edge
REAR_Y = 65.0           # rear feet, behind the board centre (world Y)
FLAT = 1.05             # desk tubes sit this far into the desk, for a flat footprint ~3.9 mm wide
SEG = 32

TH = radians(STAND_ANGLE)
S, C = sin(TH), cos(TH)
# Board-to-world lift: puts the faceplate's lowest corner (back face, bottom edge) PLATE_CLEAR up.
Z0 = PLATE_CLEAR + (HOLE_Y + 3.5 + PLATE_BELOW) * C - GLASS_FRONT * S


def to_world(p):
    x, y, z = p
    return np.array([x, y * S - z * C, y * C + z * S + Z0])


def to_board(p):
    X, Y, Z = p
    return np.array([X, Y * S + (Z - Z0) * C, -Y * C + (Z - Z0) * S])


def on_desk(X, Y):
    """Board-frame point whose tube rests on the desk at world (X, Y)."""
    return to_board((X, Y, R - FLAT))


def ball(p, r=R):
    return Manifold.sphere(r, SEG).translate(tuple(p))


def tube(a, b, r=R):
    return (ball(a, r) + ball(b, r)).hull()


def path(*pts):
    m = Manifold()
    for a, b in zip(pts, pts[1:]):
        m += tube(a, b)
    return m


def post(x, y):
    """Post from the frame to the PCB back, with a 45-degree gusset under it for printing."""
    cyl = Manifold.cylinder(-FRAME_Z, POST_D / 2, circular_segments=SEG).translate((x, y, FRAME_Z))
    # The gusset stops short of the back keep-out: only the Ø5 post goes in among the parts.
    deep = -(BACK_MAX + 0.2)
    root = Manifold.cylinder(deep - FRAME_Z, POST_D / 2, circular_segments=SEG).translate((x, y, FRAME_Z))
    foot = Manifold.cylinder(0.01, POST_D / 2, circular_segments=SEG).translate((x, y - GUSSET, FRAME_Z))
    return cyl + (root + foot).hull()


def plate_front_y():
    """World Y (negative is forward) of the faceplate's front bottom edge."""
    return to_world((0, -HOLE_Y - 3.5 - PLATE_BELOW, GLASS_FRONT + PLATE_T))[1]


def build():
    tip_y = plate_front_y() - FOOT_REACH
    m = Manifold()
    rear = []
    for sx in (-1, 1):
        hx = sx * HOLE_X
        top, bot = (hx, HOLE_Y, FRAME_Z), (hx, -HOLE_Y, FRAME_Z)
        node = (sx * (HOLE_X - CHEVRON_IN), CHEVRON_Y, FRAME_Z)
        # Upright: the frame plane carried down to the desk under the bottom post.
        bz = FRAME_Z
        by = ((R - FLAT) - Z0 - bz * S) / C
        base = (hx, by, bz)
        tip = on_desk(hx, tip_y)
        rear_foot = on_desk(node[0], REAR_Y)
        rear.append(rear_foot)
        m += path(top, node, bot, base)          # chevron, then the upright
        m += path(tip, base, rear_foot)          # foot forward, desk run back
        m += tube(node, rear_foot)               # rear strut
        m += post(hx, HOLE_Y) + post(hx, -HOLE_Y)
    m += tube(*rear)                             # rear cross bar, on the desk
    for sx in (-1, 1):
        for sy in (-1, 1):
            m -= Manifold.cylinder(PILOT_DEPTH + 0.1, PILOT_D / 2, circular_segments=24).translate(
                (sx * HOLE_X, sy * HOLE_Y, -PILOT_DEPTH))
    # Into the standing pose, then cut the desk flat.
    m = m.rotate((90 - STAND_ANGLE, 0, 0)).translate((0, 0, Z0))
    big = 1000
    return m - Manifold.cube((big, big, big)).translate((-big / 2, -big / 2, -big))


def board_and_plate():
    """The board's parts (from make_board_model.py) and the faceplate, in the standing pose."""
    import importlib.util
    spec = importlib.util.spec_from_file_location("bm", Path(__file__).parent / "make_board_model.py")
    bm = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(bm)
    parts, keepouts, z_front = bm.build()
    board = Manifold()
    for p in parts.values():
        board += p
    plate_cy = -HOLE_Y - 3.5 - PLATE_BELOW + PLATE_H / 2
    plate = Manifold.cube((PLATE_W, PLATE_H, PLATE_T), True).translate((0, plate_cy, GLASS_FRONT + PLATE_T / 2))
    win = Manifold.cube((98.04, 56.36, PLATE_T * 3), True).translate(
        (13.53 + 96.04 / 2 - PCB_W / 2, PCB_H / 2 - 7.47 - 54.36 / 2, GLASS_FRONT))
    plate -= win
    pose = lambda x: x.rotate((90 - STAND_ANGLE, 0, 0)).translate((0, 0, Z0))
    return pose(board), pose(plate), pose(keepouts["keepout_back"]), pose(keepouts["keepout_antenna"])


def to_trimesh(m):
    mesh = m.to_mesh()
    verts = np.array(mesh.vert_properties[:, :3], dtype=np.float64)
    return trimesh.Trimesh(vertices=verts, faces=np.array(mesh.tri_verts), process=True)


def checks(stand, board, plate, ko_back, ko_ant):
    tm = to_trimesh(stand)
    for name, other in (("board", board), ("faceplate", plate), ("back keep-out", ko_back),
                        ("antenna keep-out", ko_ant)):
        v = (stand ^ other).volume()
        print(f"  overlap with {name}: {v:.2f} mm3")
    # Overhangs in the print pose (as standing): faces pointing within 40 degrees of straight down,
    # off the bed.
    n = tm.face_normals
    zc = tm.triangles_center[:, 2]
    steep = (n[:, 2] < -cos(radians(40))) & (zc > 0.3)
    print(f"  overhang steeper than 50 degrees from vertical, off the bed: {tm.area_faces[steep].sum():.1f} mm2")
    # Tipping: push straight into the screen at its top centre. Masses in grams at their centres.
    plate_top = to_world((0, -HOLE_Y - 3.5 - PLATE_BELOW + PLATE_H, GLASS_FRONT + PLATE_T))
    com_board = to_world((0, 0, 3.0))
    com_plate = to_world((0, -HOLE_Y - 3.5 - PLATE_BELOW + PLATE_H / 2, GLASS_FRONT + PLATE_T / 2))
    com_stand = tm.center_mass
    m_stand = tm.volume / 1000 * 1.24
    rear_y = REAR_Y + R
    push = np.array([0, C, S])                 # into the screen: backward and down
    for label, m_plate in (("cast plate ~180 g", 180), ("aluminium plate ~40 g", 40)):
        masses = [(65, com_board), (m_plate, com_plate), (m_stand, com_stand)]
        restoring = sum(mg * (rear_y - p[1]) for mg, p in masses) / 1000 * 9.81 / 1000   # N*m
        r = plate_top - np.array([0, rear_y, 0])
        arm = abs(r[1] * push[2] - r[2] * push[1]) / 1000
        print(f"  tips backward with {label} at a push of {restoring / arm:.1f} N on the top edge")
    lo, hi = tm.bounds
    print(f"stand: {hi[0]-lo[0]:.1f} x {hi[1]-lo[1]:.1f} x {hi[2]-lo[2]:.1f} mm, {tm.volume/1000:.1f} cm3 "
          f"(~{m_stand:.0f} g PLA), watertight={tm.is_watertight}")
    print(f"  foot tip {-(plate_front_y() - FOOT_REACH):.1f} mm ahead of the board centre, "
          f"plate front edge {-plate_front_y():.1f}")
    return tm


def render(tm, board, plate):
    import pyvista as pv
    pv.OFF_SCREEN = True
    ghost = [(to_trimesh(board), "#2c3440", 1.0), (to_trimesh(plate), "#cfc8bc", 0.55)]
    # (title, camera direction from the focus, show the screen)
    views = [("3/4 from behind", (1.0, 1.3, 0.75), True), ("side", (1, 0, 0), True),
             ("3/4 front", (-0.9, -1.2, 0.45), True), ("back, stand only", (0, 1, 0.12), False),
             ("3/4 from behind, stand only", (1.0, 1.3, 0.75), False), ("side, stand only", (1, 0, 0), False)]
    pl = pv.Plotter(shape=(2, 3), window_size=(2100, 1300), off_screen=True)
    for k, (title, d, with_board) in enumerate(views):
        pl.subplot(k // 3, k % 3)
        if with_board:
            for g, col, op in ghost:
                pl.add_mesh(pv.wrap(g), color=col, opacity=op, smooth_shading=False)
        pl.add_mesh(pv.wrap(tm), color="#ece6da", smooth_shading=True, specular=0.2)
        d = np.array(d, float) / np.linalg.norm(d)
        focus = np.array([0, 10, 45.0])
        pl.camera.focal_point = tuple(focus)
        pl.camera.position = tuple(focus + d * 420)
        pl.camera.view_up = (0, 0, 1)
        if title.startswith("side") or title.startswith("back"):
            pl.enable_parallel_projection()
            pl.camera.parallel_scale = 70
        pl.add_text(title, font_size=11)
    pl.screenshot(OUT / "stand.png")


def save(tm):
    OUT.mkdir(exist_ok=True)
    tm.export(OUT / "stand.stl")
    tm.export(OUT / "stand.3mf")


if __name__ == "__main__":
    stand = build()
    board, plate, ko_back, ko_ant = board_and_plate()
    tm = checks(stand, board, plate, ko_back, ko_ant)
    save(tm)
    render(tm, board, plate)
