#include "planes.h"

#include <math.h>
#include <string.h>

// ---------------------------------------------------------------- type -> family

static bool startsWith(const char* s, const char* p) { return !strncmp(s, p, strlen(p)); }

static bool anyPrefix(const char* t, const char* const* list) {
  for (; *list; list++)
    if (startsWith(t, *list)) return true;
  return false;
}

PlaneFamily planeFamily(const char* t) {
  if (!t || !*t) return PlaneFamily::Narrowbody;
  // Order matters: bizjets before the Cessna singles (C25A vs C172), H25B before helicopters.
  static const char* const quad[] = {"B74", "A34", "A38", "IL96", "B52", "K35", nullptr};
  static const char* const wide[] = {"B76", "B77", "B78", "A30", "A310", "A33", "A35", "MD11", "DC10",
                                     "KC46", nullptr};
  static const char* const rear[] = {"CRJ", "E135", "E145", "E45X", "MD8", "MD9", "B712", "DC9", "F100",
                                     "GLF", "GLEX", "GL5T", "GL7T", "C25", "C5", "C6", "C7", "LJ", "CL3",
                                     "CL6", "FA", "E50P", "E55P", "PC24", "HDJT", "PRM1", "H25", nullptr};
  static const char* const regional[] = {"E17", "E19", "E29", "E75", "BCS", "A22", "RJ", "B46", nullptr};
  static const char* const turboprop[] = {"DH8", "AT4", "AT7", "SF34", "B190", "D328", "J41", "DHC6", nullptr};
  static const char* const heli[] = {"EC", "R22", "R44", "R66", "AS3", "AS5", "AS6", "B06", "B407", "B429",
                                     "B412", "S76", "S92", "A109", "A119", "A139", "A169", "H60", "UH",
                                     "H125", "H130", "H135", "H145", "MD50", "MD52", "MD60", nullptr};
  static const char* const light[] = {"C1", "C2", "C3", "C4", "P28", "PA", "SR2", "BE", "M20", "DA4", "DA2",
                                      "RV", "PC12", "TBM", "C208", "KODI", "G36", "AA5", nullptr};
  if (anyPrefix(t, quad) || !strcmp(t, "C17")) return PlaneFamily::Quad;  // C17 exactly, not C172
  if (anyPrefix(t, wide)) return PlaneFamily::Widebody;
  if (anyPrefix(t, rear)) return PlaneFamily::RearJet;
  if (anyPrefix(t, regional)) return PlaneFamily::Regional;
  if (anyPrefix(t, turboprop)) return PlaneFamily::Turboprop;
  if (anyPrefix(t, heli)) return PlaneFamily::Helicopter;
  if (anyPrefix(t, light)) return PlaneFamily::LightProp;
  return PlaneFamily::Narrowbody;
}

// ---------------------------------------------------------------- airframes
// Model space: y runs 0 (nose) to 1 (tail), x is lateral, both in fuselage lengths.

struct Airframe {
  float span;                                    // half wingspan
  float fuse;                                    // half fuselage width
  float wingY, rootChord, tipChord, sweep;       // sweep = tip LE y - root LE y
  float tailY, tailRoot, tailTip, tailSpan, tailSweep;
  uint8_t engines;                               // per side, under the wing
  float engPos[2];                               // fraction of half span
  float engLen, engW;
  bool rearEngines, props, noseProp;
  float propR;
};

// Real proportions, rounded: A320, 787, 747, E175, CRJ900/G650, Q400, C172.
static const Airframe kNarrow = {.475f, .053f, .36f, .17f, .045f, .17f, .82f, .10f, .04f, .17f, .08f,
                                 1, {.34f, 0}, .10f, .045f, false, false, false, 0};
static const Airframe kWide = {.46f, .045f, .35f, .16f, .035f, .19f, .84f, .09f, .035f, .16f, .08f,
                               1, {.32f, 0}, .10f, .055f, false, false, false, 0};
