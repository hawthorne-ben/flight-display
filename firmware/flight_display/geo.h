// Great-circle helpers, degrees in, nautical miles out.
#pragma once
#include <math.h>

static constexpr float GEO_EARTH_NM = 3440.065f;

static inline float geoRad(double deg) { return (float)(deg * M_PI / 180.0); }

static inline float geoDistNm(float lat1, float lon1, float lat2, float lon2) {
  float p1 = geoRad(lat1), p2 = geoRad(lat2), dp = p2 - p1, dl = geoRad(lon2 - lon1);
  float a = sinf(dp / 2) * sinf(dp / 2) + cosf(p1) * cosf(p2) * sinf(dl / 2) * sinf(dl / 2);
  return 2 * GEO_EARTH_NM * asinf(fminf(1.0f, sqrtf(a)));
}
