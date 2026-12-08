# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "manifold3d", "trimesh", "networkx", "lxml", "pyvista"]
# ///
"""Reference model of the 4.3" ESP32-S3 display board (lcdwiki ES3C43P outline drawing).

Dimensions come from ES3C43P_outline.pdf and are explained in display-dimensions.md.
Small parts (connectors, module, buttons) are envelopes estimated from the drawing's
back view at about ±0.5 mm. The outline, holes, glass, window and stack-up are drawn
dimensions (±0.2 mm).

Frame: origin at the PCB centre on its BACK face, +Z toward the viewer (screen side),
+X right and +Y up when looking at the screen. Units are mm.

    uv run hardware/make_board_model.py           # writes hardware/model/*
    uv run hardware/make_board_model.py --render  # also writes preview PNGs
"""
import argparse
from pathlib import Path

import numpy as np
import trimesh
from manifold3d import CrossSection, JoinType, Manifold

OUT = Path(__file__).parent / "model"

# ---- drawn dimensions (front view: x from PCB left edge, y from PCB top edge)
PCB_W, PCB_H, PCB_T, PCB_R = 123.0, 74.0, 1.60, 3.0
HOLE_D, HOLE_INSET = 3.2, 3.5
GAP_T, LCD_T, TP_T = 1.50, 3.00, 1.78           # PCB front -> LCD back gap, LCD, touch glass
TP = dict(x=8.53, y=3.13, w=106.04, h=67.74)
LCD = dict(w=105.50, h=67.20)                    # spec-table LCD outline, centred under the glass
VA_TOP = 7.47                                    # drawing gives 7.22 / 7.72 ambiguously; midpoint
VA = dict(x=13.53, y=VA_TOP, w=96.04, h=54.36)
BACK_MAX = 3.40                                  # tallest part behind the PCB

# ---- estimated part envelopes, front-view coords (back view mirrored)
ANTENNA = dict(x=PCB_W - 6.86, y=15.05, w=6.86, h=18.92)
MODULE = dict(x=PCB_W - 25.9, y=15.05, w=25.4, h=18.92, t=3.1)   # ESP32-S3-WROOM-1, antenna toward the right edge
USBC = dict(x=-0.4, y=33.72 - 4.47, w=7.35, h=8.94, t=3.26)      # left edge, overhangs slightly
JST_SIDE = dict(x=0.0, y=PCB_H - 23.38 - 4.05, w=5.6, h=8.1, t=3.4)
JST_BOTTOM_X = (15.95, 30.43, 49.48)                             # centres, bottom edge
JST_BOTTOM = dict(w=9.6, h=5.0, t=3.4)
MICROSD = dict(cx=71.80, w=14.5, h=15.2, t=1.9, y_bottom=PCB_H - 1.0)
BUTTONS_Y = (PCB_H - 21.12, PCB_H - 31.14)                       # centres from top
BUTTON = dict(cx=PCB_W - 5.72, w=3.2, h=4.6, t=1.6)
LCD_FPC = dict(x=27.2, y=25.4, w=22.3, h=20.8, t=1.2)
CAM_FPC = dict(x=93.6, y=43.1, w=7.1, h=11.2, t=1.5)


def box(x, y, w, h, z0, z1):
    """Box from front-view coords (x from left, y from top) to model coords."""
    return Manifold.cube((w, h, z1 - z0)).translate((x - PCB_W / 2, PCB_H / 2 - (y + h), z0))


def pcb():
    outline = CrossSection.square((PCB_W - 2 * PCB_R, PCB_H - 2 * PCB_R), center=True).offset(
        PCB_R, JoinType.Round, circular_segments=48)
    board = outline.extrude(PCB_T)
    for sx in (-1, 1):
        for sy in (-1, 1):
            hole = Manifold.cylinder(PCB_T * 3, HOLE_D / 2, circular_segments=40).translate(
                (sx * (PCB_W / 2 - HOLE_INSET), sy * (PCB_H / 2 - HOLE_INSET), -PCB_T))
            board -= hole
    return board


