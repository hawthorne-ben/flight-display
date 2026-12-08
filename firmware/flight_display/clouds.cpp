#include "clouds.h"

#include <math.h>
#include <limits.h>
#include <string.h>

static constexpr float FAR_SPEED = 0.5f;  // far deck moves at half the near deck's speed

static uint16_t smooth[256];  // smoothstep, 0..255 -> 0..256
static bool ready;

static void init() {
  for (int i = 0; i < 256; i++) {
    float t = i / 255.0f;
    smooth[i] = (uint16_t)lroundf(256 * t * t * (3 - 2 * t));
  }
  ready = true;
}

static float nearX, nearY, farX, farY;  // deck offsets in px
static uint32_t lastMs;

void cloudsStep(uint32_t nowMs, float driftDeg, float pxPerSec) {
  uint32_t dt = lastMs ? nowMs - lastMs : 0;
  if (dt > 250) dt = 250;  // after a pause, don't leap
  lastMs = nowMs;
  float a = driftDeg * (float)M_PI / 180.0f, d = pxPerSec * dt / 1000.0f;
  nearX += sinf(a) * d;
  nearY -= cosf(a) * d;
  farX += sinf(a) * d * FAR_SPEED;
  farY -= cosf(a) * d * FAR_SPEED;
}

// Value noise: random heights on a lattice, smoothly interpolated.
static inline uint32_t hash(int32_t x, int32_t y) {
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}

static inline int noise(int u, int v, int shift) {
  int32_t cu = u >> shift, cv = v >> shift;  // arithmetic shift: floor for negatives too
  int fu = ((u - (cu << shift)) << 8) >> shift, fv = ((v - (cv << shift)) << 8) >> shift;
  int a = hash(cu, cv) & 255, b = hash(cu + 1, cv) & 255;
  int c = hash(cu, cv + 1) & 255, d = hash(cu + 1, cv + 1) & 255;
  int wu = smooth[fu], wv = smooth[fv];
  int top = a * 256 + (b - a) * wu, bot = c * 256 + (d - c) * wu;
  return (top * 256 + (bot - top) * wv) >> 16;  // 0..255
}

// Density 0..255: four octaves (128, 64, 32, 16 px cells), each offset so the
// lattices don't line up (that's what shows as straight edges). `seed` picks a
// different sky for each deck.
static inline int density(int u, int v, int seed) {
  int n = noise(u + seed, v, 7) * 7 + noise(u + 517, v + 211 + seed, 6) * 5 + noise(u - 91 - seed, v + 733, 5) * 3 +
          noise(u + 1301, v - 377 - seed, 4);
  return n >> 4;
}

static const uint8_t BAYER4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

// Dither level (0..17) per 2x2 block, cached in a ring buffer indexed by the
// block's cloud-space coordinates mod the buffer size. A column (row) is
// recomputed only when the view scrolls a new block column (row) into that
// slot, so a frame costs one thin strip of noise instead of the whole field.
static constexpr int BW = 96, BH = 164;  // >= 184/2 + 1 by 320/2 + 1 blocks
struct Deck {
  uint8_t lvl[BH][BW];
  int32_t colTag[BW], rowTag[BH];
  float cover = -1;
};
// ~33 KB for both: allocated (so it lands in PSRAM) rather than static, which
// would take it from internal RAM that TLS needs.
static Deck* decks;

static inline int wrap(int a, int m) { return ((a % m) + m) % m; }

// One deck. Blocks are anchored to the clouds (they move with them, no shimmer);
// the screen-anchored Bayer pattern does the rest, as on the lamp. `bg` >= 0
// paints the clear sky too, so the panel needs no separate fill.
static void drawDeck(Deck& dk, uint16_t* fb, int16_t fbW, int16_t x0, int16_t y0, int16_t w, int16_t h,
                     float posX, float posY, int seed, float cover, uint16_t tint, int32_t bg, int bayerShift) {
  if (dk.cover != cover) {  // new look: forget everything
    dk.cover = cover;
    for (int i = 0; i < BW; i++) dk.colTag[i] = INT32_MIN;
    for (int i = 0; i < BH; i++) dk.rowTag[i] = INT32_MIN;
  }
  const int lo = (int)(170 - cover * 80), span = 40;  // density lo..lo+span -> 0..17 dither levels
  const int ox = (int)lroundf(posX), oy = (int)lroundf(posY);
  const int bu0 = (x0 - ox) >> 1, bu1 = (x0 + w - 1 - ox) >> 1;
  const int bv0 = (y0 - oy) >> 1, bv1 = (y0 + h - 1 - oy) >> 1;

  static bool colDirty[BW];
  for (int bu = bu0; bu <= bu1; bu++) {
    int i = wrap(bu, BW);
    colDirty[i] = dk.colTag[i] != bu;
    dk.colTag[i] = bu;
  }
  for (int bv = bv0; bv <= bv1; bv++) {
    int j = wrap(bv, BH);
    bool rowDirty = dk.rowTag[j] != bv;
    dk.rowTag[j] = bv;
    for (int bu = bu0; bu <= bu1; bu++) {
      int i = wrap(bu, BW);
      if (!rowDirty && !colDirty[i]) continue;
      int d = density(bu * 2, bv * 2, seed) - lo;
      dk.lvl[j][i] = d <= 0 ? 0 : d >= span ? 17 : d * 17 / span;
    }
  }

  static uint8_t slotX[256];
  if (w > 256) w = 256;
  for (int16_t x = 0; x < w; x++) slotX[x] = wrap((x0 + x - ox) >> 1, BW);
  for (int16_t y = 0; y < h; y++) {
    const uint8_t* lv = dk.lvl[wrap((y0 + y - oy) >> 1, BH)];
    uint16_t* row = fb + (y0 + y) * fbW + x0;
    const uint8_t* bayer = BAYER4[(y + bayerShift) & 3];
    if (bg >= 0) {
      for (int16_t x = 0; x < w; x++) row[x] = lv[slotX[x]] > bayer[(x + bayerShift) & 3] ? tint : (uint16_t)bg;
    } else {
      for (int16_t x = 0; x < w; x++)
        if (lv[slotX[x]] > bayer[(x + bayerShift) & 3]) row[x] = tint;
    }
  }
}

void cloudsDraw(uint16_t* fb, int16_t fbW, int16_t x0, int16_t y0, int16_t w, int16_t h, const CloudLook& look) {
  if (!ready) init();
  if (!decks && !(decks = new Deck[2])) return;
  // Far deck first (painting the sky behind it), its dither offset so the two don't lock together.
  drawDeck(decks[0], fb, fbW, x0, y0, w, h, farX, farY, 4099, look.farCover, look.far, look.sky, 2);
  drawDeck(decks[1], fb, fbW, x0, y0, w, h, nearX, nearY, 0, look.nearCover, look.near, -1, 0);
}
