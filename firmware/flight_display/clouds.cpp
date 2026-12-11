#include "clouds.h"

#include "board.h"
#include "ground.h"
#include "prof.h"

#ifdef ARDUINO_ARCH_ESP32
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#endif

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

// Two layers, each a ring buffer of 2x2-pixel blocks anchored to the layer (so it
// slides without shimmer). A block is computed once, when it scrolls into view or
// when the look changes (cover, sun, palette), and composited per pixel each frame:
// ground, darkened by the cloud's shadow, then the cloud over it, then a soft
// light vignette at the top and bottom edges, then an ordered
// dither down to RGB565 so the gradients don't band.

static constexpr int MARGIN = 14;           // extra blocks around the view, for shadow lookups

// ---------------------------------------------------------------- noise

static uint16_t smooth[256];  // smoothstep, 0..255 -> 0..256
static bool ready;

static void init() {
  for (int i = 0; i < 256; i++) {
    float t = i / 255.0f;
    smooth[i] = (uint16_t)lroundf(256 * t * t * (3 - 2 * t));
  }
  ready = true;
}

static inline uint32_t hash(int32_t x, int32_t y) {
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}

// Value noise, 0..255, on a lattice of 2^shift px.
static inline int noise(int u, int v, int shift) {
  int32_t cu = u >> shift, cv = v >> shift;
  int fu = ((u - (cu << shift)) << 8) >> shift, fv = ((v - (cv << shift)) << 8) >> shift;
  int a = hash(cu, cv) & 255, b = hash(cu + 1, cv) & 255;
  int c = hash(cu, cv + 1) & 255, d = hash(cu + 1, cv + 1) & 255;
  int wu = smooth[fu], wv = smooth[fv];
  int top = a * 256 + (b - a) * wu, bot = c * 256 + (d - c) * wu;
  return (top * 256 + (bot - top) * wv) >> 16;
}

// Four octaves (128..16 px), lattices offset so no straight edges line up.
// Block coords into the noise's units: features keep their physical size on a
// denser screen (UI_SCALE in board.h). Floor division, so no seam at 0.
static inline int unscale(int u) {
  return UI_SCALE_NUM == UI_SCALE_DEN ? u : (u * UI_SCALE_DEN - (u < 0 ? UI_SCALE_NUM - 1 : 0)) / UI_SCALE_NUM;
}

static inline int density(int u, int v, int seed) {
  u = unscale(u);
  v = unscale(v);
  int n = noise(u + seed, v, 7) * 7 + noise(u + 517, v + 211 + seed, 6) * 5 + noise(u - 91 - seed, v + 733, 5) * 3 +
          noise(u + 1301, v - 377 - seed, 4);
  return n >> 4;
}

// ---------------------------------------------------------------- motion

static float cloudX, cloudY;
static double groundX, groundY;  // layer px at the screen's top-left corner (see ground.h)
static uint32_t lastMs;

static float pendingScale = 1;
void cloudsSetGround(double originX, double originY, float scale) {
  groundX = originX;
  groundY = originY;
  pendingScale = scale;
}

void cloudsStep(uint32_t nowMs, float driftDeg, float pxPerSec) {
  uint32_t dt = lastMs ? nowMs - lastMs : 0;
  if (dt > 250) dt = 250;  // after a pause, don't leap
  lastMs = nowMs;
  float a = driftDeg * (float)M_PI / 180.0f, d = pxPerSec * dt / 1000.0f;
  cloudX += sinf(a) * d;
  cloudY -= cosf(a) * d;
}

// ---------------------------------------------------------------- look

struct Rgb {
  int r, g, b;
};
static inline Rgb mix(Rgb a, Rgb b, int t) {  // t 0..256
  return {a.r + ((b.r - a.r) * t >> 8), a.g + ((b.g - a.g) * t >> 8), a.b + ((b.b - a.b) * t >> 8)};
}
static inline Rgb scale(Rgb a, int k) { return {a.r * k >> 8, a.g * k >> 8, a.b * k >> 8}; }
static inline int clamp256(float f) { return f < 0 ? 0 : f > 256 ? 256 : (int)f; }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline uint8_t u8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

float skyDayness(float el) {
  float t = clampf((el + 6) / 12, 0, 1);
  return t * t * (3 - 2 * t);
}

// Everything the block functions need, derived once per look.
struct Params {
  Rgb water, landLo, landHi, town, haze;  // ground
  int hazeAmt, lightsOn;
  bool clouds;
  bool overcast;
  int lo, span;     // cloud density lo..lo+span -> transparent..opaque
  Rgb lit, shade;   // cloud tops facing / away from the sun
  int sunDx, sunDy; // px toward the sun, for the relief sample
  float relief;
  int shadowDx, shadowDy;  // blocks from a ground point toward the cloud that shades it
  int shadowK;             // 0..256, how dark a cloud shadow is
  Rgb glow;                // town light under a cloud at night, per unit of glow
  Rgb light;               // town light colour
  int night256, day256;
  int sunny256;            // 0..256: sun on the ground (daylight, little cloud)
  int vignette;            // 0..256
};
static Params P;

