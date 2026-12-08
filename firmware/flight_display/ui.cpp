#include "ui.h"

#include <Adafruit_GFX.h>
#include <math.h>

#include "aafont.h"
#include "airlines.h"
#include "board.h"
#include "config.h"
#include "display.h"
#include "logos.h"
#include "planes.h"
#include "qrcode.h"
#include "settings.h"

// Vertex's type pairing: Crimson Pro for words, JetBrains Mono for numbers and labels.
#include "fonts/Mono12.h"
#include "fonts/Mono16.h"
#include "fonts/SerifMed30.h"
#include "fonts/SerifReg18.h"
#include "fonts/SerifSemi22.h"
#include "fonts/SerifSemi36.h"

static GFXcanvas16* c;

static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
static constexpr uint16_t rgb24(uint32_t v) { return rgb(v >> 16, (v >> 8) & 0xFF, v & 0xFF); }

static constexpr uint32_t BG_RGB = 0x0C0C0E;
static constexpr uint16_t BG = rgb24(BG_RGB);
static constexpr uint16_t PANEL = rgb(22, 22, 25);
static constexpr uint16_t TEXT = rgb(240, 236, 228);
static constexpr uint16_t MUTED = rgb(140, 136, 128);
static constexpr uint16_t DIVIDER = rgb(52, 50, 48);
static constexpr uint16_t PLANE = rgb(226, 222, 214);
static constexpr uint16_t PLANE_WING = rgb(176, 173, 166);
static constexpr uint16_t PLANE_DETAIL = rgb(120, 117, 112);
static constexpr uint16_t PLANE_DARK = rgb(46, 46, 50);
static constexpr uint16_t PLANE_SHADOW = rgb(6, 6, 7);
static constexpr uint16_t ACCENT = rgb(255, 170, 60);  // default when the airline is unknown
static constexpr uint16_t GOOD = rgb(110, 200, 120);
static constexpr uint16_t BAD = rgb(230, 80, 70);

static constexpr int16_t MARGIN = 16;
static constexpr int16_t RIGHT = SCREEN_W - MARGIN;
static constexpr int16_t CONTENT_W = SCREEN_W - 2 * MARGIN;

// Left panel holds the clock and the aircraft; ~38% of the width.
static constexpr int16_t PANEL_W = 184;
static constexpr int16_t COL_X = PANEL_W + 20;  // right column
static constexpr int16_t COL_W = RIGHT - COL_X;

// ---------------------------------------------------------------- text

static const AAGlyph* glyphFor(const AAFont* f, char ch) {
  uint8_t u = (uint8_t)ch;
  if (u < f->first || u > f->last) u = ' ';
  return &f->glyph[u - f->first];
}

