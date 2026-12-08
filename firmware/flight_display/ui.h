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
};

bool uiBegin();
// snap == nullptr means no poll has completed yet. Call at up to UI_FPS for the
// clouds; `full` pushes the whole screen (content changed), otherwise only the
// animated regions go to the panel.
void uiRender(const Snapshot* snap, const UiStatus& st, bool full);
// Setup-hotspot screen: Wi-Fi QR code, manual join details, and net status line.
void uiRenderSetup(const NetInfo& n, const UiStatus& st);