static const Airframe kQuad = {.45f, .05f, .33f, .17f, .035f, .20f, .84f, .09f, .035f, .16f, .08f,
                               2, {.40f, .68f}, .08f, .04f, false, false, false, 0};
static const Airframe kRegional = {.41f, .048f, .38f, .16f, .05f, .13f, .82f, .11f, .05f, .17f, .09f,
                                   1, {.32f, 0}, .10f, .05f, false, false, false, 0};
static const Airframe kRear = {.40f, .042f, .44f, .15f, .045f, .11f, .88f, .08f, .04f, .15f, .06f,
                               0, {0, 0}, .13f, .042f, true, false, false, 0};
static const Airframe kTurboprop = {.435f, .045f, .38f, .10f, .055f, .01f, .86f, .08f, .05f, .15f, .03f,
                                    1, {.30f, 0}, .17f, .045f, false, true, false, .065f};
static const Airframe kLight = {.66f, .07f, .30f, .18f, .15f, 0, .85f, .12f, .09f, .20f, .02f,
                                0, {0, 0}, 0, 0, false, false, true, .11f};

static const Airframe& airframe(PlaneFamily f) {
  switch (f) {
    case PlaneFamily::Widebody: return kWide;
    case PlaneFamily::Quad: return kQuad;
    case PlaneFamily::Regional: return kRegional;
    case PlaneFamily::RearJet: return kRear;
    case PlaneFamily::Turboprop: return kTurboprop;
    case PlaneFamily::LightProp: return kLight;
    default: return kNarrow;
  }
}

// ---------------------------------------------------------------- polygons

static constexpr int MAX_PTS = 32, MAX_POLYS = 16;

struct Poly {
  float x[MAX_PTS], y[MAX_PTS];
  uint8_t n;
};

struct Shape {
  Poly p[MAX_POLYS];
  uint8_t n;
  Poly& add() {
    Poly& q = p[n < MAX_POLYS - 1 ? n++ : n];
    q.n = 0;
    return q;
  }
};

static void pt(Poly& p, float x, float y) {
  if (p.n < MAX_PTS) {
    p.x[p.n] = x;
    p.y[p.n] = y;
    p.n++;
  }
}

static void rect(Shape& s, float cx, float y0, float halfW, float len) {
  Poly& p = s.add();
  pt(p, cx - halfW, y0);
  pt(p, cx + halfW, y0);
  pt(p, cx + halfW, y0 + len);
  pt(p, cx - halfW, y0 + len);
}

// Wing or tailplane: both sides as one polygon through the centreline.
static void wing(Shape& s, float y, float root, float tip, float span, float sweep) {
  Poly& p = s.add();
  pt(p, 0, y);
  pt(p, span, y + sweep);
  pt(p, span, y + sweep + tip);
  pt(p, 0, y + root);
  pt(p, -span, y + sweep + tip);
  pt(p, -span, y + sweep);
}

// Fuselage as a half profile mirrored. Profile is (y, fraction of width).
static void fuselage(Shape& s, float halfW, float noseBluntness) {
  static const float prof[][2] = {{0, 0},      {.008f, .38f}, {.025f, .68f}, {.05f, .88f}, {.09f, 1},
                                  {.68f, 1},   {.80f, .82f},  {.90f, .55f},  {.97f, .3f},  {1, .18f}};
  constexpr int N = sizeof prof / sizeof prof[0];
  Poly& p = s.add();
  for (int i = 0; i < N; i++) pt(p, halfW * fmaxf(prof[i][1], i ? noseBluntness : 0), prof[i][0]);
  for (int i = N - 1; i >= 0; i--) pt(p, -halfW * fmaxf(prof[i][1], i ? noseBluntness : 0), prof[i][0]);
}

