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
#include "ground.h"
#include "logos.h"
#include "net.h"
#include "night.h"
#include "portal.h"
#include "prof.h"
#include "seen.h"
#include "settings.h"
#include "sim.h"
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
static uint32_t lastSettingsVersion = 0;
static int lastBrightness = -1;
static uint32_t nextFrameMs, frames, frameMsTotal, frameMsMax, framesSlow;  // slow: 150 ms or more
static uint32_t nextStatusMs = 0;
// The user button: hold 1 s for the settings QR, 3 s for the setup hotspot,
// 10 s for factory reset. While held, a screen says what letting go will do.
enum class Overlay : uint8_t { None, Hold, SettingsLink };
static Overlay overlay = Overlay::None;
static uint32_t overlayUntilMs;   // SettingsLink timeout
static uint32_t buttonDownMs = 0;
static uint32_t nextHoldFrameMs;

static NightLook look{255, 0, false};

static UiStatus readStatus() {
  UiStatus st{};
  st.wifi = netInfo().mode == NetMode::Online;
  st.nowMs = millis();
  time_t t = time(nullptr);
  st.timeValid = t > 1700000000;  // NTP has synced
  if (st.timeValid) localtime_r(&t, &st.now);
  st.warmth = look.warmth;
  Settings cfg = settingsGet();
  st.clock24 = cfg.clock24;
  st.units = cfg.units;
  st.sunKnown = st.timeValid;
  if (st.sunKnown) sunPosition(t, cfg.lat, cfg.lon, st.sunElevDeg, st.sunAzDeg);
  st.cloudCover = weatherCloudCover();
  GroundStatus g = groundStatus();
  st.groundLoading = g.loading;
  st.groundHave = g.have;
  st.groundWant = g.want;
  simApplyStatus(st);  // serial debug: another time, sun or weather
  return st;
}

// Sun-following backlight and palette; quiet hours lift for a worth-a-look flight.
static void updateNight(const UiStatus& st) {
  if (!st.timeValid) return;  // stay at day settings until the clock is known
  Settings cfg = settingsGet();
  bool wake = haveSnap && snap.count && snap.flights[0].notable != Notable::None;
  look = nightLook(simTime(), st.now, cfg, wake);
  flightsSetQuiet(look.quiet);
  seenFlush(look.quiet);
  if (look.brightness != lastBrightness) {
    displaySetBrightness(look.brightness);
    lastBrightness = look.brightness;
  }
}

