// Airline logo tiles: square PNGs on the flash filesystem at /logos/<ICAO>.png,
// LOGO_PX on a side (tools/logos/build.py makes them, tools/fs/flash.sh loads
// them). Moves to the SD card on the final board by changing where readAsset()
// looks; nothing else cares.
#pragma once
#include <stdint.h>

bool logosBegin();  // mount the filesystem; false if it's missing or empty

// RGB565 pixels, LOGO_PX x LOGO_PX, already blended over `bg` (0xRRGGBB), or
// nullptr if there's no logo for this callsign. Valid until the next call.
const uint16_t* logoFor(const char* callsign, uint32_t bg);
