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

static Snapshot snap;
static uint32_t snapSeq = 0;
static bool haveSnap = false;

static int lastMinute = -1;
static uint32_t lastNetVersion = 0;
static int lastBrightness = -1;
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
  if (flightsLatest(snap, snapSeq)) {
    haveSnap = true;
    redraw = true;
  }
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

  if (redraw) {
    NetInfo n = netInfo();
    if (n.mode == NetMode::Setup) uiRenderSetup(n, st);
    else uiRender(haveSnap ? &snap : nullptr, st);
  }

  if ((int32_t)(now - nextStatusMs) >= 0) {
    nextStatusMs = now + 30000;
    Serial.printf("status: net %d rssi %d, heap %u, psram %u, stack free %u, flights %u\n", (int)netInfo().mode,
                  WiFi.RSSI(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram(),
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr), haveSnap ? snap.count : 0);
  }

  delay(10);  // keep the web server responsive
}
