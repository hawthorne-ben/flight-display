#include "ui.h"
#include "scene.h"

#include <Adafruit_GFX.h>
#include <ctype.h>
#include <math.h>

#include "aafont.h"
#include "airlines.h"
#include "clouds.h"
#include "board.h"
#include "prof.h"
#include "config.h"
#include "display.h"
#include "geo.h"
#include "logos.h"
#include "planes.h"
#include "qrcode.h"
#include "ground.h"
#include "settings.h"

// Vertex's type pairing: Crimson Pro for words, JetBrains Mono for numbers and labels.
// Font names give the 480x320 size; the 1.5x board gets the same names at 1.5x
// from fonts/x15 (tools/fonts/convert.py).
#if UI_SCALE_NUM * 2 == UI_SCALE_DEN * 3
#include "fonts/x15/Mono12.h"
#include "fonts/x15/Mono16.h"
#include "fonts/x15/SerifMed30.h"
#include "fonts/x15/SerifReg18.h"
#include "fonts/x15/SerifReg22.h"
#include "fonts/x15/SerifSemi22.h"
#include "fonts/x15/SerifSemi26.h"
#include "fonts/x15/SerifSemi30.h"
#include "fonts/x15/SerifSemi36.h"
#elif UI_SCALE_NUM == UI_SCALE_DEN
#include "fonts/Mono12.h"
#include "fonts/Mono16.h"
#include "fonts/SerifMed30.h"
#include "fonts/SerifReg18.h"
#include "fonts/SerifReg22.h"
#include "fonts/SerifSemi22.h"
#include "fonts/SerifSemi26.h"
#include "fonts/SerifSemi30.h"
#include "fonts/SerifSemi36.h"
#else
#error "no font set for this UI_SCALE"
#endif

// The canvas draws into whatever buffer it's pointed at: its own, or (on
// double-buffered panels) the display's hidden frame buffer, frame by frame.
class Canvas : public GFXcanvas16 {
 public:
  using GFXcanvas16::GFXcanvas16;
  void setBuffer(uint16_t* b) { buffer = b; }
};
static Canvas* c;

static float warmth;  // night tint for this frame, 0..1 in 1/32 steps (sprites are cached per step)

// Point the canvas at the buffer to draw this frame into, where the display
// offers one. The frame must repaint all of x,y,w,h and push exactly that.
static void beginFrame(const UiStatus& st, int16_t x, int16_t y, int16_t w, int16_t h) {
  warmth = roundf(st.warmth * 32) / 32;
  if (uint16_t* b = displayDrawBuffer(x, y, w, h)) c->setBuffer(b);
}

#if defined(PROFILE) && defined(ARDUINO_ARCH_ESP32)
uint32_t profUs[PROF_N], profCount[PROF_N], profMaxUs[PROF_N];
void profPrint(uint32_t) {
  static const char* names[PROF_N] = {"place", "cloudstep", "groundblk", "cloudblk",
                                      "composite", "aircraft", "push", "half-main", "half-helper"};
  char line[240];
  int n = snprintf(line, sizeof line, "prof ms avg/max:");
  for (int i = 0; i < PROF_N; i++) {
    if (profCount[i])
      n += snprintf(line + n, sizeof line - n, " %s %.1f/%.0f", names[i], profUs[i] / 1000.0f / profCount[i],
                    profMaxUs[i] / 1000.0f);
    profUs[i] = profCount[i] = profMaxUs[i] = 0;
  }
  Serial.println(line);
}
#endif

static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
static constexpr uint16_t rgb24(uint32_t v) { return rgb(v >> 16, (v >> 8) & 0xFF, v & 0xFF); }

static constexpr uint32_t BG_RGB = 0x0C0C0E;
static constexpr uint16_t BG = rgb24(BG_RGB);
static constexpr uint16_t PANEL = rgb(22, 22, 25);
static constexpr uint16_t TEXT = rgb(240, 236, 228);
static constexpr uint16_t MUTED = rgb(186, 181, 172);  // subtitles; brighter than it looks on a Mac, TN panels wash out
static constexpr uint16_t DIVIDER = rgb(52, 50, 48);
static constexpr uint16_t PLANE = rgb(226, 222, 214);
static constexpr uint16_t PLANE_WING = rgb(176, 173, 166);
static constexpr uint16_t PLANE_DETAIL = rgb(120, 117, 112);
static constexpr uint16_t PLANE_DARK = rgb(46, 46, 50);
static constexpr uint16_t PLANE_SHADOW = rgb(6, 6, 7);
static constexpr uint16_t ACCENT = rgb(255, 170, 60);  // default when the airline is unknown
static constexpr uint16_t GOOD = rgb(110, 200, 120);
static constexpr uint16_t BAD = rgb(230, 80, 70);

// Layout is in 480x320 units; U() scales a length to this screen (board.h).
static constexpr int16_t U(int v) { return (int16_t)(v * UI_SCALE_NUM / UI_SCALE_DEN); }
static constexpr float UI_K = (float)UI_SCALE_NUM / UI_SCALE_DEN;

static constexpr int16_t MARGIN = U(16);

// Left panel holds the aircraft over the ground. The text column keeps its
// 480x320 proportions; any extra width on a wider screen goes to the panel.
static constexpr int16_t PANEL_W = SCREEN_W - U(480 - 184);
#if CARD_UI
// The scene runs the full width; the text sits on a rounded, see-through card at
// the right, its height fitted to what's on it. The plane flies left of it.
static constexpr int16_t CARD_MARGIN = 28, CARD_PAD = 20, CARD_W = 430, CARD_R = 20;
static constexpr int16_t CARD_X = SCREEN_W - CARD_MARGIN - CARD_W;
static constexpr int16_t CARD_MAX_H = SCREEN_H - 2 * CARD_MARGIN;
static constexpr int16_t PLANE_X = (CARD_X - 10) / 2;  // centre of the open sky left of the card
static constexpr int16_t COL_X = CARD_X + CARD_PAD;
static constexpr int16_t RIGHT = CARD_X + CARD_W - CARD_PAD;
#else
static constexpr int16_t COL_X = PANEL_W + U(20);  // right column
static constexpr int16_t RIGHT = SCREEN_W - MARGIN;
#endif
static constexpr int16_t COL_W = RIGHT - COL_X;
// Vertical shifts for each group of text, from its place in the column layout.
// Zero for the column; the card packs the groups closer (layoutCard).
static int16_t dyId, dyRoute, dyType, dyDiv, dyStats, dyClock, dyMsg;

// ---------------------------------------------------------------- text

static const AAGlyph* glyphFor(const AAFont* f, uint8_t u) {
  if (u < f->first || u > f->last) u = ' ';
  return &f->glyph[u - f->first];
}