static void derive(const SkyLook& k) {
  const float day = skyDayness(k.sunElevDeg), night = 1 - day;
  // Golden hour: strongest with the sun just above the horizon.
  const float gold = clampf((k.sunElevDeg + 4) / 5, 0, 1) * clampf(1 - (k.sunElevDeg - 2) / 12, 0, 1);
  // How much light reaches the deck: dim through twilight.
  const float sunLight = clampf((k.sunElevDeg + 6) / 8, 0.0f, 1.0f);
  const int d256 = clamp256(day * 256), g256 = clamp256(gold * 256);

  // Ground: Puget Sound in winter through haze; at night near black with town lights.
  P.water = mix(Rgb{4, 6, 11}, Rgb{30, 52, 70}, d256);
  P.landLo = mix(Rgb{7, 9, 12}, Rgb{38, 56, 40}, d256);    // evergreen
  P.landHi = mix(Rgb{11, 12, 15}, Rgb{92, 94, 76}, d256);  // open ground, ridges
  P.town = mix(Rgb{16, 15, 17}, Rgb{112, 110, 106}, d256);
  P.haze = mix(Rgb{10, 12, 20}, Rgb{170, 182, 198}, d256);
  P.hazeAmt = 40 + (int)(14 * day);
  if (g256) {
    P.haze = mix(P.haze, Rgb{230, 170, 120}, g256 * 3 / 5);
    P.water = mix(P.water, Rgb{150, 110, 90}, g256 / 3);
  }
  P.lightsOn = clamp256((night - 0.25f) / 0.6f * 256);
  P.light = Rgb{255, 190, 112};

  // Clouds. Below ~6% there's nothing to draw.
  // A full deck (overcast) is solid with soft relief; broken cloud has edges.
  P.clouds = k.cover >= 0.06f;
  P.overcast = k.cover >= 0.85f;
  P.lo = P.overcast ? -1000 : (int)(172 - clampf(k.cover, 0, 1) * 100);
  P.span = 16;
  Rgb litDay{246, 247, 249}, shadeDay{P.overcast ? 182 : 168, P.overcast ? 188 : 176, P.overcast ? 200 : 194};
  litDay = mix(litDay, Rgb{255, 190, 128}, g256 * 4 / 5);
  shadeDay = mix(shadeDay, Rgb{104, 98, 140}, g256 * 3 / 4);
  litDay = scale(litDay, 40 + (int)(216 * sunLight));
  shadeDay = scale(shadeDay, 50 + (int)(206 * sunLight));
  P.lit = mix(Rgb{40, 46, 60}, litDay, d256);
  P.shade = mix(Rgb{18, 21, 30}, shadeDay, d256);

  float az = k.sunAzDeg * (float)M_PI / 180.0f, sx = sinf(az), sy = -cosf(az);  // screen: toward the sun
  const float ui = (float)UI_SCALE_NUM / UI_SCALE_DEN;
  P.sunDx = (int)lroundf(sx * 6 * ui);
  P.sunDy = (int)lroundf(sy * 6 * ui);
  float el = clampf(k.sunElevDeg, 2, 70);
  P.relief = day * (0.5f + 1.6f * (1 - (el - 2) / 68)) + 0.3f;  // low sun: deeper relief

  float len = clampf(4.0f / tanf(el * (float)M_PI / 180.0f), 2, 12);  // cloud shadows reach further at low sun
  P.shadowDx = (int)lroundf(sx * len * ui);
  P.shadowDy = (int)lroundf(sy * len * ui);
  P.shadowK = (int)(140 * day * sunLight);
  P.glow = scale(Rgb{30, 19, 9}, clamp256(night * 256));
  P.night256 = clamp256(night * 256);
  P.day256 = d256;
  // Sunshine: daylight with few clouds. Warms the ground and thins the haze.
  P.sunny256 = clamp256(day * (1 - clampf((k.cover - 0.1f) / 0.75f, 0, 1)) * clampf(k.sunElevDeg / 10, 0, 1) * 256);
  if (P.sunny256) {  // sunlit air is warm and clear, not winter grey
    P.haze = mix(P.haze, Rgb{204, 204, 196}, P.sunny256 / 2);
    P.landLo = mix(P.landLo, Rgb{56, 76, 40}, P.sunny256 * 2 / 3);
    P.landHi = mix(P.landHi, Rgb{128, 118, 84}, P.sunny256 * 2 / 3);
    P.water = mix(P.water, Rgb{28, 62, 84}, P.sunny256 / 2);
  }
  P.vignette = 30 + (int)(40 * day);
}

static uint32_t lookKey(const SkyLook& k) {
  int cover = (int)lroundf(clampf(k.cover, 0, 1) * 20);
  int el = (int)lroundf(clampf(k.sunElevDeg, -20, 90) / 2);
  int az = (int)lroundf(k.sunAzDeg / 10) % 36;
  return (uint32_t)cover << 16 ^ (uint32_t)(el + 20) << 8 ^ (uint32_t)az;
}

// ---------------------------------------------------------------- layers

struct Ring {
  int bw = 0, bh = 0, stride = 0;
  uint8_t* data = nullptr;
  int32_t *colTag = nullptr, *rowTag = nullptr;
  bool alloc(int w, int h, int st) {
    bw = w;
    bh = h;
    stride = st;
    data = (uint8_t*)malloc((size_t)w * h * st);  // large: lands in PSRAM
    colTag = (int32_t*)malloc(w * sizeof(int32_t));
    rowTag = (int32_t*)malloc(h * sizeof(int32_t));
    return data && colTag && rowTag;
  }
  void invalidate() {
    for (int i = 0; i < bw; i++) colTag[i] = INT32_MIN;
    for (int i = 0; i < bh; i++) rowTag[i] = INT32_MIN;
  }
  uint8_t* at(int i, int j) { return data + ((size_t)j * bw + i) * stride; }
  int lastBu0 = INT32_MIN, lastBu1, lastBv0, lastBv1;  // the blocks drawn last time
};

static inline int wrap(int a, int m) { return ((a % m) + m) % m; }

