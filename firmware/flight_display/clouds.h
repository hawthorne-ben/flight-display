// Two cloud decks seen from above, drifting under the aircraft, drawn like the
// headlands-lamp fog: one tint per deck, density as a 4x4 ordered dither. The far
// deck is dimmer and slower than the near one, so they part and overlap with
// some depth.
#pragma once
#include <stdint.h>

struct CloudLook {
  uint16_t sky;                // clear sky behind both decks (painted, so no separate fill)
  uint16_t far, near;          // deck colours
  float farCover, nearCover;   // 0..1, how much of the sky each deck covers
};

// Advance the decks. driftDeg is where the clouds move to (0 = up), in px/s for
// the near deck. Call once per frame with millis(); keeps its own position so a
// change of direction doesn't jump.
void cloudsStep(uint32_t nowMs, float driftDeg, float pxPerSec);

// Draw into fb (stride fbW) over the rectangle x0,y0,w,h (w <= 256).
void cloudsDraw(uint16_t* fb, int16_t fbW, int16_t x0, int16_t y0, int16_t w, int16_t h, const CloudLook& look);
