"""Mock of the stylised above-the-clouds scene for the plane panel (356x480 on the ES3C43P).

Always above the clouds; no weather and no ground. Flat colour layers with a
few tones each, drawn at block resolution (2x2) like the board:
  sky bands + sun or moon + stars, two mountain ranges, a cloud sea in rows
  that scroll faster toward the viewer, a few high wisps, then the plane.
The horizon sits low so the white plane is framed by sky, not cloud.
Only the time of day (palette) and how full the cloud sea is (partly..full) vary.

  uv run --with pillow --with numpy --with scipy python tools/preview/sky_mock.py
"""
import math
import pathlib
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/sprites"))
from build import unpack  # noqa: E402

PW, PH = 356, 480
W, H = PW // 2, PH // 2
# The sprites' camera: 12 degrees down, the plane heading 47 degrees from
# screen-right toward the viewer. The scene uses the same camera, so the horizon
# sits above the plane and the clouds stream back past it along its track.
PITCH, HEADING = math.radians(12), math.radians(47)
F = H / (2 * math.tan(math.radians(22.5)))      # 45 degree vertical field of view
CY = H * 0.5
HY = int(CY - F * math.tan(PITCH))              # horizon row
CAM_H = 3.0                                     # height above the cloud deck
SPEED = 0.25                                    # deck units per frame
PLANE_SCALE = 1.0  # sprites are built at full size (build.py SIZE)

PALETTES = {
    "noon": dict(outline=(40, 70, 120), sky=[(46, 104, 178), (66, 128, 198), (96, 154, 212), (138, 186, 226)],
                 sun=((255, 246, 214), 0.84, 0.14, 9), far=(122, 150, 186), far_lit=(150, 176, 206),
                 near=(92, 120, 160), near_lit=(118, 146, 182), snow=(236, 244, 250),
                 lit=(232, 240, 250), mid=(204, 220, 240), shade=(160, 184, 216), gap=(104, 144, 196),
                 wisp=(236, 244, 252), plane=(1, 1, 1)),
    "sunset": dict(outline=(70, 44, 84), sky=[(52, 58, 118), (112, 76, 132), (196, 104, 112), (246, 160, 104)],
                   sun=((255, 222, 150), 0.72, 0.9, 11), far=(150, 96, 124), far_lit=(196, 120, 118),
                   near=(104, 70, 108), near_lit=(150, 90, 108), snow=(252, 196, 160),
                   lit=(244, 190, 160), mid=(214, 144, 140), shade=(156, 100, 128), gap=(104, 72, 116),
                   wisp=(255, 196, 160), plane=(1.0, 0.86, 0.76)),
    "night": dict(outline=(8, 10, 22), sky=[(8, 12, 30), (14, 20, 44), (22, 30, 60), (34, 44, 78)],
                  sun=((240, 238, 222), 0.8, 0.22, 6), far=(30, 38, 66), far_lit=(40, 50, 82),
                  near=(20, 26, 48), near_lit=(28, 36, 60), snow=(96, 108, 140),
                  lit=(96, 108, 144), mid=(70, 80, 114), shade=(46, 54, 86), gap=(24, 30, 54),
                  wisp=(70, 82, 118), plane=(0.66, 0.7, 0.84)),
}


def bands(img, cols):
    """The sky as flat bands with a one-row checker between them."""
    n = len(cols)
    for y in range(HY):
        t = (y / HY) ** 1.3 * n
        i = min(n - 1, int(t))
        img[y] = cols[i]
        if i + 1 < n and t - i > 0.85:                       # dither the seam
            img[y, (y & 1)::2] = cols[i + 1]


def ridge(seed, base, amp):
    x = np.arange(W * 3, dtype=np.float32)                   # wide, so it can scroll
    rng = np.random.default_rng(seed)
    y = np.zeros_like(x)
    f, a = 1.0 / W, 1.0
    for _ in range(3):
        y += a * np.sin(2 * math.pi * f * x + rng.uniform(0, 6.3))
        f, a = f * 2.4, a * 0.4
    y = (y - y.min()) / (y.max() - y.min())
    return (base - amp * y ** 1.7).astype(int)


RIDGES = [ridge(4, HY + 1, 30), ridge(2, HY + 2, 16)]


def mountains(img, p, scroll):
    for k, (r, c, cl) in enumerate(zip(RIDGES, (p["far"], p["near"]), (p["far_lit"], p["near_lit"]))):
        off = int(scroll * (0.02 + 0.03 * k)) % W            # far range moves slowest
        rr = np.roll(r, -off)[:W]
        for x in range(W):
            top = rr[x]
            col = cl if rr[min(W - 1, x + 2)] >= rr[max(0, x - 2)] else c   # sunward faces lighter
            img[max(0, top):HY + 1, x] = col
            if k == 0 and top < HY - 22:
                img[max(0, top):HY - 22 + (x % 3 == 0), x] = p["snow"]


def sun(img, p):
    col, fx, fy, r = p["sun"]
    cx, cy = fx * W, fy * HY
    yy, xx = np.mgrid[0:H, 0:W]
    d = np.hypot(xx - cx, yy - cy)
    halo = (d < r + 3) & (yy < HY)
    img[halo] = img[halo] * 0.75 + np.asarray(col, np.float32) * 0.25
    img[(d < r) & (yy < HY)] = col


def stars(img):
    rng = np.random.default_rng(3)
    for _ in range(70):
        x, y = rng.integers(0, W), rng.integers(0, HY - 30)
        img[y, x] = (200, 210, 240) if rng.uniform() < 0.7 else (120, 130, 170)


