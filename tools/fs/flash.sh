#!/bin/sh
# Build a LittleFS image from assets/fs/<size>/ and write it to the board's data
# partition. Doesn't touch the firmware or settings (NVS).
#   tools/fs/flash.sh [feather|s3] [port]
set -e
cd "$(dirname "$0")/../.."
BOARD=${1:-feather}
PORT=${2:-$(ls /dev/cu.usbserial-* /dev/cu.usbmodem* 2>/dev/null | head -1)}
TOOLS=$HOME/Library/Arduino15/packages/esp32/tools
MKLFS=$(ls -d $TOOLS/mklittlefs/*/mklittlefs | tail -1)
ESPTOOL=$(ls -d $TOOLS/esptool_py/*/esptool | tail -1)

# Offsets/sizes from the core's partition tables (default_8MB, app3M_fat9M_16MB).
case $BOARD in
  feather) SIZE_PX=44; CHIP=esp32;   OFFSET=0x670000; LEN=0x180000; BAUD=460800 ;;
  s3)      SIZE_PX=72; CHIP=esp32s3; OFFSET=0x610000; LEN=0x9E0000; BAUD=460800 ;;
  *) echo "board: feather or s3"; exit 1 ;;
esac

uv run -q --with pillow python tools/logos/build.py
IMG=$(mktemp -t fs).bin
"$MKLFS" -c assets/fs/$SIZE_PX -b 4096 -p 256 -s $LEN "$IMG"
echo "image: $(du -h "$IMG" | cut -f1) for $BOARD at $OFFSET on $PORT"
"$ESPTOOL" --chip $CHIP --port "$PORT" --baud $BAUD write-flash $OFFSET "$IMG"
rm -f "$IMG"
