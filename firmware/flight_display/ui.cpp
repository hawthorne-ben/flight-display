#include "ui.h"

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
static constexpr int16_t RIGHT = SCREEN_W - MARGIN;

// Left panel holds the aircraft over the ground. The text column keeps its
// 480x320 proportions; any extra width on a wider screen goes to the panel.
static constexpr int16_t PANEL_W = SCREEN_W - U(480 - 184);
static constexpr int16_t COL_X = PANEL_W + U(20);  // right column
static constexpr int16_t COL_W = RIGHT - COL_X;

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
  Brand b{airlineFor(f.callsign), ACCENT};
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
static void drawClock(const Snapshot* s, const UiStatus& st) {
  constexpr int16_t y = U(302);
  int16_t x = RIGHT;
  if (st.timeValid) {
    char t[8];
    const char* ampm;
    clockText(st.now, st.clock24, t, sizeof t, &ampm);
    if (*ampm) x -= textWidth(&Mono16, ampm) + U(6);
    x -= textWidth(&SerifMed30, t);
    int16_t e = drawText(x, y, &SerifMed30, TEXT, t);
    if (*ampm) drawText(e + U(6), y, &Mono16, MUTED, ampm);
  } else {
    x -= textWidth(&SerifMed30, "--:--");
    drawText(x, y, &SerifMed30, MUTED, "--:--");
  }
  uint16_t dot = 0;
  if (!st.wifi) dot = BAD;
  else if (s && (!s->ok || st.nowMs - s->updatedMs > STALE_AFTER_MS)) dot = ACCENT;
  if (dot) c->fillCircle(x - U(10), y - U(10), U(3), dot);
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
  if (const uint16_t* px = logoFor(f.callsign, BG_RGB)) {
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
    drawLogo(COL_X, U(14), f, b);
    int16_t x = COL_X + LOGO_PX + U(12), w = RIGHT - x;
    if (f.route == Lookup::Known && *f.airline) {
      drawFitted(x, U(34), &SerifSemi22, TEXT, f.airline, w);
      drawText(x, U(56), &Mono16, b.accent, num);
    } else {  // operator unknown: flight number as the name, tail number under it
      drawFitted(x, U(34), &SerifSemi22, TEXT, num, w);
      if (*f.reg) drawText(x, U(56), &Mono16, MUTED, f.reg);
    }
  } else {
    // No airline: private or unknown operator. Lead with the tail number.
    drawFitted(COL_X, U(34), &SerifSemi22, TEXT, *f.callsign || *f.reg ? num : "Unidentified aircraft", COL_W);
    if (f.route == Lookup::Known && *f.airline) drawFitted(COL_X, U(56), &Mono16, MUTED, f.airline, COL_W);
  }
}

// "Los Angeles -> Seattle" in the largest size that fits; airport codes under it.
static void formatClock(const struct tm& t, bool clock24, char* out, size_t n) {
  char hm[8];
  const char* ampm;
  clockText(t, clock24, hm, sizeof hm, &ampm);
  snprintf(out, n, *ampm ? "%s %s" : "%s", hm, ampm);
}

// Flight progress under the city names: origin code, a line flown in the
// brand colour with the aircraft's position on it, destination code; and
// below, when it lands. False if there isn't enough to place it.
static bool drawProgress(const Flight& f, const Brand& b, const UiStatus& st) {
  if (isnan(f.lat) || isnan(f.originLat) || isnan(f.destLat)) return false;
  float flown = geoDistNm(f.originLat, f.originLon, f.lat, f.lon);
  float left = geoDistNm(f.lat, f.lon, f.destLat, f.destLon);
  if (flown + left < 1) return false;
  float p = flown / (flown + left);

  constexpr int16_t y = U(142), lineY = y - U(6);
  int16_t x0 = drawText(COL_X, y, &Mono16, MUTED, f.origin) + U(8);
  int16_t x1 = RIGHT - textWidth(&Mono16, f.dest) - U(8);
  drawText(x1 + U(8), y, &Mono16, MUTED, f.dest);
  int16_t px = x0 + (int16_t)lroundf((x1 - x0) * p);
  for (int16_t x = px; x < x1; x += U(4)) c->fillRect(x, lineY, U(2), U(2) / 2, MUTED);  // to go: dotted
  c->fillRect(x0, lineY - U(1), px - x0, U(3), b.accent);  // flown: solid
  c->fillCircle(x0, lineY, U(3), b.accent);
  c->drawCircle(x1, lineY, U(3), MUTED);
  c->drawCircle(px, lineY, U(4), BG);  // the aircraft: same size as the end dots, white
  c->fillCircle(px, lineY, U(3), TEXT);

  return true;
}

