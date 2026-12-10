// Top-down aircraft silhouettes, drawn as antialiased vector shapes so they can
// rotate to the aircraft's track and scale to any panel. One parametric airframe
// per family (narrowbody, widebody, quad, regional, rear-engine, turboprop, GA,
// helicopter), picked from the ICAO type designator.
#pragma once
#include <stdint.h>

enum class PlaneFamily : uint8_t {
  Narrowbody, Widebody, Quad, Regional, RearJet, Turboprop, LightProp, Helicopter
};

// What to draw for a type: its family's airframe, stretched to the real
// aircraft's proportions where the type is known (an A321 is longer and slimmer
// than an A319, a 757 longer still), and how big it is.
struct PlaneType {
  PlaneFamily family;
  float lengthM, spanM, widthM;  // real dimensions; helicopters: rotor diameter for both
  uint8_t enginesPerSide;        // 0 = the family's usual
};

// `speedKt` guesses when the type is missing or unknown (pass a negative to keep
// the old airliner default, e.g. when only classifying).
PlaneType planeType(const char* typeCode, int speedKt = -1);
PlaneFamily planeFamily(const char* typeCode);

// Relative size, 0.5 (Cessna) to 1.0 (777, 747, A380): log-compressed so a
// small plane still reads but a heavy clearly fills more of the ring.
float planeSizeFrac(const PlaneType& t);

struct PlaneStyle {
  uint16_t body;       // fuselage
  uint16_t wing;       // wings and tailplane, a shade darker than the body
  uint16_t detail;     // engine nacelles, flap lines, rotor disc
  uint16_t dark;       // intakes, cockpit windows
  uint16_t highlight;  // light along the spine, suggests a round fuselage
  uint16_t shadow;     // drop shadow, usually the panel background darkened
  uint16_t fin;        // vertical fin (airline colour)
  // Light. sunX/sunY: screen direction toward the sun (unit, y down); sunElevDeg
  // sets the drop shadow's length and the modelling; day 0..1 fades both out at
  // night, when the navigation lights come on instead.
  float sunX = 0, sunY = -1, sunElevDeg = 35, day = 1;
  // Draw the drop shadow just under the plane (on a cloud deck). Off when the
  // caller places a ground shadow itself (drawPlaneFootprint).
  bool castShadow = true;
};

// Draw into an RGB565 framebuffer of w x h, centred on (cx, cy). `size` is the
// larger of length and wingspan in pixels (scale by planeSizeFrac first for true relative size); trackDeg 0 = nose up, clockwise.
// With `alpha` (w x h, cleared to 0, fb cleared to black) it renders a sprite:
// fb holds premultiplied colour and alpha the coverage, for spriteComposite().
void drawPlane(uint16_t* fb, int16_t w, int16_t h, float cx, float cy, float size, float trackDeg,
               const PlaneType& type, const PlaneStyle& style, uint8_t* alpha = nullptr);

// The plane's outline as coverage only (alpha, w x h, cleared to 0), softened by
// `blurPx`, for a shadow cast on the ground far from the plane. `scratch` is a
// w x h RGB565 buffer it may scribble on. False for helicopters (no outline).
bool drawPlaneFootprint(uint8_t* alpha, uint16_t* scratch, int16_t w, int16_t h, float size, float trackDeg,
                        const PlaneType& type, float blurPx);

// Darken dst by a coverage mask (from drawPlaneFootprint), at up to `opacity`,
// toward `tint`, centred at cx,cy; clipped to clipW x clipH.
void shadowComposite(uint16_t* dst, int16_t dstW, int16_t clipW, int16_t clipH, int16_t cx, int16_t cy,
                     const uint8_t* alpha, int16_t w, int16_t h, uint16_t tint, uint8_t opacity);

// Paste a sprite from drawPlane(..., alpha) at x,y into dst (stride dstW), clipped to clipW x clipH.
// `spans`, if given, holds each row's first and last+1 covered column (2 per row), so the
// empty parts of the square are skipped.
void spriteComposite(uint16_t* dst, int16_t dstW, int16_t clipW, int16_t clipH, int16_t x, int16_t y,
                     const uint16_t* spr, const uint8_t* alpha, int16_t w, int16_t h,
                     const int16_t* spans = nullptr);

// Alpha-blend one RGB565 pixel; a is 0-255.
static inline uint16_t blend565(uint16_t dst, uint16_t src, uint8_t a) {
  if (a == 0) return dst;
  if (a == 255) return src;
  uint32_t r = ((src >> 11) * a + (dst >> 11) * (255 - a)) / 255;
  uint32_t g = (((src >> 5) & 63) * a + ((dst >> 5) & 63) * (255 - a)) / 255;
  uint32_t b = ((src & 31) * a + (dst & 31) * (255 - a)) / 255;
  return (r << 11) | (g << 5) | b;
}
