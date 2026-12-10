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
  int lastBu = INT32_MIN, lastBv;  // where the view was last time
};

static inline int wrap(int a, int m) { return ((a % m) + m) % m; }

// Town lights for a land block: sparse points, dense in town, the odd farm light.
static void lights(int bu, int bv, bool water, int townAmt, uint8_t* o) {
  uint32_t hs = hash(bu * 7 + 3, bv * 13 - 5);
  int prob = water ? 0 : townAmt / 7 + ((hs >> 24) < 3);
  o[3] = (int)(hs & 255) < prob ? 90 + ((hs >> 8) & 127) : 0;
  o[4] = (hs >> 16) & 3;
  o[5] = u8(townAmt);
}

// How built-up each 16x16 patch of a tile is, for the warm glow a town casts up
// through the cloud at night. Built once per tile, then read bilinearly.
struct GlowMap {
  int tx = INT32_MIN, ty;
  uint32_t ver;
  uint8_t m[16][16];
};
static GlowMap glowMaps[6];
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

static uint8_t glowAt(const uint16_t* tile, int tx, int ty, int px, int py) {
  GlowMap* gm = nullptr;
  for (GlowMap& g : glowMaps)
    if (g.tx == tx && g.ty == ty && g.ver == groundVersion()) gm = &g;
  if (!gm) {
    gm = &glowMaps[glowNext];
    glowNext = (glowNext + 1) % 6;
    gm->tx = tx;
    gm->ty = ty;
    gm->ver = groundVersion();
    for (int cy = 0; cy < 16; cy++)
      for (int cx = 0; cx < 16; cx++) {
        int sum = 0;
        for (int y = cy * 16 + 2; y < cy * 16 + 16; y += 4)  // 16 samples a patch is plenty
          for (int x = cx * 16 + 2; x < cx * 16 + 16; x += 4) {
            uint16_t c = tile[y * GROUND_TILE + x];
            sum += townOf((c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3);
          }
        gm->m[cy][cx] = u8(sum / 16 * 2);  // a town is a mix of roofs and trees: scale up
      }
  }
  int fx = px * 16 - 128, fy = py * 16 - 128;  // patch centres, 1/256ths of a patch
  int cx0 = fx < 0 ? 0 : fx >> 8, cy0 = fy < 0 ? 0 : fy >> 8;
  int cx1 = cx0 < 15 ? cx0 + 1 : 15, cy1 = cy0 < 15 ? cy0 + 1 : 15;
  int wx = fx < 0 ? 0 : fx & 255, wy = fy < 0 ? 0 : fy & 255;
  int top = gm->m[cy0][cx0] * (256 - wx) + gm->m[cy0][cx1] * wx;
  int bot = gm->m[cy1][cx0] * (256 - wx) + gm->m[cy1][cx1] * wx;
  return (uint8_t)((top * (256 - wy) + bot * wy) >> 16);
}

// Ground scale: screen px per layer px (ground.h). Above 1 the ground is
// magnified (low altitude), below 1 it's a wider view (high altitude).
static float groundScale = 1;

// Bilinear sample of the imagery at fractional tile-pixel coordinates.
static bool sample(float fx, float fy, int& r, int& g, int& b) {
  int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
  int wx = (int)((fx - x0) * 256), wy = (int)((fy - y0) * 256);
  uint16_t c[4];
  if (!groundPixel(x0, y0, c[0]) || !groundPixel(x0 + 1, y0, c[1]) || !groundPixel(x0, y0 + 1, c[2]) ||
      !groundPixel(x0 + 1, y0 + 1, c[3]))
    return false;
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

// One block of satellite ground, graded: a Seattle winter under cloud (less
// saturated, cooler, hazier), warmer and clearer when the sun is out. Water is
// the dark, bluish part; town is bright and grey, and gets the lights at night.
static bool satelliteBlock(int bu, int bv, uint8_t* o) {
  // Block centre in tile pixels; four taps around it, spread to cover the block
  // when zoomed out (no shimmer).
  const float inv = 1 / (2 * groundScale);
  const float fx = (2 * bu + 1) * inv - 0.5f, fy = (2 * bv + 1) * inv - 0.5f;
  const float rad = groundScale > 1 ? 0.5f : 0.4f * fmaxf(1.0f, 2 * inv);
  int r = 0, g = 0, b = 0;
  if (!sample(fx - rad, fy - rad, r, g, b) || !sample(fx + rad, fy - rad, r, g, b) ||
      !sample(fx - rad, fy + rad, r, g, b) || !sample(fx + rad, fy + rad, r, g, b))
    return false;
  r >>= 2;
  g >>= 2;
  b >>= 2;
  // Magnified (low altitude): one bilinear tap at the centre, sharpened against
  // the four around it (unsharp mask), so stretched imagery reads crisp, not smeared.
  if (groundScale > 1) {
    int cr = 0, cg = 0, cb = 0;
    if (sample(fx, fy, cr, cg, cb)) {
      const int k = (int)(160 * fminf(1.0f, groundScale - 1));  // /256: up to ~0.6
      r = cr + (cr - r) * k / 256;
      g = cg + (cg - g) * k / 256;
      b = cb + (cb - b) * k / 256;
      r = r < 0 ? 0 : r > 255 ? 255 : r;
      g = g < 0 ? 0 : g > 255 ? 255 : g;
      b = b < 0 ? 0 : b > 255 ? 255 : b;
    }
  }
  int L = (r * 77 + g * 150 + b * 29) >> 8;
  bool water = L < 34 && b >= r;
  int townAmt = townOf(r, g, b);  // roofs and roads: bright and unsaturated
  // Day grade, from winter (desaturated, cool) to sunshine (fuller, warm).
  const int sn = P.sunny256;
  const int kr = 65 + 33 * sn / 256, kg = 58 + 34 * sn / 256, kb = 70 + 16 * sn / 256;
  Rgb day{L + (r - L) * kr / 100 + 8 * sn / 256, L + (g - L) * kg / 100 + 4 * sn / 256,
          L + (b - L) * kb / 100 + 6 - 6 * sn / 256};
  day = scale(day, 300 + 24 * sn / 256);  // the tiles are dark
  // Night: water black, land a faint cool grey.
  Rgb night = water ? Rgb{4, 6, 11} : Rgb{8 + L / 24, 9 + L / 24, 13 + L / 20};
  Rgb col = mix(night, day, P.day256);
  int haze = P.hazeAmt + 24 - 34 * sn / 256;
  col = mix(col, P.haze, haze < 16 ? 16 : haze);
  o[0] = u8(col.r);
  o[1] = u8(col.g);
  o[2] = u8(col.b);
  lights(bu, bv, water, townAmt, o);
  // Town glow through cloud at night: smooth, from the tile's patch map.
  int gx = (int)fx, gy = (int)fy;
  const uint16_t* tile = groundTile(gx >> 8, gy >> 8);
  o[5] = tile ? glowAt(tile, gx >> 8, gy >> 8, gx & 255, gy & 255) : 0;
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
  // Row and column tags only stay consistent while the view slides. After a
  // jump (a new plane, a new place) a cell's row and column can both look
  // current without the cell ever having been drawn there: start over.
  if (r.lastBu == INT32_MIN || abs(bu0 - r.lastBu) > 6 || abs(bv0 - r.lastBv) > 6) r.invalidate();
  r.lastBu = bu0;
  r.lastBv = bv0;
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
    ground.invalidate();
  }

  // Layer px = screen px + origin; written as screen - gox to match the cloud layer.
  const int gox = -(int)floor(groundX), goy = -(int)floor(groundY);
  const int cox = (int)floorf(cloudX), coy = (int)floorf(cloudY);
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

static void compositeRows(int ya, int yb) {
  uint16_t* const fb = F.fb;
  const int fbW = F.fbW, x0 = F.x0, y0 = F.y0, w = F.w, h = F.h, gox = F.gox, goy = F.goy, cox = F.cox,
            coy = F.coy;
  for (int y = ya; y < yb; y++) {
    const uint8_t* gRow = ground.at(0, wrap((y0 + y - goy) >> 1, ground.bh));
    const uint8_t* cRow = cloud.at(0, wrap((y0 + y - coy) >> 1, cloud.bh));
    const uint8_t* sRow = cloud.at(0, wrap(((y0 + y - coy) >> 1) + P.shadowDy, cloud.bh));
    // A light vignette at the top and bottom edges, like a lens.
    constexpr int V = 60 * UI_SCALE_NUM / UI_SCALE_DEN;
    float fy = 1;
    if (y < V) fy = 1 - (1 - y / (float)V) * (1 - y / (float)V);
    else if (y > h - V) fy = 1 - (1 - (h - y) / (float)V) * (1 - (h - y) / (float)V);
    const int vk = 256 - (int)((1 - fy) * P.vignette);
    const int kr = vk, kg = vk * F.tintG >> 8, kb = vk * F.tintB >> 8;  // vignette and night tint
    uint16_t* out = fb + (y0 + y) * fbW + x0;
    const int dy = (y & 1) << 1;
    for (int x = 0; x < w; x++) {
      const uint8_t* g = gRow + gSlot[x];
      int r = g[0], gg = g[1], b = g[2];
      if (g[3] && P.lightsOn) {  // town light: a point in one pixel of the block, a faint halo in the rest
        int l = g[3] * P.lightsOn >> 8;
        if (g[4] != ((x & 1) | dy)) l >>= 4;
        r += P.light.r * l >> 8;
        gg += P.light.g * l >> 8;
        b += P.light.b * l >> 8;
      }
      if (P.clouds) {
        int sa = sRow[sSlot[x] + 3];
        if (sa && P.shadowK) {
          int k = 256 - (sa * P.shadowK >> 8);
          r = r * k >> 8;
          gg = gg * k >> 8;
          b = b * k >> 8;
        }
        const uint8_t* c = cRow + cSlot[x];
        if (int a = c[3]) {
          int cr = c[0], cg = c[1], cb = c[2];
          if (P.night256) {  // towns glow up through the deck
            cr += P.glow.r * g[5] >> 8;
            cg += P.glow.g * g[5] >> 8;
            cb += P.glow.b * g[5] >> 8;
          }
          r += (cr - r) * a >> 8;
          gg += (cg - gg) * a >> 8;
          b += (cb - b) * a >> 8;
        }
      }
      const int d = DITHER[(x & 1) | dy];
      r = (r * kr >> 8) + d * 2;  // 5-bit channels: a level is 8, so quarter steps of 2
      gg = (gg * kg >> 8) + d;    // 6-bit: a level is 4
      b = (b * kb >> 8) + d * 2;
      r = r > 255 ? 255 : r;
      gg = gg > 255 ? 255 : gg;
      b = b > 255 ? 255 : b;
      out[x] = (uint16_t)((r & 0xF8) << 8 | (gg & 0xFC) << 3 | b >> 3);
    }
  }
}