// Returns true when the screen should go back to normal (overlay closed).
static bool handleButton(uint32_t now, const UiStatus& st) {
  bool down = digitalRead(PIN_RESET_BUTTON) == LOW;
  if (down) {
    if (!buttonDownMs) buttonDownMs = now;
    uint32_t held = now - buttonDownMs;
    if (held > FACTORY_RESET_HOLD_MS) {
      Serial.println("factory reset");
      settingsFactoryReset();
      delay(200);
      ESP.restart();
    }
    if (held >= 300 && (int32_t)(now - nextHoldFrameMs) >= 0) {  // ignore taps and bounce
      overlay = Overlay::Hold;
      nextHoldFrameMs = now + 100;
      uiRenderHold(held, st);
    }
    return false;
  }
  if (!buttonDownMs) {
    if (overlay == Overlay::SettingsLink && (int32_t)(now - overlayUntilMs) >= 0) {
      overlay = Overlay::None;
      return true;
    }
    return false;
  }
  // Released.
  uint32_t held = now - buttonDownMs;
  buttonDownMs = 0;
  if (held < 50) return false;  // bounce
  NetMode mode = netInfo().mode;
  if (held >= HOLD_SETUP_MS) {
    overlay = Overlay::None;
    if (mode == NetMode::Setup) netCloseSetup();
    else netOpenSetup();
    return true;
  }
  if (held >= HOLD_SETTINGS_MS) {
    overlay = Overlay::SettingsLink;
    overlayUntilMs = now + SETTINGS_QR_MS;
    uiRenderSettingsLink(netInfo(), st);
    return false;
  }
  // A short press closes whatever the button opened.
  bool hadOverlay = overlay != Overlay::None;
  overlay = Overlay::None;
  if (mode == NetMode::Setup && netInfo().manual) netCloseSetup();
  return hadOverlay;
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("\nflight display %s starting\n", FW_VERSION);
  pinMode(PIN_RESET_BUTTON, PIN_RESET_BUTTON_MODE);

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
  simPoll();
  netLoop();
  portalLoop();

  bool redraw = false;
  bool wasNotable = haveSnap && snap.count && snap.flights[0].notable != Notable::None;
  if (flightsLatest(latest, snapSeq) && present(now)) redraw = true;
  // A held flight that never resolves still has to appear eventually.
  if (holdingSince && now - holdingSince > HOLD_MAX_MS && present(now)) redraw = true;
  if (netVersion() != lastNetVersion) {
    lastNetVersion = netVersion();
    redraw = true;
  }
  static uint32_t lastSim = 0;
  bool simChanged = simVersion() != lastSim;
  if (simChanged) {
    lastSim = simVersion();
    redraw = true;
  }
  UiStatus st = readStatus();
  // Downloading the ground: the panel redraws now and then so it fills in, and
  // the flights come back when it's done.
  static bool wasLoading;
  static uint32_t groundFullMs;
  if (st.groundLoading != wasLoading || (st.groundLoading && now - groundFullMs > 4000)) {
    wasLoading = st.groundLoading;
    groundFullMs = now;
    redraw = true;
  }
  int minute = st.timeValid ? st.now.tm_hour * 60 + st.now.tm_min : -1;
  bool isNotable = haveSnap && snap.count && snap.flights[0].notable != Notable::None;
  bool settingsChanged = settingsVersion() != lastSettingsVersion;
  lastSettingsVersion = settingsVersion();
  if (minute != lastMinute || isNotable != wasNotable || settingsChanged || simChanged) {
    lastMinute = minute;
    updateNight(st);
    st.warmth = look.warmth;
    redraw = true;  // clock, and the stale-data dot
  }

  Overlay before = overlay;
  if (handleButton(now, st)) redraw = true;
  if (before == Overlay::None && overlay != Overlay::None && lastBrightness < 80) {
    displaySetBrightness(80);  // the hold screen has to be readable during quiet hours
    lastBrightness = 80;
  } else if (before != Overlay::None && overlay == Overlay::None) {
    updateNight(st);  // back to the sun's level
  }

  // The flight task is alive and backing off in 1 s steps; silence while online means it's stuck.
  uint32_t beat = flightsHeartbeatMs();
  if (netInfo().mode == NetMode::Online && beat && (int32_t)(now - beat) > (int32_t)TASK_STALL_MS) {
    Serial.println("flight task stalled, restarting");
    delay(100);
    ESP.restart();
  }

  // Content changes push the whole screen; between them the clouds tick at
  // UI_FPS, pushing only the panel. The setup screen doesn't animate, and
  // nothing moves during quiet hours.
  NetInfo n = netInfo();
  if (overlay != Overlay::None) {
    // the hold screen / settings QR is up; the flight screen waits underneath
  } else if (n.mode == NetMode::Setup) {
    if (redraw) uiRenderSetup(n, st);
  } else if (redraw || (!look.quiet && (int32_t)(now - nextFrameMs) >= 0)) {
    static Snapshot simSnap;  // large: static, not on the loop stack
    const Snapshot* shown = st.groundLoading ? nullptr : simApplySnapshot(haveSnap ? &snap : nullptr, simSnap);
    // Ground and clouds step every SKY_STEP_MS: once a second on the SPI screen
    // (smoother-looking than ~7 fps of 1-2 px moves, and far cheaper), ~15 fps
    // on the RGB panel. The loading animation runs at UI_FPS.
    nextFrameMs = now + (shown ? SKY_STEP_MS : 1000 / UI_FPS);
    uint32_t t0 = millis();
    uiRender(shown, st, redraw);
    const uint32_t ms = millis() - t0;
    frameMsTotal += ms;
    if (ms > frameMsMax) frameMsMax = ms;
    if (ms >= 150) framesSlow++;
    frames++;
  }

  if ((int32_t)(now - nextStatusMs) >= 0) {
    nextStatusMs = now + 30000;
    Serial.printf("status: net %d rssi %d, heap %u (min %u, block %u), psram %u, stack free %u, flights %u, frame %u ms (max %u, %u of %u slow)\n",
                  (int)netInfo().mode, WiFi.RSSI(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
                  (unsigned)ESP.getMaxAllocHeap(),
                  (unsigned)ESP.getFreePsram(),
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr), haveSnap ? snap.count : 0,
                  frames ? (unsigned)(frameMsTotal / frames) : 0, (unsigned)frameMsMax, (unsigned)framesSlow,
                  (unsigned)frames);
    profPrint(frames);
#ifdef PROFILE
    groundProfPrint();
#endif
    frames = frameMsTotal = frameMsMax = framesSlow = 0;
  }

  delay(10);  // keep the web server responsive
}