// Town lights for a land block: sparse points, dense in town, the odd farm light.
// Street lights. road: the road class under the block from the road map (0 none,
// 1 local street, 2 arterial, 3 freeway), -1 where there's no road map, -2 for the
// made-up landscape. With a road map only roads are lit, the bigger the denser
// and brighter; without one, a sprinkling over town.
static void lights(int bu, int bv, bool water, int townAmt, uint8_t* o, int road = -2) {
  static const uint8_t ROAD_PROB[4] = {0, 72, 125, 175}, ROAD_MIN[4] = {0, 70, 110, 150};
  uint32_t hs = hash(bu * 7 + 3, bv * 13 - 5);
  const int rnd = (hs >> 8) & 127;
  int prob, level;
  if (water) {
    prob = level = 0;
  } else if (road >= 0) {
    prob = ROAD_PROB[road];
    level = ROAD_MIN[road] + rnd * (256 - ROAD_MIN[road]) / 256;
  } else if (road == -1) {
    prob = townAmt / 24;
    level = 70 + rnd / 2;
  } else {
    prob = townAmt / 7 + ((hs >> 24) < 3);
    level = 90 + rnd;
  }
  o[3] = (int)(hs & 255) < prob ? level : 0;
  o[4] = (hs >> 16) & 3;
  o[5] = u8(townAmt);
}

// How built-up each 16x16 patch of a tile is, for the warm glow a town casts up
// through the cloud at night. Built once per tile, then read bilinearly.
struct GlowMap {
  int z, tx = INT32_MIN, ty;
  uint32_t ver;
  uint8_t m[16][16];
};
static constexpr int GLOW_MAPS = 12;  // smoothing reads across tile edges: up to 4 tiles at once
static GlowMap glowMaps[GLOW_MAPS];
static int glowNext;

static int townOf(int r, int g, int b) {
  int L = (r * 77 + g * 150 + b * 29) >> 8;
  int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
  if (L < 34 && b >= r) return 0;  // water
  int bright = (L - 70) * 6, grey = (48 - (mx - mn)) * 6;
  bright = bright < 0 ? 0 : bright > 256 ? 256 : bright;
  grey = grey < 0 ? 0 : grey > 256 ? 256 : grey;
  return bright * grey >> 8;
}

// The patch map of tile (z, tx, ty), built on first use; nullptr if the tile isn't stored.
static const GlowMap* glowMap(int z, int tx, int ty) {
  for (GlowMap& g : glowMaps)
    if (g.z == z && g.tx == tx && g.ty == ty && g.ver == groundVersion()) return &g;
  const uint16_t* tile = groundTile(z, tx, ty);
  if (!tile) return nullptr;
  GlowMap* gm = &glowMaps[glowNext];
  glowNext = (glowNext + 1) % GLOW_MAPS;
  gm->z = z;
  gm->tx = tx;
  gm->ty = ty;
  gm->ver = groundVersion();
  for (int cy = 0; cy < 16; cy++)
    for (int cx = 0; cx < 16; cx++) {
      int sum = 0;
      for (int y = cy * 16 + 2; y < cy * 16 + 16; y += 4)  // 16 samples a patch is plenty
        for (int x = cx * 16 + 2; x < cx * 16 + 16; x += 4) {
          uint16_t c = tile[y * GROUND_TILE + x];
          int r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
#ifdef GROUND_USGS
          r = r * 196 >> 8;  // as satelliteBlock: the photos are brighter than Sentinel-2
          g = g * 196 >> 8;
          b = b * 196 >> 8;
#endif
          sum += townOf(r, g, b);
        }
      gm->m[cy][cx] = u8(sum / 16 * 2);  // a town is a mix of roofs and trees: scale up
    }
  return gm;
}

// One patch by its world patch coordinates at zoom z (16 a tile); 0 if absent.
static int patchAt(int z, int px, int py) {
  const GlowMap* gm = glowMap(z, px >> 4, py >> 4);
  return gm ? gm->m[py & 15][px & 15] : 0;
}

// How built-up it is around tile pixel (gx, gy) at zoom z, smoothly across tiles.
static uint8_t glowAt(int z, int gx, int gy) {
  const int fx = gx * 16 - 128, fy = gy * 16 - 128;  // patch centres, 1/256ths of a patch
  const int cx = fx >> 8, cy = fy >> 8, wx = fx & 255, wy = fy & 255;
  const int top = patchAt(z, cx, cy) * (256 - wx) + patchAt(z, cx + 1, cy) * wx;
  const int bot = patchAt(z, cx, cy + 1) * (256 - wx) + patchAt(z, cx + 1, cy + 1) * wx;
  return (uint8_t)((top * (256 - wy) + bot * wy) >> 16);
}

// Ground scale: screen px per layer px (ground.h). Above 1 the ground is
// magnified (low altitude), below 1 it's a wider view (high altitude).
static float groundScale = 1;
// The tile zoom drawn at that scale (ground.h groundLevelFor), and the scale
// relative to that level's own pixels: 1 is one tile pixel per 2x2 block.
static int groundZ = GROUND_ZOOM;
static float levelScale = 1;

// Bilinear sample of the imagery at fractional tile-pixel coordinates.
__attribute__((optimize("O2"))) static bool sample(float fx, float fy, int& r, int& g, int& b) {
  int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
  int wx = (int)((fx - x0) * 256), wy = (int)((fy - y0) * 256);
  uint16_t c[4];
  if (!groundQuad(groundZ, x0, y0, c)) return false;
  const int w[4] = {(256 - wx) * (256 - wy), wx * (256 - wy), (256 - wx) * wy, wx * wy};
  int rr = 0, gg = 0, bb = 0;
  for (int i = 0; i < 4; i++) {
    rr += ((c[i] >> 11) << 3) * w[i];
    gg += (((c[i] >> 5) & 63) << 2) * w[i];
    bb += ((c[i] & 31) << 3) * w[i];
  }
  r += rr >> 16;
  g += gg >> 16;
  b += bb >> 16;
  return true;
}

