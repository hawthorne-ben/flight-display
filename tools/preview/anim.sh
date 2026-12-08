#!/bin/sh
# Animated review GIF: flight, loading, and nothing-nearby scenes stacked, at
# the device's 10 fps. Builds via run.sh first. Output: out/anim.gif
set -e
cd "$(dirname "$0")"
./run.sh >/dev/null
rm -rf out/anim && mkdir -p out/anim
(cd out && ./render anim)
uv run -q --with pillow python -I - "$PWD/out" <<'PY'
import sys, os
from PIL import Image
d = sys.argv[1]
frames = []
for i in range(60):
    sheet = Image.new("RGB", (480, 3 * 320 + 2 * 8), (40, 40, 44))
    for scene in range(3):
        sheet.paste(Image.open(os.path.join(d, "anim", f"{scene}_{i:02d}.ppm")), (0, scene * 328))
    frames.append(sheet.convert("P", palette=Image.ADAPTIVE, colors=255))
out = os.path.join(d, "anim.gif")
frames[0].save(out, save_all=True, append_images=frames[1:], duration=100, loop=0, optimize=True)
print(out, os.path.getsize(out) // 1024, "KB")
PY
