#!/usr/bin/env python3
"""Aircraft sprites for the board, from the generated masters and liveries (docs/sprites_proposal.md).

  uv run --with pillow --with numpy --with scipy python tools/sprites/build.py [--only B748_DLH ...]

For every anchors/<TYPE>_WHITE.png and raw/<TYPE>_<ICAO>.png:
  1. key out the magenta background (and its spill on the edges)
  2. lock a livery to its white master: same outline and scale; reject it if the
     model moved a wing or engine (outlines differ by more than --max-drift)
  3. crop, scale the plane to SIZE * planeSizeFrac (planes.cpp) in a SIZE square
  4. 4x4 Bayer-dither the premultiplied colour to RGB565, alpha kept as 8 bits
  5. write out/<NAME>.spr (format below) and out/contact_sheet.png (2x, day and night)

.spr: "SPR1", u16 w, h, flags (bit 0: premultiplied RGB565 + A8), reserved;
then h row headers {u16 x0, x1} (empty row: 0, 0); then for each non-empty row
(x1 - x0) u16 RGB565, then (x1 - x0) u8 alpha. Little-endian throughout.
"""
import argparse
import json
import zlib
import math
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SIZE = 156  # sprite px; drawn 2x (312 px on the ES3C43P), one sprite px per 2x2 block
SAME_SIZE = True
BAYER = (np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) + 0.5) / 16


def size_frac(length_m, span_m):
    """Every type at the same size: proportions and windows carry the scale, and the
    liveries get the room. (Was planes.cpp planeSizeFrac, 0.5 at 10 m to 1.0 at 75 m.)"""
    if SAME_SIZE:
        return 1.0
    m = max(length_m, span_m)
    f = 0.5 + 0.5 * math.log(max(m, 10.0) / 10.0) / math.log(75.0 / 10.0)
    return min(1.0, f)


def key(path):
    """RGB float colour (background removed) and alpha, both 0..1."""
    a = np.asarray(Image.open(path).convert("RGB")).astype(np.float32) / 255
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    magenta = np.minimum(r, b) - g  # 1 on the background, ~0 on paint
    alpha = np.clip((0.75 - magenta) / (0.75 - 0.25), 0, 1)
    alpha[alpha < 0.08] = 0
    # Keep the aircraft only: the biggest solid piece and whatever touches it
    # (a rotor disc, a strut). Smudges in the model's background are dropped.
    from scipy import ndimage
    solid, n = ndimage.label(ndimage.binary_dilation(alpha > 0.5, iterations=6))
    if n > 1:
        sizes = ndimage.sum(np.ones_like(alpha), solid, range(1, n + 1))
        alpha[solid != 1 + int(np.argmax(sizes))] = 0
    # Un-mix the background from edge pixels: observed = a * paint + (1 - a) * bg,
    # with bg the model's actual magenta (rarely exactly #FF00FF).
    border = np.concatenate([a[:8].reshape(-1, 3), a[-8:].reshape(-1, 3), a[:, :8].reshape(-1, 3), a[:, -8:].reshape(-1, 3)])
    bg = np.median(border, 0)
    safe = np.maximum(alpha, 0.05)[..., None]
    rgb = np.clip((a - (1 - alpha[..., None]) * bg) / safe, 0, 1)
    # Despill: near the outline, no pixel keeps a magenta cast (red and blue both
    # above green). Navy and red paint don't have one, so only the fringe changes.
    edge = ndimage.binary_dilation(alpha < 0.98, iterations=3) & (alpha > 0)
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    spill = np.clip(np.minimum(r, b) - g, 0, None) * edge
    rgb[..., 0] -= spill
    rgb[..., 2] -= spill
    # Pull the edge in half a pixel: the outermost ring is mostly background.
    alpha = np.clip((alpha - 0.15) / 0.85, 0, 1)
    rgb[alpha == 0] = 0
    # Keep only the aircraft: anything not joined to the largest shape (a logo the
    # model drew floating under the belly, a stray mark) is background.
    from scipy import ndimage
    labels, n = ndimage.label(ndimage.binary_dilation(alpha > 0.3, iterations=2))
    if n > 1:
        sizes = ndimage.sum(np.ones_like(alpha), labels, range(1, n + 1))
        alpha = np.where(labels == 1 + int(np.argmax(sizes)), alpha, 0).astype(alpha.dtype)
    return rgb, alpha


# The house livery is generated in one colour (sky blue); this recolours it at
# build time, so trying another needs no new images. None keeps it as generated.
HOUSE_RGB = (92, 96, 102)  # medium dark grey