// Open water at night, from tile pixel (fx, fy) at the drawn level and its
// neighbours: all alike (smooth), which in the photos tells a grey-green bay
// from a park of the same colour. The spread of brightness, -1 off the imagery.
__attribute__((optimize("O2"))) static int stillAt(float fx, float fy) {
  auto lum = [](int x, int y) -> int {
    uint16_t c;
    if (!groundPixel(groundZ, x, y, c)) return -1;
    int L = (((c >> 11) << 3) * 77 + (((c >> 5) & 63) << 2) * 150 + ((c & 31) << 3) * 29) >> 8;
#ifdef GROUND_USGS
    L = L * 196 >> 8;  // as satelliteBlock
#endif
    return L;
  };
  const int x = (int)(fx + 0.5f), y = (int)(fy + 0.5f);
  const int d = 1 + (groundZ - GROUND_ZOOM);
  int lo = 999, hi = -1;
  static const int8_t N[9][2] = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, -1}, {1, -1}, {-1, 1}};
  for (const auto& n : N) {
    const int l = lum(x + n[0] * d, y + n[1] * d);
    if (l < 0) return -1;
    lo = l < lo ? l : lo;
    hi = l > hi ? l : hi;
  }
  return hi - lo;
}

// 0..256 as v goes from a to b (either way round).
static inline int ramp(int v, int a, int b) {
  const int t = (v - a) * 256 / (b - a);
  return t < 0 ? 0 : t > 256 ? 256 : t;
}

// The biggest road under a block, from the road map (ground.h): sampled across
// the block's footprint so 1 px streets aren't missed zoomed out. -1: no road map.
__attribute__((optimize("O2"))) static int roadUnder(float fx, float fy) {
  const int k = 1 << (ROAD_ZOOM - groundZ);  // road px per tile px at the drawn level
  const float span = k / levelScale;        // road px across one block
  const float cx = (fx + 0.5f) * k, cy = (fy + 0.5f) * k;
  // Roads at the detail of the imagery drawn (one cell per tile pixel): every area
  // a view spans then fits in memory (ground.cpp roadArea).
  const int shift = ROAD_ZOOM - groundZ;
  int best = -1;
  for (int j = -1; j <= 1; j++)
    for (int i = -1; i <= 1; i++) {
      const int c = groundRoadAt((int)floorf(cx + i * span / 3), (int)floorf(cy + j * span / 3), shift);
      if (c < 0) return -1;  // an area edge without its map: don't light half a block
      best = c > best ? c : best;
    }
  return best;
}

// Little retro wave marks on open water, an arch of blocks scattered one per
// cell on a staggered grid. Fixed to the ground (block coords are global at the
// drawn scale), the same size on screen at every zoom. 0: none, 1: crest.
static int waveAt(int bu, int bv) {
  constexpr int CW = 20, CH = 12;  // blocks per cell
  static const char* const MARK[2] = {".###.", "#...#"};
  const int cy = bv >= 0 ? bv / CH : (bv - CH + 1) / CH;
  const int u = bu + (cy & 1) * CW / 2;  // stagger alternate rows
  const int cx = u >= 0 ? u / CW : (u - CW + 1) / CW;
  uint32_t h = (uint32_t)cx * 73856093u ^ (uint32_t)cy * 19349663u;
  h = (h ^ (h >> 13)) * 0x5bd1e995u;
  h ^= h >> 15;
  if ((h & 7) < 2) return 0;  // some cells calm
  const int lx = u - cx * CW - (1 + (int)((h >> 3) % (CW - 6))), ly = bv - cy * CH - (1 + (int)((h >> 9) % (CH - 3)));
  if (lx < 0 || lx >= 5 || ly < 0 || ly >= 2) return 0;
  return MARK[ly][lx] == '#';
}

// Day grade knobs (the preview overrides them to compare looks): open water
// under cloud and in sunshine, wave marks by day, and for land a warm shift,
// saturation (%) and how much the greens are lifted (fifths).
#ifndef GRADE_WATER_DULL
#define GRADE_WATER_DULL 54, 82, 88
#endif
#ifndef GRADE_WATER_SUN
#define GRADE_WATER_SUN 44, 92, 100
#endif
#ifndef GRADE_WAVE_DAY
#define GRADE_WAVE_DAY 118, 150, 150
#endif
#ifndef GRADE_LAND_WARM
#define GRADE_LAND_WARM 8
#endif
#ifndef GRADE_LAND_SAT
#define GRADE_LAND_SAT 110
#endif
#ifndef GRADE_LAND_GREEN
#define GRADE_LAND_GREEN 1
#endif