// Returns true if the progress line was drawn.
static bool drawRouteBlock(const Flight& f, const Brand& b, const UiStatus& st) {
  constexpr int16_t y = U(116);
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

    if (drawProgress(f, b, st)) return true;
    x = drawText(COL_X, U(142), &Mono16, MUTED, f.origin);
    x = drawArrow(x + U(6), U(142) - U(6), U(16), MUTED, U(5));
    drawText(x + U(6), U(142), &Mono16, MUTED, f.dest);
  } else if (f.route != Lookup::Pending) {
    // No route: say what we do know, where it's headed and whether it's
    // climbing, then note the route quietly.
    const char* vert = f.vertRateFpm >= 300 ? ", climbing" : f.vertRateFpm <= -300 ? ", descending" : ", level";
    char line[48];
    snprintf(line, sizeof line, "Heading %s%s", compass(f.trackDeg), vert);
    drawText(COL_X, U(142), &SerifReg18, TEXT, line);
    drawText(COL_X, U(166), &Mono12, MUTED, "ROUTE NOT LISTED");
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
  constexpr int16_t y = U(66), h = U(18), padX = U(7);
  int16_t w = textWidth(&Mono12, label) + 2 * padX;
  c->fillRoundRect(COL_X, y, w, h, U(4), notableColor(f, b));
  drawText(COL_X + padX, y + (h + Mono12.capHeight) / 2, &Mono12, BG, label);
}