static void ellipse(Shape& s, float cx, float cy, float rx, float ry, int n = 24) {
  Poly& p = s.add();
  for (int i = 0; i < n; i++) {
    float a = i * 2 * (float)M_PI / n;
    pt(p, cx + rx * cosf(a), cy + ry * sinf(a));
  }
}

static float wingLE(const Airframe& a, float x) { return a.wingY + a.sweep * fabsf(x) / a.span; }

// ---------------------------------------------------------------- rasteriser
// Union of polygons with 4x4 supersampling: each sub-scanline marks covered
// sub-pixels (OR across polygons), so overlapping parts don't double up.

struct Xf {
  float cx, cy, scale, c, s, pivotY;
};

static void toScreen(const Xf& t, float mx, float my, float& sx, float& sy) {
  float x = mx * t.scale, y = (my - t.pivotY) * t.scale;
  sx = t.cx + x * t.c - y * t.s;
  sy = t.cy + x * t.s + y * t.c;
}

static uint8_t* gAlpha;  // sprite mode: coverage buffer alongside fb (see drawPlane)

static void fill(uint16_t* fb, int16_t w, int16_t h, const Xf& t, const Shape& shape, uint16_t color,
                 uint8_t opacity = 255) {
  static float sx[MAX_POLYS][MAX_PTS], sy[MAX_POLYS][MAX_PTS];
  float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
  for (int k = 0; k < shape.n; k++)
    for (int i = 0; i < shape.p[k].n; i++) {
      toScreen(t, shape.p[k].x[i], shape.p[k].y[i], sx[k][i], sy[k][i]);
      minX = fminf(minX, sx[k][i]);
      maxX = fmaxf(maxX, sx[k][i]);
      minY = fminf(minY, sy[k][i]);
      maxY = fmaxf(maxY, sy[k][i]);
    }
  int x0 = (int)fmaxf(0, floorf(minX)), x1 = (int)fminf(w - 1, ceilf(maxX));
  int y0 = (int)fmaxf(0, floorf(minY)), y1 = (int)fminf(h - 1, ceilf(maxY));
  if (x1 < x0 || y1 < y0) return;
  constexpr int SS = 4, MAXW = 400;
  if (x1 - x0 + 1 > MAXW) x1 = x0 + MAXW - 1;
  static uint8_t sub[MAXW * SS], cov[MAXW];
  const int span = x1 - x0 + 1;

  for (int py = y0; py <= y1; py++) {
    memset(cov, 0, span);
    for (int ss = 0; ss < SS; ss++) {
      float yy = py + (ss + 0.5f) / SS;
      memset(sub, 0, span * SS);
      for (int k = 0; k < shape.n; k++) {
        const int n = shape.p[k].n;
        float xs[MAX_PTS];
        int m = 0;
        for (int i = 0, j = n - 1; i < n; j = i++) {
          float ya = sy[k][j], yb = sy[k][i];
          if ((ya <= yy) == (yb <= yy)) continue;
          xs[m++] = sx[k][j] + (yy - ya) / (yb - ya) * (sx[k][i] - sx[k][j]);
        }
        for (int a = 1; a < m; a++)  // insertion sort, m is tiny
          for (int b = a; b > 0 && xs[b - 1] > xs[b]; b--) {
            float tmp = xs[b];
            xs[b] = xs[b - 1];
            xs[b - 1] = tmp;
          }
        for (int a = 0; a + 1 < m; a += 2) {
          int from = (int)ceilf((xs[a] - x0) * SS - 0.5f), to = (int)floorf((xs[a + 1] - x0) * SS - 0.5f);
          if (from < 0) from = 0;
          if (to >= span * SS) to = span * SS - 1;
          for (int q = from; q <= to; q++) sub[q] = 1;
        }
      }
      for (int q = 0; q < span * SS; q++) cov[q / SS] += sub[q];
    }
    uint16_t* row = fb + py * w + x0;
    uint8_t* arow = gAlpha ? gAlpha + py * w + x0 : nullptr;
    for (int q = 0; q < span; q++) {
      if (!cov[q]) continue;
      uint8_t a = (uint8_t)(cov[q] * opacity / (SS * SS));
      row[q] = blend565(row[q], color, a);  // over black this is premultiplied colour
      if (arow) arow[q] = a + arow[q] * (255 - a) / 255;
    }
  }
}

