// Is this the plane you can hear right now? Pure maths, so it can be tested off the board.
//
// An arrival crosses the overhead circle in about 20 s and the feed is polled every 15 s, so waiting for
// a plane to be inside it would show most of them late. Its track is carried forward instead.
#pragma once
#include <math.h>

#include "config.h"

// Seconds until the plane is closest to home (negative: already past), or NAN if
// its path misses the overhead circle. `ageS` is how old the position is.
static inline float overheadIn(float distNm, float bearingDeg, float trackDeg, float speedKt, float ageS) {
  float a = (trackDeg - bearingDeg - 180) * (float)M_PI / 180;  // 0 = heading straight for home
  float nmPerS = speedKt / 3600;
  float ahead = distNm * cosf(a) - nmPerS * ageS, aside = fabsf(distNm * sinf(a));
  if (aside > OVERHEAD_NM) return NAN;
  if (ahead * ahead + aside * aside <= OVERHEAD_NM * OVERHEAD_NM && speedKt < 60) return 0;  // hovering or circling slowly
  return speedKt < 1 ? NAN : ahead / nmPerS;
}

static inline bool overheadNow(float inS, float leadS) { return !isnan(inS) && inS <= leadS && inS >= -OVERHEAD_AFTER_S; }

// Of two that are overhead, whether `b` should take over from `a`, which is on
// screen: the nearer in time, by enough that parallel arrivals don't flicker.
static inline bool overheadBeats(float b, float a) { return fabsf(b) + OVERHEAD_SWITCH_S < fabsf(a); }
