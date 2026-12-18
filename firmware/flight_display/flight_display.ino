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
#include "health.h"
#include "ota.h"
#include "history.h"
#include "logbook.h"
#include "logos.h"
#include "net.h"
#include "night.h"
#include "portal.h"
#include "prof.h"
#include "seen.h"
#include "settings.h"
#include "sim.h"
#include "touch.h"
#include "scene.h"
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
enum class Overlay : uint8_t { None, Hold, SettingsLink, Stats };
static Overlay overlay = Overlay::None;
static uint32_t overlayUntilMs;   // SettingsLink timeout
static uint32_t buttonDownMs = 0;
static uint32_t nextHoldFrameMs;

static NightLook look{255, 0, false};

// Touch history: swipe left for earlier flights, right for later; the button
// (or a minute untouched) goes back to live.
static constexpr uint32_t HISTORY_IDLE_MS = 60000;
static uint32_t histId;        // entry shown (0 = live); ids survive new entries
static uint32_t histTouchMs;
static int8_t slideDir;
static uint32_t lastTouchMs;   // any gesture: shows the settings gear for a while
static constexpr uint32_t GEAR_IN_MS = 200, GEAR_SHOW_MS = 8000, GEAR_OUT_MS = 400;

static Stats* stats;  // one per range, in PSRAM; tallied when the stats page opens
static bool statsLogged;
static uint8_t statRange = STAT_WEEK, statView = VIEW_RECENT;

static void drawStatsPage(float tabAt, float rangeAt, const UiStatus& st) {
  StatsPage p{};
  p.stats = stats, p.view = statView, p.range = statRange, p.tabAt = tabAt, p.rangeAt = rangeAt, p.haveLog = statsLogged;
  for (int i = 0; i < STAT_RECENT; i++) p.recent[i] = historyAt(i);
  uiRenderStats(p, st);
}

static void openStats(uint32_t now, const UiStatus& st) {
  if (!stats) stats = (Stats*)ps_calloc(STAT_RANGES, sizeof(Stats));
  if (!stats) return;
  statsLogged = logbookStats(time(nullptr), stats);
  overlay = Overlay::Stats;
  overlayUntilMs = now + SETTINGS_QR_MS;
  drawStatsPage(statView, statRange, st);
}

// Go to a tab and range: the new list at once, the highlight sliding to it.
static void switchStats(uint8_t view, uint8_t range, const UiStatus& st) {
  const float tab0 = statView, range0 = statRange;
  statView = view, statRange = range;
  const uint32_t t0 = millis();
  for (;;) {
    float k = (millis() - t0) / 180.0f;
    if (k >= 1) break;
    k = 1 - (1 - k) * (1 - k);
    drawStatsPage(tab0 + (view - tab0) * k, range0 + (range - range0) * k, st);
  }
  drawStatsPage(view, range, st);
}

static uint8_t gearAlpha(uint32_t now) {
  if (!lastTouchMs) return 0;
  const uint32_t t = now - lastTouchMs;
  if (t < GEAR_IN_MS) return t * 255 / GEAR_IN_MS;
  if (t < GEAR_SHOW_MS) return 255;
  if (t < GEAR_SHOW_MS + GEAR_OUT_MS) return 255 - (t - GEAR_SHOW_MS) * 255 / GEAR_OUT_MS;
  return 0;
}        // pending slide: +1 back in time (enters from the left), -1 forward

static void noteShown() {
  time_t t = time(nullptr);
  if (haveSnap && snap.count && t > 1700000000) historyNote(snap.flights[0], t);
}

