"""Normalize airline logos into square rounded tiles for the device filesystem.

    uv run --with pillow python tools/logos/build.py

Sources: assets/logos/src/<IATA>.png. Mostly Google Flights' 70px square airline
icons (https://www.gstatic.com/flights/airline_logos/70px/<IATA>.png). Beware: that
URL answers unknown codes with a generic plane placeholder rather than a 404, so
check new downloads against it. A few marks it lacks come from Wikimedia Commons
(UPS, FedEx) or pics.avs.io (SkyWest); those are wider than square and get fitted
inside the tile. Output:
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
# Chosen from a sample of West Coast traffic (SEA, SFO, PDX, YVR): the carriers that
# make up most airline flights, rather than every carrier there is. Regionals that fly
# under a mainline brand share its logo through aliases in logos.cpp instead.
ICAO = {
    # US and Canada
    "AS": "ASA", "DL": "DAL", "UA": "UAL", "AA": "AAL", "WN": "SWA", "B6": "JBU", "F9": "FFT",
    "NK": "NKS", "HA": "HAL", "SY": "SCX", "G4": "AAY", "MX": "MXY", "XE": "JSX", "OO": "SKW",
    "AC": "ACA", "WS": "WJA", "F8": "FLE", "PD": "POE", "TS": "TSC",
    # Mexico
    "AM": "AMX", "Y4": "VOI", "VB": "VIV",
    # Europe
    "BA": "BAW", "VS": "VIR", "LH": "DLH", "AF": "AFR", "KL": "KLM", "FI": "ICE", "DE": "CFG",
    "EI": "EIN", "TK": "THY", "LX": "SWR",
    # Middle East, Asia, Pacific
    "EK": "UAE", "QR": "QTR", "KE": "KAL", "OZ": "AAR", "NH": "ANA", "JL": "JAL", "CX": "CPA",
    "BR": "EVA", "CI": "CAL", "JX": "SJX", "SQ": "SIA", "PR": "PAL", "VN": "HVN", "CA": "CCA",
    "MU": "CES", "CZ": "CSN", "HU": "CHH", "QF": "QFA", "NZ": "ANZ", "FJ": "FJI",
    # Cargo
    "5X": "UPS", "FX": "FDX",
}

PAD = 0.12      # inset for marks on a transparent background, fraction of the tile
RADIUS = 0.2    # corner radius, fraction of the tile
SS = 4          # supersampling for the corner mask


def full_bleed(im):
    """True if the icon already fills its square: opaque at the middle of each edge
    (corners may be rounded already, e.g. Korean Air)."""
    w, h = im.size
    return all(im.getpixel(p)[3] > 200 for p in [(w // 2, 1), (w // 2, h - 2), (1, h // 2), (w - 2, h // 2)])


def trim(im):
    """Crop away transparent or white margins, so wide wordmarks fill the tile's width."""
    bg = Image.new("RGBA", im.size, (255, 255, 255, 255))
    bg.alpha_composite(im)
    ink = bg.convert("L").point(lambda v: 255 if v < 245 else 0)
    box = ink.getbbox()
    return im.crop(box) if box else im


def tile(src, size):
    im = Image.open(src).convert("RGBA")
    canvas = Image.new("RGBA", (size * SS, size * SS), (255, 255, 255, 255))
    if im.width == im.height and full_bleed(im):
        art = im.resize((size * SS, size * SS), Image.LANCZOS)
        canvas.alpha_composite(art)
    else:
        if im.width != im.height:
            im = trim(im)
        inner = size * SS * (1 - 2 * PAD)
        scale = inner / max(im.width, im.height)
        w, h = max(1, round(im.width * scale)), max(1, round(im.height * scale))
        art = im.resize((w, h), Image.LANCZOS)
        canvas.alpha_composite(art, ((size * SS - w) // 2, (size * SS - h) // 2))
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