// One block of satellite ground, graded: a Seattle winter under cloud (less
// saturated, cooler, hazier), warmer and clearer when the sun is out. Water is
// the dark, bluish part; town is bright and grey, and gets the lights at night.
__attribute__((optimize("O2"))) static bool satelliteBlock(int bu, int bv, uint8_t* o) {
  // Block centre in tile pixels at the drawn level; four taps around it, spread
  // to cover the block when zoomed out (no shimmer).
  const float inv = 1 / (2 * levelScale);
  const float fx = (2 * bu + 1) * inv - 0.5f, fy = (2 * bv + 1) * inv - 0.5f;
  const float rad = levelScale > 1 ? 0.5f : 0.4f * fmaxf(1.0f, 2 * inv);
  int r = 0, g = 0, b = 0;
  if (!sample(fx - rad, fy - rad, r, g, b) || !sample(fx + rad, fy - rad, r, g, b) ||
      !sample(fx - rad, fy + rad, r, g, b) || !sample(fx + rad, fy + rad, r, g, b))
    return false;
  r >>= 2;
  g >>= 2;
  b >>= 2;
  // Magnified (low altitude): one bilinear tap at the centre, sharpened against
  // the four around it (unsharp mask), so stretched imagery reads crisp, not smeared.
  if (levelScale > 1) {
    int cr = 0, cg = 0, cb = 0;
    if (sample(fx, fy, cr, cg, cb)) {
      const int k = (int)(160 * fminf(1.0f, levelScale - 1));  // /256: up to ~0.6
      r = cr + (cr - r) * k / 256;
      g = cg + (cg - g) * k / 256;
      b = cb + (cb - b) * k / 256;
      r = r < 0 ? 0 : r > 255 ? 255 : r;
      g = g < 0 ? 0 : g > 255 ? 255 : g;
      b = b < 0 ? 0 : b > 255 ? 255 : b;
    }
  }
#ifdef GROUND_USGS
  // USGS aerial photos are about twice as bright as Sentinel-2 and blue with haze
  // (blue level with green, where Sentinel-2's sits well below). Bring them to
  // the range the grade below was tuned on; water stays dark and blue.
  r = r * 196 >> 8;
  g = g * 196 >> 8;
  b = b * 196 >> 8;
#endif
  int L = (r * 77 + g * 150 + b * 29) >> 8;
  // How much this looks like water, 0..256: graded, not a yes/no, or open water
  // near the line (surf, grey-green bays) flips block by block into a checkerboard
  // of dark and light, which shows badly at night.
#ifdef GROUND_USGS
  int wet = ramp(b - g, 2, 8) * ramp(L, 38, 30) >> 8;  // dark trees and shadows are green-blue too: blue must lead
#else
  int wet = ramp(b - r, -3, 3) * ramp(L, 38, 30) >> 8;
#endif
  // The water map, where there is one, knows: no guessing, and the photo's water
  // (seams between flight strips, sun glint, surf) is painted over below.
  const int mapped = groundWetAt(groundZ, fx, fy);
  if (mapped >= 0) wet = mapped;
  // At night, find the streets and the water the colour test missed (grey-green
  // bays): smooth, dull and not bright.
  int road = -1;
  if (P.lightsOn && mapped < 0) {
    const int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (wet < 256 && L < 110 && mx - mn < 28) {
      const int spread = stillAt(fx, fy);
      if (spread >= 0) {
        const int still = ramp(spread, 18, 6) * ramp(mx - mn, 28, 20) >> 8;
        const int w = still * ramp(L, 110, 100) >> 8;
        wet = w > wet ? w : wet;
      }
    }
  }
  const bool water = wet >= 128;  // for the lights: none on water
  if (P.lightsOn && !water) road = roadUnder(fx, fy);
  int townAmt = townOf(r, g, b) * (256 - wet) >> 8;  // roofs and roads: bright and unsaturated
  // Day grade, from winter (desaturated, cool) to sunshine (fuller, warm).
  const int sn = P.sunny256;
  const int kr = 65 + 33 * sn / 256, kg = 58 + 34 * sn / 256, kb = 70 + 16 * sn / 256;
  Rgb day{L + (r - L) * kr / 100 + 8 * sn / 256, L + (g - L) * kg / 100 + 4 * sn / 256,
          L + (b - L) * kb / 100 + 6 - 6 * sn / 256};
#ifdef GROUND_USGS
  // Photos: cooler and brighter than the Sentinel-2 grade, and water a lit
  // blue-grey rather than near black.
  day = {day.r - 2 * sn / 256, day.g - 1 * sn / 256, day.b + 4};
  {  // greener on land: a little everywhere, more where it's already green (trees, grass)
    int veg = g - (r + b) / 2;
    veg = (veg < 0 ? 0 : veg) * (256 - wet) >> 8;
    day = {day.r - veg / 10, day.g + (256 - wet) / 256 + veg * GRADE_LAND_GREEN / 5, day.b - veg / 10};
    const int Ld = (day.r * 77 + day.g * 150 + day.b * 29) >> 8, wm = GRADE_LAND_WARM;
    day = {Ld + (day.r - Ld) * GRADE_LAND_SAT / 100 + wm, Ld + (day.g - Ld) * GRADE_LAND_SAT / 100 + wm / 3,
           Ld + (day.b - Ld) * GRADE_LAND_SAT / 100 - wm};
  }
  day = scale(day, 300 + 24 * sn / 256);
  day = mix(day, Rgb{70, 96, 116}, 120 * wet >> 8);
#else
  day = scale(day, 300 + 24 * sn / 256);  // the tiles are dark
#endif
  // Night: the same ground, as if by moonlight: dark, mostly grey, a little
  // blue, so shorelines, parks and the street grid still read under the lights.
  // Water goes darker still.
  const int nk = 48 - 26 * wet / 256;  // %
  Rgb night{((2 * L + r) / 3) * nk / 100 + 2, ((2 * L + g) / 3) * nk / 100 + 3,
            ((2 * L + b) / 3) * (nk + 6) / 100 + 6};
  Rgb col = mix(night, day, P.day256);
  if (mapped > 0) {  // mapped water: one even tone, cooler and clearer in sunshine
    const Rgb wd = mix(Rgb{GRADE_WATER_DULL}, Rgb{GRADE_WATER_SUN}, sn), wn{8, 11, 18};
    col = mix(col, mix(wn, wd, P.day256), mapped);
    // Wave marks on open water: soft by day, a faint glint of moonlight at night.
    if (mapped > 232 && waveAt(bu, bv)) col = mix(col, mix(Rgb{44, 58, 80}, Rgb{GRADE_WAVE_DAY}, P.day256), 150);
  }
  int haze = P.hazeAmt + 24 - 34 * sn / 256;
  col = mix(col, P.haze, haze < 16 ? 16 : haze);
  // How built-up the area is, smoothed (the tile's patch map): towns glow up
  // through cloud at night, and on a clear night as a sodium haze on the ground.
  const int glow = glowAt(groundZ, (int)fx, (int)fy);
  if (P.lightsOn && !water) {
    const int k = glow * P.lightsOn >> 8;
    col = {col.r + (P.glow.r * k >> 9), col.g + (P.glow.g * k >> 9), col.b + (P.glow.b * k >> 9)};
  }
  o[0] = u8(col.r);
  o[1] = u8(col.g);
  o[2] = u8(col.b);
  lights(bu, bv, water, townAmt, o, road);
  o[5] = u8(glow);
  return true;
}

