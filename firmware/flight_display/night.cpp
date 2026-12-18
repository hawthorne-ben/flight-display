#include "night.h"

#include <math.h>

#include "config.h"
#include "settings.h"

static float rad(float d) { return d * (float)M_PI / 180.0f; }
static float deg(float r) { return r * 180.0f / (float)M_PI; }

void sunPosition(time_t utc, double lat, double lon, float& elevDeg, float& azDeg) {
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
  elevDeg = deg(asinf(sinf(la) * sinf(dec) + cosf(la) * cosf(dec) * cosf(ha)));
  float az = deg(atan2f(-sinf(ha), tanf(dec) * cosf(la) - sinf(la) * cosf(ha)));
  azDeg = az < 0 ? az + 360 : az;
}

float moonPhaseDeg(time_t utc) {
  const double d = (utc - 946728000.0) / 86400.0;  // days since J2000.0
  const float e = fmod(297.850 + 12.19074912 * d, 360.0);       // mean elongation
  const float D = rad(e), M = rad(fmod(357.529 + 0.98560028 * d, 360.0));  // and the sun's mean anomaly
  const float Mm = rad(fmod(134.963 + 13.06499295 * d, 360.0));            // and the moon's
  const float p = e + 6.289f * sinf(Mm) + 1.274f * sinf(2 * D - Mm) + 0.658f * sinf(2 * D) + 0.214f * sinf(2 * Mm) -
                  2.101f * sinf(M) - 0.114f * sinf(2 * Mm - 2 * D);
  return fmodf(p + 720, 360);
}

float sunElevationDeg(time_t utc, double lat, double lon) {
  float el, az;
  sunPosition(utc, lat, lon, el, az);
  return el;
}

static bool inQuietHours(const Settings& c, int hour) {
  if (c.quietMode == QUIET_OFF || c.quietStart == c.quietEnd) return false;
  return c.quietStart > c.quietEnd ? (hour >= c.quietStart || hour < c.quietEnd)
                                   : (hour >= c.quietStart && hour < c.quietEnd);
}

static float pct(uint8_t p, uint8_t lo) { return 255.0f * (p < lo ? lo : p > 100 ? 100 : p) / 100.0f; }

NightLook nightLook(time_t utc, const struct tm& local, const Settings& cfg, bool wake) {
  float el = sunElevationDeg(utc, cfg.lat, cfg.lon);
  // 0 = night, 1 = day, smoothstep across twilight.
  float t = (el - SUN_NIGHT_DEG) / (SUN_DAY_DEG - SUN_NIGHT_DEG);
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  t = t * t * (3 - 2 * t);
  NightLook n;
  // Geometric between the two levels: the eye hears brightness in ratios.
  float day = pct(cfg.brightDay, 5), night = fminf(pct(cfg.brightNight, 1), day);
  n.brightness = (uint8_t)lroundf(night * powf(day / night, t));
  n.warmth = NIGHT_WARMTH * (1 - t);
  n.quiet = inQuietHours(cfg, local.tm_hour) && !wake;
  if (n.quiet) n.brightness = cfg.quietMode == QUIET_DARK ? 0 : BRIGHT_QUIET;
  return n;
}