static int16_t textWidth(const AAFont* f, const char* s) {
  int16_t w = 0;
  for (; *s; s++) w += glyphFor(f, *s)->xAdvance;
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
  for (; *s; s++) {
    const AAGlyph* g = glyphFor(f, *s);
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

// Filled arrowhead centred on (cx, cy) pointing at `deg` (0 = up/north, clockwise).
static void drawPointer(int16_t cx, int16_t cy, int16_t r, float deg, uint16_t color) {
  float a = deg * (float)M_PI / 180.0f;
  auto px = [&](float ang, float rad) { return (int16_t)lroundf(cx + rad * sinf(ang)); };
  auto py = [&](float ang, float rad) { return (int16_t)lroundf(cy - rad * cosf(ang)); };
  float wing = 2.5f;
  c->fillTriangle(px(a, r), py(a, r), px(a + wing, r), py(a + wing, r), px(a, -r * 0.35f), py(a, -r * 0.35f), color);
  c->fillTriangle(px(a, r), py(a, r), px(a - wing, r), py(a - wing, r), px(a, -r * 0.35f), py(a, -r * 0.35f), color);
}

// Thin horizontal arrow from x, vertically centred on midY. Returns x past the head.
static int16_t drawArrow(int16_t x, int16_t midY, int16_t len, uint16_t color) {
  int16_t head = 7;
  c->fillRect(x, midY, len - head, 2, color);
  c->fillTriangle(x + len - head, midY - 5, x + len - head, midY + 6, x + len, midY + 1, color);
  return x + len;
}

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
static void drawClock(const Snapshot* s, const UiStatus& st) {
  int16_t x = MARGIN, y = 44;
  if (st.timeValid) {
    char t[8];
    int h = st.now.tm_hour % 12;
    snprintf(t, sizeof t, "%d:%02d", h ? h : 12, st.now.tm_min);
    x = drawText(x, y, &SerifMed30, TEXT, t);
    x = drawText(x + 6, y, &Mono12, MUTED, st.now.tm_hour < 12 ? "AM" : "PM");
  } else {
    x = drawText(x, y, &SerifMed30, MUTED, "--:--");
  }
  uint16_t dot = 0;
  if (!st.wifi) dot = BAD;
  else if (s && (!s->ok || st.nowMs - s->updatedMs > STALE_AFTER_MS)) dot = ACCENT;
  if (dot) c->fillCircle(x + 10, y - 5, 3, dot);
}

static constexpr int16_t RING_CX = PANEL_W / 2, RING_CY = 176, RING_R = 80;

static void drawPanel(const Snapshot* s, const UiStatus& st) {
  c->fillRect(0, 0, PANEL_W, SCREEN_H, PANEL);
  drawClock(s, st);
  // Compass ring the aircraft sits in: north tick at the top.
  c->drawCircle(RING_CX, RING_CY, RING_R, DIVIDER);
  c->drawFastVLine(RING_CX, RING_CY - RING_R - 4, 9, MUTED);
}

// Logo tile from flash; if there isn't one, a brand-colour tile with the IATA code.
static void drawLogo(int16_t x, int16_t y, const Flight& f, const Brand& b) {
  if (const uint16_t* px = logoFor(f.callsign, BG_RGB)) {
    c->drawRGBBitmap(x, y, px, LOGO_PX, LOGO_PX);
    return;
  }
  c->fillRoundRect(x, y, LOGO_PX, LOGO_PX, LOGO_PX / 5, b.accent);
  drawCenteredIn(x, LOGO_PX, y + (LOGO_PX + SerifSemi22.capHeight) / 2, &SerifSemi22, BG, b.airline->iata);
}

static const char* displayName(const Flight& f) {
  if (*f.callsign) return f.callsign;
  if (*f.reg) return f.reg;
  return f.hex;
}

// ---------------------------------------------------------------- flight screen

static void drawAircraft(const Flight& f, const Brand& b) {
  PlaneStyle style{PLANE, PLANE_WING, PLANE_DETAIL, PLANE_DARK, 0xFFFF, PLANE_SHADOW, b.accent};
  drawPlane(c->getBuffer(), SCREEN_W, SCREEN_H, RING_CX, RING_CY, RING_R * 1.62f, f.trackDeg,
            planeFamily(f.typeCode), style);

  // Where to look: a dot on the ring at the bearing from home.
  float a = f.bearingDeg * (float)M_PI / 180.0f;
  c->fillCircle(RING_CX + lroundf(RING_R * sinf(a)), RING_CY - lroundf(RING_R * cosf(a)), 4, b.accent);

  // Type designator and registration under the ring.
  char line[24];
  if (*f.typeCode && *f.reg) snprintf(line, sizeof line, "%s " AA_DOT " %s", f.typeCode, f.reg);
  else snprintf(line, sizeof line, "%s", *f.typeCode ? f.typeCode : f.reg);
  drawCenteredIn(0, PANEL_W, 300, &Mono12, MUTED, line);
}

static void drawIdentity(const Flight& f, const Brand& b) {
  char num[16];
  flightNumber(displayName(f), num, sizeof num);
  if (b.airline) {
    drawLogo(COL_X, 14, f, b);
    int16_t x = COL_X + LOGO_PX + 12, w = RIGHT - x;
    const char* name = f.route == Lookup::Known && *f.airline ? f.airline : num;
    drawFitted(x, 34, &SerifSemi22, b.accent, name, w);
    drawText(x, 56, &Mono16, MUTED, num);
  } else {
    // No airline: private or unknown operator. Lead with the tail number.
    drawFitted(COL_X, 34, &SerifSemi22, TEXT, num, COL_W);
    if (f.route == Lookup::Known && *f.airline) drawFitted(COL_X, 56, &Mono16, MUTED, f.airline, COL_W);
  }
}

static void drawRouteBlock(const Flight& f, const Brand& b) {
  constexpr int16_t y = 116;
  if (f.route == Lookup::Known && *f.origin && *f.dest) {
    int16_t x = drawText(COL_X, y, &SerifSemi36, TEXT, f.origin);
    x = drawArrow(x + 10, y - SerifSemi36.capHeight / 2 - 1, 34, b.accent);
    drawText(x + 10, y, &SerifSemi36, TEXT, f.dest);
    char cities[64];
    snprintf(cities, sizeof cities, "%s to %s", *f.originCity ? f.originCity : f.origin,
             *f.destCity ? f.destCity : f.dest);
    drawFitted(COL_X, 142, &SerifReg18, MUTED, cities, COL_W);
  } else if (f.route != Lookup::Pending) {
    drawText(COL_X, 142, &SerifReg18, MUTED, "Route not listed");
  }  // Pending: leave blank rather than flash "unknown" for a second
}

static void drawStats(const Flight& f, const Brand& b) {
  constexpr int16_t col2 = COL_X + COL_W / 2, y1 = 232, y2 = 258;
  char buf[16];

  withCommas(f.altFt, buf, sizeof buf);
  int16_t x = drawText(COL_X, y1, &Mono16, TEXT, buf);
  x = drawText(x + 4, y1, &Mono12, MUTED, "ft");
  if (abs(f.vertRateFpm) >= 300)
    drawText(x + 4, y1, &Mono16, f.vertRateFpm > 0 ? GOOD : b.accent, f.vertRateFpm > 0 ? AA_UP : AA_DOWN);

  snprintf(buf, sizeof buf, "%d", (int)lroundf(f.speedKt));
  x = drawText(col2, y1, &Mono16, TEXT, buf);
  drawText(x + 4, y1, &Mono12, MUTED, "kt");

  snprintf(buf, sizeof buf, "%.1f", f.distNm);
  x = drawText(COL_X, y2, &Mono16, TEXT, buf);
  drawText(x + 4, y2, &Mono12, MUTED, "nm");

  drawPointer(col2 + 6, y2 - 6, 7, f.bearingDeg, b.accent);
  x = drawText(col2 + 18, y2, &Mono16, TEXT, compass(f.bearingDeg));
  drawText(x + 6, y2, &Mono12, MUTED, "look");
}

static void drawOthers(const Snapshot& s) {
  uint8_t others = s.count > 3 ? 2 : s.count - 1;
  if (!others) return;
  char line[96] = "ALSO  ", num[16], part[32];
  for (uint8_t i = 0; i < others; i++) {
    const Flight& f = s.flights[1 + i];
    flightNumber(displayName(f), num, sizeof num);
    snprintf(part, sizeof part, "%s%s %.1fnm", i ? "  " AA_DOT "  " : "", num, f.distNm);
    strlcat(line, part, sizeof line);
  }
  drawFitted(COL_X, 300, &Mono12, MUTED, line, COL_W);
}

static void drawMessage(const char* title, const char* detail) {
  drawCenteredIn(COL_X, COL_W, 160, &SerifSemi22, TEXT, title);
  if (detail && *detail) {
    char buf[64];
    fitText(&SerifReg18, detail, COL_W, buf, sizeof buf);
    drawCenteredIn(COL_X, COL_W, 188, &SerifReg18, MUTED, buf);
  }
}

// ---------------------------------------------------------------- public

bool uiBegin() {
  c = new GFXcanvas16(SCREEN_W, SCREEN_H);  // ~300 KB, lands in PSRAM
  if (!c->getBuffer()) {
    Serial.println("ui: canvas allocation failed (is PSRAM enabled?)");
    return false;
  }
  return true;
}

void uiRender(const Snapshot* s, const UiStatus& st) {
  if (!c || !c->getBuffer()) return;
  c->fillScreen(BG);
  drawPanel(s, st);

  char detail[64];
  if (!s) {
    char joining[48];
    snprintf(joining, sizeof joining, "Joining %s", settingsGet().ssid);
    drawMessage(st.wifi ? "Looking up" : "Connecting", st.wifi ? "Checking the sky" : joining);
  } else if (s->count == 0) {
    if (!s->ok && s->updatedMs == 0) {
      drawMessage("Can't reach flight data", s->error);
    } else {
      snprintf(detail, sizeof detail, "Nothing within %d nm", (int)settingsGet().radiusNm);
      drawMessage("Clear skies", detail);
    }
  } else {
    const Flight& f = s->flights[0];
    Brand b = brandFor(f);
    drawAircraft(f, b);
    drawIdentity(f, b);
    drawRouteBlock(f, b);
    const char* type = f.type == Lookup::Known && *f.typeName ? f.typeName : "";
    bool hasRoute = f.route == Lookup::Known && *f.origin && *f.dest;
    // No route (private flights, mostly): the airframe takes the headline slot.
    if (*type && hasRoute) drawFitted(COL_X, 180, &SerifReg18, TEXT, type, COL_W);
    else if (*type) drawFitted(COL_X, 108, &SerifSemi22, TEXT, type, COL_W);
    c->drawFastHLine(COL_X, 202, COL_W, DIVIDER);
    drawStats(f, b);
    drawOthers(*s);
  }

  displayPush(c->getBuffer());
}

// ---------------------------------------------------------------- setup screen

static int16_t qrX, qrY, qrScale;

static void drawQr(esp_qrcode_handle_t q) {
  int n = esp_qrcode_get_size(q);
  for (int y = 0; y < n; y++)
    for (int x = 0; x < n; x++)
      if (esp_qrcode_get_module(q, x, y)) c->fillRect(qrX + x * qrScale, qrY + y * qrScale, qrScale, qrScale, 0x0000);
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
  c->fillScreen(BG);

  if (st.timeValid) {
    char t[12];
    int h = st.now.tm_hour % 12;
    snprintf(t, sizeof t, "%d:%02d", h ? h : 12, st.now.tm_min);
    drawRight(RIGHT, 30, &Mono16, MUTED, t);
  }

  // QR code on a white tile. Version 3-4 (29-33 modules) for this payload, plus a quiet zone.
  constexpr int16_t tile = 236, tileX = MARGIN, tileY = 42;
  c->fillRoundRect(tileX, tileY, tile, tile, 10, 0xFFFF);
  char payload[128];
  wifiQrText(n.apSsid, n.apPass, payload, sizeof payload);
  esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
  cfg.max_qrcode_version = 6;
  cfg.display_func = [](esp_qrcode_handle_t q) {
    int modules = esp_qrcode_get_size(q);
    qrScale = (tile - 24) / modules;  // >= 12 px quiet zone each side
    int16_t size = modules * qrScale;
    qrX = tileX + (tile - size) / 2;
    qrY = tileY + (tile - size) / 2;
    drawQr(q);
  };
  esp_qrcode_generate(&cfg, payload);

  constexpr int16_t x = tileX + tile + 22, w = RIGHT - x;
  drawText(x, 76, &SerifSemi36, TEXT, "Set up");
  drawText(x, 110, &SerifSemi36, TEXT, "Wi-Fi");
  if (n.joining) {
    drawFitted(x, 140, &SerifReg18, TEXT, "Trying your network...", w);
  } else if (n.apClients > 0) {
    drawText(x, 140, &SerifReg18, TEXT, "Phone connected.");
    drawText(x, 160, &SerifReg18, TEXT, "Finish on your phone.");
  } else {
    drawText(x, 140, &SerifReg18, TEXT, "Scan the code with");
    drawText(x, 160, &SerifReg18, TEXT, "your phone's camera,");
    drawText(x, 180, &SerifReg18, TEXT, "then pick your Wi-Fi.");
  }

  // Manual fallback: the password gets its own larger line so it's easy to copy.
  drawText(x, 216, &Mono12, MUTED, "OR JOIN BY HAND");
  drawFitted(x, 238, &Mono16, TEXT, n.apSsid, w);
  drawText(x, 260, &Mono12, MUTED, "PASSWORD");
  drawFitted(x, 282, &Mono16, TEXT, n.apPass, w);

  if (n.message[0]) drawFitted(MARGIN, 306, &SerifReg18, ACCENT, n.message, CONTENT_W);

  displayPush(c->getBuffer());
}
