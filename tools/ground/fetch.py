"""Download ground imagery around a point, laid out the way the device stores it.
The preview uses this for its samples; the device downloads its own (ground.cpp).

    python3 tools/ground/fetch.py <lat> <lon> <out_dir> [radius_tiles] [zoom]
        Sentinel-2 cloudless (EOX) at one zoom, as on the Feather's flash:
        <out>/ground/<z>/<x>_<y>.jpg in a square radius_tiles around the point.

    python3 tools/ground/fetch.py --usgs <lat> <lon> <out_dir> <radius_nm>
        USGS aerial photos at z12-z14, as on the ES3C43P's SD card:
        <out>/ground/<z>/<x>/<y>.jpg, the same tiles the device plans for that
        watch radius (ground.cpp replan), and a road map for each z13 area:
        <out>/ground/roads/<x>/<y>.bin (ground.cpp downloadRoads).

Imagery: Sentinel-2 cloudless https://s2maps.eu by EOX IT Services GmbH (contains
modified Copernicus Sentinel data 2023), CC BY-NC-SA 4.0. USGS National Map
ImageryOnly and transportation, public domain. Keep the tiles out of git.
"""
import io
import math
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

EOX = "https://tiles.maps.eox.at/wmts/1.0.0/s2cloudless-2023_3857/default/g/{z}/{y}/{x}.jpg"
USGS = "https://basemap.nationalmap.gov/arcgis/rest/services/USGSImageryOnly/MapServer/tile/{z}/{y}/{x}"

# ES3C43P (ground.cpp replan): 800x480 screen, widest view 0.36 * UI scale 1.5.
SCREEN_W, SCREEN_H = 800, 480
MIN_SCALE = 0.36 * 1.5
BASE_Z, MAX_Z = 12, 14


def tile_xy(lat, lon, z):
    """Fractional tile coordinates."""
    n = 2**z
    la = math.radians(lat)
    return (lon + 180) / 360 * n, (1 - math.log(math.tan(la) + 1 / math.cos(la)) / math.pi) / 2 * n


def get(url, path):
    req = urllib.request.Request(url, headers={"User-Agent": "flight-display-preview/1.0"})
    try:
        with urllib.request.urlopen(req, timeout=20) as resp:
            data = resp.read()
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return False  # no imagery there
        raise
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return True


ROADS = "https://carto.nationalmap.gov/arcgis/rest/services/transportation/MapServer/export"
ROAD_GROUPS = [(1, "32"), (2, "30,31,33"), (3, "29")]  # local streets; arterials and ramps; freeways
ROAD_PX = 512


