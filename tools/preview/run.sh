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
  render.cpp "$FW/ui.cpp" "$FW/airlines.cpp" "$FW/planes.cpp" "$FW/logos.cpp" "$PNGDEC/PNGdec.cpp" \
  "$GFX/Adafruit_GFX.cpp" out/obj/*.o -o out/render
(cd out && ./render && for f in *.ppm; do sips -s format png "$f" --out "${f%.ppm}.png" >/dev/null && rm "$f"; done)
ls out/*.png