// Ground block: r, g, b, town light (0 = none), which of the 4 pixels holds it, glow.
// Satellite where there's a tile; otherwise a made-up landscape.
static void groundBlock(int bu, int bv, uint8_t* o) {
  if (satelliteBlock(bu, bv, o)) return;
  int u = bu * 2, v = bv * 2;
  int h = density(u >> 1, v >> 1, 9001);  // larger features: shorelines a few hundred px apart
  Rgb c;
  int townAmt = 0;
  if (h < 116) {
    c = mix(P.water, P.haze, (116 - h) < 5 ? 40 : 0);  // a lighter line along the shore
  } else {
    int t = (h - 116) * 256 / 140;
    c = mix(P.landLo, P.landHi, t > 256 ? 256 : t);
    int grain = noise(u + 71, v + 913, 3) - 128;  // fields and forest patches
    c = {c.r + grain / 10, c.g + grain / 9, c.b + grain / 12};
    townAmt = (noise(u + 333, v - 777, 7) - 138) * 5;
    townAmt = townAmt < 0 ? 0 : townAmt > 256 ? 256 : townAmt;
    c = mix(c, P.town, townAmt * 7 / 10);
  }
  c = mix(c, P.haze, P.hazeAmt);
  o[0] = u8(c.r);
  o[1] = u8(c.g);
  o[2] = u8(c.b);
  lights(bu, bv, h < 116, townAmt, o);
}

// Cloud block: r, g, b, alpha.
static void cloudBlock(int bu, int bv, uint8_t* o) {
  o[3] = 0;
  if (!P.clouds) return;
  int u = bu * 2, v = bv * 2;
  int d = density(u, v, 0);
  int a = P.overcast ? 256 : (d - P.lo) * 256 / P.span;
  if (a <= 0) return;
  if (a < 256) a = smooth[a];  // soft but definite edge
  // Relief: lit where the deck rises away from the sun, shaded where it falls;
  // thicker cloud (higher tops) a little brighter.
  int dl = density(u + P.sunDx, v + P.sunDy, 0);
  int thick = P.overcast ? (d - 128) : (d - P.lo) * 3;
  float s = 150 + (d - dl) * P.relief * 4 + thick * 0.9f;
  Rgb c = mix(P.shade, P.lit, s < 0 ? 0 : s > 256 ? 256 : (int)s);
  o[0] = u8(c.r);
  o[1] = u8(c.g);
  o[2] = u8(c.b);
  o[3] = u8(a);
}

// Make sure blocks covering [bu0..bu1] x [bv0..bv1] are current.
static void ensure(Ring& r, int bu0, int bu1, int bv0, int bv1, void (*fn)(int, int, uint8_t*)) {
  // A cell is current when its row and column tags both are. That only holds for
  // rows and columns drawn last time (every cell between them was): forget the
  // tags of any others, so the view can slide any distance, as after a slow
  // frame, and still only redo what moved in. (Clearing everything on a big
  // move made each slow frame cause the next.)
  if (r.lastBu0 == INT32_MIN) {
    r.invalidate();
  } else {
    for (int i = 0; i < r.bw; i++)
      if (r.colTag[i] < r.lastBu0 || r.colTag[i] > r.lastBu1) r.colTag[i] = INT32_MIN;
    for (int j = 0; j < r.bh; j++)
      if (r.rowTag[j] < r.lastBv0 || r.rowTag[j] > r.lastBv1) r.rowTag[j] = INT32_MIN;
  }
  r.lastBu0 = bu0;
  r.lastBu1 = bu1;
  r.lastBv0 = bv0;
  r.lastBv1 = bv1;
  // Only rows and columns that scrolled in need work: at 15 fps that's a strip
  // or two, so don't visit the rest.
  static int dirtyCols[512];
  int nDirty = 0;
  for (int bu = bu0; bu <= bu1; bu++) {
    int i = wrap(bu, r.bw);
    if (r.colTag[i] != bu) dirtyCols[nDirty++] = bu;
    r.colTag[i] = bu;
  }
  for (int bv = bv0; bv <= bv1; bv++) {
    int j = wrap(bv, r.bh);
    if (r.rowTag[j] != bv) {
      r.rowTag[j] = bv;
      for (int bu = bu0; bu <= bu1; bu++) fn(bu, bv, r.at(wrap(bu, r.bw), j));
    } else {
      for (int k = 0; k < nDirty; k++) fn(dirtyCols[k], bv, r.at(wrap(dirtyCols[k], r.bw), j));
    }
  }
}

