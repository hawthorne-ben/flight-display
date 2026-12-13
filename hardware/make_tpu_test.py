# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "manifold3d", "trimesh", "networkx", "lxml", "matplotlib"]
# ///
"""Small TPU test tray: the faceplate molds' floor and wall thickness on a 30 mm square.

    uv run hardware/make_tpu_test.py   # hardware/model/tpu_test.stl

Hold the floor to a light to find pinholes, then fill it with water over a paper
towel: if it leaks, a mold printed with the same settings will too.
"""
from pathlib import Path

import make_faceplate_cast as c
import make_faceplate_test as fp

SIZE, DEPTH, R = 30.0, 3.4, 3.0

if __name__ == "__main__":
    top = c.FLOOR + DEPTH
    tray = fp.slab(SIZE, SIZE, R, 0, top) - fp.slab(SIZE - 2 * c.WALL, SIZE - 2 * c.WALL, R - 2, c.FLOOR, top + 1)
    m = c.mesh(tray)
    m.export(c.OUT / "tpu_test.stl")
    lo, hi = m.bounds
    print(f"tpu_test: {hi[0]-lo[0]:.1f} x {hi[1]-lo[1]:.1f} x {hi[2]-lo[2]:.1f} mm, floor {c.FLOOR}, walls {c.WALL}, "
          f"{m.volume/1000:.1f} cm3, watertight={m.is_watertight}")
