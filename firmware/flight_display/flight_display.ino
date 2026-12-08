// Ambient overhead-flight display.
//
// A background task (flights.cpp) polls adsb.lol for aircraft near the configured
// location and looks up routes and airframes on adsbdb.com. loop() runs the Wi-Fi state
// machine (net.cpp) and the device's web page (portal.cpp), and redraws when there's
// a new snapshot, the minute changes, or the network state changes.
//
// Board/screen selection: board.h. Wi-Fi and location: set on the device's web page
// (stored in NVS); secrets.h, if present, only seeds them on first boot.

#include <WiFi.h>

#include "board.h"
#include "config.h"
#include "display.h"
#include "flights.h"
#include "logos.h"
#include "net.h"
#include "portal.h"
#include "settings.h"
#include "ui.h"

static Snapshot snap;      // what's on screen
static Snapshot latest;    // newest from the flight task
static uint32_t snapSeq = 0;
static bool haveSnap = false;
static uint32_t holdingSince = 0;  // millis() when a new lead flight started waiting for details

static bool detailsReady(const Flight& f) { return f.route != Lookup::Pending && f.type != Lookup::Pending; }

// Decide what to show from a new snapshot. A new closest flight only takes over
// once its route and airframe are looked up, so the screen doesn't show a bare
// callsign and then jump; until then the previous one stays (with fresh
// position if it's still in range). Gives up waiting after HOLD_MAX_MS.
// Returns true if what's on screen changed.
static bool present(uint32_t now) {
  bool newLead = latest.count && !(haveSnap && snap.count && !strcmp(snap.flights[0].hex, latest.flights[0].hex));
  if (!newLead || detailsReady(latest.flights[0]) || latest.count == 0) {
    snap = latest;
    haveSnap = true;
    holdingSince = 0;
    return true;
  }
  if (!holdingSince) holdingSince = now;
  if (now - holdingSince > HOLD_MAX_MS) {
    snap = latest;
    haveSnap = true;
    holdingSince = 0;
    return true;
  }
  if (!haveSnap || !snap.count) return false;  // loader / nothing nearby stays until it's ready
  // Keep the current lead on top, with its new position if it's still listed.
  Snapshot next = latest;
  uint8_t i = 0;
  while (i < next.count && strcmp(next.flights[i].hex, snap.flights[0].hex)) i++;
  if (i < next.count) {  // still listed: move it to the top, the newcomer drops to second
    Flight t = next.flights[0];
    next.flights[0] = next.flights[i];
    next.flights[i] = t;
  } else {  // gone from range: keep showing its last position until the newcomer is ready
    next.flights[0] = snap.flights[0];
  }
  snap = next;
  return true;
}

static int lastMinute = -1;
static uint32_t lastNetVersion = 0;
static int lastBrightness = -1;
static uint32_t nextFrameMs, frames, frameMsTotal;
static uint32_t nextStatusMs = 0;
static uint32_t buttonDownMs = 0;

static UiStatus readStatus() {
  UiStatus st{};
  st.wifi = netInfo().mode == NetMode::Online;
  st.nowMs = millis();
  time_t t = time(nullptr);
  st.timeValid = t > 1700000000;  // NTP has synced
  if (st.timeValid) localtime_r(&t, &st.now);
  return st;
}

static void updateBrightness(const UiStatus& st) {
  int level = BRIGHT_DAY;
  if (st.timeValid) {
    int h = st.now.tm_hour;
    bool night = NIGHT_START_HOUR > NIGHT_END_HOUR ? (h >= NIGHT_START_HOUR || h < NIGHT_END_HOUR)
                                                   : (h >= NIGHT_START_HOUR && h < NIGHT_END_HOUR);
    if (night) level = BRIGHT_NIGHT;
  }
  if (level != lastBrightness) {
    displaySetBrightness(level);
    lastBrightness = level;
  }
}

// Hold the button for FACTORY_RESET_HOLD_MS to forget Wi-Fi and settings.
static void checkFactoryReset(uint32_t now) {
  if (digitalRead(PIN_RESET_BUTTON) == LOW) {
    if (!buttonDownMs) buttonDownMs = now;
    else if (now - buttonDownMs > FACTORY_RESET_HOLD_MS) {
      Serial.println("factory reset");
      settingsFactoryReset();
      delay(200);
      ESP.restart();
    }
  } else {
    buttonDownMs = 0;
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("\nflight display %s starting\n", FW_VERSION);
  pinMode(PIN_RESET_BUTTON, INPUT);  // the board has its own pull-up

  settingsLoad();
  if (!displayBegin()) Serial.println("display: unexpected size, check board.h rotation");
  if (!uiBegin()) {
    while (true) delay(1000);  // nothing useful to do without a framebuffer
  }

  logosBegin();
  netBegin();
  portalBegin();
  // SNTP starts from the flight task once online (see startClock in flights.cpp).
  setenv("TZ", settingsGet().tz, 1);
  tzset();
  flightsBegin();
}

void loop() {
  uint32_t now = millis();
  netLoop();
  portalLoop();
  checkFactoryReset(now);

  bool redraw = false;
  if (flightsLatest(latest, snapSeq) && present(now)) redraw = true;
  // A held flight that never resolves still has to appear eventually.
  if (holdingSince && now - holdingSince > HOLD_MAX_MS && present(now)) redraw = true;
  if (netVersion() != lastNetVersion) {
    lastNetVersion = netVersion();
    redraw = true;
  }
  UiStatus st = readStatus();
  int minute = st.timeValid ? st.now.tm_hour * 60 + st.now.tm_min : -1;
  if (minute != lastMinute) {
    lastMinute = minute;
    updateBrightness(st);
    redraw = true;  // clock, and the stale-data dot
  }

  // Content changes push the whole screen; between them the clouds tick at
  // UI_FPS, pushing only the panel. The setup screen doesn't animate.
  NetInfo n = netInfo();
  if (n.mode == NetMode::Setup) {
    if (redraw) uiRenderSetup(n, st);
  } else if (redraw || (int32_t)(now - nextFrameMs) >= 0) {
    nextFrameMs = now + 1000 / UI_FPS;
    uint32_t t0 = millis();
    uiRender(haveSnap ? &snap : nullptr, st, redraw);
    frameMsTotal += millis() - t0;
    frames++;
  }

  if ((int32_t)(now - nextStatusMs) >= 0) {
    nextStatusMs = now + 30000;
    Serial.printf("status: net %d rssi %d, heap %u (min %u), psram %u, stack free %u, flights %u, frame %u ms\n",
                  (int)netInfo().mode, WiFi.RSSI(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
                  (unsigned)ESP.getFreePsram(),
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr), haveSnap ? snap.count : 0,
                  frames ? (unsigned)(frameMsTotal / frames) : 0);
    frames = frameMsTotal = 0;
  }

  delay(10);  // keep the web server responsive
}