static Ring ground, cloud;
static bool allocated, allocFailed;
static uint32_t curKey = 0xFFFFFFFF, curGroundVer;

// Ordered dither per 2x2 position, in quarter steps of an RGB565 level.
static const uint8_t DITHER[4] = {0, 2, 3, 1};

// One frame's blend, shared by the two halves (one per core).
static struct {
  uint16_t* fb;
  int fbW, x0, y0, w, h, gox, goy, cox, coy;
  int tintG, tintB;  // /256
} F;
static int gSlot[512], cSlot[512], sSlot[512];

static void compositeRows(int ya, int yb);

#ifdef ARDUINO_ARCH_ESP32
// The other core blends the bottom half of the panel while this one does the top.
static TaskHandle_t helper;
static SemaphoreHandle_t helperDone;
static volatile int helperYa, helperYb;
static void helperTask(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    PROF_BEGIN(PROF_HALF_HELPER);
    compositeRows(helperYa, helperYb);
    PROF_END(PROF_HALF_HELPER);
    xSemaphoreGive(helperDone);
  }
}
#endif

void cloudsDraw(uint16_t* fb, int16_t fbW, int16_t x0, int16_t y0, int16_t w, int16_t h, const SkyLook& look,
                float warmth) {
  if (!ready) init();
  if (w > 512) w = 512;
  if (!allocated && !allocFailed) {
    int bw = w / 2 + 2 * MARGIN + 4, bh = h / 2 + 2 * MARGIN + 4;
    allocated = ground.alloc(bw, bh, 6) && cloud.alloc(bw, bh, 4);
    allocFailed = !allocated;
  }
  if (!allocated) return;

  uint32_t key = lookKey(look);
  if (key != curKey) {
    curKey = key;
    derive(look);
    ground.invalidate();
    cloud.invalidate();
  }
  if (curGroundVer != groundVersion() || pendingScale != groundScale) {  // tiles arrived, or new zoom
    curGroundVer = groundVersion();
    groundScale = pendingScale;
    groundZ = groundLevelFor(groundScale);
    levelScale = groundScale / (1 << (groundZ - GROUND_ZOOM));
    ground.invalidate();
  }

  // Layer px = screen px + origin; written as screen - gox to match the cloud layer.
  const int gox = -(int)floor(groundX), goy = -(int)floor(groundY);
  // Clouds snap to the ground's pixel parity (at most 1 px off, on soft 2x2 blocks):
  // then every layer's blocks cover the same 2x2 screen pixels, and the blend is
  // worked out once per block rather than per pixel (see compositeRows).
  int cox = (int)floorf(cloudX), coy = (int)floorf(cloudY);
  cox += (cox - gox) & 1;
  coy += (coy - goy) & 1;
  PROF_BEGIN(PROF_GROUNDBLK);
  ensure(ground, (x0 - gox) >> 1, (x0 + w - 1 - gox) >> 1, (y0 - goy) >> 1, (y0 + h - 1 - goy) >> 1, groundBlock);
  PROF_END(PROF_GROUNDBLK);
  PROF_BEGIN(PROF_CLOUDBLK);
  ensure(cloud, ((x0 - cox) >> 1) - MARGIN, ((x0 + w - 1 - cox) >> 1) + MARGIN, ((y0 - coy) >> 1) - MARGIN,
         ((y0 + h - 1 - coy) >> 1) + MARGIN, cloudBlock);
  PROF_END(PROF_CLOUDBLK);
  PROF_BEGIN(PROF_COMPOSITE);

  for (int x = 0; x < w; x++) {
    gSlot[x] = wrap((x0 + x - gox) >> 1, ground.bw) * 6;
    cSlot[x] = wrap((x0 + x - cox) >> 1, cloud.bw) * 4;
    sSlot[x] = wrap(((x0 + x - cox) >> 1) + P.shadowDx, cloud.bw) * 4;
  }

  F = {fb, fbW, x0, y0, w, h, gox, goy, cox, coy, (int)lroundf(256 * (1 - 0.08f * warmth)),
       (int)lroundf(256 * (1 - 0.28f * warmth))};
#ifdef ARDUINO_ARCH_ESP32
  if (!helper) {
    helperDone = xSemaphoreCreateBinary();
    // Core 0, above the flight fetch task (1) and below Wi-Fi.
    // Stack in PSRAM: internal RAM is the scarce kind, and this task never touches flash.
    xTaskCreatePinnedToCoreWithCaps(helperTask, "blend", 4096, nullptr, 2, &helper, 0, MALLOC_CAP_SPIRAM);
  }
  if (helper && helperDone) {
    const int split = h / 2;
    helperYa = split;
    helperYb = h;
    xTaskNotifyGive(helper);
    PROF_BEGIN(PROF_HALF_MAIN);
    compositeRows(0, split);
    PROF_END(PROF_HALF_MAIN);
    xSemaphoreTake(helperDone, portMAX_DELAY);
  } else
#endif
    compositeRows(0, h);
  PROF_END(PROF_COMPOSITE);
}

