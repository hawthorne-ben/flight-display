#!/bin/bash
# The settings page's fonts, cut down to Western European letters, as a C header.
#   tools/fonts/web.sh <folder with stix_regular.ttf, geist_regular.ttf, geist_medium.ttf>
# STIX Two Text and Geist, both under the SIL Open Font License (tools/fonts/web/OFL.txt).
set -euo pipefail
SRC=$(cd "$1" && pwd); cd "$(dirname "$0")/../.."
OUT=firmware/flight_display/portal_fonts.h TMP=$(mktemp -d)
for f in stix_regular geist_regular geist_medium; do
  uv run -q --with fonttools --with brotli pyftsubset "$SRC/$f.ttf" --flavor=woff2 --output-file="$TMP/$f.woff2" \
    --unicodes="U+0020-007E,U+00A0-00FF,U+2013,U+2014,U+2018,U+2019,U+201C,U+201D,U+2022,U+2026" --layout-features=kern,liga,lnum,tnum
done
python3 - "$TMP" > "$OUT" <<'PY'
import sys
print("// Made by tools/fonts/web.sh. STIX Two Text and Geist, SIL Open Font License (tools/fonts/web/OFL.txt).\n#pragma once\n#include <pgmspace.h>\n")
for f, name in (("stix_regular", "FONT_SERIF"), ("geist_regular", "FONT_SANS"), ("geist_medium", "FONT_SANS_MEDIUM")):
    b = open(f"{sys.argv[1]}/{f}.woff2", "rb").read()
    print(f"static const uint8_t {name}[{len(b)}] PROGMEM = {{")
    for i in range(0, len(b), 32): print("    " + ",".join(map(str, b[i:i + 32])) + ",")
    print("};\n")
PY
rm -r "$TMP"