def recolour_house(rgb, alpha, target):
    """Move the house blue (cheatline, tail) to `target`, keeping its shading. rgb is 0..1."""
    import colorsys
    a = rgb.astype(np.float32)
    mx, mn = a.max(-1), a.min(-1)
    sat = (mx - mn) / np.maximum(mx, 1e-6)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    # Hue 180-230 degrees and clearly coloured: the blue paint, not grey metal or glass.
    hue = np.degrees(np.arctan2(np.sqrt(3) * (g - b), 2 * r - g - b)) % 360
    m = (alpha > 0) & (sat > 0.25) & (hue > 175) & (hue < 235)
    if not m.any():
        return rgb
    ref = np.median(a[m], 0)  # the generated blue, lit
    th, ts, tv = colorsys.rgb_to_hsv(*(np.array(target) / 255))
    rh, rs, rv = colorsys.rgb_to_hsv(*ref)
    out = a.copy()
    px = a[m]
    for i, (pr, pg, pb) in enumerate(px):
        h, s_, v = colorsys.rgb_to_hsv(pr, pg, pb)
        px[i] = colorsys.hsv_to_rgb(th, min(1, s_ * ts / max(rs, 1e-3)), min(1, v * tv / max(rv, 1e-3)))
    out[m] = px
    return out.clip(0, 1)


def bbox(alpha):
    ys, xs = np.nonzero(alpha > 0.5)
    if len(xs) == 0:
        return None
    return xs.min(), ys.min(), xs.max() + 1, ys.max() + 1


def resize(arr, w, h):
    """Float image (H, W) or (H, W, C) resized with Lanczos, channel by channel."""
    chans = arr[..., None] if arr.ndim == 2 else arr
    out = np.stack([np.asarray(Image.fromarray(chans[..., c]).resize((w, h), Image.LANCZOS)) for c in range(chans.shape[2])], -1)
    return out[..., 0] if arr.ndim == 2 else out


def lock(rgb, alpha, m_rgb, m_alpha, max_drift):
    """The livery's paint on its master's outline. None if the outlines differ too much.
    An edit usually leaves the plane where it was: overlay directly. Otherwise
    (redrawn a little bigger or smaller) align the two outlines' boxes."""
    if alpha.shape == m_alpha.shape:
        m = m_alpha > 0.5
        drift = float(np.logical_xor(alpha > 0.5, m).sum() / max(1, m.sum()))
        if drift <= max_drift:
            paint = np.where((alpha > 0.3)[..., None], rgb, m_rgb)
            return (np.clip(paint, 0, 1), m_alpha.copy()), drift
    lb, mb = bbox(alpha), bbox(m_alpha)
    if lb is None or mb is None:
        return None, 1.0
    mw, mh = mb[2] - mb[0], mb[3] - mb[1]
    l_rgb = resize(rgb[lb[1]:lb[3], lb[0]:lb[2]], mw, mh)
    l_a = resize(alpha[lb[1]:lb[3], lb[0]:lb[2]], mw, mh)
    m_a = m_alpha[mb[1]:mb[3], mb[0]:mb[2]]
    drift = float(np.logical_xor(l_a > 0.5, m_a > 0.5).sum() / max(1, (m_a > 0.5).sum()))
    if drift > max_drift:
        return None, drift
    # Where the master has plane but the livery doesn't, keep the master's white.
    paint = np.where((l_a > 0.3)[..., None], l_rgb, m_rgb[mb[1]:mb[3], mb[0]:mb[2]])
    return (np.clip(paint, 0, 1), m_a.copy()), drift


def frame(rgb, alpha, frac):
    """Crop to the plane, scale its larger side to SIZE * frac, centre in a SIZE square.
    Returns premultiplied RGB and alpha, 0..1."""
    b = bbox(alpha)
    rgb, alpha = rgb[b[1]:b[3], b[0]:b[2]], alpha[b[1]:b[3], b[0]:b[2]]
    h, w = alpha.shape
    s = SIZE * frac / max(w, h)
    nw, nh = max(1, round(w * s)), max(1, round(h * s))
    pre = resize(rgb * alpha[..., None], nw, nh)
    a = np.clip(resize(alpha, nw, nh), 0, 1)
    pre = np.clip(np.minimum(pre, a[..., None]), 0, 1)
    out_rgb = np.zeros((SIZE, SIZE, 3), np.float32)
    out_a = np.zeros((SIZE, SIZE), np.float32)
    x0, y0 = (SIZE - nw) // 2, (SIZE - nh) // 2
    out_rgb[y0:y0 + nh, x0:x0 + nw] = pre
    out_a[y0:y0 + nh, x0:x0 + nw] = a
    return out_rgb, out_a


