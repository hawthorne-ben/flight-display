// Draws whole frames into an off-screen RGB565 canvas (PSRAM) and pushes them
// through display.h, so nothing here knows which panel is attached.
#pragma once
#include <time.h>

#include "flights.h"
#include "net.h"

struct UiStatus {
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
  int8_t cloudCover;
  // Ground imagery download for a new home (ground.h GroundStatus): while it runs
  // the column shows its progress instead of flights.
  bool groundLoading;
  int groundHave, groundWant;
};

bool uiBegin();
// snap == nullptr means no poll has completed yet. Call at up to UI_FPS for the
// clouds; `full` pushes the whole screen (content changed), otherwise only the
// animated regions go to the panel.
void uiRender(const Snapshot* snap, const UiStatus& st, bool full);
// Setup-hotspot screen: Wi-Fi QR code, manual join details, and net status line.
void uiRenderSetup(const NetInfo& n, const UiStatus& st);
// QR code for the settings page (http://<ip>/), shown after a 1 s button hold.
void uiRenderSettingsLink(const NetInfo& n, const UiStatus& st);
// While the button is held: what letting go now will do, and progress toward
// setup and factory reset.
void uiRenderHold(uint32_t heldMs, const UiStatus& st);

