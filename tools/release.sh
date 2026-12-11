#!/bin/bash
# Build an OTA release for the ES3C43P (docs/ota_proposal.md).
#
#   tools/release.sh 0.4.0              build, write dist/0.4.0/{flight-display-0.4.0.bin,manifest.json}
#   tools/release.sh 0.4.0 --publish    ...and publish them as GitHub release v0.4.0
#   tools/release.sh 0.4.0 --base-url http://192.168.1.20:8765
#                                       manifest points at a local server instead (bench tests;
#                                       serve dist/0.4.0 and use the serial command "ota url")
#   tools/release.sh 0.4.0 --dirty      allow uncommitted changes (local tests only)
#
# Boards check releases/latest/download/manifest.json nightly and install anything newer.
set -euo pipefail
cd "$(dirname "$0")/.."
VER=${1:?usage: tools/release.sh <version> [--publish] [--base-url URL] [--dirty]}
shift
PUBLISH=0 DIRTY=0 BASE=""
while [ $# -gt 0 ]; do
  case "$1" in
    --publish) PUBLISH=1 ;;
    --dirty) DIRTY=1 ;;
    --base-url) BASE=$2; shift ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
  shift
done
[[ $VER =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "version must be X.Y.Z" >&2; exit 2; }

CONFIG_VER=$(sed -n 's/^#define FW_VERSION "\(.*\)"/\1/p' firmware/flight_display/config.h)
BUILD_FLAGS=""
if [ "$CONFIG_VER" != "$VER" ]; then
  if [ $PUBLISH = 1 ]; then echo "config.h says $CONFIG_VER; bump FW_VERSION to $VER first" >&2; exit 1; fi
  BUILD_FLAGS="-DFW_VERSION=\\\"$VER\\\""   # local test builds only
fi
if [ -e firmware/flight_display/secrets.h ]; then echo "secrets.h is present: remove it before a release" >&2; exit 1; fi
if [ $DIRTY = 0 ] && [ -n "$(git status --porcelain -- firmware)" ]; then
  echo "firmware/ has uncommitted changes (--dirty to allow, local tests only)" >&2; exit 1
fi
if [ $PUBLISH = 1 ] && { [ $DIRTY = 1 ] || [ -n "$BASE" ]; }; then echo "--publish can't be combined with --dirty or --base-url" >&2; exit 1; fi

(cd firmware && PLATFORMIO_BUILD_FLAGS="$BUILD_FLAGS" ~/.local/bin/pio run -e es3c43p | tail -3)
OUT=dist/$VER
mkdir -p "$OUT"
BIN=flight-display-$VER.bin
cp firmware/.pio/build/es3c43p/firmware.bin "$OUT/$BIN"
SHA=$(shasum -a 256 "$OUT/$BIN" | cut -d' ' -f1)
SIZE=$(stat -f%z "$OUT/$BIN" 2>/dev/null || stat -c%s "$OUT/$BIN")
URL=${BASE:+$BASE/$BIN}
URL=${URL:-https://github.com/hawthorne-ben/flight-display/releases/download/v$VER/$BIN}
cat > "$OUT/manifest.json" <<JSON
{
  "version": "$VER",
  "url": "$URL",
  "sha256": "$SHA",
  "size": $SIZE
}
JSON
echo "wrote $OUT/$BIN ($SIZE bytes) and $OUT/manifest.json"
if [ $PUBLISH = 1 ]; then
  gh release create "v$VER" "$OUT/$BIN" "$OUT/manifest.json" --title "v$VER" --notes "Firmware $VER for the ES3C43P."
fi
