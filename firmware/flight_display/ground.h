// The real ground under the plane, downloaded around home once and decoded on demand:
//  - USGS ImageryOnly aerial photos (public domain, US only), z12-GROUND_MAX_ZOOM, on
//    the SD card (boards with GROUND_USGS / GROUND_ON_SD), or
//  - Sentinel-2 cloudless satellite tiles (https://s2maps.eu by EOX IT Services GmbH,
//    contains modified Copernicus Sentinel data 2023; CC BY-NC-SA 4.0) at z12 on flash.
//
// Coordinates: "layer px" are Web Mercator pixels at GROUND_ZOOM, doubled, so at
// scale 1 one screen pixel is one layer px and each 2x2 block of the sky is one z12
// tile pixel. Finer levels (z13, z14) are picked per view so a tile pixel is about
// the size of a block: see groundLevelFor().
#pragma once
#include <stdint.h>

#include "board.h"

static constexpr int GROUND_ZOOM = 12;  // the base level: ~26 m per tile pixel at Seattle
#ifndef GROUND_MAX_ZOOM
#define GROUND_MAX_ZOOM GROUND_ZOOM
#endif
static constexpr int GROUND_TILE = 256;

// The tile zoom to draw a view at `scale` (screen px per layer px) with: the
// coarsest level whose pixels are no bigger than a 2x2 block.
int groundLevelFor(float scale);

void groundLayerPx(double lat, double lon, double& x, double& y);
float groundMetresPerLayerPx(double lat);

// UI task. A decoded tile, GROUND_TILE^2 RGB565 (native byte order), or nullptr
// if it isn't on flash. Keeps a few in PSRAM; the pointer is valid until the
// next call.
const uint16_t* groundTile(int z, int tx, int ty);
// One tile pixel by its world position at zoom z (tile px, not layer px);
// false if its tile isn't stored.
bool groundPixel(int z, int gx, int gy, uint16_t& out);
// The 2x2 pixels at (gx, gy)..(gx+1, gy+1), for a bilinear tap: one tile lookup
// when they're in the same tile (almost always). False if any is missing.
bool groundQuad(int z, int gx, int gy, uint16_t out[4]);
// Changes whenever tiles arrive or are cleared, so callers can retry misses.
uint32_t groundVersion();

// Debug (sim): fetch tiles around this point instead of home; off goes back.
// Roads (boards with GROUND_ROADS): the USGS National Map transportation layer,
// one map per z13 tile area at z14 detail (512x512 "road px"), for the night lights.
// Class of the road at road px (rx, ry), world coordinates at z14:
//   0 none, 1 local street, 2 arterial or ramp, 3 freeway; -1 no road map there.
static constexpr int ROAD_ZOOM = 14, ROAD_AREA_ZOOM = 13, ROAD_PX = 512;
// Water (same boards): how much of the ground at global pixel (fx, fy) of level z
// is water, 0..256, from the USGS hydrography map of the drawn tile; -1 when the
// tile isn't loaded or has no water map (guess from the photo's colour then).
int groundWetAt(int z, float fx, float fy);
int groundRoadAt(int rx, int ry, int shift = 0);  // shift: sample at 1/2^shift detail (max road class per cell)

// Warm the tile cache for a view (UI task; the fetch task does the reading): its
// centre and half-size in layer px, its scale, and how fast it moves (layer px a
// second). Loads the tiles in view now, then those along the way ahead, so drawing
// reads from memory, not the card. Call on a new view and now and then as it moves.
void groundPrefetch(double cx, double cy, float halfW, float halfH, float scale, float vx, float vy);
// With -DPROFILE: tile decodes and card reads since the last call, to serial.
void groundProfPrint();

// Fetch task: does the latest prefetch request, if any.
void groundPrefetchStep();
// Fetch task, when idle: pools the road maps for zoomed-out views, an area a call.
void groundRoadPoolStep();

// Moving the centre clears the tiles, like moving home does.
void groundSetCentre(bool on, float lat, float lon);

// Fetch task: download a few missing tiles around home, nearest first, while
// there's room on flash. Clears the old set when home moves.
void groundDownloadStep();

struct GroundStatus {
  int have, want;  // tiles stored, tiles wanted around home (want 0 = not started)
  bool full;       // stopped early: storage is full
  bool loading;    // first pass over a new plan (first boot, home or radius changed):
                   // the screen shows a download progress loader meanwhile
};
GroundStatus groundStatus();