// ---------------------------------------------------------------- drawing

// ~4 KB, so one static scratch shape rather than several on the stack: Arduino's
// loop task has 8 KB, and overflowing it corrupts the heap next to it.
static Shape scratch;

static void drawHelicopter(uint16_t* fb, int16_t w, int16_t h, const Xf& t, const PlaneStyle& st) {
  Shape& s = scratch;
  s.n = 0;
  ellipse(s, 0, .5f, .46f, .46f, MAX_PTS);  // rotor disc, faint
  fill(fb, w, h, t, s, st.detail, 45);
  s.n = 0;
  ellipse(s, 0, .3f, .1f, .2f);  // cabin
  rect(s, 0, .45f, .022f, .5f);  // tail boom
  rect(s, 0, .9f, .09f, .03f);   // stabiliser
  fill(fb, w, h, t, s, st.body);
  s.n = 0;
  for (int i = 0; i < 2; i++) {  // two blades through the hub, 45 degrees off the boom
    Poly& p = s.add();
    float a = (float)M_PI / 4 + i * (float)M_PI / 2, dx = cosf(a), dy = sinf(a), r = .46f, wd = .012f;
    pt(p, -dx * r - dy * wd, .5f - dy * r + dx * wd);
    pt(p, dx * r - dy * wd, .5f + dy * r + dx * wd);
    pt(p, dx * r + dy * wd, .5f + dy * r - dx * wd);
    pt(p, -dx * r + dy * wd, .5f - dy * r - dx * wd);
  }
  fill(fb, w, h, t, s, st.body, 200);
}

// How much of the nacelle sits ahead of the leading edge. Jet pods hang well
// forward on pylons; turboprop nacelles are mostly over the wing.
static float engAhead(const Airframe& af) { return af.props ? 0.45f : 0.75f; }
// True-to-scale pods vanish at ~130 px, so jets get slightly fat ones.
static float engHalfW(const Airframe& af) { return af.engW * (af.props ? 0.5f : 0.62f); }

// Nacelle as a capsule-ish octagon, front at y0.
static void nacelle(Shape& s, float cx, float y0, float halfW, float len) {
  Poly& p = s.add();
  float r = halfW * 0.6f;
  pt(p, cx - r, y0);
  pt(p, cx + r, y0);
  pt(p, cx + halfW, y0 + r);
  pt(p, cx + halfW, y0 + len - r);
  pt(p, cx + r * 0.6f, y0 + len);
  pt(p, cx - r * 0.6f, y0 + len);
  pt(p, cx - halfW, y0 + len - r);
  pt(p, cx - halfW, y0 + r);
}

static void engines(Shape& s, const Airframe& af, bool intakesOnly) {
  for (int side = -1; side <= 1; side += 2) {
    for (int i = 0; i < af.engines; i++) {
      float x = side * af.engPos[i] * af.span, y0 = wingLE(af, x) - af.engLen * engAhead(af);
      if (intakesOnly) rect(s, x, y0, engHalfW(af) * 0.7f, af.engLen * 0.14f);
      else nacelle(s, x, y0, engHalfW(af), af.engLen);
    }
    if (af.rearEngines) {
      float x = side * (af.fuse + af.engW * 0.6f);
      if (intakesOnly) rect(s, x, .66f, af.engW * 0.32f, af.engLen * 0.1f);
      else nacelle(s, x, .66f, af.engW / 2, af.engLen);
    }
  }
}

