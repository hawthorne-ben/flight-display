// Draws whole frames into an off-screen RGB565 canvas (PSRAM) and pushes them
// through display.h, so nothing here knows which panel is attached.
#pragma once
#include <time.h>

#include "flights.h"
#include "logbook.h"
#include "net.h"

struct UiStatus {
  const char* joining;  // the network it's connecting to, null or empty if unknown
  bool wifi;
  bool timeValid;
  struct tm now;     // local time, valid when timeValid
  uint32_t nowMs;
  float warmth;      // 0 = day palette, 1 = full night warm shift
  bool clock24;      // settings page preferences
  uint8_t units;     // UNITS_* from settings.h
  // The sky behind the plane: sun position (when the clock and location are
  // known) and cloud cover from the weather, 0-100 or -1 if unknown.
  bool sunKnown;
  float sunElevDeg, sunAzDeg;
  float moonDeg;        // its phase, when timeValid: 0 new, 90 first quarter, 180 full (night.h)
  int8_t cloudCover;
  // Ground imagery download for a new home (ground.h GroundStatus): while it runs
  // the column shows its progress instead of flights.
  bool groundLoading;
  int groundHave, groundWant;
  // Showing a past flight (touch history): `now` and the sun are from when it
  // passed, and a button offers the way back to live.
  bool history;
  // Nothing nearby but a flight went by earlier: offered as "Just missed ..." (card UI).
  const Flight* justMissed;
  // Settings gear in the card's corner: 0 hidden, 255 fully shown (fades with touches).
  uint8_t gearAlpha;
};

bool uiBegin();
// snap == nullptr means no poll has completed yet. Call at up to UI_FPS for the
// clouds; `full` pushes the whole screen (content changed), otherwise only the
// animated regions go to the panel.
void uiRender(const Snapshot* snap, const UiStatus& st, bool full);
// Like uiRender(full), but slides the new screen in over the old one: from the
// left (dir +1, going back in time) or the right (dir -1). Blocks ~0.3 s.
void uiSlide(const Snapshot* snap, const UiStatus& st, int8_t dir);
// A tap at (x, y): if it's on the plane, the plane flies off past the camera,
// then a few seconds later flies back in from the distance. True if it took the tap.
bool uiPlaneTap(int16_t x, int16_t y, uint32_t nowMs);
// True if (x, y) is on the card's settings gear (while it's showing).
bool uiGearHit(int16_t x, int16_t y);
// ...and on the stats list icon beside it.
bool uiListHit(int16_t x, int16_t y);
// The stats page: four tabs, all the same list. Recent: the last flights shown here.
constexpr int STAT_RECENT = 5;
struct StatsPage {
  const Stats* stats;                     // STAT_RANGES of them
  const PastFlight* recent[STAT_RECENT];  // newest first, null past the end
  uint8_t view, range;
  float tabAt, rangeAt;                   // where the two highlights sit; fractional while they slide
  bool haveLog;                           // false: no SD card to keep a log on
};
void uiRenderStats(const StatsPage& p, const UiStatus& st);
// The tab (StatView) under (x, y), or -1.
int uiStatsViewHit(int16_t x, int16_t y);
// The range under (x, y) on the time switch, or -1. Only where the view has one.
int uiStatsRangeHit(uint8_t view, int16_t x, int16_t y);
// The list row under (x, y), or -1.
int uiStatsRowHit(int16_t x, int16_t y);
// True if (x, y) is on the settings screen's "Change Wi-Fi" button.
bool uiWifiButtonHit(int16_t x, int16_t y);
// True if (x, y) is on the "back to live" button shown with a past flight.
bool uiLiveButtonHit(int16_t x, int16_t y);
// True if (x, y) is on the "Just missed" button of the nothing-nearby card.
bool uiJustMissedHit(int16_t x, int16_t y);
// Setup-hotspot screen: Wi-Fi QR code, manual join details, and net status line.
void uiRenderSetup(const NetInfo& n, const UiStatus& st);
// QR code for the settings page (http://<ip>/), shown after a 1 s button hold.
void uiRenderSettingsLink(const NetInfo& n, const UiStatus& st);
// While the button is held: what letting go now will do, and progress toward
// setup and factory reset.
void uiRenderHold(uint32_t heldMs, const UiStatus& st);
// Installing an update: version and progress.
void uiRenderUpdating(const char* version, uint8_t pct, const UiStatus& st);