def project(X, Z):
    """A point on the deck (X right, Z ahead) to screen (x, y, scale)."""
    depth = Z * math.cos(PITCH) + CAM_H * math.sin(PITCH)
    yc = -Z * math.sin(PITCH) + CAM_H * math.cos(PITCH)   # below the view axis
    return W / 2 + F * X / depth, CY + F * yc / depth, F / depth


Z0, Z1 = 3.5, 70.0
def puffs(cover):
    rng = np.random.default_rng(5)
    n = int(700 + 2600 * cover)
    out = []
    for _ in range(n):
        if rng.uniform() < 0.25 + 0.75 * cover:
            out.append((rng.uniform(-1, 1), rng.uniform(0, 1), rng.uniform(0.35, 0.8)))
    return out


def cloud_sea(img, p, cover, t):
    """Puffs scattered on a flat deck, drifting back along the plane's track."""
    img[HY:] = p["gap"] if cover < 1 else (np.asarray(p["gap"], np.float32) + p["shade"]) / 2
    vx, vz = -math.cos(HEADING) * SPEED, math.sin(HEADING) * SPEED
    items = []
    for u, v, size in puffs(cover):
        Z = Z0 + (v * (Z1 - Z0) + vz * t) % (Z1 - Z0)
        half = Z * 0.55 + 4
        X = (u * half + vx * t + half) % (2 * half) - half
        x, y, k = project(X, Z)
        items.append((Z, x, y, size * k))
    for Z, cx, y, rr in sorted(items, reverse=True):
        if cx < -2 * rr or cx > W + 2 * rr or y - rr > H:
            continue
        top, bot = int(y - rr * 0.9), int(y + rr * 0.3)
        for yy in range(top, bot + 1):
            if not HY <= yy < H:
                continue
            dy = (yy - y) / (rr * 0.9)                       # -1 at the top of the dome
            half = rr * 1.5 * math.sqrt(max(0.0, 1 - min(dy, 0) ** 2))
            if dy > 0:                                        # a flat, shaded base
                half *= 1 - dy * 1.2
            a, b = max(0, int(cx - half)), min(W, int(cx + half) + 1)
            if a < b:
                img[yy, a:b] = p["lit"] if dy < -0.5 else p["mid"] if dy < 0.0 else p["shade"]
    for y in range(HY, min(H, HY + 3)):            # a soft line where the deck meets the sky
        img[y] = img[y] * 0.5 + np.asarray(p["mid"], np.float32) * 0.5


def wisps(img, p, scroll):
    """A couple of long, flat high-altitude streaks drifting by."""
    for k, (y, ln, speed) in enumerate(((HY * 0.3, 26, 0.25), (HY * 0.7, 18, 0.4))):
        x = (W * (0.2 + 0.5 * k) - scroll * speed) % (W + ln) - ln
        for j in range(2):
            a, b = int(x + j * 6), int(x + ln - j * 4)
            img[int(y) + j, max(0, a):max(0, min(W, b))] = p["wisp"]


def plane(img, p, name, bob):
    rgb, a = unpack((ROOT / "tools/sprites/out" / f"{name}.spr").read_bytes())
    big = lambda arr: np.asarray(Image.fromarray((arr * 255).astype(np.uint8)).resize(
        (int(arr.shape[1] * PLANE_SCALE), int(arr.shape[0] * PLANE_SCALE)), Image.LANCZOS), np.float32) / 255
    rgb, a = big(rgb), big(a)
    rgb = rgb * np.asarray(p["plane"], np.float32)
    h, w = a.shape
    ox, oy = (W - w) // 2, int(CY) - h // 2 + bob
    reg = img[oy:oy + h, ox:ox + w]
    reg = img[oy:oy + h, ox:ox + w]
    img[oy:oy + h, ox:ox + w] = reg * (1 - a[..., None]) + rgb * 255


def frame(pal, cover, sprite, scroll=0.0, bob=0):
    p = PALETTES[pal]
    img = np.zeros((H, W, 3), np.float32)
    bands(img, p["sky"])
    if pal == "night":
        stars(img)
    sun(img, p)
    wisps(img, p, scroll)
    mountains(img, p, scroll)
    cloud_sea(img, p, cover, scroll)
    plane(img, p, sprite, bob)
    return Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).resize((PW, PH), Image.NEAREST)


def main():
    out = ROOT / "tools/preview/out/sky_mock"
    out.mkdir(parents=True, exist_ok=True)
    shots = [("noon", 0.6, "B748_DLH"), ("noon", 1.0, "A320_WHITE"), ("sunset", 0.7, "B789_WHITE"),
             ("sunset", 1.0, "B748_DLH"), ("night", 0.65, "B738_WHITE"), ("night", 1.0, "DH8D_WHITE")]
    sheet = Image.new("RGB", (3 * (PW + 8) + 8, 2 * (PH + 8) + 8), (24, 24, 24))
    for i, (pal, cover, spr) in enumerate(shots):
        sheet.paste(frame(pal, cover, spr, scroll=40), (8 + (i % 3) * (PW + 8), 8 + (i // 3) * (PH + 8)))
    sheet.save(out / "sheet.png")
    full = Image.open(ROOT / "tools/preview/out/05_emirates_heavy.png").convert("RGB")
    full.paste(frame("noon", 0.6, "B748_DLH", scroll=40), (0, 0))
    full.save(out / "full_noon.png")
    frames = [frame("noon", 0.6, "B748_DLH", scroll=s, bob=round(math.sin(s / 6)))
              for s in range(60)]
    frames[0].save(out / "loop.gif", save_all=True, append_images=frames[1:], duration=80, loop=0)
    print(out)


if __name__ == "__main__":
    main()
