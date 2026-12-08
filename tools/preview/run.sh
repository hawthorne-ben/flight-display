#!/bin/sh
# Render the UI on the Mac with fake flights, no hardware needed.
# Builds ui.cpp + Adafruit_GFX against tiny Arduino stubs; PNGs land in out/.
set -e
cd "$(dirname "$0")"
GFX="${GFX:-$HOME/Documents/Arduino/libraries/Adafruit_GFX_Library}"
FW=../../firmware/flight_display
PNGDEC="${PNGDEC:-$HOME/Documents/Arduino/libraries/PNGdec/src}"
mkdir -p out/obj
# PNGdec's zlib is C; build it separately. Logos come from assets/fs/44 (tools/logos/build.py).
for f in adler32 crc32 infback inffast inflate inftrees zutil; do
  clang -w -c "$PNGDEC/$f.c" -I "$PNGDEC" -o out/obj/$f.o
done
clang++ -std=c++17 -w -DARDUINO=10819 -DASSET_ROOT="\"$PWD/../../assets/fs/44\"" -I stub -I "$GFX" -I "$FW" -I "$PNGDEC" \
  render.cpp "$FW/ui.cpp" "$FW/airlines.cpp" "$FW/planes.cpp" "$FW/logos.cpp" "$FW/clouds.cpp" "$PNGDEC/PNGdec.cpp" \
  "$GFX/Adafruit_GFX.cpp" out/obj/*.o -o out/render
rm -f out/*.png
(cd out && ./render && for f in *.ppm; do sips -s format png "$f" --out "${f%.ppm}.png" >/dev/null && rm "$f"; done)
# One sheet with every sample, two per row, for review.
uv run -q --with pillow python -I - "$PWD/out" <<'PY'
import sys, glob, os
from PIL import Image, ImageDraw
d = sys.argv[1]
fs = sorted(f for f in glob.glob(os.path.join(d, "[0-9]*.png")))
W, H, GAP, LABEL = 480, 320, 16, 22
rows = (len(fs) + 1) // 2
sheet = Image.new("RGB", (2 * W + 3 * GAP, rows * (H + LABEL + GAP) + GAP), (40, 40, 44))
draw = ImageDraw.Draw(sheet)
for i, f in enumerate(fs):
    x, y = GAP + (i % 2) * (W + GAP), GAP + (i // 2) * (H + LABEL + GAP)
    draw.text((x, y + 4), os.path.basename(f)[:-4], fill=(200, 200, 200))
    sheet.paste(Image.open(f), (x, y + LABEL))
sheet.save(os.path.join(d, "review.png"))
print(f"{len(fs)} samples -> out/review.png")
PY