def road_map(ax, ay):
    """2-bit road classes for z13 area (ax, ay) at z14 detail, packed as on the device."""
    import numpy as np
    from PIL import Image

    R = 20037508.342789244
    s = 2 * R / 2**13
    x0, y1 = -R + ax * s, R - ay * s
    cls = np.zeros((ROAD_PX, ROAD_PX), np.uint8)
    for c, layers in ROAD_GROUPS:
        url = (f"{ROADS}?bbox={x0:.2f},{y1 - s:.2f},{x0 + s:.2f},{y1:.2f}&bboxSR=3857&imageSR=3857"
               f"&size={ROAD_PX},{ROAD_PX}&dpi=32&format=png8&transparent=true&layers=show:{layers}&f=image")
        req = urllib.request.Request(url, headers={"User-Agent": "flight-display-preview/1.0"})
        with urllib.request.urlopen(req, timeout=30) as resp:
            im = Image.open(io.BytesIO(resp.read())).convert("RGBA")
        a = np.asarray(im).astype(int)
        rgb = a[..., :3] * a[..., 3:4] // 255  # over black, as the device decodes it
        lum = (rgb[..., 0] >> 3) + (rgb[..., 1] >> 2) // 2 + (rgb[..., 2] >> 3)
        cls[(lum >= 12) & (cls < c)] = c
    flat = cls.reshape(ROAD_PX, ROAD_PX // 4, 4)
    return (flat[..., 0] | flat[..., 1] << 2 | flat[..., 2] << 4 | flat[..., 3] << 6).astype(np.uint8).tobytes()


WATER = "https://hydro.nationalmap.gov/arcgis/rest/services/nhd/MapServer/export"
WATER_PX = 128  # coverage cells per z13 area: 4x4 of the 512 px export each


def water_map(ax, ay):
    """How much of each cell of z13 area (ax, ay) is water (0..255), from the USGS
    National Hydrography Dataset (sea, bays, lakes, rivers), as on the device."""
    import numpy as np
    from PIL import Image

    R = 20037508.342789244
    s = 2 * R / 2**13
    x0, y1 = -R + ax * s, R - ay * s
    url = (f"{WATER}?bbox={x0:.2f},{y1 - s:.2f},{x0 + s:.2f},{y1:.2f}&bboxSR=3857&imageSR=3857"
           f"&size={ROAD_PX},{ROAD_PX}&dpi=32&format=png8&transparent=true&layers=show:9,12&f=image")
    req = urllib.request.Request(url, headers={"User-Agent": "flight-display-preview/1.0"})
    with urllib.request.urlopen(req, timeout=30) as resp:
        im = Image.open(io.BytesIO(resp.read())).convert("RGBA")
    wet = (np.asarray(im)[..., 3] > 0).astype(np.uint32)
    k = ROAD_PX // WATER_PX
    cov = wet.reshape(WATER_PX, k, WATER_PX, k).sum((1, 3)) * 255 // (k * k)
    return cov.astype(np.uint8).tobytes()


def usgs_plan(lat, lon, radius_nm):
    """Tiles the device wants: see ground.cpp replan."""
    mpl = 40075016.686 * math.cos(math.radians(lat)) / (256 * 2**BASE_Z) / 2  # metres per layer px
    half_diag = 0.5 * math.hypot(SCREEN_W, SCREEN_H)
    out = []
    for z in range(BASE_Z, MAX_Z + 1):
        k = 2 ** (z - BASE_Z)
        scale_min = MIN_SCALE if z == BASE_Z else k / 2
        tile_m = mpl * 2 * 256 / k
        reach = (radius_nm * 1852 + half_diag * mpl / scale_min) / tile_m
        cx, cy = tile_xy(lat, lon, z)
        r = math.ceil(reach) + 1
        for ty in range(int(cy) - r, int(cy) + r + 1):
            for tx in range(int(cx) - r, int(cx) + r + 1):
                d = math.hypot(tx + 0.5 - cx, ty + 0.5 - cy)
                if d <= reach + 0.71:
                    out.append((z, d, tx, ty))
    out.sort()
    return [(z, tx, ty) for z, _, tx, ty in out]


def main():
    args = sys.argv[1:]
    if args and args[0] == "--usgs":
        lat, lon, out, radius_nm = float(args[1]), float(args[2]), Path(args[3]), float(args[4])
        plan = usgs_plan(lat, lon, radius_nm)
        got = missing = 0
        for z, tx, ty in plan:
            p = out / "ground" / str(z) / str(tx) / f"{ty}.jpg"
            if p.exists():
                continue
            if get(USGS.format(z=z, x=tx, y=ty), p):
                got += 1
            else:
                missing += 1
            time.sleep(0.05)
        roads = 0
        for z, tx, ty in plan:
            p = out / "ground" / "roads" / str(tx) / f"{ty}.bin"
            if z != 13 or p.exists():
                continue
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(road_map(tx, ty))
            roads += 1
        waters = 0
        for z, tx, ty in plan:
            p = out / "ground" / "water" / str(tx) / f"{ty}.bin"
            if z != 13 or p.exists():
                continue
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(water_map(tx, ty))
            waters += 1
        print(f"ground: USGS {got} new tiles, {len(plan)} planned, {missing} with no imagery, {roads} new road maps, "
              f"{waters} new water maps")
        return

    lat, lon, out = float(args[0]), float(args[1]), Path(args[2])
    r = int(args[3]) if len(args) > 3 else 3
    z = int(args[4]) if len(args) > 4 else 12
    cx, cy = (int(v) for v in tile_xy(lat, lon, z))
    d = out / "ground" / str(z)
    got = 0
    for ty in range(cy - r, cy + r + 1):
        for tx in range(cx - r, cx + r + 1):
            p = d / f"{tx}_{ty}.jpg"
            if not p.exists() and get(EOX.format(z=z, x=tx, y=ty), p):
                got += 1
                time.sleep(0.1)
    print(f"ground: {got} new tiles, {len(list(d.glob('*.jpg')))} in {d}")


if __name__ == "__main__":
    main()
