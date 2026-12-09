// The real ground under the plane: Sentinel-2 cloudless satellite tiles
// (https://s2maps.eu by EOX IT Services GmbH, contains modified Copernicus
// Sentinel data 2023; CC BY-NC-SA 4.0) around home, downloaded once to flash
// and decoded on demand.
//
// Coordinates: "layer px" are Web Mercator pixels at GROUND_ZOOM, doubled, so
// one screen pixel is one layer px and each 2x2 block of the sky is one tile pixel.
#pragma once
#include <stdint.h>

static constexpr int GROUND_ZOOM = 12;  // ~26 m per tile pixel at Seattle, ~13 m per screen pixel
static constexpr int GROUND_TILE = 256;

void groundLayerPx(double lat, double lon, double& x, double& y);
float groundMetresPerLayerPx(double lat);

// UI task. A decoded tile, GROUND_TILE^2 RGB565 (native byte order), or nullptr
// if it isn't on flash. Keeps a few in PSRAM; the pointer is valid until the
// next call.
const uint16_t* groundTile(int tx, int ty);
// One tile pixel by its world position at GROUND_ZOOM (tile px, not layer px);
// false if its tile isn't on flash.
bool groundPixel(int gx, int gy, uint16_t& out);
// Changes whenever tiles arrive or are cleared, so callers can retry misses.
uint32_t groundVersion();

// Debug (sim): fetch tiles around this point instead of home; off goes back.
// Moving the centre clears the tiles, like moving home does.
void groundSetCentre(bool on, float lat, float lon);

// Fetch task: download a few missing tiles around home, nearest first, while
// there's room on flash. Clears the old set when home moves.
void groundDownloadStep();

struct GroundStatus {
  int have, want;  // tiles on flash, tiles wanted around home (want 0 = not started)
  bool full;       // stopped early: flash is full
};
GroundStatus groundStatus();
