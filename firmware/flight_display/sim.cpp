#include "sim.h"
#include "ota.h"

#include <Arduino.h>
#include <math.h>
#include <string.h>

#include "night.h"
#include "ground.h"
#include "scene.h"
#include "settings.h"

namespace {
struct Sim {
  int cover = -1;         // 0..100, -1 = real weather
  bool timeSet = false;   // simulated clock: base + (millis - setMs)
  time_t base = 0;
  uint32_t setMs = 0;
  bool sunSet = false;    // fixed sun, overrides the clock's sun
  float el = 0, az = 0;
  int32_t alt = -1;       // altitude of the shown plane, -1 = real
  bool plane = false;     // a made-up plane crossing over home
  uint32_t planeMs = 0;
  float track = 160;
  bool placeSet = false;  // somewhere other than home
  float lat = 0, lon = 0;
  char place[16] = "";
  bool overSet = false;  // the fake plane crosses this point (tiles stay put)
  float overLat = 0, overLon = 0;
} sim;

// Where the sim is: a chosen place, else home.
void where(float& lat, float& lon) {
  if (sim.placeSet) {
    lat = sim.lat;
    lon = sim.lon;
  } else {
    Settings cfg = settingsGet();
    lat = cfg.lat;
    lon = cfg.lon;
  }
}
uint32_t version = 1;
int8_t swipe;  // a pretend swipe waiting: 1 right (back in time), -1 left
char buf[96];
uint8_t len = 0;

const char* HELP =
    "sim commands (nothing is saved; reboot clears):\n"
    "  sim                     show what's simulated\n"
    "  sim off                 back to real everything\n"
    "  sim swipe right|left    as if swiped: earlier or later flights\n"
    "  sim sprites             check every plane on the SD card against the index\n"
    "  sim cover <0-100>       cloud cover %%, or 'sim cover real'\n"
    "  sim time <HH:MM>        today at that local time (sun and clock follow)\n"
    "  sim time <YYYY-MM-DD> <HH:MM>   a date too, e.g. 2026-06-21 13:00\n"
    "  sim time real\n"
    "  sim sun <elev> <az>     pin the sun (degrees), or 'sim sun real'\n"
    "  sim alt <ft>            altitude of the shown plane, or 'sim alt real'\n"
    "  sim plane on|off        a 737 crossing over home (track: 'sim plane on 90')\n"
    "  sim over <lat> <lon>    the fake plane crosses there instead (tiles stay)\n"
    "  sim over home\n"
    "  sim at sf | <lat> <lon> | home   move the sim (plane, sun, satellite tiles;\n"
    "                          new tiles take ~2 min, home's come back after)\n"
    "  presets: sim winter-noon | summer-noon | summer-evening | sunset |\n"
    "           overcast-day | partly-day | clear-night | overcast-night\n";

time_t localTime(int y, int mo, int d, int h, int mi) {
  struct tm tm {};
  tm.tm_year = y - 1900;
  tm.tm_mon = mo - 1;
  tm.tm_mday = d;
  tm.tm_hour = h;
  tm.tm_min = mi;
  tm.tm_isdst = -1;
  return mktime(&tm);  // TZ is the device's own
}

void setTime(time_t t) {
  sim.timeSet = true;
  sim.base = t;
  sim.setMs = millis();
  sim.sunSet = false;
}

// Today (real date) at h:m local.
bool today(int h, int mi) {
  time_t now = time(nullptr);
  if (now < 1700000000) {
    Serial.println("sim: clock not set yet; give a date: sim time 2026-06-21 13:00");
    return false;
  }
  struct tm tm;
  localtime_r(&now, &tm);
  setTime(localTime(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, h, mi));
  return true;
}

void preset(int mo, int d, int h, int mi, int cover, bool plane = true) {
  time_t now = time(nullptr);
  int y = 2026;
  if (now > 1700000000) {
    struct tm tm;
    localtime_r(&now, &tm);
    y = tm.tm_year + 1900;
  }
  setTime(localTime(y, mo, d, h, mi));
  sim.cover = cover;
  if (plane && !sim.plane) {
    sim.plane = true;
    sim.planeMs = millis();
  }
}

void show() {
  Serial.print("sim: ");
  bool any = false;
  if (sim.timeSet) {
    time_t t = simTime();
    struct tm tm;
    localtime_r(&t, &tm);
    Serial.printf("time %04d-%02d-%02d %02d:%02d  ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                  tm.tm_min);
    any = true;
  }
  float el, az, la, lo;
  where(la, lo);
  if (sim.sunSet) el = sim.el, az = sim.az;
  else sunPosition(simTime(), la, lo, el, az);
  if (sim.timeSet || sim.sunSet) {
    Serial.printf("sun %.0f deg up, az %.0f%s  ", el, az, sim.sunSet ? " (pinned)" : "");
    any = true;
  }
  if (sim.cover >= 0) Serial.printf("cover %d%%  ", sim.cover), any = true;
  if (sim.alt >= 0) Serial.printf("alt %ld ft  ", (long)sim.alt), any = true;
  if (sim.plane) Serial.printf("fake plane, track %.0f  ", sim.track), any = true;
  if (sim.overSet) Serial.printf("plane over %.4f, %.4f  ", sim.overLat, sim.overLon), any = true;
  if (sim.placeSet) Serial.printf("at %s (%.4f, %.4f)  ", sim.place, sim.lat, sim.lon), any = true;
  Serial.println(any ? "" : "off (all real)");
}

bool word(const char*& p, const char* w) {
  size_t n = strlen(w);
  if (strncmp(p, w, n) || (p[n] && p[n] != ' ')) return false;
  p += n;
  while (*p == ' ') p++;
  return true;
}

void command(char* line) {
  const char* p = line;
  while (*p == ' ') p++;
  if (word(p, "ota")) {
    otaCommand(p);
    return;
  }
  if (!word(p, "sim")) {
    if (*p) Serial.println("type 'sim help' for the debug commands");
    return;
  }
  int a, b, c, d, e;
  float f1, f2;
  bool changed = true;
  if (!*p) changed = false;
  else if (word(p, "help")) Serial.printf(HELP), changed = false;
  else if (word(p, "off")) {
    sim = Sim{};
    groundSetCentre(false, 0, 0);
  } else if (word(p, "over")) {
    float la, lo;
    if (word(p, "home")) sim.overSet = false;
    else if (sscanf(p, "%f %f", &la, &lo) == 2) sim.overSet = true, sim.overLat = la, sim.overLon = lo;
    else changed = false, Serial.println("sim: over <lat> <lon> | home");
  } else if (word(p, "at")) {
    if (word(p, "home")) {
      sim.placeSet = false;
      groundSetCentre(false, 0, 0);
    } else {
      float la = 0, lo = 0;
      const char* name = nullptr;
      if (word(p, "sf")) la = 37.7749f, lo = -122.4194f, name = "SF";
      else if (sscanf(p, "%f %f", &la, &lo) == 2) name = "lat/lon";
      if (!name) {
        changed = false;
        Serial.println("sim: at sf | <lat> <lon> | home");
      } else {
        sim.placeSet = true;
        sim.lat = la;
        sim.lon = lo;
        strncpy(sim.place, name, sizeof sim.place - 1);
        groundSetCentre(true, la, lo);
      }
    }
  }
  else if (word(p, "sprites")) sceneCheckSprites(), changed = false;
  else if (word(p, "swipe")) swipe = word(p, "left") ? -1 : 1, changed = false;
  else if (word(p, "cover")) {
    if (word(p, "real")) sim.cover = -1;
    else if (sscanf(p, "%d", &a) == 1) sim.cover = a < 0 ? 0 : a > 100 ? 100 : a;
    else changed = false, Serial.println("sim: cover <0-100>");
  } else if (word(p, "time")) {
    if (word(p, "real")) sim.timeSet = false;
    else if (sscanf(p, "%d-%d-%d %d:%d", &a, &b, &c, &d, &e) == 5) setTime(localTime(a, b, c, d, e));
    else if (sscanf(p, "%d:%d", &a, &b) == 2) changed = today(a, b);
    else changed = false, Serial.println("sim: time HH:MM, or time YYYY-MM-DD HH:MM");
  } else if (word(p, "sun")) {
    if (word(p, "real")) sim.sunSet = false;
    else if (sscanf(p, "%f %f", &f1, &f2) == 2) sim.sunSet = true, sim.el = f1, sim.az = f2;
    else changed = false, Serial.println("sim: sun <elev> <az>");
  } else if (word(p, "alt")) {
    if (word(p, "real")) sim.alt = -1;
    else if (sscanf(p, "%d", &a) == 1) sim.alt = a < 0 ? 0 : a;
    else changed = false, Serial.println("sim: alt <ft>");
  } else if (word(p, "plane")) {
    if (word(p, "off")) sim.plane = false;
    else if (word(p, "on")) {
      sim.plane = true;
      sim.planeMs = millis();
      if (sscanf(p, "%f", &f1) == 1) sim.track = fmodf(f1 + 360, 360);
    } else changed = false, Serial.println("sim: plane on [track] | off");
  } else if (word(p, "winter-noon")) preset(12, 21, 12, 15, 0);
  else if (word(p, "summer-noon")) preset(6, 21, 13, 15, 0);
  else if (word(p, "summer-evening")) preset(6, 21, 19, 30, 10);
  else if (word(p, "sunset")) preset(10, 15, 18, 0, 40);
  else if (word(p, "overcast-day")) preset(11, 20, 12, 0, 100);
  else if (word(p, "partly-day")) preset(6, 21, 11, 0, 45);
  else if (word(p, "clear-night")) preset(8, 10, 22, 30, 0);  // before quiet hours (23:00), which hold the screen still
  else if (word(p, "overcast-night")) preset(12, 10, 21, 0, 100);
  else changed = false, Serial.println("sim: unknown; try 'sim help'");
  if (changed) version++;
  show();
}
}  // namespace

void simPoll() {
  while (Serial.available()) {
    int ch = Serial.read();
    if (ch == '\r' || ch == '\n') {
      if (len) {
        buf[len] = 0;
        command(buf);
        len = 0;
      }
    } else if (len < sizeof(buf) - 1) {
      buf[len++] = (char)ch;
    }
  }
}

uint32_t simVersion() { return version; }

bool simTouchNext(TouchEvent& e) {
  if (!swipe) return false;
  e = TouchEvent{};
  e.gesture = swipe > 0 ? Gesture::SwipeRight : Gesture::SwipeLeft;
  swipe = 0;
  return true;
}

time_t simTime() {
  if (!sim.timeSet) return time(nullptr);
  return sim.base + (time_t)((millis() - sim.setMs) / 1000);
}

void simApplyStatus(UiStatus& st) {
  if (sim.timeSet) {
    time_t t = simTime();
    st.timeValid = true;
    localtime_r(&t, &st.now);
    float la, lo;
    where(la, lo);
    st.sunKnown = true;
    sunPosition(t, la, lo, st.sunElevDeg, st.sunAzDeg);
    st.moonDeg = moonPhaseDeg(t);
  }
  if (sim.sunSet) {
    st.sunKnown = true;
    st.sunElevDeg = sim.el;
    st.sunAzDeg = sim.az;
  }
  if (sim.cover >= 0) st.cloudCover = sim.cover;
}

const Snapshot* simApplySnapshot(const Snapshot* real, Snapshot& out) {
  if (!sim.plane && sim.alt < 0) return real;
  if (real) out = *real;
  else memset(&out, 0, sizeof(out));
  if (sim.plane) {
    // Starts 1.5 nm short of home and crosses it; starts over every 50 s (the
    // UI carries a position forward for at most 60 s).
    float hLat, hLon;
    where(hLat, hLon);
    if (sim.overSet) hLat = sim.overLat, hLon = sim.overLon;
    uint32_t now = millis();
    if (now - sim.planeMs > 50000) sim.planeMs = now;
    const float kt = 180, back = 1.5f;
    float tr = sim.track * (float)M_PI / 180;
    float dLat = -cosf(tr) * back / 60, dLon = -sinf(tr) * back / 60 / cosf(hLat * (float)M_PI / 180);
    Flight f{};
    strcpy(f.hex, "5157ed");
    strcpy(f.callsign, "ASA331");
    strcpy(f.reg, "N915AK");
    strcpy(f.typeCode, "B39M");
    strcpy(f.typeName, "Boeing 737 MAX 9");
    strcpy(f.airline, "Alaska Airlines");
    strcpy(f.origin, "LAX");
    strcpy(f.originCity, "Los Angeles");
    strcpy(f.dest, "SEA");
    strcpy(f.destCity, "Seattle");
    f.route = Lookup::Known;
    f.type = Lookup::Known;
    f.originLat = 33.94f, f.originLon = -118.41f, f.destLat = 47.45f, f.destLon = -122.31f;
    f.altFt = 4000;
    f.vertRateFpm = -700;
    f.speedKt = kt;
    f.trackDeg = sim.track;
    f.lat = hLat + dLat;
    f.lon = hLon + dLon;
    f.distNm = back;
    f.bearingDeg = fmodf(sim.track + 180, 360);
    strcpy(f.category, "A3");
    f.notable = Notable::None;
    f.posMs = sim.planeMs;
    // Shift the real ones down a place.
    int n = out.count < MAX_FLIGHTS ? out.count : MAX_FLIGHTS - 1;
    memmove(&out.flights[1], &out.flights[0], n * sizeof(Flight));
    out.flights[0] = f;
    out.count = n + 1;
    out.ok = true;
    out.updatedMs = sim.planeMs;  // the UI carries it forward from here by speed and track
  }
  if (sim.alt >= 0 && out.count) out.flights[0].altFt = sim.alt;
  return &out;
}