def build():
    z_lcd0 = PCB_T + GAP_T
    z_tp0 = z_lcd0 + LCD_T
    z_front = z_tp0 + TP_T
    lcd_x = TP["x"] + (TP["w"] - LCD["w"]) / 2
    lcd_y = TP["y"] + (TP["h"] - LCD["h"]) / 2

    parts = {
        "pcb": pcb(),
        "lcd": box(lcd_x, lcd_y, LCD["w"], LCD["h"], z_lcd0, z_tp0),
        "touch_glass": box(TP["x"], TP["y"], TP["w"], TP["h"], z_tp0, z_front - 0.05),
        # Thin plate on the glass marking the visible area: size the bezel window from this.
        "viewing_area": box(VA["x"], VA["y"], VA["w"], VA["h"], z_front - 0.05, z_front),
        "esp32_module": box(MODULE["x"], MODULE["y"], MODULE["w"] - ANTENNA["w"], MODULE["h"], -MODULE["t"], 0)
        + box(ANTENNA["x"], ANTENNA["y"], ANTENNA["w"], ANTENNA["h"], -0.8, 0),
        "usb_c": box(USBC["x"], USBC["y"], USBC["w"], USBC["h"], -USBC["t"], 0),
        "jst_side": box(JST_SIDE["x"], JST_SIDE["y"], JST_SIDE["w"], JST_SIDE["h"], -JST_SIDE["t"], 0),
        "microsd": box(MICROSD["cx"] - MICROSD["w"] / 2, MICROSD["y_bottom"] - MICROSD["h"], MICROSD["w"],
                       MICROSD["h"], -MICROSD["t"], 0),
        "lcd_fpc": box(LCD_FPC["x"], LCD_FPC["y"], LCD_FPC["w"], LCD_FPC["h"], -LCD_FPC["t"], 0),
        "camera_fpc": box(CAM_FPC["x"], CAM_FPC["y"], CAM_FPC["w"], CAM_FPC["h"], -CAM_FPC["t"], 0),
    }
    jst = Manifold()
    for cx in JST_BOTTOM_X:
        jst += box(cx - JST_BOTTOM["w"] / 2, PCB_H - JST_BOTTOM["h"], JST_BOTTOM["w"], JST_BOTTOM["h"],
                   -JST_BOTTOM["t"], 0)
    parts["jst_bottom"] = jst
    btn = Manifold()
    for cy in BUTTONS_Y:
        btn += box(BUTTON["cx"] - BUTTON["w"] / 2, cy - BUTTON["h"] / 2, BUTTON["w"], BUTTON["h"], -BUTTON["t"], 0)
    parts["buttons"] = btn

    # Keep-outs: not physical. Subtract or check against them in the enclosure.
    keepouts = {
        # Everything behind the PCB is crowded up to BACK_MAX; keep the back cover clear of it.
        "keepout_back": box(0, 0, PCB_W, PCB_H, -BACK_MAX, 0) - pcb_hole_pads(),
        # Antenna: no metal or thick material from the back cover to past the glass front.
        "keepout_antenna": box(ANTENNA["x"] - 1.0, ANTENNA["y"] - 1.0, ANTENNA["w"] + 6.0, ANTENNA["h"] + 2.0,
                               -BACK_MAX - 6.0, z_front + 6.0),
    }
    return parts, keepouts, z_front


def pcb_hole_pads():
    """Columns around each hole where standoffs can sit (Ø5 pad), cut out of the back keep-out."""
    pads = Manifold()
    for sx in (-1, 1):
        for sy in (-1, 1):
            pads += Manifold.cylinder(20, 2.5, circular_segments=40).translate(
                (sx * (PCB_W / 2 - HOLE_INSET), sy * (PCB_H / 2 - HOLE_INSET), -10))
    return pads


def to_trimesh(m):
    mesh = m.to_mesh()
    return trimesh.Trimesh(vertices=np.asarray(mesh.vert_properties)[:, :3], faces=np.asarray(mesh.tri_verts),
                           process=False)


COLORS = {
    "pcb": "#1d1d1d", "lcd": "#5a5f66", "touch_glass": "#9fb4c8", "viewing_area": "#101820",
    "esp32_module": "#b8b8bc", "usb_c": "#d8d8dc", "jst_side": "#f2efe6", "jst_bottom": "#f2efe6",
    "microsd": "#c9c9cc", "buttons": "#e8e8e8", "lcd_fpc": "#d0882e", "camera_fpc": "#d0882e",
    "keepout_back": "#3a7bd5", "keepout_antenna": "#e04a3a",
}


def export(parts, keepouts):
    OUT.mkdir(exist_ok=True)
    scene = trimesh.Scene()
    for name, m in {**parts, **keepouts}.items():
        tm = to_trimesh(m)
        tm.visual.face_colors = trimesh.visual.color.hex_to_rgba(COLORS[name])
        tm.export(OUT / f"{name}.stl")
        scene.add_geometry(tm, geom_name=name, node_name=name)
    physical = trimesh.util.concatenate([to_trimesh(m) for m in parts.values()])
    physical.export(OUT / "board_all_parts.stl")
    scene.export(OUT / "board_reference.3mf")
    return scene


def render(scene, z_front):
    import pyvista as pv
    pv.OFF_SCREEN = True
    views = [("front (screen side)", (0, 0, 1), (0, 1, 0)), ("back", (0, 0, -1), (0, 1, 0)),
             ("iso from front-left", (-0.8, -0.9, 1.0), (0, 0, 1)), ("iso from back-right", (0.9, -0.7, -0.8), (0, 0, 1))]
    pl = pv.Plotter(shape=(2, 2), window_size=(1800, 1200), off_screen=True)
    for k, (title, d, up) in enumerate(views):
        pl.subplot(k // 2, k % 2)
        for name, geom in scene.geometry.items():
            ko = name.startswith("keepout")
            pl.add_mesh(pv.wrap(geom), color=COLORS[name], opacity=0.25 if ko else 1.0, show_edges=False)
        d = np.array(d, float) / np.linalg.norm(d)
        pl.camera.focal_point = (0, 0, 0)
        pl.camera.position = tuple(d * 260)
        pl.camera.view_up = up
        if k < 2:
            pl.enable_parallel_projection()
            pl.camera.parallel_scale = 48
        pl.add_text(title, font_size=11)
    out = OUT / "preview.png"
    pl.screenshot(out)
    print("wrote", out)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--render", action="store_true")
    args = ap.parse_args()
    parts, keepouts, z_front = build()
    scene = export(parts, keepouts)
    lo, hi = trimesh.util.concatenate([to_trimesh(m) for m in parts.values()]).bounds
    print(f"physical envelope: {hi - lo} mm  (z {lo[2]:.2f} .. {hi[2]:.2f}; glass front at {z_front:.2f})")
    print("wrote", sorted(p.name for p in OUT.iterdir()))
    if args.render:
        render(scene, z_front)
