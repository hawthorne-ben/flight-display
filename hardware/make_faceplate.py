# /// script
# requires-python = ">=3.11"
# dependencies = ["ezdxf", "matplotlib"]
# ///
"""Flat faceplate for the 4.3" ES3C43P display, as DXF for laser/waterjet cutting
(SendCutSend), plus a preview PNG with the board drawn behind it.

Two variants:
  plain   window with small corner radii
  window  aircraft cabin window: big corner radii (the UI must keep clear of the corners)

The plate has no holes: it's meant to be stuck to the printed frame with VHB tape,
which is quickest to order and needs no hardware.

    uv run hardware/make_faceplate.py   # writes hardware/faceplate/*.dxf and *.png

Board numbers come from display-dimensions.md (front view, mm, origin at the PCB's
top-left corner). Plate coordinates: origin at the plate's top-left, y down.
"""
import math
from pathlib import Path

import ezdxf
import matplotlib.pyplot as plt
from matplotlib.patches import FancyBboxPatch, Rectangle

OUT = Path(__file__).parent / "faceplate"

# ---- board (display-dimensions.md)
PCB_W, PCB_H = 123.0, 74.0
GLASS = dict(x=8.53, y=3.13, w=106.04, h=67.74)
VA = dict(x=13.53, y=7.47, w=96.04, h=54.36)  # VA top is ambiguous (7.22 / 7.72): midpoint
ANTENNA = dict(x=PCB_W - 6.86, y=15.05, w=6.86, h=18.92)

# ---- plate
PLATE_W, PLATE_H, PLATE_R = 150.0, 100.0, 4.0
WINDOW_MARGIN = 1.0  # past the viewing area on every side; glass outside the VA is black, so this only hides tolerance
WINDOW_TOP = 20.0    # plate top edge to window top; the rest goes to a slightly deeper chin
VARIANTS = {"plain": 2.0, "window": 14.0}  # window corner radius

WIN_W, WIN_H = VA["w"] + 2 * WINDOW_MARGIN, VA["h"] + 2 * WINDOW_MARGIN
WIN_X = (PLATE_W - WIN_W) / 2
# Board placement behind the plate, from lining the window up with the viewing area.
PCB_X = WIN_X + WINDOW_MARGIN - VA["x"]
PCB_Y = WINDOW_TOP + WINDOW_MARGIN - VA["y"]


def rounded_rect(x, y, w, h, r):
    """Closed LWPOLYLINE points (x, y, bulge), counter-clockwise in DXF space (y up)."""
    b = math.tan(math.radians(90) / 4)
    # DXF is y-up: flip plate y.
    def P(px, py, bulge=0.0):
        return (px, PLATE_H - py, bulge)
    return [
        P(x + r, y + h), P(x + w - r, y + h, b), P(x + w, y + h - r), P(x + w, y + r, b),
        P(x + w - r, y), P(x + r, y, b), P(x, y + r), P(x, y + h - r, b),
    ]


def write_dxf(name, win_r):
    doc = ezdxf.new("R2010", setup=False)
    doc.units = ezdxf.units.MM
    doc.header["$INSUNITS"] = 4  # millimetres
    msp = doc.modelspace()
    msp.add_lwpolyline(rounded_rect(0, 0, PLATE_W, PLATE_H, PLATE_R), format="xyb", close=True)
    msp.add_lwpolyline(rounded_rect(WIN_X, WINDOW_TOP, WIN_W, WIN_H, win_r), format="xyb", close=True)
    path = OUT / f"faceplate_{name}.dxf"
    doc.saveas(path)
    return path


def preview(name, win_r):
    fig, ax = plt.subplots(figsize=(7.5, 5.4), dpi=150)
    ax.add_patch(FancyBboxPatch((PLATE_R, PLATE_R), PLATE_W - 2 * PLATE_R, PLATE_H - 2 * PLATE_R,
                                boxstyle=f"round,pad={PLATE_R}", fc="#b08d57", ec="#5a4526", lw=1))
    ax.add_patch(FancyBboxPatch((WIN_X + win_r, WINDOW_TOP + win_r), WIN_W - 2 * win_r, WIN_H - 2 * win_r,
                                boxstyle=f"round,pad={win_r}", fc="#14161b", ec="#5a4526", lw=1))
    # Board behind, dashed: PCB, glass, viewing area, antenna keep-out.
    def dashed(d, color, label):
        ax.add_patch(Rectangle((PCB_X + d["x"], PCB_Y + d["y"]), d["w"], d["h"], fill=False, ec=color,
                               ls="--", lw=0.8, label=label))
    dashed(dict(x=0, y=0, w=PCB_W, h=PCB_H), "#2f6fdf", "PCB behind (123 x 74)")
    dashed(GLASS, "#888888", "touch glass")
    dashed(VA, "#3cb371", "viewing area")
    ax.add_patch(Rectangle((PCB_X + ANTENNA["x"], PCB_Y + ANTENNA["y"]), ANTENNA["w"], ANTENNA["h"],
                           fc="#e0483e", alpha=0.45, ec="#e0483e", label="Wi-Fi antenna"))
    ax.set_xlim(-8, PLATE_W + 8)
    ax.set_ylim(PLATE_H + 8, -8)
    ax.set_aspect("equal")
    ax.set_title(f"faceplate_{name}: {PLATE_W:.0f} x {PLATE_H:.0f} mm, window {WIN_W:.1f} x {WIN_H:.1f} R{win_r:g}",
                 fontsize=9)
    ax.legend(loc="lower center", bbox_to_anchor=(0.5, -0.17), ncol=4, fontsize=7, frameon=False)
    ax.tick_params(labelsize=7)
    fig.tight_layout()
    path = OUT / f"faceplate_{name}.png"
    fig.savefig(path)
    plt.close(fig)
    return path


def main():
    OUT.mkdir(exist_ok=True)
    for name, r in VARIANTS.items():
        print(write_dxf(name, r), preview(name, r))
    print(f"window {WIN_W:.2f} x {WIN_H:.2f} at x {WIN_X:.2f}, y {WINDOW_TOP:.2f}")
    print(f"PCB behind the plate at x {PCB_X:.2f}..{PCB_X + PCB_W:.2f}, y {PCB_Y:.2f}..{PCB_Y + PCB_H:.2f}")
    a0 = PCB_X + ANTENNA["x"]
    print(f"antenna under the plate at x {a0:.2f}..{a0 + ANTENNA['w']:.2f} (plate edge {PLATE_W})")


if __name__ == "__main__":
    main()