def dither565(pre):
    """Premultiplied RGB (0..1) to RGB565 with a 4x4 Bayer threshold per sprite pixel."""
    h, w, _ = pre.shape
    t = BAYER[np.arange(h)[:, None] % 4, np.arange(w)[None, :] % 4]
    def q(v, bits):
        top = (1 << bits) - 1
        return np.clip(np.floor(v * top + t), 0, top).astype(np.uint16)
    return (q(pre[..., 0], 5) << 11) | (q(pre[..., 1], 6) << 5) | q(pre[..., 2], 5)


def pack(c565, a8):
    h, w = a8.shape
    rows, data = [], bytearray()
    for y in range(h):
        xs = np.nonzero(a8[y])[0]
        if len(xs) == 0:
            rows.append((0, 0))
            continue
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        rows.append((x0, x1))
        data += c565[y, x0:x1].astype("<u2").tobytes() + a8[y, x0:x1].astype(np.uint8).tobytes()
    head = b"SPR1" + struct.pack("<HHHH", w, h, 1, 0)
    return head + b"".join(struct.pack("<HH", *r) for r in rows) + bytes(data)


def unpack(blob):
    """The .spr back to (premultiplied RGB 0..1, alpha 0..1): proves the format round-trips."""
    assert blob[:4] == b"SPR1"
    w, h, flags, _ = struct.unpack_from("<HHHH", blob, 4)
    rows = [struct.unpack_from("<HH", blob, 12 + 4 * y) for y in range(h)]
    off = 12 + 4 * h
    c = np.zeros((h, w), np.uint16)
    a = np.zeros((h, w), np.uint8)
    for y, (x0, x1) in enumerate(rows):
        n = x1 - x0
        if not n:
            continue
        c[y, x0:x1] = np.frombuffer(blob, "<u2", n, off)
        a[y, x0:x1] = np.frombuffer(blob, np.uint8, n, off + 2 * n)
        off += 3 * n
    rgb = np.stack([(c >> 11) / 31, ((c >> 5) & 63) / 63, (c & 31) / 31], -1).astype(np.float32)
    return rgb, a.astype(np.float32) / 255


def swatch(kind):
    """A patch of ground to judge the sprites against: the preview's render if it has one."""
    p = ROOT / "tools" / "preview" / "out" / "11b_nothing_nearby_clear.png"  # ground and water, no plane
    if p.exists():
        g = np.asarray(Image.open(p).convert("RGB").crop((0, 80, 356, 436))
                       .resize((2 * SIZE, 2 * SIZE))).astype(np.float32) / 255
        return g if kind == "day" else g * np.array([0.16, 0.15, 0.18], np.float32)
    col = (0.30, 0.42, 0.40) if kind == "day" else (0.04, 0.05, 0.07)
    return np.ones((2 * SIZE, 2 * SIZE, 3), np.float32) * np.array(col, np.float32)