// Flap hinge line, root to ~70% span, at 70% chord.
static void flapLines(Shape& s, const Airframe& af) {
  float x0 = af.fuse, x1 = af.span * 0.7f, w = .0045f;
  auto chordAt = [&](float x) { return af.rootChord + (af.tipChord - af.rootChord) * x / af.span; };
  for (int side = -1; side <= 1; side += 2) {
    Poly& p = s.add();
    float ya = wingLE(af, x0) + chordAt(x0) * 0.7f, yb = wingLE(af, x1) + chordAt(x1) * 0.7f;
    pt(p, side * x0, ya);
    pt(p, side * x1, yb);
    pt(p, side * x1, yb + w);
    pt(p, side * x0, ya + w);
  }
}

// Vertical fin from above: a tapered blade on the centreline, thickest about
// two-thirds back, drawn wider than life so the airline colour reads. `side`
// -1/+1 gives one half, so the lit and shaded halves can differ.
static void finHalf(Shape& s, const Airframe& af, int side) {
  Poly& p = s.add();
  float y0 = af.tailY - .08f, w = af.fuse * 0.42f * side;
  pt(p, 0, y0);
  pt(p, w * 0.7f, y0 + .06f);
  pt(p, w, y0 + .15f);
  pt(p, w * 0.45f, 1.0f);
  pt(p, 0, 1.0f);
}

static uint16_t shade565(uint16_t c, uint8_t keep) { return blend565(0, c, keep); }

void spriteComposite(uint16_t* dst, int16_t dstW, int16_t clipW, int16_t clipH, int16_t x, int16_t y,
                     const uint16_t* spr, const uint8_t* alpha, int16_t w, int16_t h) {
  for (int16_t r = 0; r < h; r++) {
    int16_t dy = y + r;
    if (dy < 0 || dy >= clipH) continue;
    for (int16_t c = 0; c < w; c++) {
      int16_t dx = x + c;
      uint8_t a = alpha[r * w + c];
      if (!a || dx < 0 || dx >= clipW) continue;
      uint16_t& d = dst[dy * dstW + dx];
      uint16_t s = spr[r * w + c];
      if (a == 255) {
        d = s;
        continue;
      }
      uint16_t under = blend565(d, 0, a);  // dst * (1 - a)
      uint16_t rr = (under >> 11) + (s >> 11), gg = ((under >> 5) & 63) + ((s >> 5) & 63),
               bb = (under & 31) + (s & 31);
      d = ((rr > 31 ? 31 : rr) << 11) | ((gg > 63 ? 63 : gg) << 5) | (bb > 31 ? 31 : bb);
    }
  }
}

