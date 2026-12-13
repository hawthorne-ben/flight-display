// Serial debug mode: pretend it's another time, weather, altitude, or that a
// plane is overhead, at the configured location. Type `sim help` at 115200.
// Nothing is saved; a reboot clears it.
#pragma once
#include <time.h>

#include "flights.h"
#include "touch.h"
#include "ui.h"

// Read and act on any serial input. Call from loop().
void simPoll();
// Bumps whenever the simulation changes, so the screen redraws.
uint32_t simVersion();
// A swipe typed at the console, if one is waiting.
bool simTouchNext(TouchEvent& e);
// The time to use: simulated if set, else real.
time_t simTime();
// Override what the UI sees: sun, clouds, clock.
void simApplyStatus(UiStatus& st);
// The snapshot to draw: `real` with overrides applied (altitude, a fake plane
// overhead), copied into `out`. Returns `real` untouched when nothing applies.
const Snapshot* simApplySnapshot(const Snapshot* real, Snapshot& out);