def sheet(sprites, out):
    """Each sprite at 2x over day ground, then over night ground (dimmed, as at night)."""
    W = 2 * SIZE
    names = sorted(sprites)
    img = np.zeros((2 * (W + 20), max(1, len(names)) * (W + 10), 3), np.float32) + 0.12
    for kind, row in (("day", 0), ("night", 1)):
        bg = swatch(kind)
        for i, n in enumerate(names):
            rgb, a = sprites[n]
            rgb2 = rgb.repeat(2, 0).repeat(2, 1)
            a2 = a.repeat(2, 0).repeat(2, 1)[..., None]
            if kind == "night":
                rgb2 = rgb2 * np.array([0.42, 0.38, 0.36], np.float32)
            tile = rgb2 + bg * (1 - a2)
            y, x = row * (W + 20) + 20, i * (W + 10)
            img[y:y + W, x:x + W] = tile
    im = Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8))
    from PIL import ImageDraw
    d = ImageDraw.Draw(im)
    for i, n in enumerate(names):
        d.text((i * (W + 10) + 4, 4), n, fill=(220, 220, 220))
    im.save(out)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--only", nargs="*")
    p.add_argument("--max-drift", type=float, default=0.06, help="outline mismatch allowed, fraction of the master")
    p.add_argument("--anchors", type=Path, default=HERE / "anchors")
    p.add_argument("--raw", type=Path, default=HERE / "raw")
    p.add_argument("--out", type=Path, default=HERE / "out")
    p.add_argument("--install", action="store_true",
                   help="also write each board's sprites and aliases.txt into assets/fs/<logo px>/sprites "
                        "(gitignored; tools/fs/flash.sh puts them on the board)")
    p.add_argument("--all", dest="validated", action="store_false",
                   help="include liveries the reality check hasn't passed (by default only pass or minor, "
                        "on the image as it is now)")
    a = p.parse_args()
    fleet = json.loads((HERE / "fleet.json").read_text())
    checks = json.loads((a.raw / "checks.json").read_text()) if (a.raw / "checks.json").exists() else {}
    planned = {f"{lv['type']}_{lv['icao']}" for lv in fleet["liveries"]}
    a.out.mkdir(exist_ok=True)
    jobs = [(f.stem, f, None) for f in sorted(a.anchors.glob("*_WHITE.png"))]
    jobs += [(f.stem, f, a.anchors / f"{f.stem.split('_')[0]}_WHITE.png") for f in sorted(a.raw.glob("*_*.png"))]
    built, rejected, keyed = {}, [], {}
    for name, path, master in jobs:
        if a.only and name not in a.only:
            continue
        if master is not None and name not in planned:
            print(f"{name}: not in fleet.json's liveries, left out")
            continue
        if a.validated and master is not None:
            c = checks.get(name, {})
            if c.get("verdict") not in ("pass", "minor") or c.get("image_mtime", int(path.stat().st_mtime)) != int(path.stat().st_mtime):
                print(f"{name}: not validated ({c.get('verdict', 'unchecked')}), left out")
                continue
        t = name.split("_")[0]
        af = fleet["airframes"].get(t)
        if not af:
            print(f"{name}: {t} isn't in fleet.json")
            continue
        rgb, alpha = key(path)
        if name.endswith("_DFLT") and HOUSE_RGB:
            rgb = recolour_house(rgb, alpha, HOUSE_RGB)
        proxy = a.anchors / f"{t}_PROXY.png"
        if master is None and proxy.exists():  # the guide is loose, but a master shouldn't be mirrored or re-posed
            drift = lock(rgb, alpha, *key(proxy), 1.0)[1]
            if drift > 0.6:
                print(f"{name}: outline {drift:.1%} off its layout guide: mirrored or re-posed? "
                      f"(re-roll: generate.py --force masters {t})")
        if master is not None:
            if not master.exists():
                print(f"{name}: no master {master.name}")
                continue
            locked, drift = lock(rgb, alpha, *key(master), a.max_drift)
            if locked is None:
                print(f"{name}: rejected, outline {drift:.1%} off its master (re-roll: generate.py --force liveries --only {name})")
                rejected.append(name)
                continue
            rgb, alpha = locked
        keyed[name] = (rgb, alpha, size_frac(af["length_m"], af["span_m"]))
        pre, al = frame(rgb, alpha, size_frac(af["length_m"], af["span_m"]))
        c565 = dither565(pre)
        a8 = np.round(al * 255).astype(np.uint8)
        a8[a8 < 8] = 0
        blob = pack(c565, a8)
        (a.out / f"{name}.spr").write_bytes(blob)
        built[name] = unpack(blob)
        print(f"{name}: {len(blob) / 1024:.1f} KB")
    if built:
        sheet(built, a.out / "contact_sheet.png")
        print(f"{len(built)} sprites -> {a.out / 'contact_sheet.png'}")
    if a.install and keyed:
        install(keyed, fleet)
    if rejected:
        sys.exit(1)


# Per board: the sprite size (ES3C43P: the open sky left of the text card, in 2x2
# blocks; Feather: about 91% of the sky panel's width)
# and the filesystem image it goes in (assets/fs/<LOGO_PX>, see board.h).
BOARDS = {"es3c43p": (312, "72"), "feather": (84, "44")}


def install(keyed, fleet):
    global SIZE
    keep = SIZE
    for board, (px, fs) in BOARDS.items():
        SIZE = px
        dest = ROOT / "assets" / "fs" / fs / "sprites"
        dest.mkdir(parents=True, exist_ok=True)
        total = 0
        for old in dest.glob("*.spr"):  # what's installed is exactly this build
            if old.stem not in keyed:
                old.unlink()
        index = []
        for name, (rgb, alpha, frac) in keyed.items():
            pre, al = frame(rgb, alpha, frac)
            a8 = np.round(al * 255).astype(np.uint8)
            a8[a8 < 8] = 0
            blob = pack(dither565(pre), a8)
            (dest / f"{name}.spr").write_bytes(blob)
            index.append(f"{name} {len(blob)} {zlib.crc32(blob):08x}\n")
            total += len(blob)
        # The board copies sprites to its SD card when their line here changes.
        (dest / "index.txt").write_text("".join(sorted(index)))
        pairs = sorted(fleet["aliases"].items()) + sorted(fleet.get("operators", {}).items())  # types, then operators
        (dest / "aliases.txt").write_text("".join(f"{k} {v}\n" for k, v in pairs))
        print(f"{board}: {len(keyed)} sprites, {total / 1024:.0f} KB -> {dest.relative_to(ROOT)}")
    SIZE = keep


if __name__ == "__main__":
    main()