// Returns true when what's on screen changed.
static bool handleTouch(uint32_t now, const UiStatus& st) {
  bool changed = false;
#if HISTORY_DEMO
  static bool seeded;
  if (!seeded && time(nullptr) > 1700000000) {
    seeded = true, changed = true;
    historySeedDemo(time(nullptr));
  }
#endif
  int pos = histId ? historyFind(histId) : -1;
  if (histId && (pos < 0 || now - histTouchMs > HISTORY_IDLE_MS)) pos = -1, changed = true, slideDir = -1;
  TouchEvent e;
  while (touchNext(e) || simTouchNext(e)) {
    if (netInfo().mode == NetMode::Setup) continue;
    if (overlay == Overlay::SettingsLink) {  // a tap closes it, or starts Wi-Fi setup
      if (e.gesture != Gesture::Tap) continue;
      overlay = Overlay::None;
      if (uiWifiButtonHit(e.x, e.y)) netOpenSetup();
      lastTouchMs = 0;
      changed = true;
      continue;
    }
    if (overlay == Overlay::Stats) {  // tabs, the time switch, a recent flight to open; anywhere else, back
      const bool tap = e.gesture == Gesture::Tap;
      int v = tap                                ? uiStatsViewHit(e.x, e.y)
              : e.gesture == Gesture::SwipeLeft  ? (statView + 1 < STAT_VIEWS ? statView + 1 : statView)
              : e.gesture == Gesture::SwipeRight ? (statView ? statView - 1 : 0)
                                                 : -1;
      const int r = tap ? uiStatsRangeHit(statView, e.x, e.y) : -1;
      if (v >= 0 || r >= 0) {
        const uint8_t view = v >= 0 ? v : statView, range = r >= 0 ? r : statRange;
        if (view != statView || range != statRange) switchStats(view, range, st);
        overlayUntilMs = millis() + SETTINGS_QR_MS;
        continue;
      }
      if (!tap) continue;
      const int row = statView == VIEW_RECENT ? uiStatsRowHit(e.x, e.y) : -1;
      if (row >= 0 && row < historyCount()) {  // that flight, as if swiped back to; the one overhead now is just live
        const bool live = !row && haveSnap && snap.count && !strcmp(historyAt(0)->f.hex, snap.flights[0].hex);
        pos = live ? -1 : row;
        histTouchMs = now;
      }
      overlay = Overlay::None;
      lastTouchMs = 0;
      changed = true;
      continue;
    }
    if (overlay != Overlay::None) continue;
    // The icons only take a tap once they're showing: the first touch reveals them.
    if (e.gesture == Gesture::Tap && gearAlpha(now) && uiListHit(e.x, e.y)) {
      openStats(now, st);
      continue;
    }
    if (e.gesture == Gesture::Tap && gearAlpha(now) && uiGearHit(e.x, e.y)) {
      overlay = Overlay::SettingsLink;
      overlayUntilMs = now + SETTINGS_QR_MS;
      uiRenderSettingsLink(netInfo(), st);
      continue;
    }
    lastTouchMs = now ? now : 1;
    if (e.gesture == Gesture::Tap && uiPlaneTap(e.x, e.y, now)) continue;
    // Entry 0 is usually the flight on screen now: start past it.
    int first = historyCount() && haveSnap && snap.count && !strcmp(historyAt(0)->f.hex, snap.flights[0].hex);
    int was = pos;
    // Pulling the screen in from the left (a rightward swipe) goes back in time.
    if (e.gesture == Gesture::SwipeRight) {
      if (pos + 1 < historyCount()) pos = pos < 0 ? (first < historyCount() ? first : -1) : pos + 1;
    } else if (e.gesture == Gesture::SwipeLeft) {
      if (pos >= 0) pos = pos - 1 < first ? -1 : pos - 1;
    } else if (e.gesture == Gesture::Tap && pos >= 0 && uiLiveButtonHit(e.x, e.y)) {
      pos = -1;
    } else if (e.gesture == Gesture::Tap && pos < 0 && historyCount() && uiJustMissedHit(e.x, e.y)) {
      pos = 0;
    }
    histTouchMs = now;
    if (pos != was) slideDir = pos > was ? 1 : -1;  // -1 is live, so higher is older
    changed |= pos != was;
  }
  histId = pos >= 0 ? historyAt(pos)->id : 0;
  return changed;
}