// Soft accent glow around the screen edge: the one time it asks to be looked at.
// Only x < clipW is drawn: frames that repaint just the panel mustn't blend it
// again onto the column, which isn't repainted.
static void drawGlow(uint16_t color, int16_t clipW) {
  uint16_t* fb = c->getBuffer();
  static const uint8_t alpha[] = {200, 110, 50, 18};
  for (int i = 0; i < 4; i++) {
    for (int16_t x = i; x < SCREEN_W - i && x < clipW; x++) {
      fb[i * SCREEN_W + x] = blend565(fb[i * SCREEN_W + x], color, alpha[i]);
      fb[(SCREEN_H - 1 - i) * SCREEN_W + x] = blend565(fb[(SCREEN_H - 1 - i) * SCREEN_W + x], color, alpha[i]);
    }
    for (int16_t y = i + 1; y < SCREEN_H - 1 - i; y++) {
      fb[y * SCREEN_W + i] = blend565(fb[y * SCREEN_W + i], color, alpha[i]);
      if (SCREEN_W - 1 - i < clipW)
        fb[y * SCREEN_W + SCREEN_W - 1 - i] = blend565(fb[y * SCREEN_W + SCREEN_W - 1 - i], color, alpha[i]);
    }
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

static void drawStats(const Flight& f, const Brand& b, uint8_t units) {
  bool metric = units == UNITS_METRIC;
  constexpr int16_t col2 = COL_X + COL_W / 2, y1 = U(232), y2 = U(260);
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
  c->fillRect(COL_X, LOADER_Y, COL_W, LOADER_H, BG);
  const char* title = "Downloading the ground";
  int dots = (st.nowMs / 400) % 4;
  char line[40];
  snprintf(line, sizeof line, "%s%.*s", title, dots, "...");
  drawText(COL_X + (COL_W - textWidth(&SerifSemi22, title)) / 2, U(160), &SerifSemi22, TEXT, line);
  int want = st.groundWant > 0 ? st.groundWant : 1, have = st.groundHave < want ? st.groundHave : want;
  char detail[48];
  snprintf(detail, sizeof detail, "%d of %d map tiles", have, want);
  drawCenteredIn(COL_X, COL_W, U(188), &SerifReg18, MUTED, detail);
  int16_t bw = COL_W * 3 / 4, bx = COL_X + (COL_W - bw) / 2, by = U(206), bh = U(6);
  c->fillRoundRect(bx, by, bw, bh, bh / 2, DIVIDER);
  int16_t fw = (int16_t)((int32_t)bw * have / want);
  if (fw >= bh) c->fillRoundRect(bx, by, fw, bh, bh / 2, ACCENT);
}

static void drawLoaderText(const UiStatus& st, const char* title, const char* detail) {
  c->fillRect(COL_X, LOADER_Y, COL_W, LOADER_H, BG);
  int dots = (st.nowMs / 400) % 4;
  char line[40];
  snprintf(line, sizeof line, "%s%.*s", title, dots, "...");
  // Centre on the title without dots, so it doesn't shuffle as they grow.
  drawText(COL_X + (COL_W - textWidth(&SerifSemi22, title)) / 2, U(160), &SerifSemi22, TEXT, line);
  if (detail && *detail) {
    char buf[64];
    fitText(&SerifReg18, detail, COL_W, buf, sizeof buf);
    drawCenteredIn(COL_X, COL_W, U(188), &SerifReg18, MUTED, buf);
  }
  int stage = !st.wifi ? 0 : !st.timeValid ? 1 : 2;
  for (int i = 0; i < 3; i++) {
    int16_t cx = COL_X + COL_W / 2 + (i - 1) * U(16), cy = U(214);
    if (i < stage) c->fillCircle(cx, cy, U(3), TEXT);
    else if (i == stage) c->fillCircle(cx, cy, (st.nowMs / 300) % 2 ? U(3) : U(2), ACCENT);
    else c->drawCircle(cx, cy, U(3), MUTED);
  }
}

static void drawMessage(const char* title, const char* detail) {
  drawCenteredIn(COL_X, COL_W, U(160), &SerifSemi22, TEXT, title);
  if (detail && *detail) {
    char buf[64];
    fitText(&SerifReg18, detail, COL_W, buf, sizeof buf);
    drawCenteredIn(COL_X, COL_W, U(188), &SerifReg18, MUTED, buf);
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

// Everything in the left panel: ground, clouds, aircraft. Redrawn every frame.
static void renderPanel(const Snapshot* s, const UiStatus& st) {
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

// The text column. Redrawn only when content changes (full frames).
static void renderColumn(const Snapshot* s, const UiStatus& st) {
  c->fillRect(PANEL_W, 0, SCREEN_W - PANEL_W, SCREEN_H, BG);
  char detail[64];
  if (!s) {
    // drawn by the loader every frame
  } else if (s->count == 0) {
    if (!s->ok) {
      drawMessage("Can't reach flight data", s->error);
    } else {
      snprintf(detail, sizeof detail, "Nothing within %.0f %s", distIn(settingsGet().radiusNm, st.units),
               distUnit(st.units));
      drawMessage("Nothing nearby", detail);
    }
  } else {
    const Flight& f = s->flights[0];
    Brand b = brandFor(f);
    drawIdentity(f, b);
    drawBadge(f, b);
    drawRouteBlock(f, b, st);
    // Model: the full name from adsbdb, else a plain name for the type code, else the code itself.
    const char* type = f.type == Lookup::Known && *f.typeName ? f.typeName
                       : friendlyType(f.typeCode)                 ? friendlyType(f.typeCode)
                       : *f.typeCode                              ? f.typeCode
                       : f.speedKt < 150                          ? "Small aircraft"  // same guess as the drawing
                                                                  : "";
    bool hasRoute = f.route == Lookup::Known && *f.origin && *f.dest;
    int16_t typeY = U(182), dividerY = U(202);
    // No route (private flights, mostly): the airframe takes the headline slot.
    if (*type && hasRoute) drawFitted(COL_X, typeY, &SerifReg22, TEXT, type, COL_W);
    else if (*type) drawFitted(COL_X, U(108), &SerifSemi22, TEXT, type, COL_W);
    c->drawFastHLine(COL_X, dividerY, COL_W, DIVIDER);
    drawStats(f, b, st.units);
  }
  drawClock(s, st);
}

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
    snprintf(joining, sizeof joining, "Joining %s", settingsGet().ssid);
    drawLoaderText(st, st.wifi ? "Looking up" : "Connecting", st.wifi ? "Checking the sky" : joining);
  }
  if (full) tintRect(PANEL_W, 0, SCREEN_W - PANEL_W, SCREEN_H);  // the column
  else if (!s) tintRect(x, y, w, h);

  if (s && s->count && s->flights[0].notable != Notable::None)
    drawGlow(tint565(notableColor(s->flights[0], brandFor(s->flights[0]))), x + w);

  PROF_BEGIN(PROF_PUSH);
  displayPushRect(c->getBuffer(), x, y, w, h);
  PROF_END(PROF_PUSH);
}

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

void uiRenderSettingsLink(const NetInfo& n, const UiStatus& st) {
  if (!c || !c->getBuffer()) return;
  beginFrame(st, 0, 0, SCREEN_W, SCREEN_H);
  c->fillScreen(BG);
  drawCornerClock(st);
  constexpr int16_t tile = U(236), tileX = SX + MARGIN, tileY = U(42);
  constexpr int16_t x = tileX + tile + U(22), w = SX + U(480) - MARGIN - x;
  drawText(x, U(76), &SerifSemi36, TEXT, "Settings");
  if (!*n.ip) {
    drawText(x, U(112), &SerifReg18, TEXT, "Not on Wi-Fi yet.");
    drawText(x, U(134), &SerifReg18, TEXT, "Hold the button 3 s");
    drawText(x, U(156), &SerifReg18, TEXT, "to set it up.");
  } else {
    char url[40];
    snprintf(url, sizeof url, "http://%s/", n.ip);
    drawQrTile(url, tileX, tileY, tile);
    drawText(x, U(112), &SerifReg18, TEXT, "Scan with a phone");
    drawText(x, U(134), &SerifReg18, TEXT, "on the same Wi-Fi.");
    drawText(x, U(216), &Mono12, MUTED, "OR OPEN");
    drawFitted(x, U(238), &Mono16, TEXT, n.ip, w);
    drawFitted(x, U(260), &Mono16, TEXT, HOSTNAME ".local", w);
  }
  drawFitted(SX + MARGIN, U(306), &SerifReg18, MUTED, "Press the button to go back.", U(480) - 2 * MARGIN);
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
