// Night behaviour (PRD 4.4): backlight and palette follow the sun at the
// configured location, plus optional quiet hours. Pure functions, no hardware.
#pragma once
#include <time.h>
#include <stdint.h>

// Sun elevation above the horizon in degrees (NOAA low-precision formulas, ~0.5 deg).
float sunElevationDeg(time_t utc, double lat, double lon);
// Elevation and azimuth (degrees clockwise from north) together.
void sunPosition(time_t utc, double lat, double lon, float& elevDeg, float& azDeg);

struct NightLook {
  uint8_t brightness;  // backlight 0-255
  float warmth;        // 0 = daytime palette, 1 = full warm shift
  bool quiet;          // quiet hours: hold the animation still
};

struct Settings;
// `local` is local time (for quiet hours); `wake` lifts quiet hours (something worth a look).
// Location, levels and quiet hours come from `cfg`.
NightLook nightLook(time_t utc, const struct tm& local, const Settings& cfg, bool wake);