static UiStatus readStatus() {
  UiStatus st{};
  static NetInfo net;
  net = netInfo();
  st.wifi = net.mode == NetMode::Online;
  st.joining = net.trying;
  st.nowMs = millis();
  time_t t = time(nullptr);
  st.timeValid = t > 1700000000;  // NTP has synced
  if (st.timeValid) localtime_r(&t, &st.now);
  st.warmth = look.warmth;
  Settings cfg = settingsGet();
  st.clock24 = cfg.clock24;
  st.units = cfg.units;
  st.sunKnown = st.timeValid;
  if (st.timeValid) st.moonDeg = moonPhaseDeg(t);
  if (st.sunKnown) sunPosition(t, cfg.lat, cfg.lon, st.sunElevDeg, st.sunAzDeg);
  st.cloudCover = weatherCloudCover();
  GroundStatus g = groundStatus();
  st.groundLoading = g.loading && !SKY_SCENE;
  st.groundHave = g.have;
  st.groundWant = g.want;
  simApplyStatus(st);  // serial debug: another time, sun or weather
  // Nothing on screen but something went by: offer it.
  if (haveSnap && snap.ok && !snap.count && historyCount()) st.justMissed = &historyAt(0)->f;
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
    if ((overlay == Overlay::SettingsLink || overlay == Overlay::Stats) && (int32_t)(now - overlayUntilMs) >= 0) {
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
  healthBegin();
  otaBegin();  // did the last update roll back? and log this boot
  if (!displayBegin()) Serial.println("display: unexpected size, check board.h rotation");
  if (!uiBegin()) {
    while (true) delay(1000);  // nothing useful to do without a framebuffer
  }

  logosBegin();
  sceneBegin();
  logbookBegin();  // after the scene mounts the SD card: past flights come back
  netBegin();
  portalBegin();
  // SNTP starts from the flight task once online (see startClock in flights.cpp).
  setenv("TZ", settingsGet().tz, 1);
  tzset();
  flightsBegin();
  touchBegin();
  enableLoopWDT();  // a hung loop() resets the board (and rolls back an unconfirmed update)
}

void loop() {
  uint32_t now = millis();
  simPoll();
  netLoop();
  portalLoop();
  otaLoop(now);
  logbookLoop(time(nullptr));
#ifdef OTA_TEST_HANG  // test builds only: a broken release that hangs before it can confirm
  if (now > 6000) for (;;) {}
#endif

  bool redraw = false;
  bool wasNotable = haveSnap && snap.count && snap.flights[0].notable != Notable::None;
  if (flightsLatest(latest, snapSeq) && present(now)) redraw = true, noteShown();
  // A held flight that never resolves still has to appear eventually.
  if (holdingSince && now - holdingSince > HOLD_MAX_MS && present(now)) redraw = true, noteShown();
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
  if (handleTouch(now, st)) redraw = true;
  st.gearAlpha = gearAlpha(now);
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
  OtaStatus ota = otaStatus();
  static uint32_t otaShownMs;
  if (ota.phase == OtaPhase::Downloading || ota.phase == OtaPhase::Rebooting) {
    if (now - otaShownMs > 400) {  // the flight screen waits; progress a few times a second
      otaShownMs = now;
      uiRenderUpdating(ota.version, ota.pct, st);
    }
  } else if (overlay != Overlay::None) {
    // the hold screen / settings QR is up; the flight screen waits underneath
  } else if (n.mode == NetMode::Setup) {
    if (redraw) uiRenderSetup(n, st);
  } else if (redraw || (!look.quiet && (int32_t)(now - nextFrameMs) >= 0)) {
    static Snapshot simSnap;  // large: static, not on the loop stack
    const Snapshot* shown = st.groundLoading ? nullptr : simApplySnapshot(haveSnap ? &snap : nullptr, simSnap);
    // A past flight: on its own, as it was at its closest, under that time's sky.
    UiStatus past = st;
    if (const PastFlight* p = histId ? historyAt(historyFind(histId)) : nullptr) {
      memset(&simSnap, 0, sizeof simSnap);
      simSnap.flights[0] = p->f;
      simSnap.flights[0].posMs = now;
      simSnap.count = 1;
      simSnap.totalInRange = 1;
      simSnap.ok = true;
      simSnap.updatedMs = now;
      shown = &simSnap;

      past.history = true;
      localtime_r(&p->at, &past.now);
      Settings cfg = settingsGet();
      past.sunKnown = true;
      past.moonDeg = moonPhaseDeg(p->at);
      sunPosition(p->at, cfg.lat, cfg.lon, past.sunElevDeg, past.sunAzDeg);
    }
    const UiStatus& shownSt = shown == &simSnap && histId ? past : st;
    // Ground and clouds step every SKY_STEP_MS: once a second on the SPI screen
    // (smoother-looking than ~7 fps of 1-2 px moves, and far cheaper), ~15 fps
    // on the RGB panel. The loading animation runs at UI_FPS.
    nextFrameMs = now + (shown ? SKY_STEP_MS : 1000 / UI_FPS);
    uint32_t t0 = millis();
    if (slideDir && redraw) uiSlide(shown, shownSt, slideDir);
    else uiRender(shown, shownSt, redraw);
    slideDir = 0;
    const uint32_t ms = millis() - t0;
    frameMsTotal += ms;
    if (ms > frameMsMax) frameMsMax = ms;
    if (ms >= 150) framesSlow++;
    frames++;
  }

  if ((int32_t)(now - nextStatusMs) >= 0) {
#ifdef PROFILE
    nextStatusMs = now + 10000;
#else
    nextStatusMs = now + 30000;
#endif
    Serial.printf("status: net %d rssi %d, heap %u (min %u, block %u), psram %u, stack free %u, flights %u, frame %u ms (max %u, %u of %u slow)\n",
                  (int)netInfo().mode, WiFi.RSSI(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
                  (unsigned)ESP.getMaxAllocHeap(),
                  (unsigned)ESP.getFreePsram(),
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr), haveSnap ? snap.count : 0,
                  frames ? (unsigned)(frameMsTotal / frames) : 0, (unsigned)frameMsMax, (unsigned)framesSlow,
                  (unsigned)frames);
    profPrint(frames);
#ifdef PROFILE
    char ts[96];
    touchStats(ts, sizeof ts);
    if (*ts) Serial.printf("touch: %s\n", ts);
    groundProfPrint();
#endif
    frames = frameMsTotal = frameMsMax = framesSlow = 0;
  }

  delay(10);  // keep the web server responsive
}