// Next font slot from s, advancing past it; 0 for nothing to draw. Text from the
// feeds is UTF-8: Latin-1 letters have their own slots (Zürich, São Paulo), Latin
// Extended-A folds to the base letter (Gdańsk -> Gdansk), and a few marks to
// ASCII. A byte that doesn't start a valid sequence is a slot itself, which is
// how our own AA_* symbols (0x7F-0x82) get through.
static uint8_t nextSlot(const char*& s) {
  static const char FOLD_100[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
  const uint8_t* p = (const uint8_t*)s;
  uint8_t c0 = p[0];
  int len = c0 >= 0xF0 && c0 <= 0xF4 ? 4 : c0 >= 0xE0 ? 3 : c0 >= 0xC2 ? 2 : 1;
  if (c0 >= 0xF5) len = 1;
  uint32_t cp = len == 2 ? c0 & 0x1F : len == 3 ? c0 & 0x0F : c0 & 0x07;
  for (int i = 1; i < len; i++) {
    if ((p[i] & 0xC0) != 0x80) {
      len = 1;  // not a sequence after all
      break;
    }
    cp = cp << 6 | (p[i] & 0x3F);
  }
  s += len;
  if (len == 1) return c0;
  if (cp >= 0xC0 && cp <= 0xFF) return (uint8_t)cp;
  if (cp >= 0x100 && cp < 0x180) return (uint8_t)FOLD_100[cp - 0x100];
  if (cp == 0xA0 || cp == 0x2009 || cp == 0x202F) return ' ';
  if (cp == 0xB7) return 0x7F;  // AA_DOT
  if (cp == 0xB0) return 0x80;  // AA_DEG
  if (cp == 0x2018 || cp == 0x2019) return '\'';
  if (cp == 0x201C || cp == 0x201D) return '"';
  if (cp == 0x2013 || cp == 0x2014) return '-';
  return 0;
}

static int16_t textWidth(const AAFont* f, const char* s) {
  int16_t w = 0;
  while (*s)
    if (uint8_t u = nextSlot(s)) w += glyphFor(f, u)->xAdvance;
  return w;
}

static void drawGlyph(int16_t x, int16_t y, const AAFont* f, const AAGlyph* g, uint16_t color) {
  uint16_t* fb = c->getBuffer();
  const uint8_t* bits = f->bitmap + g->offset;
  int16_t gx = x + g->xOff, gy = y + g->yOff;
  for (int16_t row = 0; row < g->h; row++) {
    int16_t py = gy + row;
    for (int16_t col = 0; col < g->w; col++) {
      uint32_t i = row * g->w + col;
      uint8_t a = (bits[i >> 1] >> ((i & 1) ? 0 : 4)) & 0x0F;
      int16_t px = gx + col;
      if (!a || py < 0 || py >= SCREEN_H || px < 0 || px >= SCREEN_W) continue;
      uint16_t& d = fb[py * SCREEN_W + px];
      d = blend565(d, color, a * 17);
    }
  }
}

// y is the baseline. Returns the x just past the text.
static int16_t drawText(int16_t x, int16_t y, const AAFont* f, uint16_t color, const char* s) {
  while (*s) {
    uint8_t u = nextSlot(s);
    if (!u) continue;
    const AAGlyph* g = glyphFor(f, u);
    if (g->w) drawGlyph(x, y, f, g, color);
    x += g->xAdvance;
  }
  return x;
}

static void drawRight(int16_t xRight, int16_t y, const AAFont* f, uint16_t color, const char* s) {
  drawText(xRight - textWidth(f, s), y, f, color, s);
}

static void drawCenteredIn(int16_t x, int16_t w, int16_t y, const AAFont* f, uint16_t color, const char* s) {
  drawText(x + (w - textWidth(f, s)) / 2, y, f, color, s);
}

// Copy `in` to `out`, cutting it with "..." so it fits in maxW pixels.
static void fitText(const AAFont* f, const char* in, int16_t maxW, char* out, size_t n) {
  strlcpy(out, in, n);
  if (textWidth(f, out) <= maxW) return;
  char tmp[100];
  tmp[0] = 0;
  for (size_t len = strlen(out); len > 0; len--) {
    // Drop a whole UTF-8 letter, not half of one.
    while (len > 1 && ((uint8_t)out[len - 1] & 0xC0) == 0x80 && (uint8_t)out[len - 2] >= 0x80) len--;
    out[len - 1] = 0;
    while (len > 1 && out[len - 2] == ' ') out[--len - 1] = 0;  // no "Foo ..."
    snprintf(tmp, sizeof tmp, "%s...", out);
    if (textWidth(f, tmp) <= maxW) break;
  }
  strlcpy(out, tmp, n);
}

static int16_t drawFitted(int16_t x, int16_t y, const AAFont* f, uint16_t color, const char* s, int16_t maxW) {
  char buf[96];
  fitText(f, s, maxW, buf, sizeof buf);
  return drawText(x, y, f, color, buf);
}

static void withCommas(int32_t v, char* out, size_t n) {
  char raw[16];
  snprintf(raw, sizeof raw, "%ld", (long)labs(v));
  size_t len = strlen(raw), o = 0;
  if (v < 0 && o + 1 < n) out[o++] = '-';
  for (size_t i = 0; i < len && o + 1 < n; i++) {
    if (i && (len - i) % 3 == 0 && o + 1 < n) out[o++] = ',';
    out[o++] = raw[i];
  }
  out[o] = 0;
}

static const char* compass(float deg) {
  static const char* pts[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  int i = (int)floorf(fmodf(deg + 22.5f + 360.0f, 360.0f) / 45.0f);
  return pts[i & 7];
}

// ---------------------------------------------------------------- shapes

// Thin horizontal arrow from x, vertically centred on midY. Returns x past the head.
static int16_t drawArrow(int16_t x, int16_t midY, int16_t len, uint16_t color, int16_t head = U(7)) {
  c->fillRect(x, midY, len - head, head > U(5) ? U(2) : 1, color);
  c->fillTriangle(x + len - head, midY - head * 5 / 7, x + len - head, midY + head * 6 / 7, x + len, midY + (head > 5),
                  color);
  return x + len;
}

static const char* friendlyType(const char* code);

// ---------------------------------------------------------------- shared pieces

struct Brand {
  const Airline* airline;  // may be null
  uint16_t accent;
};

static Brand brandFor(const Flight& f) {
  char cs[9];
  brandCallsign(f, cs);
  Brand b{airlineFor(cs), ACCENT};
  if (b.airline) b.accent = rgb24(b.airline->rgb);
  return b;
}

// Clock at the top of the panel, with a status dot when something's wrong:
// red = no Wi-Fi, amber = last poll failed or data is stale.
// "5:42" (12 h, with *ampm set to "AM"/"PM") or "17:42" (24 h, *ampm "").
static void clockText(const struct tm& t, bool clock24, char* out, size_t n, const char** ampm) {
  if (clock24) {
    snprintf(out, n, "%d:%02d", t.tm_hour, t.tm_min);
    *ampm = "";
  } else {
    int h = t.tm_hour % 12;
    snprintf(out, n, "%d:%02d", h ? h : 12, t.tm_min);
    *ampm = t.tm_hour < 12 ? "AM" : "PM";
  }
}

// Bottom right of the text column, with a dot to its left when offline (red)
// or the data is stale (amber).
#if CARD_UI
static const AAFont* const CLOCK_FONT = &SerifSemi36;  // centred along the card's bottom row
#else
static const AAFont* const CLOCK_FONT = &SerifMed30;   // bottom right of the column
#endif
static void drawClock(const Snapshot* s, const UiStatus& st) {
  const int16_t y = U(302) + dyClock;
  char t[8] = "--:--";
  const char* ampm = "";
  if (st.timeValid) clockText(st.now, st.clock24, t, sizeof t, &ampm);
  int16_t w = textWidth(CLOCK_FONT, t) + (*ampm ? textWidth(&Mono16, ampm) + U(6) : 0);
  int16_t x = CARD_UI ? COL_X + (COL_W - w) / 2 : RIGHT - w;
  int16_t e = drawText(x, y, CLOCK_FONT, st.timeValid ? TEXT : MUTED, t);
  if (*ampm) drawText(e + U(6), y, &Mono16, MUTED, ampm);
  uint16_t dot = 0;
  if (!st.wifi) dot = BAD;
  else if (s && (!s->ok || st.nowMs - s->updatedMs > STALE_AFTER_MS)) dot = ACCENT;
  if (dot && st.timeValid) c->fillCircle(x - U(10), y - U(10), U(3), dot);  // not beside "--:--"
}

// The plane sits in the middle of the sky panel; the ground under it is where it is.
static constexpr int16_t PLANE_CX = PANEL_W / 2, PLANE_CY = SCREEN_H / 2;
static constexpr float PLANE_PX = U(193);  // the largest airframe's span or length; smaller types scale down
static constexpr float PLANE_MAX_PX = PANEL_W - 2 * U(8);  // ...but never wider than the panel, less margins
static constexpr int16_t HERO_PX = U(240);  // hero sprite: the plane plus its cloud-top shadow

// The sky for this frame, from the status: the real sun and cloud cover. Without
// a clock, mid-morning; without a forecast, a broken deck (Seattle's usual).
static SkyLook sky{0.7f, 30, 160};
static float day = 1;
static void setSky(const UiStatus& st) {
  sky.cover = st.cloudCover >= 0 ? st.cloudCover / 100.0f : 0.7f;
  sky.sunElevDeg = st.sunKnown ? st.sunElevDeg : 30;
  sky.sunAzDeg = st.sunKnown ? st.sunAzDeg : 160;
  day = skyDayness(sky.sunElevDeg);
}

// Plane colours lit for the time of day: full in daylight, down to about
// two-thirds at night (seen by town light from below the deck), with the drop
// shadow and modelling from the sun.
static uint16_t dim565(uint16_t c, float k) {
  int r = (c >> 11) * k, g = ((c >> 5) & 63) * k, b = (c & 31) * k;
  return (uint16_t)(r << 11 | g << 5 | b);
}
static uint16_t warm565(uint16_t c, float t) {  // toward (255, 196, 140)
  int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
  r += (31 - r) * t;
  g += (49 - g) * t;
  b += (17 - b) * t;
  return (uint16_t)(r << 11 | g << 5 | b);
}
static PlaneStyle planeStyle(uint16_t fin) {
  float k = 0.66f + 0.34f * day;  // at night still clearly a plane, just not sunlit
  // Golden hour: the top surfaces pick up the low sun's colour.
  float el = sky.sunElevDeg;
  float gold = fmaxf(0, fminf(1, (el + 4) / 5)) * fmaxf(0, fminf(1, 1 - (el - 2) / 12));
  auto lit = [&](uint16_t c) { return warm565(dim565(c, k), gold * 0.35f); };
  // Shadows fall on cloud or haze: cool and translucent, not black.
  uint16_t shadow = gold > 0.3f ? rgb(52, 36, 64) : rgb(30, 36, 52);
  PlaneStyle s{lit(PLANE), lit(PLANE_WING), dim565(PLANE_DETAIL, k), PLANE_DARK,
               lit(0xFFFF), shadow, dim565(fin, 0.5f + 0.5f * day)};
  float az = sky.sunAzDeg * (float)M_PI / 180.0f;
  s.sunX = sinf(az);
  s.sunY = -cosf(az);
  s.sunElevDeg = sky.sunElevDeg;
  s.day = day;
  return s;
}
// Sprite cache key for the light: changes when the sun moves ~10 degrees or day/night shifts.
static uint32_t lightKey() {
  return (uint32_t)lroundf(sky.sunAzDeg / 10) * 977 + (uint32_t)lroundf(sky.sunElevDeg / 3 + 40) * 31 +
         (uint32_t)lroundf(day * 8);
}

// ---------------------------------------------------------------- night tint

// Warm shift for night: green eased down slightly, blue more, like a 2700K lamp. Applied to each
// region right before it's pushed (every pushed region is freshly drawn).
static uint8_t tintG[64], tintB[32];
static float tintFor = -1;

// The sky panel is tinted as it's drawn (cloudsDraw, the plane sprites); text
// and the rest get tintRect before the push.
static bool tintReady() {
  if (warmth <= 0.01f) return false;
  if (warmth != tintFor) {
    tintFor = warmth;
    for (int i = 0; i < 64; i++) tintG[i] = (uint8_t)lroundf(i * (1 - 0.08f * warmth));
    for (int i = 0; i < 32; i++) tintB[i] = (uint8_t)lroundf(i * (1 - 0.28f * warmth));
  }
  return true;
}
static uint16_t tint565(uint16_t v) {
  return tintReady() ? (v & 0xF800) | (tintG[(v >> 5) & 63] << 5) | tintB[v & 31] : v;
}
static void tintPixels(uint16_t* p, int n) {
  if (!tintReady()) return;
  for (int i = 0; i < n; i++) p[i] = (p[i] & 0xF800) | (tintG[(p[i] >> 5) & 63] << 5) | tintB[p[i] & 31];
}
static void tintRect(int16_t x, int16_t y, int16_t w, int16_t h) {
  if (!tintReady()) return;
  uint16_t* fb = c->getBuffer();
  for (int16_t r = y; r < y + h; r++) tintPixels(fb + r * SCREEN_W + x, w);
}

// A soft dark glow a few px wide behind the plane, so its outline separates
// from bright cloud and roofs without a drawn line. Built once per sprite
// render (not per frame) from the solid part only, so the soft cloud-top
// shadow doesn't get one.
static uint8_t* glowTmp;
__attribute__((optimize("O2"))) static void glowSprite(uint16_t* px, uint8_t* alpha, int n) {
  if (!glowTmp) glowTmp = (uint8_t*)malloc(HERO_PX * HERO_PX);
  if (!glowTmp || n > HERO_PX) return;
  uint8_t* m = glowTmp;
  for (int i = 0; i < n * n; i++) m[i] = alpha[i] >= 160 ? 255 : 0;
  // Box blur radius 2, twice each way: a ~4 px soft falloff.
  static uint8_t line[HERO_PX];
  const int r = U(2), w = 2 * r + 1;
  for (int pass = 0; pass < 2; pass++) {
    for (int y = 0; y < n; y++) {
      uint8_t* row = m + y * n;
      int sum = 0;
      for (int x = -r; x <= r; x++) sum += (x >= 0 && x < n) ? row[x] : 0;
      for (int x = 0; x < n; x++) {
        line[x] = sum / w;
        int out = x - r, in = x + r + 1;
        sum += (in < n ? row[in] : 0) - (out >= 0 ? row[out] : 0);
      }
      memcpy(row, line, n);
    }
    for (int x = 0; x < n; x++) {
      int sum = 0;
      for (int y = -r; y <= r; y++) sum += (y >= 0 && y < n) ? m[y * n + x] : 0;
      for (int y = 0; y < n; y++) {
        line[y] = sum / w;
        int out = y - r, in = y + r + 1;
        sum += (in < n ? m[in * n + x] : 0) - (out >= 0 ? m[out * n + x] : 0);
      }
      for (int y = 0; y < n; y++) m[y * n + x] = line[y];
    }
  }
  // Under the plane: a dark cool tint at up to ~45%, by day; little at night,
  // when the ground is already dark.
  const int peak = (int)(45 + 70 * day);
  const uint16_t er = 2, eg = 3, eb = 4;  // cool near-black (565 units)
  for (int i = 0; i < n * n; i++) {
    int add = m[i] * peak / 255 * (255 - alpha[i]) / 255;
    if (add <= 0) continue;
    uint16_t c = px[i];
    int rr = (c >> 11) + er * add / 255, gg = ((c >> 5) & 63) + eg * add / 255, bb = (c & 31) + eb * add / 255;
    px[i] = (uint16_t)((rr > 31 ? 31 : rr) << 11 | (gg > 63 ? 63 : gg) << 5 | (bb > 31 ? 31 : bb));
    alpha[i] = (uint8_t)(alpha[i] + add);
  }
}

// Plane sprites, rendered once and pasted every frame (re-rendering the vector
// plane each frame is too slow on the Feather). Premultiplied colour + coverage.
struct Sprite {
  int16_t size;
  uint16_t* px;
  uint8_t* alpha;
  int16_t* spans;  // per row: first and last+1 covered column
  uint32_t key;  // what's in it; 0 = nothing
  bool alloc(int16_t n) {
    size = n;
    px = (uint16_t*)malloc(n * n * sizeof(uint16_t));  // large: lands in PSRAM
    alpha = (uint8_t*)malloc(n * n);
    spans = (int16_t*)malloc(2 * n * sizeof(int16_t));
    return px && alpha && spans;
  }
  // Re-render if `k` differs from what's there.
  void render(uint32_t k, float sz, float track, const PlaneType& type, const PlaneStyle& style) {
    k ^= (uint32_t)lroundf(warmth * 32) * 0x9E3779B1u;  // tinted for the night, like everything else
    if (k == key || !px) return;
    key = k;
    memset(px, 0, size * size * sizeof(uint16_t));
    memset(alpha, 0, size * size);
    drawPlane(px, size, size, size / 2.0f, size / 2.0f, sz, track, type, style, alpha);
    glowSprite(px, alpha, size);
    tintPixels(px, size * size);  // premultiplied colour scales the same way
    for (int r = 0; r < size; r++) {
      const uint8_t* row = alpha + r * size;
      int a = 0, b = size;
      while (a < size && !row[a]) a++;
      while (b > a && !row[b - 1]) b--;
      spans[2 * r] = a;
      spans[2 * r + 1] = b;
    }
  }
  void paste(int16_t cx, int16_t cy) {
    if (px)
      spriteComposite(c->getBuffer(), SCREEN_W, PANEL_W, SCREEN_H, cx - size / 2, cy - size / 2, px, alpha, size, size,
                      spans);
  }
};
static Sprite heroSprite, shadowSprite;

// Where the plane's shadow falls on the ground, in screen px from the plane, and
// how it looks. Under a cloud deck it falls on the cloud tops instead, just
// below the plane (drawPlane does that one). Physics: the shadow lies
// altitude / tan(sun elevation) away from the sun; the sun's disc (0.53 deg)
// blurs it by 0.0093 x the slant distance, so from high up it's a faint smudge.
// Drawn 5x its true size and sharper than the physics, or it would be a faint
// smudge a few pixels across.
static float groundZoom(int32_t altFt);
struct GroundShadow {
  bool on;
  float dx, dy, size, blur;
  uint8_t opacity;
};
static GroundShadow groundShadow(const Flight& f, const PlaneType& type) {
  GroundShadow g{};
  if (sky.cover >= 0.5f || isnan(f.lat) || f.altFt <= 0 || sky.sunElevDeg < 4 || day < 0.5f) return g;
  const float el = sky.sunElevDeg * (float)M_PI / 180.0f, az = sky.sunAzDeg * (float)M_PI / 180.0f;
  const float altM = f.altFt * 0.3048f;
  const float mpp = groundMetresPerLayerPx(f.lat) / groundZoom(f.altFt);  // metres per screen px
  const float dist = altM / tanf(el) / mpp;
  const float spanM = fmaxf(type.lengthM, type.spanM);
  const float penM = altM / sinf(el) * 0.0093f;
  g.dx = -sinf(az) * dist;
  g.dy = cosf(az) * dist;
  g.size = fmaxf(U(10), 5 * spanM / mpp);
  g.blur = fminf(g.size / 12, fmaxf(0.6f, penM / mpp));
  // Fainter as the penumbra swamps the outline; fainter with thin cloud about.
  float k = spanM / (spanM + penM) * (1 - sky.cover * 1.2f) * day;
  g.opacity = (uint8_t)fmaxf(0, fminf(200, 270 * k));
  g.on = g.opacity > 12;
  return g;
}

// The ground under the ring's centre: the shown plane's real position, carried
// forward between polls by its speed and track; home when there's no plane.
// Small corrections ease in; a new plane is a cut. Zoom follows altitude, like
// looking down from it: close at 2,000 ft, the city at 10,000 ft. In steps of
// ~9% (each redraws the ground), so a descent zooms in a notch at a time.
// Zooms are for the 480x320 screen; a denser screen scales them by UI_K so the
// same view covers the same ground.
static constexpr float HOME_ZOOM = 0.36f * UI_K;  // the widest the tile cache can hold
static float groundZoom(int32_t altFt) {
  float s = altFt > 0 ? powf(4000.0f / altFt, 0.75f) : 1.8f;
  s = s < 0.36f ? 0.36f : s > 1.8f ? 1.8f : s;  // widest: ~4 tiles across, what the tile cache holds
  return exp2f(roundf(log2f(s) * 8) / 8) * UI_K;
}
static float groundPxPerSec;  // how fast the ground passes, for the cloud deck's speed
static void placeGround(const Snapshot* s, const UiStatus& st) {
  static double curX, curY;
  static bool placed;
  static uint32_t lastMs;
  static float lastZoom;
  static char lastHex[8];
  double x, y;
  float zoom = 1;
  float vx = 0, vy = 0;  // ground motion, screen px per second
  groundPxPerSec = 0;
  const Flight* f = s && s->count && !isnan(s->flights[0].lat) ? &s->flights[0] : nullptr;
  if (f) {
    zoom = groundZoom(f->altFt);
    groundLayerPx(f->lat, f->lon, x, y);
    x *= zoom;
    y *= zoom;
    float mpp = groundMetresPerLayerPx(f->lat) / zoom;
    groundPxPerSec = f->speedKt * 0.5144f / mpp;
    float a = f->trackDeg * (float)M_PI / 180.0f;
    vx = sinf(a) * groundPxPerSec;
    vy = -cosf(a) * groundPxPerSec;
    // Carry the reported position forward to now, from when it was true.
    float dt = (int32_t)(st.nowMs - f->posMs) / 1000.0f;
    dt = dt < 0 ? 0 : dt > 60 ? 60 : dt;
    x += vx * dt;
    y += vy * dt;
  } else {
    // No plane (nothing nearby, an error, still loading): home, zoomed out far
    // enough to recognise the neighbourhood.
    Settings cfg = settingsGet();
    zoom = HOME_ZOOM;
    groundLayerPx(cfg.lat, cfg.lon, x, y);
    x *= zoom;
    y *= zoom;
  }
  x -= PLANE_CX;
  y -= PLANE_CY;
  float fdt = placed ? (st.nowMs - lastMs) / 1000.0f : 0;
  fdt = fdt < 0 ? 0 : fdt > 1 ? 1 : fdt;
  lastMs = st.nowMs;
  const char* hex = f ? f->hex : "";
  const bool cut = !placed || zoom != lastZoom || strcmp(hex, lastHex) || fabs(x - curX) > U(80) || fabs(y - curY) > U(80);
  if (cut) {
    // New plane, new zoom, or way off: cut.
    curX = x;
    curY = y;
    placed = true;
    lastZoom = zoom;
    strlcpy(lastHex, hex, sizeof lastHex);
  } else {
    // Glide at the plane's own speed, and work off any error (a fresher
    // position from the feed, a turn) over about 3 s, never moving backwards:
    // a correction speeds the ground up or slows it, it doesn't lurch.
    double px = curX + vx * fdt, py = curY + vy * fdt;
    float k = fminf(1.0f, fdt / 3.0f);
    double nx = px + (x - px) * k, ny = py + (y - py) * k;
    if (groundPxPerSec > 0) {
      float ux = vx / groundPxPerSec, uy = vy / groundPxPerSec;
      double along = (nx - curX) * ux + (ny - curY) * uy, minAlong = 0.4 * groundPxPerSec * fdt;
      if (along < minAlong) {
        nx += (minAlong - along) * ux;
        ny += (minAlong - along) * uy;
      }
    }
    curX = nx;
    curY = ny;
  }
  // Have the fetch task load the tiles for this view and the way ahead into memory:
  // on a new view, then now and then as it moves along.
  static uint32_t prefetchMs;
  if (cut || st.nowMs - prefetchMs > 15000) {
    prefetchMs = st.nowMs;
    groundPrefetch((curX + PANEL_W / 2.0) / zoom, (curY + SCREEN_H / 2.0) / zoom, PANEL_W / 2.0f / zoom,
                   SCREEN_H / 2.0f / zoom, zoom, vx / zoom, vy / zoom);
  }
  cloudsSetGround(curX, curY, zoom);  // a frame every SKY_STEP_MS
}

// Panel background: the ground under the plane, the cloud deck drifting
// `driftDeg` at `pxPerSec` (closer than the ground, so faster across it).
static void drawPanel(const Snapshot* s, const UiStatus& st, float driftDeg, float pxPerSec) {
  PROF_BEGIN(PROF_PLACE);
  placeGround(s, st);
  PROF_END(PROF_PLACE);
  pxPerSec = groundPxPerSec > 0 ? fmaxf(3 * UI_K, groundPxPerSec * 1.6f) : pxPerSec * UI_K;
  PROF_BEGIN(PROF_CLOUDSTEP);
  cloudsStep(st.nowMs, driftDeg, pxPerSec);
  PROF_END(PROF_CLOUDSTEP);
  cloudsDraw(c->getBuffer(), SCREEN_W, 0, 0, PANEL_W, SCREEN_H, sky, warmth);
}

// Logo tile from flash; if there isn't one, a brand-colour tile with the IATA code.
// "ABC123": an airline-style callsign (3-letter operator code + flight number),
// as opposed to a tail number like "N172SP".
static bool airlineCallsign(const char* cs) {
  return strlen(cs) >= 4 && isalpha((unsigned char)cs[0]) && isalpha((unsigned char)cs[1]) &&
         isalpha((unsigned char)cs[2]) && isdigit((unsigned char)cs[3]);
}

// Logo tile from flash. Without one: a brand-colour tile with the IATA code for
// airlines in the table, else a neutral tile with the operator's 3-letter code,
// so every airline flight has something in that spot.
static void drawLogo(int16_t x, int16_t y, const Flight& f, const Brand& b) {
  char cs[9];
  brandCallsign(f, cs);
  if (const uint16_t* px = logoFor(cs, BG_RGB)) {
    c->drawRGBBitmap(x, y, px, LOGO_PX, LOGO_PX);
    return;
  }
  char code[4];
  bool iata = b.airline && *b.airline->iata;
  strlcpy(code, iata ? b.airline->iata : f.callsign, iata ? sizeof code : 4);
  c->fillRoundRect(x, y, LOGO_PX, LOGO_PX, LOGO_PX / 5, b.airline ? b.accent : DIVIDER);
  const AAFont* font = strlen(code) > 2 ? &Mono16 : &SerifSemi22;
  drawCenteredIn(x, LOGO_PX, y + (LOGO_PX + font->capHeight) / 2, font, b.airline ? BG : TEXT, code);
}

// Callsign, else tail number. With neither (often a "~" address relayed by
// ground radar), the raw hex means nothing to anyone, so say so plainly.
static const char* displayName(const Flight& f) {
  if (*f.callsign) return f.callsign;
  if (*f.reg) return f.reg;
  return "Unidentified";
}

// ---------------------------------------------------------------- flight screen

static void drawAircraft(const Flight& f, const Brand& b) {
  PlaneStyle style = planeStyle(b.accent);
  // Real proportions for the type, and real relative size: a Cessna draws at about
  // half the size of a 777. No type (common for ground-radar relays): guessed from speed.
  PlaneType type = planeType(f.typeCode, f.speedKt);
  uint32_t typeHash = 0;
  for (const char* p = f.typeCode; *p; p++) typeHash = typeHash * 31 + (uint8_t)*p;
  uint32_t key = 1 + ((uint32_t)type.family << 28 ^ typeHash << 20 ^ (uint32_t)lroundf(f.trackDeg) << 8 ^ b.accent ^
                      lightKey() * 2654435761u);
  // Clear sky: the shadow lies on the ground where the sun puts it, often off
  // the panel. Cloudy: on the cloud tops just below the plane, drawn with it.
  GroundShadow gs = groundShadow(f, type);
  style.castShadow = !gs.on && sky.cover >= 0.5f;
  key ^= style.castShadow ? 0x5A5A5A5Au : 0;
  if (gs.on) {
    int16_t sx = PLANE_CX + (int16_t)lroundf(gs.dx), sy = PLANE_CY + (int16_t)lroundf(gs.dy);
    int16_t half = shadowSprite.size / 2;
    if (sx > -half && sx < PANEL_W + half && sy > -half && sy < SCREEN_H + half) {
      uint32_t skey = 1 + ((uint32_t)lroundf(gs.size * 4) << 20 ^ (uint32_t)lroundf(f.trackDeg) << 8 ^
                           (uint32_t)lroundf(gs.blur * 4) ^ typeHash * 2654435761u);
      if (skey != shadowSprite.key && shadowSprite.px) {
        shadowSprite.key = skey;
        memset(shadowSprite.px, 0, shadowSprite.size * shadowSprite.size * sizeof(uint16_t));
        memset(shadowSprite.alpha, 0, shadowSprite.size * shadowSprite.size);
        if (!drawPlaneFootprint(shadowSprite.alpha, shadowSprite.px, shadowSprite.size, shadowSprite.size,
                                fminf(gs.size, shadowSprite.size - 4 * gs.blur - 2), f.trackDeg, type, gs.blur))
          shadowSprite.key = 0;
      }
      if (shadowSprite.key == skey)
        shadowComposite(c->getBuffer(), SCREEN_W, PANEL_W, SCREEN_H, sx, sy, shadowSprite.alpha, shadowSprite.size,
                        shadowSprite.size, tint565(rgb(12, 16, 26)), gs.opacity);
    }
  }
  heroSprite.render(key, fminf(PLANE_MAX_PX, PLANE_PX * planeSizeFrac(type)), f.trackDeg, type, style);
  heroSprite.paste(PLANE_CX, PLANE_CY);
}

static void drawIdentity(const Flight& f, const Brand& b) {
  char num[16];
  flightNumber(displayName(f), num, sizeof num);
  if (b.airline || airlineCallsign(f.callsign)) {
    drawLogo(COL_X, U(14) + dyId, f, b);
    int16_t x = COL_X + LOGO_PX + U(12), w = RIGHT - x;
    if (f.route == Lookup::Known && *f.airline) {
      drawFitted(x, U(34) + dyId, &SerifSemi22, TEXT, f.airline, w);
      drawText(x, U(56) + dyId, &Mono16, b.accent, num);
    } else {  // operator unknown: flight number as the name, tail number under it
      drawFitted(x, U(34) + dyId, &SerifSemi22, TEXT, num, w);
      if (*f.reg) drawText(x, U(56) + dyId, &Mono16, MUTED, f.reg);
    }
  } else {
    // No airline: private or unknown operator. Lead with the tail number.
    drawFitted(COL_X, U(34) + dyId, &SerifSemi22, TEXT, *f.callsign || *f.reg ? num : "Unidentified aircraft", COL_W);
    if (f.route == Lookup::Known && *f.airline) drawFitted(COL_X, U(56) + dyId, &Mono16, MUTED, f.airline, COL_W);
  }
}

// "Los Angeles -> Seattle" in the largest size that fits; airport codes under it.
static void formatClock(const struct tm& t, bool clock24, char* out, size_t n) {
  char hm[8];
  const char* ampm;
  clockText(t, clock24, hm, sizeof hm, &ampm);
  snprintf(out, n, *ampm ? "%s %s" : "%s", hm, ampm);
}

static void thousands(uint32_t v, char* out, size_t n);
static float distIn(float nm, uint8_t u);
static const char* distUnit(uint8_t u);

// How far the flight goes, under the city names: the two codes at the card's edges,
// joined by a line with the distance in the middle. Where along it the aircraft is
// isn't shown: home is near one end of most flights, so it was always full or empty.
// False if an end isn't known.
static bool drawDistance(const Flight& f, const Brand& b) {
  if (isnan(f.originLat) || isnan(f.destLat)) return false;
  const float route = geoDistNm(f.originLat, f.originLon, f.destLat, f.destLon);
  if (route < 1) return false;

  const uint8_t units = settingsGet().units;
  char num[16];
  thousands((uint32_t)lroundf(distIn(route, units)), num, sizeof num);
  const char* unit = distUnit(units);

  const int16_t y = U(142) + dyRoute, lineY = y - U(6), dot = U(3), th = U(2) / 2 + 1;
  const int16_t x0 = drawText(COL_X, y, &Mono16, MUTED, f.origin) + U(8);
  const int16_t x1 = RIGHT - textWidth(&Mono16, f.dest) - U(8);
  drawText(x1 + U(8), y, &Mono16, MUTED, f.dest);

  // The card is see-through, so the line stops either side of the distance.
  const int16_t wNum = textWidth(&Mono16, num), w = wNum + U(4) + textWidth(&Mono12, unit);
  const int16_t xl = (x0 + x1 - w) / 2, l0 = xl - U(8), l1 = xl + w + U(8);
  drawText(xl, y, &Mono16, TEXT, num);
  drawText(xl + wNum + U(4), y, &Mono12, MUTED, unit);
  c->fillRect(x0, lineY - th / 2, l0 - x0, th, b.accent);
  c->fillRect(l1, lineY - th / 2, x1 - l1, th, b.accent);
  c->fillCircle(x0, lineY, dot, b.accent);
  c->fillCircle(x1, lineY, dot, b.accent);
  return true;
}

// Returns true if the distance line was drawn.
static bool drawRouteBlock(const Flight& f, const Brand& b, const UiStatus& st) {
  const int16_t y = U(116) + dyRoute, y2 = U(142) + dyRoute;
  if (f.route == Lookup::Known && *f.origin && *f.dest) {
    const char* from = *f.originCity ? f.originCity : f.origin;
    const char* to = *f.destCity ? f.destCity : f.dest;
    static const AAFont* const sizes[] = {&SerifSemi36, &SerifSemi30, &SerifSemi26, &SerifSemi22};
    const AAFont* font = sizes[3];
    int16_t arrow = 0, gap = 0;
    for (const AAFont* fs : sizes) {
      arrow = fs->capHeight + U(10);
      gap = fs->capHeight / 3 + U(2);
      if (textWidth(fs, from) + textWidth(fs, to) + arrow + 2 * gap <= COL_W) {
        font = fs;
        break;
      }
    }
    // Still too long at the smallest size: share the width, cutting the longer name first.
    int16_t room = COL_W - arrow - 2 * gap, wFrom = textWidth(font, from), wTo = textWidth(font, to);
    if (wFrom + wTo > room) {
      if (wTo <= room / 2) wFrom = room - wTo;
      else if (wFrom <= room / 2) wTo = room - wFrom;
      else wFrom = wTo = room / 2;
    }
    int16_t x = drawFitted(COL_X, y, font, TEXT, from, wFrom);
    x = drawArrow(x + gap, y - font->capHeight / 2 - 1, arrow, b.accent);
    drawFitted(x + gap, y, font, TEXT, to, wTo);

    if (drawDistance(f, b)) return true;
    x = drawText(COL_X, y2, &Mono16, MUTED, f.origin);
    x = drawArrow(x + U(6), y2 - U(6), U(16), MUTED, U(5));
    drawText(x + U(6), y2, &Mono16, MUTED, f.dest);
  } else if (f.route != Lookup::Pending) {
    // No route: say what we do know, where it's headed and whether it's
    // climbing, then note the route quietly.
    const char* vert = f.vertRateFpm >= 300 ? ", climbing" : f.vertRateFpm <= -300 ? ", descending" : ", level";
    char line[48];
    snprintf(line, sizeof line, "Heading %s%s", compass(f.trackDeg), vert);
    drawText(COL_X, y2, &SerifReg18, TEXT, line);
    drawText(COL_X, U(166) + dyRoute, &Mono12, MUTED, "ROUTE NOT LISTED");
  }  // Pending: leave blank rather than flash "unknown" for a second
  return false;
}

// ---------------------------------------------------------------- worth a look

static constexpr uint16_t EMERGENCY = rgb(235, 64, 52);

static uint16_t notableColor(const Flight& f, const Brand& b) {
  return f.notable == Notable::Emergency ? EMERGENCY : b.accent;
}

// Plain names for the "first seen" badge, so it says 777-300ER rather than B77W.
// Mostly widebodies and less common jets: the everyday types never trigger it
// (seen.cpp). Short enough to fit the badge; unknown codes fall back to "NEW TYPE".
static const char* friendlyType(const char* code) {
  static const char* const map[][2] = {
      {"A332", "A330-200"},   {"A333", "A330-300"},   {"A337", "BELUGA XL"},  {"A338", "A330-800"},
      {"A339", "A330-900"},   {"A342", "A340-200"},   {"A343", "A340-300"},   {"A345", "A340-500"},
      {"A346", "A340-600"},   {"A359", "A350-900"},   {"A35K", "A350-1000"},  {"A388", "A380"},
      {"A306", "A300"},       {"A310", "A310"},       {"A318", "A318"},       {"B741", "747-100"},
      {"B742", "747-200"},    {"B743", "747-300"},    {"B744", "747-400"},    {"B748", "747-8"},
      {"BLCF", "DREAMLIFTER"}, {"B762", "767-200"},   {"B763", "767-300"},    {"B764", "767-400"},
      {"B772", "777-200"},    {"B77L", "777-200LR"},  {"B773", "777-300"},    {"B77W", "777-300ER"},
      {"B778", "777-8"},      {"B779", "777-9"},      {"B788", "787-8"},      {"B789", "787-9"},
      {"B78X", "787-10"},     {"B732", "737-200"},    {"B733", "737-300"},    {"B734", "737-400"},
      {"B735", "737-500"},    {"B736", "737-600"},    {"B37M", "737 MAX 7"},  {"B722", "727"},
      {"B701", "707"},        {"MD11", "MD-11"},      {"DC10", "DC-10"},      {"MD80", "MD-80"},
      {"MD82", "MD-82"},      {"MD83", "MD-83"},      {"MD88", "MD-88"},      {"MD90", "MD-90"},
      {"A124", "AN-124"},     {"A225", "AN-225"},     {"C5M", "C-5 GALAXY"},  {"C17", "C-17"},
      {"C130", "C-130"},      {"C30J", "C-130J"},     {"K35R", "KC-135"},     {"KC46", "KC-46"},
      {"P8", "P-8 POSEIDON"}, {"E3TF", "E-3 AWACS"},  {"CONC", "CONCORDE"},   {"A400", "A400M"},
      {"IL76", "IL-76"},      {"B52", "B-52"},        {"DC3", "DC-3"},        {"DC6", "DC-6"},
      {"CL2T", "CL-415"},     {"DHC6", "TWIN OTTER"}, {"E135", "ERJ-135"},    {"E145", "ERJ-145"},
      {"SW4", "METROLINER"},  {"SB20", "SAAB 2000"},  {"SF34", "SAAB 340"},   {"F100", "FOKKER 100"},
      {"BA46", "BAE 146"},    {"RJ85", "AVRO RJ85"},  {"SU95", "SUPERJET"},   {"C919", "C919"},
  };
  for (auto& m : map)
    if (!strcmp(m[0], code)) return m[1];
  return nullptr;
}

static void notableLabel(const Flight& f, char* out, size_t n) {
  switch (f.notable) {
    case Notable::Emergency:
      if (f.squawk == 7600) snprintf(out, n, "RADIO FAILURE " AA_DOT " 7600");
      else if (f.squawk == 7500) snprintf(out, n, "SQUAWK 7500");
      else snprintf(out, n, "EMERGENCY%s", f.squawk == 7700 ? " " AA_DOT " 7700" : "");
      break;
    case Notable::Military: snprintf(out, n, "MILITARY"); break;
    case Notable::Unusual: snprintf(out, n, "RARE SIGHT"); break;
    case Notable::FirstType:
      if (const char* name = friendlyType(f.typeCode)) snprintf(out, n, "FIRST %s SEEN HERE", name);
      else snprintf(out, n, "NEW TYPE");
      break;
    case Notable::RareAirline: snprintf(out, n, "RARE VISITOR"); break;
    case Notable::Widebody: snprintf(out, n, "WIDEBODY"); break;
    default: out[0] = 0;
  }
}

// A small filled tag under the airline name.
static void drawBadge(const Flight& f, const Brand& b) {
  char label[32];
  notableLabel(f, label, sizeof label);
  if (!*label) return;
  const int16_t y = U(66) + dyId, h = U(18), padX = U(7);
  int16_t w = textWidth(&Mono12, label) + 2 * padX;
  c->fillRoundRect(COL_X, y, w, h, U(4), notableColor(f, b));
  drawText(COL_X + padX, y + (h + Mono12.capHeight) / 2, &Mono12, BG, label);
}

// Which of the worth-a-look flights get the edge glow: not every widebody, only those of
// airlines from abroad and the four-engined ones (747, A380, A340). The rest keep the badge.
static bool glows(const Flight& f) {
  if (f.notable != Notable::Widebody) return f.notable != Notable::None;
  char op[4] = {};
  strlcpy(op, f.callsign, sizeof op);
  return airlineForeign(op) || (*f.typeCode && planeFamily(f.typeCode) == PlaneFamily::Quad);
}

// Solid pixels at the very edge, before the glow fades: the glass sits proud of the
// screen and hides the outermost ones from an angle.
static constexpr int16_t GLOW_EDGE = 4, GLOW_R = 20;  // the radius as CARD_R

// How strong the glow is, d pixels in from the edge.
static uint8_t glowAlpha(float d) {
  static const uint8_t alpha[] = {200, 110, 50, 18, 0};
  d -= GLOW_EDGE - 1;
  if (d <= 0) return alpha[0];
  if (d >= 4) return 0;
  const int i = (int)d;
  return lroundf(alpha[i] + (alpha[i + 1] - alpha[i]) * (d - i));
}

// Soft accent glow around the screen edge, its inside corners rounded like the card's:
// the one time it asks to be looked at.
// Only x < clipW is drawn: frames that repaint just the panel mustn't blend it
// again onto the column, which isn't repainted.
static void drawGlow(uint16_t color, int16_t clipW) {
  uint16_t* fb = c->getBuffer();
  auto put = [&](int16_t x, int16_t y, uint8_t a) {
    if (a && x < clipW) fb[y * SCREEN_W + x] = blend565(fb[y * SCREEN_W + x], color, a);
  };
  constexpr int16_t K = GLOW_EDGE + GLOW_R;  // the corner squares; the straight sides run between them
  for (int16_t i = 0; i < GLOW_EDGE + 3; i++) {
    const uint8_t a = glowAlpha(i);
    for (int16_t x = K; x < SCREEN_W - K; x++) put(x, i, a), put(x, SCREEN_H - 1 - i, a);
    for (int16_t y = K; y < SCREEN_H - K; y++) put(i, y, a), put(SCREEN_W - 1 - i, y, a);
  }
  for (int16_t y = 0; y < K; y++)
    for (int16_t x = 0; x < K; x++) {
      const float dx = K - x - 0.5f, dy = K - y - 0.5f;
      const uint8_t a = glowAlpha(K - sqrtf(dx * dx + dy * dy) - 0.5f);
      put(x, y, a), put(SCREEN_W - 1 - x, y, a);
      put(x, SCREEN_H - 1 - y, a), put(SCREEN_W - 1 - x, SCREEN_H - 1 - y, a);
    }
}

// Which way: a thin arrow like the route arrow, pointing from you toward the
// aircraft (0 = up/north), centred on cx, cy.
static void drawDirArrow(int16_t cx, int16_t cy, int16_t len, float deg, uint16_t color) {
  float a = deg * (float)M_PI / 180.0f, dx = sinf(a), dy = -cosf(a);
  float half = len / 2.0f, head = 6 * UI_K, wing = 4.5f * UI_K;
  float tx = cx + dx * half, ty = cy + dy * half;   // tip
  float bx = cx - dx * half, by = cy - dy * half;   // tail
  float hx = tx - dx * head, hy = ty - dy * head;   // base of the head
  for (int o = 0; o < U(2); o++)  // 2 px shaft (scaled)
    c->drawLine(lroundf(bx - dy * o * 0.5f), lroundf(by + dx * o * 0.5f), lroundf(hx - dy * o * 0.5f),
                lroundf(hy + dx * o * 0.5f), color);
  c->fillTriangle(lroundf(tx), lroundf(ty), lroundf(hx - dy * wing), lroundf(hy + dx * wing), lroundf(hx + dy * wing),
                  lroundf(hy - dx * wing), color);
}

// Distance in the chosen units: "1.8" + "nm", or "3.3" + "km".
// Distance and speed in the chosen units (settings page). Imperial is the default:
// feet, mph and statute miles; "aviation" keeps knots and nautical miles.
static float distIn(float nm, uint8_t u) { return u == UNITS_METRIC ? nm * 1.852f : u == UNITS_IMPERIAL ? nm * 1.15078f : nm; }
static const char* distUnit(uint8_t u) { return u == UNITS_METRIC ? "km" : u == UNITS_IMPERIAL ? "mi" : "nm"; }
static float speedIn(float kt, uint8_t u) { return u == UNITS_METRIC ? kt * 1.852f : u == UNITS_IMPERIAL ? kt * 1.15078f : kt; }
static const char* speedUnit(uint8_t u) { return u == UNITS_METRIC ? "km/h" : u == UNITS_IMPERIAL ? "mph" : "kt"; }

#if CARD_UI
// One line: altitude, speed, then distance and which way, spread across the card.
static void drawStats(const Flight& f, const Brand& b, uint8_t units) {
  bool metric = units == UNITS_METRIC;
  const int16_t y = U(232) + dyStats;
  char alt[16], spd[8], dist[8];
  withCommas(metric ? (int32_t)lroundf(f.altFt * 0.3048f) : f.altFt, alt, sizeof alt);
  snprintf(spd, sizeof spd, "%d", (int)lroundf(speedIn(f.speedKt, units)));
  snprintf(dist, sizeof dist, "%.1f", distIn(f.distNm, units));
  const char* vert = abs(f.vertRateFpm) >= 300 ? (f.vertRateFpm > 0 ? AA_UP : AA_DOWN) : "";
  const char* dir = compass(f.bearingDeg);
  int16_t wAlt = textWidth(&Mono16, alt) + U(4) + textWidth(&Mono12, metric ? "m" : "ft") +
                 (*vert ? U(4) + textWidth(&Mono16, vert) : 0);
  int16_t wSpd = textWidth(&Mono16, spd) + U(4) + textWidth(&Mono12, speedUnit(units));
  int16_t wDist = textWidth(&Mono16, dist) + U(4) + textWidth(&Mono12, distUnit(units)) + U(8) +
                  textWidth(&Mono16, dir) + U(25);
  int16_t gap = (COL_W - wAlt - wSpd - wDist) / 2;
  if (gap < U(8)) gap = U(8);

  int16_t x = drawText(COL_X, y, &Mono16, TEXT, alt);
  x = drawText(x + U(4), y, &Mono12, MUTED, metric ? "m" : "ft");
  if (*vert) drawText(x + U(4), y, &Mono16, f.vertRateFpm > 0 ? GOOD : b.accent, vert);
  x = COL_X + wAlt + gap;
  x = drawText(x, y, &Mono16, TEXT, spd);
  drawText(x + U(4), y, &Mono12, MUTED, speedUnit(units));
  x = COL_X + wAlt + gap + wSpd + gap;
  x = drawText(x, y, &Mono16, TEXT, dist);
  x = drawText(x + U(4), y, &Mono12, MUTED, distUnit(units));
  x = drawText(x + U(8), y, &Mono16, TEXT, dir);
  drawDirArrow(x + U(16), y - U(6), U(18), f.bearingDeg, b.accent);
}
#else
static void drawStats(const Flight& f, const Brand& b, uint8_t units) {
  bool metric = units == UNITS_METRIC;
  const int16_t col2 = COL_X + COL_W / 2, y1 = U(232) + dyStats, y2 = U(260) + dyStats;
  char buf[16];

  withCommas(metric ? (int32_t)lroundf(f.altFt * 0.3048f) : f.altFt, buf, sizeof buf);
  int16_t x = drawText(COL_X, y1, &Mono16, TEXT, buf);
  x = drawText(x + U(4), y1, &Mono12, MUTED, metric ? "m" : "ft");
  if (abs(f.vertRateFpm) >= 300)
    drawText(x + U(4), y1, &Mono16, f.vertRateFpm > 0 ? GOOD : b.accent, f.vertRateFpm > 0 ? AA_UP : AA_DOWN);

  snprintf(buf, sizeof buf, "%d", (int)lroundf(speedIn(f.speedKt, units)));
  x = drawText(col2, y1, &Mono16, TEXT, buf);
  drawText(x + U(4), y1, &Mono12, MUTED, speedUnit(units));

  // Distance and direction as one line: 1.8 nm away NW, then an arrow that way
  snprintf(buf, sizeof buf, "%.1f", distIn(f.distNm, units));
  x = drawText(COL_X, y2, &Mono16, TEXT, buf);
  char away[12];
  snprintf(away, sizeof away, "%s away", distUnit(units));
  x = drawText(x + U(4), y2, &Mono12, MUTED, away);
  x = drawText(x + U(8), y2, &Mono16, TEXT, compass(f.bearingDeg));
  drawDirArrow(x + U(16), y2 - U(6), U(18), f.bearingDeg, b.accent);
}
#endif


// Loading: a 747, nose up and still, over home while the deck drifts past.
static void drawLoaderPlane(const UiStatus& st) {
  (void)st;
  PlaneType type = planeType("B744");
  PlaneStyle style = planeStyle(ACCENT);
  heroSprite.render(0x747000u ^ lightKey() * 2654435761u, fminf(PLANE_MAX_PX, PLANE_PX * planeSizeFrac(type)), 0,
                    type, style);
  heroSprite.paste(PLANE_CX, PLANE_CY);
}

// Loader text: animated dots and pips for Wi-Fi, clock, flights. Clears its own
// box so animation frames can redraw just this.
static constexpr int16_t LOADER_Y = U(140), LOADER_H = U(82);
// Downloading the ground around a new home: a progress bar and the tile count.
static void drawGroundLoader(const UiStatus& st) {
  c->fillRect(COL_X, LOADER_Y + dyMsg, COL_W, LOADER_H, BG);
  const char* title = "Downloading the ground";
  int dots = (st.nowMs / 400) % 4;
  char line[40];
  snprintf(line, sizeof line, "%s%.*s", title, dots, "...");
  drawText(COL_X + (COL_W - textWidth(&SerifSemi22, title)) / 2, U(160) + dyMsg, &SerifSemi22, TEXT, line);
  int want = st.groundWant > 0 ? st.groundWant : 1, have = st.groundHave < want ? st.groundHave : want;
  char detail[48];
  snprintf(detail, sizeof detail, "%d of %d map tiles", have, want);
  drawCenteredIn(COL_X, COL_W, U(188) + dyMsg, &SerifReg18, MUTED, detail);
  int16_t bw = COL_W * 3 / 4, bx = COL_X + (COL_W - bw) / 2, by = U(206) + dyMsg, bh = U(6);
  c->fillRoundRect(bx, by, bw, bh, bh / 2, DIVIDER);
  int16_t fw = (int16_t)((int32_t)bw * have / want);
  if (fw >= bh) c->fillRoundRect(bx, by, fw, bh, bh / 2, ACCENT);
}

static void drawLoaderText(const UiStatus& st, const char* title, const char* detail) {
  c->fillRect(COL_X, LOADER_Y + dyMsg, COL_W, LOADER_H, BG);
  int dots = (st.nowMs / 400) % 4;
  char line[40];
  snprintf(line, sizeof line, "%s%.*s", title, dots, "...");
  // Centre on the title without dots, so it doesn't shuffle as they grow.
  drawText(COL_X + (COL_W - textWidth(&SerifSemi22, title)) / 2, U(160) + dyMsg, &SerifSemi22, TEXT, line);
  if (detail && *detail) {
    char buf[64];
    fitText(&SerifReg18, detail, COL_W, buf, sizeof buf);
    drawCenteredIn(COL_X, COL_W, U(188) + dyMsg, &SerifReg18, MUTED, buf);
  }
  int stage = !st.wifi ? 0 : !st.timeValid ? 1 : 2;
  for (int i = 0; i < 3; i++) {
    int16_t cx = COL_X + COL_W / 2 + (i - 1) * U(16), cy = U(214) + dyMsg;
    if (i < stage) c->fillCircle(cx, cy, U(3), TEXT);
    else if (i == stage) c->fillCircle(cx, cy, (st.nowMs / 300) % 2 ? U(3) : U(2), ACCENT);
    else c->drawCircle(cx, cy, U(3), MUTED);
  }
}

static void drawMessage(const char* title, const char* detail) {
  drawCenteredIn(COL_X, COL_W, U(160) + dyMsg, &SerifSemi22, TEXT, title);
  if (detail && *detail) {
    char buf[64];
    fitText(&SerifReg18, detail, COL_W, buf, sizeof buf);
    drawCenteredIn(COL_X, COL_W, U(188) + dyMsg, &SerifReg18, MUTED, buf);
  }
}

// ---------------------------------------------------------------- public

bool uiBegin() {
  // Draw straight into the display's frame buffers where it has them; otherwise
  // a canvas of our own (300-750 KB, lands in PSRAM).
  uint16_t* direct = displayDrawBuffer(0, 0, SCREEN_W, SCREEN_H);
  c = new Canvas(SCREEN_W, SCREEN_H, !direct);
  if (direct) c->setBuffer(direct);
  if (!c->getBuffer()) {
    Serial.println("ui: canvas allocation failed (is PSRAM enabled?)");
    return false;
  }
  // Hero plane: up to PLANE_PX across plus its cloud-top shadow. Loader jet is small.
  if (!heroSprite.alloc(HERO_PX) || !shadowSprite.alloc(U(72))) Serial.println("ui: sprite allocation failed");
  return true;
}

// Tap the plane: it speeds up along its track and flies past the camera, off the
// lower right and over the card; after a pause it comes back in from the horizon.
// Live or a past flight alike.
enum class Fly : uint8_t { Rest, Leaving, Gone, Returning };
static Fly fly;
static uint32_t flyT0;
static bool planeOnScreen;
static constexpr uint32_t FLY_OUT_MS = 1300, FLY_GONE_MS = 5000, FLY_BACK_MS = 1800;

// Deck units along the track for now: ease in (speeding up) on the way out, ease
// out (slowing) on the way back.
static float flyOffset(uint32_t now) {
  const uint32_t t = now - flyT0;
  switch (fly) {
    case Fly::Leaving:
      if (t < FLY_OUT_MS) {
        const float u = t / (float)FLY_OUT_MS;
        return 12.0f * u * u;
      }
      fly = Fly::Gone, flyT0 = now;
      return 12;
    case Fly::Gone:
      if (t < FLY_GONE_MS) return 12;
      fly = Fly::Returning, flyT0 = now;
      return -24;
    case Fly::Returning:
      if (t < FLY_BACK_MS) {
        const float u = 1 - t / (float)FLY_BACK_MS;
        return -24.0f * u * u;
      }
      fly = Fly::Rest;
      return 0;
    default:
      return 0;
  }
}

bool uiPlaneTap(int16_t x, int16_t y, uint32_t nowMs) {
#if CARD_UI
  if (fly != Fly::Rest || !planeOnScreen) return false;
  if (abs(x - PLANE_X) > 150 || abs(y - SCREEN_H / 2) > 90) return false;
  fly = Fly::Leaving, flyT0 = nowMs;
  return true;
#else
  return false;
#endif
}

// Everything in the left panel: ground, clouds, aircraft. Redrawn every frame.
static void renderPanel(const Snapshot* s, const UiStatus& st) {
#if SKY_SCENE
  // Above the clouds (scene.h): the plane as a pre-drawn sprite in its livery.
  setSky(st);
  constexpr int16_t sceneW = CARD_UI ? SCREEN_W : PANEL_W;
#if CARD_UI
  constexpr int16_t planeX = PLANE_X;
#else
  constexpr int16_t planeX = PANEL_W / 2;
#endif
  sceneSetFly(CARD_UI ? flyOffset(st.nowMs) : 0);
  planeOnScreen = s && s->count;
  if (!s || s->count == 0) {
    sceneSetMoon(st.timeValid ? st.moonDeg : 180);
    sceneDraw(c->getBuffer(), SCREEN_W, sceneW, SCREEN_H, planeX, sky.sunElevDeg, st.cloudCover, st.nowMs, 0, s ? nullptr : "B748",
              "", PlaneFamily::Quad);
  } else {
    const Flight& f = s->flights[0];
    char icao[4] = "";
    char cs[9];
    brandCallsign(f, cs);
    if (airlineCallsign(cs)) strlcpy(icao, cs, sizeof icao);
    PROF_BEGIN(PROF_AIRCRAFT);
    sceneSetMoon(st.timeValid ? st.moonDeg : 180);
    sceneDraw(c->getBuffer(), SCREEN_W, sceneW, SCREEN_H, planeX, sky.sunElevDeg, st.cloudCover, st.nowMs, f.speedKt, f.typeCode,
              icao, planeType(f.typeCode, f.speedKt).family);
    PROF_END(PROF_AIRCRAFT);
  }
  if (!CARD_UI) tintRect(0, 0, PANEL_W, SCREEN_H);  // the card tints the whole screen at the end
  return;
#endif
  if (!s) {
    drawPanel(s, st, 180, 0);  // still: just home and the weather, until the first poll
    drawLoaderPlane(st);
  } else if (s->count == 0) {
    drawPanel(s, st, 70, 3);  // an idle drift
  } else {
    const Flight& f = s->flights[0];
    // The deck streams past opposite the track, faster for faster aircraft.
    drawPanel(s, st, f.trackDeg + 180, 4 + f.speedKt / 30);
    PROF_BEGIN(PROF_AIRCRAFT);
    drawAircraft(f, brandFor(f));
    PROF_END(PROF_AIRCRAFT);
  }
}

// Model: the full name from adsbdb, else a plain name for the type code, else the code itself.
static const char* typeLabel(const Flight& f) {
  return f.type == Lookup::Known && *f.typeName ? f.typeName
         : friendlyType(f.typeCode)             ? friendlyType(f.typeCode)
         : *f.typeCode                          ? f.typeCode
         : f.speedKt < 150                      ? "Small aircraft"  // same guess as the drawing
                                                : "";
}

// The text column. Redrawn only when content changes (full frames).
static void renderColumn(const Snapshot* s, const UiStatus& st) {
  if (!CARD_UI) c->fillRect(PANEL_W, 0, SCREEN_W - PANEL_W, SCREEN_H, BG);
  if (!s) {
    // drawn by the loader every frame
  } else if (s->count == 0) {
    if (!s->ok) {
      drawMessage("Can't reach flight data", s->error);
    } else {
      drawMessage("Nothing nearby", nullptr);
    }
  } else {
    const Flight& f = s->flights[0];
    Brand b = brandFor(f);
    drawIdentity(f, b);
    drawBadge(f, b);
    drawRouteBlock(f, b, st);
    const char* type = typeLabel(f);
    bool hasRoute = f.route == Lookup::Known && *f.origin && *f.dest;
    int16_t typeY = U(182) + dyType, dividerY = U(202) + dyDiv;
    // No route (private flights, mostly): the airframe takes the headline slot.
    if (*type && hasRoute) drawFitted(COL_X, typeY, &SerifReg22, TEXT, type, COL_W);
    else if (*type) drawFitted(COL_X, U(108) + dyRoute, &SerifSemi22, TEXT, type, COL_W);
    c->drawFastHLine(COL_X, dividerY, COL_W, DIVIDER);
    drawStats(f, b, st.units);
  }
  drawClock(s, st);
}

#if CARD_UI
// ---------------------------------------------------------------- the card

static uint16_t* cardPx;  // the card's text over BG, as last laid out; BG pixels let the scene through
static int16_t cardY, cardH;

// One size for every screen, centred. A flight's groups of text stack from the
// top with tight gaps (each keeps its own internal layout); the clock sits
// centred along the bottom row; messages and the loader centre in between.
static constexpr int16_t STATS_TOP = U(220), STATS_BOT = U(236);  // the stats line's extent in the column layout
static int16_t cardHeight() {
  return CARD_PAD + (U(84) - U(14)) + 20 + (U(187) - U(98)) + 12 + 16 + (STATS_BOT - STATS_TOP) + 18 +
         SerifSemi36.capHeight + CARD_PAD;  // the tallest flight: a badge and a route
}

static void layoutCard(const Snapshot* s, const UiStatus& st) {
  cardH = cardHeight();
  cardY = (SCREEN_H - cardH) / 2;
  const int16_t clockBase = cardY + cardH - CARD_PAD;
  dyClock = clockBase - U(302);
  dyId = dyRoute = dyType = dyDiv = dyStats = dyMsg = 0;
  if (!s || s->count == 0) {
    // Centre the message's lines in the space above the clock.
    const int16_t areaTop = cardY + CARD_PAD, areaBot = clockBase - SerifSemi36.capHeight - 16;
    const int16_t top = U(160) - SerifSemi22.capHeight;
    const int16_t bot = !s ? U(217) : !s->ok ? U(191) : U(160);  // loader pips / detail line / title alone
    dyMsg = (areaTop + areaBot) / 2 - (top + bot) / 2;
    return;
  }
  const Flight& f = s->flights[0];
  int16_t y = cardY + CARD_PAD;
  dyId = y - U(14);
  y = U(84) + dyId + 20;  // room for a badge either way, so the details don't jump when one appears
  dyRoute = y - U(98);  // top of the route line's capitals
  const bool hasRoute = f.route == Lookup::Known && *f.origin && *f.dest;
  if (hasRoute) {
    dyType = U(146) + dyRoute + 14 - U(168);  // under the distance line
    y = U(187) + dyType;
  } else if (f.route != Lookup::Pending) {
    dyType = dyRoute;
    y = U(170) + dyRoute;  // "ROUTE NOT LISTED"
  } else {
    dyType = dyRoute;
    y = *typeLabel(f) ? U(112) + dyRoute : y - 20;
  }
  dyDiv = y + 12 - U(202);
  dyStats = U(202) + dyDiv + 16 - STATS_TOP;
}

// The card's text as runs of non-background pixels in cardPx; the background
// itself is the scene's dark glass (sceneSetGlass), so only these are copied.
struct CardRun {
  int16_t x, y, n;
};
static CardRun* cardRuns;
static int cardRunCount;
static constexpr int MAX_CARD_RUNS = 16384;

static void findCardRuns() {
  cardRunCount = 0;
  if (!cardPx || !cardRuns) return;
  for (int16_t y = 0; y < cardH; y++) {
    const uint16_t* row = cardPx + y * CARD_W;
    for (int16_t x = 0; x < CARD_W;) {
      if (row[x] == BG) {
        x++;
        continue;
      }
      int16_t x0 = x;
      while (x < CARD_W && row[x] != BG) x++;
      if (cardRunCount < MAX_CARD_RUNS) cardRuns[cardRunCount++] = {x0, y, (int16_t)(x - x0)};
    }
  }
}

// The card's text over the scene, tinted like everything else. The tinted copy
// is made when the text or the tint changes, not every frame.
static uint16_t* cardTinted;
static float cardTintFor = -1;
static void drawCardText(bool rebuilt) {
  if (!cardTinted) cardTinted = (uint16_t*)malloc(CARD_W * CARD_MAX_H * sizeof(uint16_t));
  if (!cardTinted) return;
  if (rebuilt || warmth != cardTintFor) {
    cardTintFor = warmth;
    const bool tint = tintReady();
    for (int i = 0; i < cardRunCount; i++) {
      const CardRun& r = cardRuns[i];
      const uint16_t* src = cardPx + r.y * CARD_W + r.x;
      uint16_t* dst = cardTinted + r.y * CARD_W + r.x;
      for (int16_t k = 0; k < r.n; k++) dst[k] = tint ? tint565(src[k]) : src[k];
    }
  }
  uint16_t* fb = c->getBuffer();
  for (int i = 0; i < cardRunCount; i++) {
    const CardRun& r = cardRuns[i];
    memcpy(fb + (cardY + r.y) * SCREEN_W + CARD_X + r.x, cardTinted + r.y * CARD_W + r.x, r.n * sizeof(uint16_t));
  }
}

// Settings gear, top right of the card, over an opaque disc so a long airline
// name runs under it rather than through it. Drawn per pixel so it can fade.
static constexpr int16_t GEAR_R = 22;  // disc radius
static int16_t gearCx, gearCy, listCx;
static bool gearUp;

// Coverage (0..1) of the list glyph at (x, y) from the disc's centre: three rows,
// each a dot and a line, with rounded ends.
static float listInk(int16_t x, int16_t y) {
  float best = 0;
  for (int row = -1; row <= 1; row++) {
    const float cy = row * 6.0f, dy = fabsf(y - cy);
    // dot at x = -8, line from x = -3 to 8: centred on the disc
    const float dDot = sqrtf((x + 8.0f) * (x + 8.0f) + dy * dy);
    const float lx = x < -3 ? -3.0f : x > 8 ? 8.0f : (float)x;
    const float dLine = sqrtf((x - lx) * (x - lx) + dy * dy);
    const float d = fminf(dDot, dLine);
    best = fmaxf(best, fminf(1.0f, fmaxf(0.0f, 2.1f - d)));
  }
  return best;
}

// One icon disc: `gear` true for the gear, false for the list.
static void drawIconDisc(int16_t cx, int16_t cy, uint8_t alpha, bool gear) {
  const uint16_t disc = tint565(BG), ring = tint565(DIVIDER), ink = tint565(MUTED);
  uint16_t* fb = c->getBuffer();
  for (int16_t y = -GEAR_R - 1; y <= GEAR_R + 1; y++)
    for (int16_t x = -GEAR_R - 1; x <= GEAR_R + 1; x++) {
      const float d = sqrtf((float)(x * x + y * y));
      float cov = GEAR_R + 0.5f - d;  // disc, antialiased edge
      if (cov <= 0) continue;
      if (cov > 1) cov = 1;
      uint16_t col = disc;
      if (d > GEAR_R - 2) col = ring;  // 2 px border
      float g = 0;
      if (gear) {
        // Gear: a ring with a hole and eight teeth.
        const float th = atan2f((float)y, (float)x) * 8 / (2 * (float)M_PI);
        const float frac = th - floorf(th);
        const bool tooth = fabsf(frac - 0.5f) < 0.2f;
        const float outer = tooth ? 11.5f : 8.5f;
        if (d < outer + 0.5f && d > 3.5f) g = fminf(1.0f, fminf(outer + 0.5f - d, d - 3.5f));
      } else {
        g = listInk(x, y);
      }
      if (g > 0) col = blend565(col, ink, (uint8_t)(g * 255));
      uint16_t& p = fb[(cy + y) * SCREEN_W + cx + x];
      p = blend565(p, col, (uint8_t)(cov * alpha));
    }
}

static void drawGear(uint8_t alpha) {
  gearUp = alpha > 0;
  if (!gearUp) return;
  gearCx = CARD_X + CARD_W - 18 - GEAR_R;
  gearCy = cardY + cardH - CARD_PAD - SerifSemi36.capHeight / 2;  // level with the clock
  listCx = gearCx - 2 * GEAR_R - 14;  // the stats list, left of it, clear of the clock
  drawIconDisc(listCx, gearCy, alpha, false);
  drawIconDisc(gearCx, gearCy, alpha, true);
}

static bool discHit(int16_t cx, int16_t x, int16_t y) {
  // Fingers are wide: a box well past the disc, split halfway between the two.
  const int16_t half = GEAR_R + 11, up = GEAR_R + 20, down = GEAR_R + 24;
  if (!gearUp || y < gearCy - up || y > gearCy + down) return false;
  if (cx == gearCx) return x > gearCx - half && x < CARD_X + CARD_W + 16;
  return x > listCx - GEAR_R - 22 && x <= gearCx - half;
}
bool uiGearHit(int16_t x, int16_t y) { return discHit(gearCx, x, y); }
bool uiListHit(int16_t x, int16_t y) { return discHit(listCx, x, y); }

// One button in the open sky, bottom left: "Back to live" while a past flight
// is shown, "Just missed <type>" (two lines) when nothing is nearby.
enum class SkyButton : uint8_t { None, Live, JustMissed };
static SkyButton skyBtn;
static int16_t btnX, btnY, btnW, btnH;

// The card's glass (75% toward BG) over the scene, inside a rounded rect.
static void glassRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r) {
  const uint16_t bg = tint565(BG);
  const uint16_t bg75 = ((bg >> 1) & 0x7BEF) + ((bg >> 2) & 0x39E7);
  uint16_t* fb = c->getBuffer();
  for (int16_t j = 0; j < h; j++) {
    int16_t inset = 0;
    const int16_t d = j < r ? r - j : j >= h - r ? j - (h - 1 - r) : 0;  // rows into a corner
    if (d > 0) inset = r - (int16_t)sqrtf((float)(r * r - (d - 0.5f) * (d - 0.5f)));
    uint16_t* row = fb + (y + j) * SCREEN_W + x;
    for (int16_t i = inset; i < w - inset; i++) row[i] = ((row[i] >> 2) & 0x39E7) + bg75;
  }
}

// A plain arrow, `dir` -1 pointing left, +1 right; (x, y) is its tail-side end, vertically centred.
static void drawButtonArrow(int16_t x, int16_t y, int8_t dir, uint16_t color) {
  const int16_t len = 18, head = 7, t = 3;
  const int16_t tip = x + dir * len;
  c->fillRect(dir > 0 ? x : tip + 2, y - t / 2, len - 2, t, color);
  c->fillTriangle(tip, y, tip - dir * head, y - head, tip - dir * head, y + head, color);
}

static constexpr int16_t ARROW_W = 18, ARROW_GAP = 12;

static void drawSkyButton(SkyButton kind, const char* line1, const char* line2, uint16_t fill) {
  // Solid, in the airline's colour: the one opaque swatch in the sky, so it reads as a button.
  // Same serif as the card: a regular-weight label over the semibold type.
  const int16_t pad = 20, gap = 16;
  const AAFont* f1 = line2 ? &SerifReg22 : &SerifSemi22;
  int16_t w = textWidth(f1, line1);
  if (line2 && textWidth(&SerifSemi22, line2) > w) w = textWidth(&SerifSemi22, line2);
  btnW = w + 2 * pad + ARROW_W + ARROW_GAP;
  btnH = 2 * pad + f1->capHeight + (line2 ? gap + SerifSemi22.capHeight : 0);
  btnX = (CARD_X - btnW) / 2;   // centred in the open sky
  btnY = cardY + cardH - btnH;  // bottom edge level with the card's
  glassRoundRect(btnX + 2, btnY + 5, btnW, btnH, 18);  // soft shadow beneath
  c->fillRoundRect(btnX, btnY, btnW, btnH, 18, tint565(fill));
  // Dark text on a light colour, light text on a dark one.
  const int r = (fill >> 11) << 3, g = ((fill >> 5) & 0x3F) << 2, b = (fill & 0x1F) << 3;
  const bool light = 299 * r + 587 * g + 114 * b > 150000;
  const uint16_t ink = tint565(light ? BG : TEXT);
  const uint16_t soft = tint565(light ? rgb(r * 2 / 5, g * 2 / 5, b * 2 / 5) : rgb((r + 2 * 240) / 3, (g + 2 * 236) / 3, (b + 2 * 228) / 3));
  const int16_t mid = btnY + btnH / 2;
  // Back to live points on to the present (arrow after); Just missed points back (arrow before).
  int16_t tx = btnX + pad;
  if (line2) {
    drawButtonArrow(tx + ARROW_W, mid, -1, ink);
    tx += ARROW_W + ARROW_GAP;
  } else {
    drawButtonArrow(btnX + btnW - pad - ARROW_W, mid, 1, ink);
  }
  const int16_t y = btnY + pad + f1->capHeight;
  drawText(tx, y, f1, line2 ? soft : ink, line1);
  if (line2) drawText(tx, y + gap + SerifSemi22.capHeight, &SerifSemi22, ink, line2);
  skyBtn = kind;
}

static void drawSkyButtons(const Snapshot* s, const UiStatus& st) {
  skyBtn = SkyButton::None;
  if (st.history) {
    drawSkyButton(SkyButton::Live, "Back to live", nullptr, s && s->count ? brandFor(s->flights[0]).accent : TEXT);
  } else if (st.justMissed && s && s->ok && !s->count) {
    char type[48];
    const char* t = typeLabel(*st.justMissed);
    const int16_t maxW = CARD_X - 2 * CARD_MARGIN - 40 - ARROW_W - ARROW_GAP;  // the open sky, less margins
    const char* model = strchr(t, ' ');  // too long: drop the maker ("Boeing 737 MAX 8" -> "737 MAX 8")
    if (textWidth(&SerifSemi22, t) > maxW && model) t = model + 1;
    fitText(&SerifSemi22, *t ? t : "A flight", maxW, type, sizeof type);
    drawSkyButton(SkyButton::JustMissed, "Just missed", type, brandFor(*st.justMissed).accent);
  }
}

static bool skyButtonHit(SkyButton kind, int16_t x, int16_t y) {
  const int16_t slop = 16;  // fingers are wide
  return skyBtn == kind && x >= btnX - slop && x < btnX + btnW + slop && y >= btnY - slop && y < btnY + btnH + slop;
}
bool uiLiveButtonHit(int16_t x, int16_t y) { return skyButtonHit(SkyButton::Live, x, y); }
bool uiJustMissedHit(int16_t x, int16_t y) { return skyButtonHit(SkyButton::JustMissed, x, y); }

// The whole frame, into the display's back buffer, not yet pushed.
static void renderCardFrame(const Snapshot* s, const UiStatus& st, bool full) {
  if (!cardPx) cardPx = (uint16_t*)malloc(CARD_W * CARD_MAX_H * sizeof(uint16_t));
  if (!cardRuns) cardRuns = (CardRun*)malloc(MAX_CARD_RUNS * sizeof(CardRun));
  beginFrame(st, 0, 0, SCREEN_W, SCREEN_H);
  setSky(st);
  // The card's content changes only on full frames (and the loader's dots):
  // draw it into the frame, keep a copy, and paint the scene over it.
  const bool rebuild = full || !s;
  if (rebuild) {
    layoutCard(s, st);
    c->fillRect(CARD_X, cardY, CARD_W, cardH, BG);
    renderColumn(s, st);
    if (!s && st.groundLoading) {
      drawGroundLoader(st);
    } else if (!s) {
      char joining[48];
      snprintf(joining, sizeof joining, "Joining %s", st.joining && *st.joining ? st.joining : settingsGet().ssid);
      drawLoaderText(st, st.wifi ? "Looking up" : "Connecting", st.wifi ? "Checking the sky" : joining);
    }
    if (cardPx)
      for (int16_t r = 0; r < cardH; r++)
        memcpy(cardPx + r * CARD_W, c->getBuffer() + (cardY + r) * SCREEN_W + CARD_X, CARD_W * sizeof(uint16_t));
    findCardRuns();
    sceneSetGlass(CARD_X, cardY, CARD_W, cardH, CARD_R, BG);
  }
  sceneSetTint(tintReady() ? tintG : nullptr, tintB);
  renderPanel(s, st);
  drawCardText(rebuild);
  drawSkyButtons(s, st);
  drawGear(st.gearAlpha);
  sceneDrawFlyer(c->getBuffer(), SCREEN_W, SCREEN_H);  // over the card
  if (s && s->count && glows(s->flights[0]))
    drawGlow(tint565(notableColor(s->flights[0], brandFor(s->flights[0]))), SCREEN_W);
}

void uiRender(const Snapshot* s, const UiStatus& st, bool full) {
  if (!c || !c->getBuffer()) return;
  renderCardFrame(s, st, full);
  PROF_BEGIN(PROF_PUSH);
  displayPushRect(c->getBuffer(), 0, 0, SCREEN_W, SCREEN_H);
  PROF_END(PROF_PUSH);
}

void uiSlide(const Snapshot* s, const UiStatus& st, int8_t dir) {
  constexpr size_t N = (size_t)SCREEN_W * SCREEN_H;
  const uint16_t* shown = displayShownBuffer();
#ifndef ARDUINO_ARCH_ESP32
  shown = nullptr;  // the preview renders stills
#endif
  if (!c || !c->getBuffer() || !shown) return uiRender(s, st, true);
  // Draw the new screen first, so its sprite loads while memory is free. Then 768 KB
  // each for the two screens, only while they slide: most of the free PSRAM.
  renderCardFrame(s, st, true);
  uint16_t* from = (uint16_t*)malloc(N * 2);
  uint16_t* to = (uint16_t*)malloc(N * 2);
  if (!from || !to) {  // no room: just show it
    free(from), free(to);
    displayPushRect(c->getBuffer(), 0, 0, SCREEN_W, SCREEN_H);
    return;
  }
  memcpy(from, shown, N * 2);
  memcpy(to, c->getBuffer(), N * 2);
  // Ease out over ~0.3 s: each step only copies rows from the two frames.
#ifdef ARDUINO_ARCH_ESP32
  const uint32_t t0 = millis(), dur = 300;
  for (;;) {
    float u = (millis() - t0) / (float)dur;
    if (u > 1) u = 1;
    const float e = 1 - (1 - u) * (1 - u) * (1 - u);
    const int o = (int)(e * SCREEN_W + 0.5f);
    uint16_t* out = displayDrawBuffer(0, 0, SCREEN_W, SCREEN_H);
    if (!out) break;
    for (int y = 0; y < SCREEN_H; y++) {
      uint16_t* row = out + y * SCREEN_W;
      const uint16_t *a = from + y * SCREEN_W, *b = to + y * SCREEN_W;
      if (dir > 0) {  // new screen enters from the left
        memcpy(row, b + SCREEN_W - o, o * 2);
        memcpy(row + o, a, (SCREEN_W - o) * 2);
      } else {        // from the right
        memcpy(row, a + o, (SCREEN_W - o) * 2);
        memcpy(row + SCREEN_W - o, b, o * 2);
      }
    }
    displayPushRect(out, 0, 0, SCREEN_W, SCREEN_H);
    if (u >= 1) break;
  }
#endif
  free(from), free(to);
}
#else
void uiRender(const Snapshot* s, const UiStatus& st, bool full) {
  if (!c || !c->getBuffer()) return;
  // What this frame repaints: everything, the sky panel (clouds, plane), or
  // while loading just the dots and pips.
  int16_t x = 0, y = 0, w = SCREEN_W, h = SCREEN_H;
  if (!full && s) w = PANEL_W;
  else if (!full) x = COL_X, y = LOADER_Y, w = COL_W, h = LOADER_H;
  beginFrame(st, x, y, w, h);
  setSky(st);
  if (full) renderColumn(s, st);
  // Loading: the panel is still (home, the weather, the 747), so only full
  // frames draw it; the animation frames just tick the status dots.
  if (s || full) renderPanel(s, st);  // tinted as it's drawn
  if (!s && st.groundLoading) {
    drawGroundLoader(st);
  } else if (!s) {
    char joining[48];
    snprintf(joining, sizeof joining, "Joining %s", st.joining && *st.joining ? st.joining : settingsGet().ssid);
    drawLoaderText(st, st.wifi ? "Looking up" : "Connecting", st.wifi ? "Checking the sky" : joining);
  }
  if (full) tintRect(PANEL_W, 0, SCREEN_W - PANEL_W, SCREEN_H);  // the column
  else if (!s) tintRect(x, y, w, h);

  if (s && s->count && glows(s->flights[0]))
    drawGlow(tint565(notableColor(s->flights[0], brandFor(s->flights[0]))), x + w);

  PROF_BEGIN(PROF_PUSH);
  displayPushRect(c->getBuffer(), x, y, w, h);
  PROF_END(PROF_PUSH);
}
#endif

#if !CARD_UI
bool uiGearHit(int16_t, int16_t) { return false; }
bool uiListHit(int16_t, int16_t) { return false; }
void uiRenderStats(const StatsPage&, const UiStatus&) {}
int uiStatsViewHit(int16_t, int16_t) { return -1; }
int uiStatsRangeHit(uint8_t, int16_t, int16_t) { return -1; }
int uiStatsRowHit(int16_t, int16_t) { return -1; }
void uiSlide(const Snapshot* s, const UiStatus& st, int8_t) { uiRender(s, st, true); }
bool uiLiveButtonHit(int16_t, int16_t) { return false; }  // no touch on the column layout
bool uiJustMissedHit(int16_t, int16_t) { return false; }
#endif

// ---------------------------------------------------------------- setup screen

static int16_t qrX, qrY, qrScale, qrTile, qrTileX, qrTileY;

static void drawQr(esp_qrcode_handle_t q) {
  int n = esp_qrcode_get_size(q);
  for (int y = 0; y < n; y++)
    for (int x = 0; x < n; x++)
      if (esp_qrcode_get_module(q, x, y)) c->fillRect(qrX + x * qrScale, qrY + y * qrScale, qrScale, qrScale, 0x0000);
}

// QR code on a white tile, scaled to fill it with a >= 12 px quiet zone.
static void drawQrTile(const char* payload, int16_t tileX, int16_t tileY, int16_t tile) {
  c->fillRoundRect(tileX, tileY, tile, tile, U(10), 0xFFFF);
  qrTile = tile;
  qrTileX = tileX;
  qrTileY = tileY;
  esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
  cfg.max_qrcode_version = 6;
  cfg.display_func = [](esp_qrcode_handle_t q) {
    int modules = esp_qrcode_get_size(q);
    qrScale = (qrTile - U(24)) / modules;
    int16_t size = modules * qrScale;
    qrX = qrTileX + (qrTile - size) / 2;
    qrY = qrTileY + (qrTile - size) / 2;
    drawQr(q);
  };
  esp_qrcode_generate(&cfg, payload);
}

// The setup and settings screens keep their 480x320 shape, centred on a wider screen.
static constexpr int16_t SX = (SCREEN_W - U(480)) / 2;

static void drawCornerClock(const UiStatus& st) {
  if (!st.timeValid) return;
  char t[12];
  const char* ampm;
  clockText(st.now, st.clock24, t, sizeof t, &ampm);
  drawRight(RIGHT, U(30), &Mono16, MUTED, t);
}

// Wi-Fi QR payload; \ ; , : " must be escaped in the SSID and password.
static void wifiQrText(const char* ssid, const char* pass, char* out, size_t n) {
  size_t o = 0;
  auto put = [&](const char* s, bool escape) {
    for (; *s && o + 2 < n; s++) {
      if (escape && (*s == '\\' || *s == ';' || *s == ',' || *s == ':' || *s == '"')) out[o++] = '\\';
      out[o++] = *s;
    }
  };
  put("WIFI:T:WPA;S:", false);
  put(ssid, true);
  put(";P:", false);
  put(pass, true);
  put(";;", false);
  out[o] = 0;
}

void uiRenderSetup(const NetInfo& n, const UiStatus& st) {
  if (!c || !c->getBuffer()) return;
  beginFrame(st, 0, 0, SCREEN_W, SCREEN_H);
  c->fillScreen(BG);

  drawCornerClock(st);

  constexpr int16_t tile = U(236), tileX = SX + MARGIN, tileY = U(42);
  char payload[128];
  wifiQrText(n.apSsid, n.apPass, payload, sizeof payload);
  drawQrTile(payload, tileX, tileY, tile);

  constexpr int16_t x = tileX + tile + U(22), w = SX + U(480) - MARGIN - x;
  drawText(x, U(76), &SerifSemi36, TEXT, n.manual ? "Change" : "Set up");
  drawText(x, U(110), &SerifSemi36, TEXT, "Wi-Fi");
  if (n.joining) {
    drawFitted(x, U(140), &SerifReg18, TEXT, "Trying your network...", w);
  } else if (n.apClients > 0) {
    drawText(x, U(140), &SerifReg18, TEXT, "Phone connected.");
    drawText(x, U(160), &SerifReg18, TEXT, "Finish on your phone.");
  } else {
    drawText(x, U(140), &SerifReg18, TEXT, "Scan the code with");
    drawText(x, U(160), &SerifReg18, TEXT, "your phone's camera,");
    drawText(x, U(180), &SerifReg18, TEXT, "then pick your Wi-Fi.");
  }

  // Manual fallback: the password gets its own larger line so it's easy to copy.
  drawText(x, U(216), &Mono12, MUTED, "OR JOIN BY HAND");
  drawFitted(x, U(238), &Mono16, TEXT, n.apSsid, w);
  drawText(x, U(260), &Mono12, MUTED, "PASSWORD");
  drawFitted(x, U(282), &Mono16, TEXT, n.apPass, w);

  if (n.message[0]) drawFitted(SX + MARGIN, U(306), &SerifReg18, ACCENT, n.message, U(480) - 2 * MARGIN);

  displayPush(c->getBuffer());
}

// ---------------------------------------------------------------- button screens

static int16_t wifiX, wifiY, wifiW, wifiH;

bool uiWifiButtonHit(int16_t x, int16_t y) {
  const int16_t slop = 16;
  return wifiW && x >= wifiX - slop && x < wifiX + wifiW + slop && y >= wifiY - slop && y < wifiY + wifiH + slop;
}

// "Change Wi-Fi": starts the setup hotspot (touch screens; the button's 3 s hold otherwise).
static void drawWifiButton(int16_t x, int16_t y) {
  const int16_t pad = 20;
  wifiH = 2 * pad + SerifSemi22.capHeight;
  wifiW = textWidth(&SerifSemi22, "Change Wi-Fi") + 2 * pad;
  wifiX = x, wifiY = y;
  c->fillRoundRect(x, y, wifiW, wifiH, 18, TEXT);
  drawText(x + pad, y + pad + SerifSemi22.capHeight, &SerifSemi22, BG, "Change Wi-Fi");
}

void uiRenderSettingsLink(const NetInfo& n, const UiStatus& st) {
  if (!c || !c->getBuffer()) return;
  beginFrame(st, 0, 0, SCREEN_W, SCREEN_H);
  c->fillScreen(BG);
  drawCornerClock(st);
  constexpr int16_t tile = U(236), tileX = SX + MARGIN, tileY = U(42);
  constexpr int16_t x = tileX + tile + U(22), w = SX + U(480) - MARGIN - x;
  drawText(x, U(76), &SerifSemi36, TEXT, "Settings");
  wifiW = 0;
  if (!*n.ip && CARD_UI) {
    drawText(x, U(112), &SerifReg18, TEXT, "Not on Wi-Fi yet.");
    drawWifiButton(x, U(130));
  } else if (!*n.ip) {
    drawText(x, U(112), &SerifReg18, TEXT, "Not on Wi-Fi yet.");
    drawText(x, U(134), &SerifReg18, TEXT, "Hold the button 3 s");
    drawText(x, U(156), &SerifReg18, TEXT, "to set it up.");
  } else {
    char url[40];
    snprintf(url, sizeof url, "http://%s/", n.ip);
    drawQrTile(url, tileX, tileY, tile);
    drawText(x, U(112), &SerifReg18, TEXT, "Scan with a phone");
    drawText(x, U(134), &SerifReg18, TEXT, "on the same Wi-Fi.");
    if (CARD_UI) drawWifiButton(x, U(150));
    drawText(x, U(216), &Mono12, MUTED, "OR OPEN");
    drawFitted(x, U(238), &Mono16, TEXT, n.ip, w);
    drawFitted(x, U(260), &Mono16, TEXT, HOSTNAME ".local", w);
  }
  drawFitted(SX + MARGIN, U(306), &SerifReg18, MUTED,
             CARD_UI ? "Tap anywhere else to go back." : "Press the button to go back.", U(480) - 2 * MARGIN);
  tintRect(0, 0, SCREEN_W, SCREEN_H);
  displayPush(c->getBuffer());
}

#if CARD_UI
// ---------------------------------------------------------------- stats page

// One grid for all four tabs: a bar of tabs, then five rows.
static constexpr int16_t ST_L = 36, ST_R = SCREEN_W - 36;
static constexpr int16_t TAB_Y = 22, TAB_H = 46, TAB_PAD = 20;
static constexpr int16_t ROW_Y = 92, ROW_H = 74, ROW_LOGO = 50, ROW_N = 5;
static constexpr int16_t RNG_W = 62, RNG_H = 32, RNG_Y = TAB_Y + (TAB_H - RNG_H) / 2, RNG_X = ST_R - 46 - STAT_RANGES * RNG_W;
static constexpr int16_t CLOSE_X = ST_R - 9, CLOSE_Y = TAB_Y + TAB_H / 2;  // a cross; a tap anywhere unused closes too
static const char* const kTabs[STAT_VIEWS] = {"Recent", "Common", "Intl", "Rare"};
static const char* const kRanges[STAT_RANGES] = {"24H", "7D", "30D"};

static int16_t tabW(int v) { return textWidth(&SerifReg18, kTabs[v]) + 2 * TAB_PAD; }
static int16_t tabX(int v) {
  int16_t x = ST_L;
  for (int i = 0; i < v; i++) x += tabW(i);
  return x;
}
int uiStatsViewHit(int16_t x, int16_t y) {
  if (y >= ROW_Y - 8) return -1;
  for (int v = 0; v < STAT_VIEWS; v++)
    if (x >= tabX(v) - (v ? 0 : ST_L) && x < tabX(v) + tabW(v)) return v;
  return -1;
}
int uiStatsRangeHit(uint8_t view, int16_t x, int16_t y) {
  if (!statViewRanged(view) || y >= ROW_Y - 8 || x < RNG_X - 12 || x >= RNG_X + STAT_RANGES * RNG_W + 6) return -1;
  const int r = (x - RNG_X) / RNG_W;
  return x < RNG_X ? 0 : r >= STAT_RANGES ? STAT_RANGES - 1 : r;
}
int uiStatsRowHit(int16_t, int16_t y) {
  return y < ROW_Y || y >= ROW_Y + ROW_N * ROW_H ? -1 : (y - ROW_Y) / ROW_H;
}

// The airline's logo shrunk to `px`, else a brand-colour tile with its code.
static void drawMiniLogo(int16_t x, int16_t y, int16_t px, const char* op, uint16_t color) {
  char cs[8];
  snprintf(cs, sizeof cs, "%s1", op);
  if (const uint16_t* src = logoFor(cs, BG_RGB)) {
    uint16_t* fb = c->getBuffer();
    for (int16_t dy = 0; dy < px; dy++)
      for (int16_t dx = 0; dx < px; dx++) {
        // Box filter over the source pixels this one covers.
        const int sx0 = dx * LOGO_PX / px, sx1 = (dx + 1) * LOGO_PX / px;
        const int sy0 = dy * LOGO_PX / px, sy1 = (dy + 1) * LOGO_PX / px;
        uint32_t r = 0, g = 0, b = 0, n = 0;
        for (int sy = sy0; sy < sy1; sy++)
          for (int sx = sx0; sx < sx1; sx++, n++) {
            const uint16_t v = src[sy * LOGO_PX + sx];
            r += v >> 11, g += v >> 5 & 0x3F, b += v & 0x1F;
          }
        if (n) fb[(y + dy) * SCREEN_W + x + dx] = (r / n) << 11 | (g / n) << 5 | (b / n);
      }
    return;
  }
  const Airline* a = airlineFor(cs);
  c->fillRoundRect(x, y, px, px, px / 5, color ? color : DIVIDER);
  const char* code = a && *a->iata ? a->iata : op;
  drawCenteredIn(x, px, y + (px + Mono12.capHeight) / 2, &Mono12, color ? BG : TEXT, code);
}

// 1204 -> "1,204"
static void thousands(uint32_t v, char* out, size_t n) {
  char raw[12];
  int len = snprintf(raw, sizeof raw, "%lu", (unsigned long)v), o = 0;
  for (int i = 0; i < len && o + 1 < (int)n; i++) {
    if (i && (len - i) % 3 == 0 && o + 2 < (int)n) out[o++] = ',';
    out[o++] = raw[i];
  }
  out[o] = 0;
}

// "B77W" -> "777-300ER": the aircraft as people say it.
static const char* statType(const char* code) {
  static const char* const map[][2] = {
      {"B737", "737-700"},   {"B738", "737-800"},   {"B739", "737-900"}, {"B38M", "737 MAX 8"}, {"B39M", "737 MAX 9"},
      {"B3XM", "737 MAX 10"}, {"B752", "757-200"},  {"B753", "757-300"}, {"A319", "A319"},      {"A320", "A320"},
      {"A321", "A321"},      {"A19N", "A319neo"},   {"A20N", "A320neo"}, {"A21N", "A321neo"},   {"BCS1", "A220-100"},
      {"BCS3", "A220-300"},  {"E75L", "Embraer 175"}, {"E75S", "Embraer 175"}, {"E170", "Embraer 170"},
      {"E190", "Embraer 190"}, {"E195", "Embraer 195"}, {"E290", "E190-E2"}, {"E295", "E195-E2"},
      {"DH8D", "Dash 8"},    {"DH8C", "Dash 8"},    {"CRJ2", "CRJ200"},  {"CRJ7", "CRJ700"},    {"CRJ9", "CRJ900"},
      {"BLCF", "Dreamlifter"}, {"A337", "Beluga XL"}, {"C5M", "C-5 Galaxy"}, {"P8", "P-8 Poseidon"}, {"E3TF", "E-3 AWACS"},
      {"E6", "E-6 Mercury"}, {"F18S", "F/A-18"},    {"F18H", "F/A-18"},  {"F35", "F-35"},       {"F16", "F-16"},
      {"F15", "F-15"},       {"F22", "F-22"},       {"V22", "V-22 Osprey"}, {"P3", "P-3 Orion"}, {"H60", "Black Hawk"},
      {"H47", "Chinook"},    {"B17", "B-17"},       {"B29", "B-29"},     {"B25", "B-25"},       {"P51", "P-51 Mustang"},
      {"GLID", "Glider"},    {"BALL", "Balloon"},   {"DHC6", "Twin Otter"},
      {"C172", "Cessna 172"}, {"C152", "Cessna 152"}, {"C182", "Cessna 182"}, {"C208", "Cessna Caravan"}, {"P28A", "Piper Cherokee"},
      {"SR20", "Cirrus SR20"}, {"SR22", "Cirrus SR22"}, {"DHC2", "Beaver"}, {"DHC3", "Otter"}, {"PC12", "Pilatus PC-12"},
  };
  for (auto& m : map)
    if (!strcmp(m[0], code)) return m[1];
  const char* f = friendlyType(code);
  return f ? f : code;
}

// "Today", "Yesterday", "Thursday", "Dec 3".
static void dayName(uint32_t at, const struct tm& now, char* out, size_t n) {
  time_t t = at;
  struct tm d, noon = now;
  localtime_r(&t, &d);
  noon.tm_hour = 12, noon.tm_min = noon.tm_sec = 0;
  struct tm dn = d;
  dn.tm_hour = 12, dn.tm_min = dn.tm_sec = 0;
  const long days = lround(difftime(mktime(&noon), mktime(&dn)) / 86400);
  if (days <= 0) strlcpy(out, "Today", n);
  else if (days == 1) strlcpy(out, "Yesterday", n);
  else if (days < 7) strftime(out, n, "%A", &d);
  else {
    char mon[8];
    strftime(mon, sizeof mon, "%b", &d);
    snprintf(out, n, "%s %d", mon, d.tm_mday);
  }
}

// The row every tab is made of: who, and what under it; on the right one value, and
// what it means under that. A bar, where there is one, runs along the rule below.
struct ListRow {
  char op[4];       // for the logo; "" = a plain tile saying `tile`, or no tile if that's empty too
  char tile[5];
  uint16_t color;
  char title[40], sub[72];
  char value[16], note[28];
  float bar;        // 0..1, < 0 for none
};
static void drawListRow(int16_t x, int16_t w, int i, const ListRow& r) {
  const int16_t y = ROW_Y + i * ROW_H, right = x + w;
  if (*r.op) drawMiniLogo(x, y + 10, ROW_LOGO, r.op, r.color);
  else if (*r.tile) {
    c->fillRoundRect(x, y + 10, ROW_LOGO, ROW_LOGO, ROW_LOGO / 5, DIVIDER);
    drawCenteredIn(x, ROW_LOGO, y + 10 + (ROW_LOGO + Mono12.capHeight) / 2, &Mono12, MUTED, r.tile);
  }
  const int16_t tx = x + (*r.op || *r.tile ? ROW_LOGO + 16 : 0);
  const int16_t y1 = y + (*r.sub || *r.note ? 30 : 42), y2 = y + 54;
  drawRight(right, y1, &SerifReg18, TEXT, r.value);
  drawRight(right, y2, &Mono12, MUTED, r.note);
  drawFitted(tx, y1, &SerifReg18, TEXT, r.title, right - tx - textWidth(&SerifReg18, r.value) - 14);
  drawFitted(tx, y2, &Mono12, MUTED, r.sub, right - tx - textWidth(&Mono12, r.note) - (*r.note ? 14 : 0));
  if (i < ROW_N - 1 || r.bar >= 0) c->fillRect(x, y + ROW_H - 3, w, 1, DIVIDER);
  if (r.bar >= 0) c->fillRect(x, y + ROW_H - 4, (int16_t)fmaxf(3, w * r.bar), 3, MUTED);
}

// A pill of `n` choices' highlight, `at` choice (fractional while it slides).
static uint16_t lit(float at, int i, uint16_t off, uint16_t on) {
  return blend565(off, on, (uint8_t)(255 * fmaxf(0, 1 - fabsf(at - i))));
}

static void recentRow(const PastFlight& p, const UiStatus& st, ListRow& r) {
  char cs[9];
  brandCallsign(p.f, cs);
  const Airline* a = airlineFor(cs);
  const char* type = *p.f.typeCode ? statType(p.f.typeCode) : "";
  if (type == p.f.typeCode && p.f.type == Lookup::Known && *p.f.typeName) type = p.f.typeName;  // no short name for it
  const char* who = a ? a->name : p.f.airline;
  if (a) {
    strlcpy(r.op, a->icao, sizeof r.op);
    r.color = rgb24(a->rgb);
  } else strlcpy(r.tile, *p.f.typeCode ? p.f.typeCode : "?", sizeof r.tile);
  strlcpy(r.title, *who ? who : *type ? type : "Unknown aircraft", sizeof r.title);
  if (!*who) strlcpy(r.sub, *p.f.reg ? p.f.reg : p.f.callsign, sizeof r.sub);
  else if (p.f.route == Lookup::Known && *p.f.originCity && *p.f.destCity) {
    snprintf(r.sub, sizeof r.sub, "%s " AA_DOT " %s to %s", type, p.f.originCity, p.f.destCity);
    if (textWidth(&Mono12, r.sub) > 480) snprintf(r.sub, sizeof r.sub, "%s " AA_DOT " %s to %s", type, p.f.origin, p.f.dest);
  } else strlcpy(r.sub, type, sizeof r.sub);
  struct tm t, now = st.now;
  localtime_r(&p.at, &t);
  const char* ampm = "";
  char clock[8];
  clockText(t, st.clock24, clock, sizeof clock, &ampm);
  snprintf(r.value, sizeof r.value, "%s%s%s", clock, *ampm ? " " : "", ampm);
  const long mins = lround(difftime(mktime(&now), p.at) / 60);
  if (mins < 1) strlcpy(r.note, "just now", sizeof r.note);
  else if (mins < 60) snprintf(r.note, sizeof r.note, "%ld min ago", mins);
  else if (mins < 12 * 60) snprintf(r.note, sizeof r.note, "%ld hr ago", (mins + 30) / 60);
  else dayName(p.at, st.now, r.note, sizeof r.note);
}

static void countRow(const StatRow& s, const Stats& all, uint32_t top, uint8_t range, ListRow& r) {
  strlcpy(r.op, s.op, sizeof r.op);
  r.color = s.color;
  strlcpy(r.title, s.label, sizeof r.title);
  withCommas(s.count, r.value, sizeof r.value);
  r.bar = top ? (float)s.count / top : 0;
  const long d = (long)s.count - (long)s.before;
  if (!all.hasBefore) snprintf(r.sub, sizeof r.sub, "%ld%% of flights", lround(100.0 * s.count / (all.total ? all.total : 1)));
  else if (!d) snprintf(r.sub, sizeof r.sub, "same as %s", range == STAT_DAY ? "yesterday" : "last week");
  else snprintf(r.sub, sizeof r.sub, "%ld %s than %s", labs(d), d > 0 ? "more" : "fewer", range == STAT_DAY ? "yesterday" : "last week");
}

static void tailRow(const TailRow& t, bool intl, bool young, const UiStatus& st, ListRow& r) {
  const char* type = statType(t.type);
  strlcpy(r.op, t.op, sizeof r.op);
  r.color = t.color;
  if (!*t.op) strlcpy(r.tile, *t.name ? "MIL" : t.type, sizeof r.tile);
  strlcpy(r.title, *t.name ? t.name : type, sizeof r.title);
  char day[16];
  dayName(t.last, st.now, day, sizeof day);
  if (intl) {
    withCommas(t.count, r.value, sizeof r.value);
    strlcpy(r.note, t.count == 1 ? "flight" : "flights", sizeof r.note);
    if (!strcmp(day, "Today") || !strcmp(day, "Yesterday")) day[0] += 'a' - 'A';
    snprintf(r.sub, sizeof r.sub, "%s " AA_DOT " last seen %s", type, day);
  } else {
    if (*t.name) strlcpy(r.sub, type, sizeof r.sub);
    strlcpy(r.value, day, sizeof r.value);
    snprintf(r.note, sizeof r.note, "%s %s", t.count == 1 ? "once" : "twice", young ? "so far" : "in 30 days");
  }
}

void uiRenderStats(const StatsPage& p, const UiStatus& st) {
  if (!c || !c->getBuffer()) return;
  beginFrame(st, 0, 0, SCREEN_W, SCREEN_H);
  c->fillScreen(BG);
  const Stats& s = p.stats[statViewRanged(p.view) ? p.range : STAT_MONTH];

  // Tabs: the highlight slides, and stretches to the name it's going to.
  const int t0 = (int)p.tabAt, t1 = t0 + 1 < STAT_VIEWS ? t0 + 1 : t0;
  const float k = p.tabAt - t0;
  const int16_t hx = lroundf(tabX(t0) + (tabX(t1) - tabX(t0)) * k), hw = lroundf(tabW(t0) + (tabW(t1) - tabW(t0)) * k);
  c->fillRoundRect(hx, TAB_Y, hw, TAB_H, TAB_H / 2, TEXT);
  for (int v = 0; v < STAT_VIEWS; v++)
    drawCenteredIn(tabX(v), tabW(v), TAB_Y + (TAB_H + SerifReg18.capHeight) / 2, &SerifReg18, lit(p.tabAt, v, MUTED, BG), kTabs[v]);

  // The time switch, only where counts depend on it.
  if (statViewRanged(p.view)) {
    c->fillRoundRect(RNG_X + (int16_t)lroundf(p.rangeAt * RNG_W), RNG_Y, RNG_W, RNG_H, RNG_H / 2, DIVIDER);
    for (int r = 0; r < STAT_RANGES; r++)
      drawCenteredIn(RNG_X + r * RNG_W, RNG_W, RNG_Y + (RNG_H + Mono12.capHeight) / 2, &Mono12,
                     lit(p.rangeAt, r, blend565(BG, MUTED, 170), TEXT), kRanges[r]);
  }

  for (int8_t o = 0; o < 3; o++) {  // close
    c->drawLine(CLOSE_X - 8 + o, CLOSE_Y - 8, CLOSE_X + 6 + o, CLOSE_Y + 8, MUTED);
    c->drawLine(CLOSE_X - 8 + o, CLOSE_Y + 8, CLOSE_X + 6 + o, CLOSE_Y - 8, MUTED);
  }

  const char* none = nullptr;
  if (p.view == VIEW_RECENT) {
    for (int i = 0; i < STAT_RECENT && p.recent[i]; i++) {
      ListRow r{};
      r.bar = -1;
      recentRow(*p.recent[i], st, r);
      drawListRow(ST_L, ST_R - ST_L, i, r);
    }
    if (!p.recent[0]) none = "No flights yet";
  } else if (!p.haveLog) {
    none = "Needs an SD card";
  } else if (p.view == VIEW_COMMON) {
    constexpr int16_t gap = 44, w = (ST_R - ST_L - gap) / 2;  // airlines, then aircraft
    for (int i = 0; i < s.nAirlines; i++) {
      ListRow r{};
      countRow(s.airlines[i], s, s.airlines[0].count, p.range, r);
      drawListRow(ST_L, w, i, r);
    }
    for (int i = 0; i < s.nTypes; i++) {
      ListRow r{};
      countRow(s.types[i], s, s.types[0].count, p.range, r);
      drawListRow(ST_L + w + gap, w, i, r);
    }
    if (!s.total) none = "No flights yet";
  } else {
    const bool intl = p.view == VIEW_INTL;
    const TailRow* rows = intl ? s.tail.intl : s.tail.rare;
    const int n = intl ? s.tail.nIntl : s.tail.nRare;
    struct tm now = st.now;
    const bool young = s.firstAt && difftime(mktime(&now), s.firstAt) < 29 * 86400;  // too soon to say "30 days"
    for (int i = 0; i < n && i < ROW_N; i++) {
      ListRow r{};
      r.bar = intl ? (float)rows[i].count / rows[0].count : -1;
      tailRow(rows[i], intl, young, st, r);
      drawListRow(ST_L, ST_R - ST_L, i, r);
    }
    if (!n) none = intl ? "No international flights" : "Nothing rare yet";
  }
  if (none) drawCenteredIn(0, SCREEN_W, 270, &SerifReg22, MUTED, none);
  tintRect(0, 0, SCREEN_W, SCREEN_H);
  displayPush(c->getBuffer());
}
#endif

void uiRenderUpdating(const char* version, uint8_t pct, const UiStatus& st) {
  if (!c || !c->getBuffer()) return;
  beginFrame(st, 0, 0, SCREEN_W, SCREEN_H);
  c->fillScreen(BG);
  drawCenteredIn(0, SCREEN_W, U(120), &SerifSemi36, TEXT, pct >= 100 ? "Restarting" : "Updating");
  char detail[48];
  snprintf(detail, sizeof detail, "Version %s " AA_DOT " %u%%", version, (unsigned)pct);
  drawCenteredIn(0, SCREEN_W, U(156), &SerifReg18, MUTED, detail);
  constexpr int16_t x0 = SX + U(60), x1 = SCREEN_W - SX - U(60), y = U(210);
  c->fillRect(x0, y - U(1), x1 - x0, U(3), DIVIDER);
  c->fillRect(x0, y - U(1), (int16_t)((x1 - x0) * (pct > 100 ? 100 : pct) / 100), U(3), ACCENT);
  tintRect(0, 0, SCREEN_W, SCREEN_H);
  displayPush(c->getBuffer());
}

void uiRenderHold(uint32_t heldMs, const UiStatus& st) {
  if (!c || !c->getBuffer()) return;
  beginFrame(st, 0, 0, SCREEN_W, SCREEN_H);
  c->fillScreen(BG);
  // What letting go does now, as the headline.
  bool resetting = heldMs >= HOLD_SETUP_MS + 2000;
  const char* title = heldMs < HOLD_SETTINGS_MS ? "Keep holding..."
                      : heldMs < HOLD_SETUP_MS  ? "Let go for settings"
                      : !resetting              ? "Let go for Wi-Fi setup"
                                                : "Factory reset";
  drawCenteredIn(0, SCREEN_W, U(120), &SerifSemi36, resetting ? BAD : TEXT, title);
  char detail[48];
  if (resetting) {
    uint32_t left = (FACTORY_RESET_HOLD_MS - heldMs + 999) / 1000;
    snprintf(detail, sizeof detail, "in %lu s. Let go to cancel.", (unsigned long)left);
  } else {
    snprintf(detail, sizeof detail, "1 s settings " AA_DOT " 3 s Wi-Fi " AA_DOT " 10 s reset");
  }
  drawCenteredIn(0, SCREEN_W, U(156), &SerifReg18, MUTED, detail);

  // Progress to the reset, with marks at the settings and setup points.
  constexpr int16_t x0 = SX + U(60), x1 = SCREEN_W - SX - U(60), y = U(210);
  float p = fminf(1.0f, (float)heldMs / FACTORY_RESET_HOLD_MS);
  c->fillRect(x0, y - U(1), x1 - x0, U(3), DIVIDER);
  c->fillRect(x0, y - U(1), (int16_t)((x1 - x0) * p), U(3), resetting ? BAD : ACCENT);
  static const uint32_t marks[] = {HOLD_SETTINGS_MS, HOLD_SETUP_MS};
  for (uint32_t mark : marks) {
    int16_t mx = x0 + (int16_t)((x1 - x0) * (float)mark / FACTORY_RESET_HOLD_MS);
    c->fillCircle(mx, y, U(5), heldMs >= mark ? ACCENT : DIVIDER);
  }
  c->fillCircle(x1, y, U(5), resetting ? BAD : DIVIDER);
  tintRect(0, 0, SCREEN_W, SCREEN_H);
  displayPush(c->getBuffer());
}
