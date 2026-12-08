"""Normalize airline logos into square rounded tiles for the device filesystem.

    uv run --with pillow python tools/logos/build.py

Sources: assets/logos/src/<IATA>.png (70px square airline icons). Output:
assets/fs/<size>/logos/<ICAO>.png, one folder per board size, ready for
tools/fs/flash.sh. Every logo sits on the same white rounded tile, so marks
drawn for light backgrounds (navy Lufthansa, red JAL text) read on the dark UI
and full-bleed icons (jetBlue, Spirit) look like the rest.

Airline logos are trademarks: fine on a private gift, but keep this folder out
of any public repo.
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "assets" / "logos" / "src"
OUT = ROOT / "assets" / "fs"

# Tile size per board: 44 on the 480x320 dev panel, 72 on the 800x480 board.
SIZES = [44, 72]

# IATA (source file) -> ICAO (callsign prefix, output file). Keep in step with airlines.cpp.
ICAO = {
    "AS": "ASA", "DL": "DAL", "UA": "UAL", "AA": "AAL", "WN": "SWA", "B6": "JBU", "F9": "FFT",
    "NK": "NKS", "HA": "HAL", "SY": "SCX", "AC": "ACA", "WS": "WJA", "BA": "BAW", "LH": "DLH",
    "EK": "UAE", "KE": "KAL", "NH": "ANA", "JL": "JAL", "CX": "CPA", "OO": "SKW",
}

PAD = 0.12      # inset for marks on a transparent background, fraction of the tile
RADIUS = 0.2    # corner radius, fraction of the tile
SS = 4          # supersampling for the corner mask


def full_bleed(im):
    """True if the icon already fills its square: opaque at the middle of each edge
    (corners may be rounded already, e.g. Korean Air)."""
    w, h = im.size
    return all(im.getpixel(p)[3] > 200 for p in [(w // 2, 1), (w // 2, h - 2), (1, h // 2), (w - 2, h // 2)])


def tile(src, size):
    im = Image.open(src).convert("RGBA")
    canvas = Image.new("RGBA", (size * SS, size * SS), (255, 255, 255, 255))
    if full_bleed(im):
        art = im.resize((size * SS, size * SS), Image.LANCZOS)
        canvas.alpha_composite(art)
    else:
        inner = round(size * SS * (1 - 2 * PAD))
        art = im.resize((inner, inner), Image.LANCZOS)
        off = (size * SS - inner) // 2
        canvas.alpha_composite(art, (off, off))
    mask = Image.new("L", canvas.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, size * SS - 1, size * SS - 1], radius=RADIUS * size * SS, fill=255)
    canvas.putalpha(mask)
    out = canvas.resize((size, size), Image.LANCZOS)
    if size < 64:  # 70 -> 44 softens the marks a little
        out = out.filter(ImageFilter.UnsharpMask(radius=0.6, percent=60, threshold=2))
    return out


def main():
    missing = sorted(set(ICAO) - {p.stem for p in SRC.glob("*.png")})
    if missing:
        print("no source for", ", ".join(missing))
    for size in SIZES:
        d = OUT / str(size) / "logos"
        d.mkdir(parents=True, exist_ok=True)
        total = 0
        for iata, icao in sorted(ICAO.items()):
            src = SRC / f"{iata}.png"
            if not src.exists():
                continue
            path = d / f"{icao}.png"
            tile(src, size).save(path, optimize=True)
            total += path.stat().st_size
        print(f"{size}px: {len(list(d.glob('*.png')))} logos, {total / 1024:.1f} KB")


if __name__ == "__main__":
    main()
