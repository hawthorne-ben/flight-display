// Frame-stage timing: wrap a stage in PROF_BEGIN(n) / PROF_END(n) and the status
// line prints the average per stage. Compiled out unless PROFILE is defined.
#pragma once
#include <stdint.h>

enum ProfStage : uint8_t {
  PROF_PLACE,       // ground position for this frame
  PROF_CLOUDSTEP,   // cloud deck motion
  PROF_GROUNDBLK,   // new ground blocks (satellite sampling + grade)
  PROF_CLOUDBLK,    // new cloud blocks (noise)
  PROF_COMPOSITE,   // per-pixel blend of ground, shadow, cloud, vignette, dither
  PROF_AIRCRAFT,    // plane sprite, shadow, glow
  PROF_PUSH,        // hand the frame to the display (swap, or copy on SPI boards)
  PROF_HALF_MAIN,   // composite: this core's half
  PROF_HALF_HELPER, // composite: the other core's half
  PROF_N
};

#if defined(PROFILE) && defined(ARDUINO_ARCH_ESP32)
#include <esp_timer.h>
extern uint32_t profUs[PROF_N];
extern uint32_t profCount[PROF_N];
extern uint32_t profMaxUs[PROF_N];
#define PROF_BEGIN(n) int64_t _prof_##n = esp_timer_get_time()
#define PROF_END(n)                                                   \
  do {                                                                \
    const uint32_t _d = (uint32_t)(esp_timer_get_time() - _prof_##n); \
    profUs[n] += _d;                                                  \
    if (_d > profMaxUs[n]) profMaxUs[n] = _d;                         \
    profCount[n]++;                                                   \
  } while (0)
void profPrint(uint32_t frames);  // average ms per frame for each stage, then resets
#else
#define PROF_BEGIN(n) (void)0
#define PROF_END(n) (void)0
static inline void profPrint(uint32_t) {}
#endif