// Per 2x2 block (all layers line up, see cloudsDraw): the ground, its cloud shadow,
// the cloud over it and the night glow through it. Per pixel: the town light's
// pinpoint (shadowed and covered like the ground under it), vignette, night tint
// and dither.
// One pixel: the block's colour plus the town light's pinpoint or halo, then
// vignette, night tint and dither, packed to 565.
__attribute__((always_inline)) static inline uint16_t px565(int r, int g, int b, int lr, int lg, int lb, bool point,
                                                            int kr, int kg, int kb, int d) {
  if (lr | lg | lb) {
    const int sh = point ? 0 : 4;
    r += lr >> sh;
    g += lg >> sh;
    b += lb >> sh;
  }
  r = (r * kr >> 8) + d * 2;  // 5-bit channels: a level is 8, so quarter steps of 2
  g = (g * kg >> 8) + d;      // 6-bit: a level is 4
  b = (b * kb >> 8) + d * 2;
  r = r > 255 ? 255 : r;
  g = g > 255 ? 255 : g;
  b = b > 255 ? 255 : b;
  return (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
}

// The hottest loop on the board: built for speed, not size (the rest is -Os).
__attribute__((optimize("O2"))) static void compositeRows(int ya, int yb) {
  uint16_t* const fb = F.fb;
  const int fbW = F.fbW, x0 = F.x0, y0 = F.y0, w = F.w, h = F.h, gox = F.gox, goy = F.goy, coy = F.coy;
  const bool clouds = P.clouds, lights = P.lightsOn, night = P.night256;
  const int shadowK = P.shadowK, lightsOn = P.lightsOn;
  constexpr int V = 60 * UI_SCALE_NUM / UI_SCALE_DEN;  // a light vignette at the top and bottom, like a lens
  for (int y = ya; y < yb;) {
    // This block row covers one screen row, or two when both are ours.
    const int rows = (((y0 + y - goy) & 1) == 0 && y + 1 < yb) ? 2 : 1;
    const uint8_t* gRow = ground.at(0, wrap((y0 + y - goy) >> 1, ground.bh));
    const uint8_t* cRow = cloud.at(0, wrap((y0 + y - coy) >> 1, cloud.bh));
    const uint8_t* sRow = cloud.at(0, wrap(((y0 + y - coy) >> 1) + P.shadowDy, cloud.bh));
    int kr[2], kg[2], kb[2], dy[2];
    uint16_t* out[2] = {nullptr, nullptr};
    for (int i = 0; i < rows; i++) {
      const int yy = y + i;
      float fy = 1;
      if (yy < V) fy = 1 - (1 - yy / (float)V) * (1 - yy / (float)V);
      else if (yy > h - V) fy = 1 - (1 - (h - yy) / (float)V) * (1 - (h - yy) / (float)V);
      const int vk = 256 - (int)((1 - fy) * P.vignette);
      kr[i] = vk;
      kg[i] = vk * F.tintG >> 8;  // vignette and night tint
      kb[i] = vk * F.tintB >> 8;
      dy[i] = (yy & 1) << 1;
      out[i] = fb + (y0 + yy) * fbW + x0;
    }
    for (int x = 0; x < w;) {
      const int cols = (((x0 + x - gox) & 1) == 0 && x + 1 < w) ? 2 : 1;
      const uint8_t* g = gRow + gSlot[x];
      int r = g[0], gg = g[1], b = g[2];
      int keep = 256;  // how much of a town light under here survives shadow and cloud
      if (clouds) {
        const int sa = sRow[sSlot[x] + 3];
        if (sa && shadowK) {
          const int k = 256 - (sa * shadowK >> 8);
          r = r * k >> 8;
          gg = gg * k >> 8;
          b = b * k >> 8;
          keep = k;
        }
        const uint8_t* c = cRow + cSlot[x];
        if (const int a = c[3]) {
          int cr = c[0], cg = c[1], cb = c[2];
          if (night) {  // towns glow up through the deck
            cr += P.glow.r * g[5] >> 8;
            cg += P.glow.g * g[5] >> 8;
            cb += P.glow.b * g[5] >> 8;
          }
          r += (cr - r) * a >> 8;
          gg += (cg - gg) * a >> 8;
          b += (cb - b) * a >> 8;
          keep = keep * (256 - a) >> 8;
        }
      }
      // Town light: a point in one pixel of the block, a faint halo in the rest.
      const int lAll = lights && g[3] ? (g[3] * lightsOn >> 8) * keep >> 8 : 0;
      const int lr = P.light.r * lAll >> 8, lg = P.light.g * lAll >> 8, lb = P.light.b * lAll >> 8;
      const int p = g[4];  // which pixel of the block (by screen parity) has the point
      if (rows == 2 && cols == 2) {
        const int q0 = x & 1, q1 = q0 ^ 1;  // dy[0] is 0 or 2, dy[1] the other
        uint16_t* o0 = out[0] + x;
        uint16_t* o1 = out[1] + x;
        o0[0] = px565(r, gg, b, lr, lg, lb, p == (q0 | dy[0]), kr[0], kg[0], kb[0], DITHER[q0 | dy[0]]);
        o0[1] = px565(r, gg, b, lr, lg, lb, p == (q1 | dy[0]), kr[0], kg[0], kb[0], DITHER[q1 | dy[0]]);
        o1[0] = px565(r, gg, b, lr, lg, lb, p == (q0 | dy[1]), kr[1], kg[1], kb[1], DITHER[q0 | dy[1]]);
        o1[1] = px565(r, gg, b, lr, lg, lb, p == (q1 | dy[1]), kr[1], kg[1], kb[1], DITHER[q1 | dy[1]]);
      } else {
        for (int i = 0; i < rows; i++)
          for (int j = 0; j < cols; j++) {
            const int q = ((x + j) & 1) | dy[i];
            out[i][x + j] = px565(r, gg, b, lr, lg, lb, p == q, kr[i], kg[i], kb[i], DITHER[q]);
          }
      }
      x += cols;
    }
    y += rows;
  }
}

