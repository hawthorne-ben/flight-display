#include "night.h"

#include <math.h>

#include "config.h"

static float rad(float d) { return d * (float)M_PI / 180.0f; }
static float deg(float r) { return r * 180.0f / (float)M_PI; }

float sunElevationDeg(time_t utc, double lat, double lon) {
  double d = (utc - 946728000.0) / 86400.0;  // days since J2000.0 (2000-01-01 12:00 UTC)
  float g = rad(fmod(357.529 + 0.98560028 * d, 360.0));  // mean anomaly
  float q = fmod(280.459 + 0.98564736 * d, 360.0);       // mean longitude
  float L = rad(q + 1.915f * sinf(g) + 0.020f * sinf(2 * g));
  float e = rad(23.439f - 0.00000036f * (float)d);       // obliquity
  float ra = atan2f(cosf(e) * sinf(L), cosf(L));
  float dec = asinf(sinf(e) * sinf(L));
  double gmst = fmod(18.697374558 + 24.06570982441908 * d, 24.0);
  float ha = rad(fmod(gmst * 15.0 + lon, 360.0)) - ra;   // local hour angle
  float la = rad(lat);
  return deg(asinf(sinf(la) * sinf(dec) + cosf(la) * cosf(dec) * cosf(ha)));
}

static bool inQuietHours(int hour) {
  if (QUIET_START_HOUR == QUIET_END_HOUR) return false;
  return QUIET_START_HOUR > QUIET_END_HOUR ? (hour >= QUIET_START_HOUR || hour < QUIET_END_HOUR)
                                           : (hour >= QUIET_START_HOUR && hour < QUIET_END_HOUR);
}

NightLook nightLook(time_t utc, const struct tm& local, double lat, double lon, bool wake) {
  float el = sunElevationDeg(utc, lat, lon);
  // 0 = night, 1 = day, smoothstep across twilight.
  float t = (el - SUN_NIGHT_DEG) / (SUN_DAY_DEG - SUN_NIGHT_DEG);
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  t = t * t * (3 - 2 * t);
  NightLook n;
  // Geometric between the two levels: the eye hears brightness in ratios.
  n.brightness = (uint8_t)lroundf(BRIGHT_NIGHT * powf((float)BRIGHT_DAY / BRIGHT_NIGHT, t));
  n.warmth = NIGHT_WARMTH * (1 - t);
  n.quiet = inQuietHours(local.tm_hour) && !wake;
  if (n.quiet) n.brightness = BRIGHT_QUIET;
  return n;
}
