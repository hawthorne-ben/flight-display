"""Download Sentinel-2 cloudless tiles around a point, laid out the way the
device stores them (<out>/ground/<z>/<x>_<y>.jpg). The preview uses this for
its samples; the device downloads its own (ground.cpp).

    python3 tools/ground/fetch.py <lat> <lon> <out_dir> [radius_tiles] [zoom]

Imagery: https://s2maps.eu by EOX IT Services GmbH (contains modified
Copernicus Sentinel data 2023), CC BY-NC-SA 4.0. Keep the tiles out of git.
"""
import math
import sys
import time
import urllib.request
from pathlib import Path

URL = "https://tiles.maps.eox.at/wmts/1.0.0/s2cloudless-2023_3857/default/g/{z}/{y}/{x}.jpg"


def tile_of(lat, lon, z):
    n = 2 ** z
    la = math.radians(lat)
    x = (lon + 180) / 360 * n
    y = (1 - math.log(math.tan(la) + 1 / math.cos(la)) / math.pi) / 2 * n
    return int(x), int(y)


def main():
    lat, lon, out = float(sys.argv[1]), float(sys.argv[2]), Path(sys.argv[3])
    r = int(sys.argv[4]) if len(sys.argv) > 4 else 3
    z = int(sys.argv[5]) if len(sys.argv) > 5 else 12
    cx, cy = tile_of(lat, lon, z)
    d = out / "ground" / str(z)
    d.mkdir(parents=True, exist_ok=True)
    got = 0
    for ty in range(cy - r, cy + r + 1):
        for tx in range(cx - r, cx + r + 1):
            p = d / f"{tx}_{ty}.jpg"
            if p.exists():
                continue
            req = urllib.request.Request(URL.format(z=z, x=tx, y=ty), headers={"User-Agent": "flight-display-preview/1.0"})
            with urllib.request.urlopen(req, timeout=20) as resp:
                p.write_bytes(resp.read())
            got += 1
            time.sleep(0.1)
    print(f"ground: {got} new tiles, {len(list(d.glob('*.jpg')))} in {d}")


if __name__ == "__main__":
    main()
