// The view below the aircraft: a cloud deck lit by the real sun over hazy ground
// (water, forest, town), with cloud shadows by day and town lights by night.
// Cloud cover comes from the weather (clear, broken or overcast); sun elevation
// and azimuth set the palette, relief and shadow direction.
#pragma once
#include <stdint.h>

struct SkyLook {
  float cover;       // 0..1 cloud cover
  float sunElevDeg;  // above the horizon; negative at night
  float sunAzDeg;    // clockwise from north (screen up)
};

// 0 at night, 1 in daylight, smooth through civil twilight.
float skyDayness(float sunElevDeg);

// Advance the cloud deck. driftDeg is where it moves to (0 = up), in px/s.
// Call once per frame.
void cloudsStep(uint32_t nowMs, float driftDeg, float pxPerSec);

// Place the ground: the scaled layer px (ground.h, times `scale`) at the
// screen's top-left corner.
// The UI moves it with the plane's real position, so the ground is what's
// actually below it.
// `scale` is screen px per layer px: above 1 zooms in (low altitude), below 1
// shows more ground (high). It changes in steps; each step redraws the ground.
void cloudsSetGround(double originX, double originY, float scale = 1);

// Draw into fb (stride fbW) over the rectangle x0,y0,w,h.
// `warmth` (0..1) is the night tint: green eased down slightly, blue more.
void cloudsDraw(uint16_t* fb, int16_t fbW, int16_t x0, int16_t y0, int16_t w, int16_t h, const SkyLook& look,
                float warmth);