void drawPlane(uint16_t* fb, int16_t w, int16_t h, float cx, float cy, float size, float trackDeg,
               PlaneFamily fam, const PlaneStyle& st, uint8_t* alpha) {
  struct Reset { ~Reset() { gAlpha = nullptr; } } reset;
  gAlpha = alpha;
  float a = trackDeg * (float)M_PI / 180.0f;
  Xf t{cx, cy, 0, cosf(a), sinf(a), 0.5f};

  if (fam == PlaneFamily::Helicopter) {
    t.scale = size;  // 1.0 = rotor diameter-ish
    drawHelicopter(fb, w, h, t, st);
    return;
  }

  const Airframe& af = airframe(fam);
  t.scale = size / fmaxf(1.0f, 2 * af.span);
  t.pivotY = 0.5f;
  const bool light = fam == PlaneFamily::LightProp;
  Shape& s = scratch;

  // Shadow: the whole footprint, offset down-right as if lit from the upper left.
  Xf sh = t;
  sh.cx += size * 0.035f;
  sh.cy += size * 0.05f;
  s.n = 0;
  fuselage(s, af.fuse, light ? .5f : 0);
  wing(s, af.wingY, af.rootChord, af.tipChord, af.span, af.sweep);
  wing(s, af.tailY, af.tailRoot, af.tailTip, af.tailSpan, af.tailSweep);
  engines(s, af, false);
  fill(fb, w, h, sh, s, st.shadow, 150);

  // Underwing engines first, so the wing covers all but the intake end.
  if (af.engines && !af.props) {
    s.n = 0;
    engines(s, af, false);
    fill(fb, w, h, t, s, st.detail);
    s.n = 0;
    engines(s, af, true);
    fill(fb, w, h, t, s, st.dark);
  }

  // Turboprops and light singles here are high-wing: the wing (and the
  // nacelles on it) cover the fuselage. Jets are low-wing: the reverse.
  const bool highWing = af.props || light;
  auto drawWings = [&]() {
    s.n = 0;
    wing(s, af.wingY, af.rootChord, af.tipChord, af.span, af.sweep);
    if (!highWing) wing(s, af.tailY, af.tailRoot, af.tailTip, af.tailSpan, af.tailSweep);
    fill(fb, w, h, t, s, st.wing);
    if (!light) {
      s.n = 0;
      flapLines(s, af);
      fill(fb, w, h, t, s, st.detail, 170);
    }
    if (af.props) {
      s.n = 0;
      engines(s, af, false);
      fill(fb, w, h, t, s, st.detail);
    }
  };
  auto drawFuselage = [&]() {
    s.n = 0;
    fuselage(s, af.fuse, light ? .5f : 0);
    fill(fb, w, h, t, s, st.body);
    s.n = 0;  // spine highlight
    rect(s, 0, .07f, af.fuse * 0.3f, .7f);
    fill(fb, w, h, t, s, st.highlight, 110);
  };
  if (highWing) {
    s.n = 0;  // low-set tailplane still goes under the fuselage
    wing(s, af.tailY, af.tailRoot, af.tailTip, af.tailSpan, af.tailSweep);
    fill(fb, w, h, t, s, st.wing);
    drawFuselage();
    drawWings();
  } else {
    drawWings();
    drawFuselage();
  }

  if (af.rearEngines) {  // beside the fuselage, under the T-tail
    s.n = 0;
    engines(s, af, false);
    fill(fb, w, h, t, s, st.detail);
    s.n = 0;
    engines(s, af, true);
    fill(fb, w, h, t, s, st.dark);
    s.n = 0;
    wing(s, af.tailY, af.tailRoot, af.tailTip, af.tailSpan, af.tailSweep);
    fill(fb, w, h, t, s, st.wing);
  }

  // Cockpit windows: a shallow chevron just behind the nose.
  if (!light) {
    s.n = 0;
    Poly& p = s.add();
    float fw = af.fuse, y = .045f;
    pt(p, -fw * .7f, y + .012f);
    pt(p, 0, y);
    pt(p, fw * .7f, y + .012f);
    pt(p, fw * .7f, y + .022f);
    pt(p, 0, y + .01f);
    pt(p, -fw * .7f, y + .022f);
    fill(fb, w, h, t, s, st.dark, 220);
  }

  s.n = 0;  // propellers, edge-on
  if (af.props)
    for (int side = -1; side <= 1; side += 2) {
      float x = side * af.engPos[0] * af.span;
      rect(s, x, wingLE(af, x) - af.engLen * engAhead(af) - .012f, af.propR, .008f);
    }
  if (af.noseProp) rect(s, 0, -.012f, af.propR, .008f);
  if (s.n) fill(fb, w, h, t, s, st.dark, 180);

  // Fin, lit from the upper left like the shadow: the half facing away is darker.
  float lightX = -t.s - t.c;  // screen-space "which side faces the light" for the fin's +x half
  s.n = 0;
  finHalf(s, af, -1);
  fill(fb, w, h, t, s, lightX > 0 ? shade565(st.fin, 150) : st.fin);
  s.n = 0;
  finHalf(s, af, 1);
  fill(fb, w, h, t, s, lightX > 0 ? st.fin : shade565(st.fin, 150));
}
