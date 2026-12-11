#!/bin/sh
# Render the UI on the Mac with fake flights, no hardware needed.
# Builds ui.cpp + Adafruit_GFX against tiny Arduino stubs; PNGs land in out/.
#   tools/preview/run.sh              480x320 dev screen (Feather)
#   BOARD=es3c43p tools/preview/run.sh  800x480 final board
set -e
case "${BOARD:-feather}" in
  feather) BOARD_DEF=BOARD_FEATHER_V2_HX8357; LOGO=44; GROUND=out ;;
  es3c43p) BOARD_DEF=BOARD_ES3C43P; LOGO=72; GROUND=out/usgs ;;
  *) echo "BOARD: feather or es3c43p"; exit 1 ;;
esac
cd "$(dirname "$0")"
GFX="${GFX:-$HOME/Documents/Arduino/libraries/Adafruit_GFX_Library}"
FW=../../firmware/flight_display
PNGDEC="${PNGDEC:-$HOME/Documents/Arduino/libraries/PNGdec/src}"
JPEGDEC="${JPEGDEC:-$HOME/Documents/Arduino/libraries/JPEGDEC/src}"
mkdir -p out/obj
# Satellite ground for the samples, around the preview's (public, generic) Seattle home.
# Only fetches what's missing. The Feather draws EOX at z12, the ES3C43P USGS z12-z14.
if [ "$GROUND" = out ]; then python3 ../ground/fetch.py 47.62 -122.32 out 4
else  # road maps need numpy and Pillow
  PY="uv run -q --with pillow --with numpy python"
  $PY ../ground/fetch.py --usgs 47.62 -122.32 "$GROUND" 6
  $PY ../ground/fetch.py --usgs 37.793 -122.4161 "$GROUND" 1  # Nob Hill samples
  $PY ../ground/fetch.py --usgs 37.76 -122.51 "$GROUND" 3; fi  # Ocean Beach samples
# PNGdec's zlib is C; build it separately. Logos come from assets/fs/44 (tools/logos/build.py).
for f in adler32 crc32 infback inffast inflate inftrees zutil; do
  clang -w -c "$PNGDEC/$f.c" -I "$PNGDEC" -o out/obj/$f.o
done
clang++ -std=c++17 -w $PREVIEW_FLAGS -DARDUINO=10819 -D$BOARD_DEF -DASSET_ROOT="\"$PWD/../../assets/fs/$LOGO\"" -DGROUND_ROOT="\"$PWD/$GROUND\"" \
  -I stub -I "$GFX" -I "$FW" -I "$PNGDEC" -I "$JPEGDEC" \
  render.cpp "$FW/ui.cpp" "$FW/airlines.cpp" "$FW/planes.cpp" "$FW/logos.cpp" "$FW/clouds.cpp" "$FW/ground.cpp" "$FW/scene.cpp" \
  "$PNGDEC/PNGdec.cpp" "$JPEGDEC/JPEGDEC.cpp" \
  "$GFX/Adafruit_GFX.cpp" out/obj/*.o -o out/render
rm -f out/*.png
(cd out && ./render && for f in *.ppm; do sips -s format png "$f" --out "${f%.ppm}.png" >/dev/null && rm "$f"; done)
# One sheet with every sample, two per row, for review.
uv run -q --with pillow python -I - "$PWD/out" <<'PY'
import sys, glob, os
from PIL import Image, ImageDraw
d = sys.argv[1]
fs = sorted(f for f in glob.glob(os.path.join(d, "[0-9]*.png")))
W, H = Image.open(fs[0]).size
GAP, LABEL = 16, 22
rows = (len(fs) + 1) // 2
sheet = Image.new("RGB", (2 * W + 3 * GAP, rows * (H + LABEL + GAP) + GAP), (40, 40, 44))
draw = ImageDraw.Draw(sheet)
for i, f in enumerate(fs):
    x, y = GAP + (i % 2) * (W + GAP), GAP + (i // 2) * (H + LABEL + GAP)
    draw.text((x, y + 4), os.path.basename(f)[:-4], fill=(200, 200, 200))
    sheet.paste(Image.open(f), (x, y + LABEL))
sheet.save(os.path.join(d, "review.png"))
# Silhouette gallery with type labels.
g = Image.open(os.path.join(d, "gallery.png")).convert("RGB")
gd = ImageDraw.Draw(g)
types = "A319 A320 A321 B38M B39M B752 B753 B763 B789 B77W A359 A35K B748 A388 E75L BCS3 CRJ9 E145 GLF6 C56X HDJT DH8D C30J C27J B350 DA62 PC12 C172 C152 SR22 R44 EC35 H60 B212 ZZZZ".split()
for i, t in enumerate(types):
    gd.text(((i % 7) * 140 + 6, (i // 7) * 140 + 124), t, fill=(170, 170, 170))
g.save(os.path.join(d, "gallery.png"))
print(f"{len(fs)} samples -> out/review.png")
PY
