// Fixed review samples for the UI. Keep this list stable between revisions so
// before/after sheets line up; add cases at the end rather than reshuffling.
// Output: out/<name>.png per screen, plus out/review.png with all of them.
#include "Arduino.h"
#include "board.h"
#include "display.h"
#include "logos.h"
#include "settings.h"
#include "scene.h"
#include "ui.h"
#include "airlines.h"
#include "planes.h"
#include <math.h>
#include <stdio.h>

Settings settingsGet() {
  Settings s{};
  strcpy(s.ssid, "HomeNetwork");
  s.radiusNm = 6;
  s.lat = 47.62;  // generic Seattle, matching make()
  s.lon = -122.32;
  return s;
}
FakeSerial Serial;
static const char* outName;
bool displayBegin() { return true; }
void displaySetBrightness(uint8_t) {}
uint16_t* displayDrawBuffer(int16_t, int16_t, int16_t, int16_t) { return nullptr; }
void brandCallsign(const Flight& f, char* out) {  // flights.cpp isn't in the preview
  if (f.brand[0]) snprintf(out, 9, "%.3s%s", f.brand, f.callsign + 3);
  else strlcpy(out, f.callsign, 9);
}
const uint16_t* displayShownBuffer() { return nullptr; }
void displayPush(uint16_t* px);
// The UI pushes every frame as a rectangle; a whole-screen one is a sample.
void displayPushRect(const uint16_t* px, int16_t x, int16_t y, int16_t w, int16_t h) {
  if (x == 0 && y == 0 && w == SCREEN_W && h == SCREEN_H) displayPush((uint16_t*)px);
}
void displayPush(uint16_t* px) {
  FILE* f = fopen(outName, "wb");
  fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
  for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
    uint16_t p = px[i];
    uint8_t c[3] = {(uint8_t)((p >> 11) << 3), (uint8_t)(((p >> 5) & 63) << 2), (uint8_t)((p & 31) << 3)};
    fwrite(c, 1, 3, f);
  }
  fclose(f);
}

struct Spec {
  const char *cs, *reg, *type, *typeName;
  int alt, vr, kt;
  float dist, bearing, track;
  const char *airline, *o, *oc, *d, *dc;  // o == nullptr: route unknown; o == "" : implausible (airline only)
};

// Airports the samples use, so the progress line has real geometry.
struct Airport {
  const char* code;
  float lat, lon;
};
static const Airport kAirports[] = {
    {"SEA", 47.4490f, -122.3093f}, {"ANC", 61.1744f, -149.9960f}, {"LAX", 33.9425f, -118.4081f}, {"ICN", 37.4602f, 126.4407f},
    {"PDX", 45.5887f, -122.5975f}, {"SFO", 37.6190f, -122.3750f}, {"DXB", 25.2532f, 55.3657f},
    {"FRA", 50.0333f, 8.5706f},    {"ZRH", 47.4581f, 8.5555f},    {"BOS", 42.3656f, -71.0096f},  {"NRT", 35.7720f, 140.3929f},
    {"ATL", 33.6407f, -84.4277f},  {"LHR", 51.4700f, -0.4543f},
};
static bool airport(const char* code, float& lat, float& lon) {
  for (const Airport& a : kAirports)
    if (code && !strcmp(a.code, code)) {
      lat = a.lat;
      lon = a.lon;
      return true;
    }
  return false;
}

static Flight make(const Spec& s) {
  Flight f{};
  f.lat = f.lon = f.originLat = f.originLon = f.destLat = f.destLon = NAN;
  // Place the aircraft at its distance and bearing from a home on Capitol Hill-ish Seattle.
  const float homeLat = 47.62f, homeLon = -122.32f, b = s.bearing * (float)M_PI / 180;
  f.lat = homeLat + s.dist / 60 * cosf(b);
  f.lon = homeLon + s.dist / 60 * sinf(b) / cosf(homeLat * (float)M_PI / 180);
  strcpy(f.hex, "a1d0a3");
  strcpy(f.callsign, s.cs);
  strcpy(f.reg, s.reg);
  strcpy(f.typeCode, s.type);
  f.altFt = s.alt;
  f.vertRateFpm = s.vr;
  f.speedKt = s.kt;
  f.distNm = s.dist;
  f.bearingDeg = s.bearing;
  f.trackDeg = s.track;
  if (s.typeName) {
    f.type = Lookup::Known;
    strcpy(f.typeName, s.typeName);
  } else {
    f.type = Lookup::Unknown;
  }
  if (!s.o) {
    f.route = Lookup::Unknown;
  } else {
    f.route = Lookup::Known;
    strcpy(f.airline, s.airline);
    strcpy(f.origin, s.o);
    strcpy(f.originCity, s.oc);
    strcpy(f.dest, s.d);
    strcpy(f.destCity, s.dc);
    if (*s.o && (!airport(s.o, f.originLat, f.originLon) || !airport(s.d, f.destLat, f.destLon)))
      f.originLat = f.destLat = NAN;
  }
  return f;
}

// Background traffic for the "also" line.
static const Spec kOthers[] = {
    {"DAL2290", "N916DU", "A321", "Airbus A321-211", 9100, 1800, 290, 4.6f, 20, 340, "Delta Air Lines", "SEA", "Seattle", "ATL", "Atlanta"},
    {"N424DG", "N424DG", "SR22", "Cirrus SR22", 3500, 0, 150, 5.2f, 250, 90, nullptr, nullptr, nullptr, nullptr, nullptr},
};

static void render(const char* name, const Snapshot& s, const UiStatus& st) {
  static char path[64];
  snprintf(path, sizeof path, "%s.ppm", name);
  outName = path;
  uiRender(&s, st, true);
}


static Snapshot one(const Spec& main, int others) {
  Snapshot s{};
  s.ok = true;
  s.updatedMs = 1000;
  s.flights[0] = make(main);
  for (int i = 0; i < others; i++) s.flights[1 + i] = make(kOthers[i]);
  s.count = 1 + others;
  s.totalInRange = s.count;
  return s;
}

static void animate();

// Every silhouette side by side at the size it gets on the dev panel (ring
// 130 px x planeSizeFrac), nose up, labelled by the caller (gallery.ppm -> png).
static void gallery() {
  static const char* const types[] = {
      "A319", "A320", "A321", "B38M", "B39M", "B752", "B753",   // narrowbody stretches
      "B763", "B789", "B77W", "A359", "A35K", "B748", "A388",   // heavies
      "E75L", "BCS3", "CRJ9", "E145", "GLF6", "C56X", "HDJT",   // regional and bizjets
      "DH8D", "C30J", "C27J", "B350", "DA62", "PC12", "C172",   // props
      "C152", "SR22", "R44", "EC35", "H60", "B212", "ZZZZ",     // light, helicopters, unknown
  };
  constexpr int COLS = 7, CELL = 140;
  const int n = sizeof types / sizeof types[0], rows = (n + COLS - 1) / COLS;
  const int W = COLS * CELL, H = rows * CELL;
  static uint16_t fb[COLS * CELL * 5 * CELL];
  auto rgb = [](int r, int g, int b) { return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); };
  for (int i = 0; i < W * H; i++) fb[i] = rgb(22, 22, 25);
  PlaneStyle st{rgb(226, 222, 214), rgb(176, 173, 166), rgb(120, 117, 112), rgb(46, 46, 50), 0xFFFF, rgb(6, 6, 7),
                rgb(90, 140, 210)};
  for (int i = 0; i < n; i++) {
    PlaneType t = planeType(types[i], 250);
    float cx = (i % COLS) * CELL + CELL / 2.0f, cy = (i / COLS) * CELL + CELL / 2.0f - 6;
    drawPlane(fb, W, H, cx, cy, 130 * planeSizeFrac(t), 0, t, st);
  }
  FILE* f = fopen("gallery.ppm", "wb");
  fprintf(f, "P6\n%d %d\n255\n", W, H);
  for (int i = 0; i < W * H; i++) {
    uint16_t c = fb[i];
    uint8_t px[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)};
    fwrite(px, 1, 3, f);
  }
  fclose(f);
}

int main(int argc, char** argv) {
  gallery();
  if (argc > 1 && !strcmp(argv[1], "anim")) {
    animate();
    return 0;
  }
  uiBegin();
  logosBegin();
  sceneBegin();
  UiStatus st{};
  st.wifi = true;
  st.timeValid = true;
  st.now.tm_hour = 17;
  st.now.tm_min = 42;
  st.now.tm_year = 126;
  st.now.tm_mon = 11;
  st.now.tm_mday = 8;
  st.now.tm_isdst = -1;
  st.nowMs = 1000;
  // Default sky for the samples: a December afternoon under a full deck.
  st.moonDeg = 180;
  st.sunKnown = true;
  st.sunElevDeg = 16;
  st.sunAzDeg = 200;
  st.cloudCover = 95;

  // South-flow arrivals into SEA pass overhead heading ~160, descending.
  render("01_alaska_arrival", one({"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", 4200, -900, 182, 1.8f, 305, 162,
                                   "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"}, 2), st);
  render("02_delta_widebody", one({"DAL197", "N510DN", "A359", "Airbus A350-941", 5600, -1100, 205, 3.1f, 20, 160,
                                   "Delta Air Lines", "ICN", "Seoul", "SEA", "Seattle"}, 1), st);
  render("03_horizon_q400", one({"QXE2042", "N441QX", "DH8D", "De Havilland Canada DHC-8-402", 3600, -700, 160, 1.2f,
                                 200, 158, "Horizon Air", "PDX", "Portland", "SEA", "Seattle"}, 2), st);
  render("04_united_departure", one({"UAL2155", "N37529", "B39M", "Boeing 737 MAX 9", 11800, 2400, 310, 4.4f, 70, 340,
                                     "United Airlines", "SEA", "Seattle", "SFO", "San Francisco"}, 0), st);
  render("05_emirates_heavy", one({"UAE229", "A6-EGO", "B77W", "Boeing 777-31H/ER", 6900, -1000, 220, 5.4f, 150, 165,
                                   "Emirates", "DXB", "Dubai", "SEA", "Seattle"}, 1), st);
  // Airline known, route rejected as implausible (or not in adsbdb): logo, no airports.
  render("06_southwest_no_route", one({"SWA1289", "N8722L", "B38M", "Boeing 737 MAX 8", 7400, 0, 250, 2.6f, 95, 300,
                                       "Southwest Airlines", "", "", "", ""}, 2), st);
  // No logo on flash: brand-colour fallback tile. Origin with an accent (UTF-8, as the feeds send it).
  render("07_condor_fallback", one({"CFG2050", "D-ANRA", "A339", "Airbus A330-941", 5100, -800, 210, 2.9f, 240, 162,
                                    "Condor", "ZRH", "Z\xC3\xBCrich", "SEA", "Seattle"}, 1), st);
  render("08_private_cessna", one({"N172SP", "N172SP", "C172", "Cessna 172 Skyhawk", 2300, 0, 104, 1.4f, 135, 300,
                                   nullptr, nullptr, nullptr, nullptr, nullptr}, 0), st);
  render("09_helicopter", one({"N911KC", "N911KC", "EC35", "Eurocopter EC135", 1100, 0, 112, 0.9f, 15, 45, nullptr,
                               nullptr, nullptr, nullptr, nullptr}, 0), st);
  {  // Long names: truncation
    Snapshot s = one({"DLH490", "D-AIXP", "A359", "Airbus A350-941 XWB long variant name", 37000, 0, 480, 5.9f, 330,
                      250, "Deutsche Lufthansa Aktiengesellschaft", "FRA", "Frankfurt am Main", "SEA",
                      "Seattle-Tacoma International"}, 2);
    render("10_long_names", s, st);
  }
  {
    Snapshot e{};
    e.ok = true;
    e.updatedMs = 1000;
    render("11_clear_skies", e, st);
    UiStatus clear = st;  // the same, on a clear afternoon: home from high up
    clear.cloudCover = 5;
    clear.sunElevDeg = 30;
    clear.sunAzDeg = 210;
    render("11b_nothing_nearby_clear", e, clear);
    UiStatus partly = clear;
    partly.cloudCover = 45;
    render("11c_nothing_nearby_partly", e, partly);
    static Snapshot missed = one({"SWA1289", "N8722L", "B38M", "Boeing 737 MAX 8", 7400, 0, 250, 2.6f, 95, 300,
                                  "Southwest Airlines", "SEA", "Seattle", "OAK", "Oakland"}, 0);
    UiStatus jm = clear;
    jm.justMissed = &missed.flights[0];
    render("11d_nothing_nearby_just_missed", e, jm);
  }
  {
    Snapshot s = one({"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", 4200, -900, 182, 1.8f, 305, 162,
                      "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"}, 2);
    s.ok = false;  // last poll failed: amber dot by the clock
    UiStatus stale = st;
    stale.nowMs = 200000;
    outName = "12_stale_data.ppm";
    uiRender(&s, stale, true);
  }
  {
    // Touch history: a flight from earlier, under that evening's sky.
    Snapshot s = one({"DLH490", "D-ABYT", "B748", "Boeing 747-830", 8200, 1600, 290, 3.4f, 330, 300,
                      "Lufthansa", "SEA", "Seattle", "FRA", "Frankfurt"}, 0);
    UiStatus past = st;
    past.history = true;
    past.gearAlpha = 255;
    past.sunElevDeg = 3;
    past.now.tm_hour = 17;
    past.now.tm_min = 12;
    outName = "61_history_lufthansa.ppm";
    uiRender(&s, past, true);
  }
  {
    // Tap the plane: frames of it flying off and coming back.
    Snapshot s = one({"DLH490", "D-ABYT", "B748", "Boeing 747-830", 8200, 1600, 290, 3.4f, 330, 300,
                      "Lufthansa", "SEA", "Seattle", "FRA", "Frankfurt"}, 0);
    UiStatus f = st;
    const uint32_t t0 = 500000;
    f.nowMs = t0;
    outName = "fly_00.ppm";
    uiRender(&s, f, true);
    uiPlaneTap(166, 240, t0);
    const uint32_t at[] = {300, 600, 850, 1050, 1200, 1290, 1400, 6400, 6900, 7400, 7900, 8300};
    static char name[32];
    for (int i = 0; i < 12; i++) {
      f.nowMs = t0 + at[i];
      snprintf(name, sizeof name, "fly_%02d.ppm", i + 1);
      outName = name;
      uiRender(&s, f, false);
    }
  }
  NetInfo n{};
  n.mode = NetMode::Setup;
  strcpy(n.apSsid, "Flight Display-1A2B");
  strcpy(n.apPass, "k7mqx2hwpe");
  outName = "13_setup.ppm";
  uiRenderSetup(n, st);
  render("15_long_city_pair", one({"UAL1981", "N77296", "B738", "Boeing 737-8", 9800, 1500, 280, 3.7f, 120, 140,
                                   "United Airlines", "SFO", "San Francisco", "BOS", "Boston"}, 1), st);
  render("16_longer_city_pair", one({"ANA7", "JA873A", "B789", "Boeing 787-9", 34000, 0, 470, 5.1f, 60, 290,
                                     "All Nippon Airways", "SFO", "San Francisco", "NRT", "Tokyo Narita"}, 1), st);
  {  // TIS-B target: no callsign, no registration, "~" address
    Snapshot s = one({"", "", "", nullptr, 1800, 0, 95, 2.2f, 200, 330, nullptr, nullptr, nullptr, nullptr, nullptr}, 1);
    strcpy(s.flights[0].hex, "~2b0d9a");
    render("17_unidentified", s, st);
  }
  {  // Worth a look: first time this type has been on the display
    Snapshot s = one({"BAW49", "G-XLEA", "A388", "Airbus A380-841", 6200, -900, 215, 2.4f, 330, 162,
                      "British Airways", "LHR", "London", "SEA", "Seattle"}, 1);
    s.flights[0].notable = Notable::FirstType;
    render("18_first_type", s, st);
  }
  {
    Snapshot s = one({"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", 4200, -900, 182, 1.8f, 305, 162,
                      "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"}, 1);
    s.flights[0].notable = Notable::Emergency;
    s.flights[0].squawk = 7700;
    render("19_emergency", s, st);
  }
  {
    Snapshot s = one({"RCH431", "05-5141", "C17", "Boeing C-17A Globemaster III", 8000, 0, 260, 3.3f, 100, 200,
                      nullptr, nullptr, nullptr, nullptr, nullptr}, 1);
    s.flights[0].notable = Notable::Military;
    render("20_military", s, st);
  }
  {  // Widebodies: only some glow
    Snapshot s = one({"EVA26", "B-16703", "B77W", "Boeing 777-35E/ER", 6900, -1000, 220, 2.4f, 150, 165,
                      "EVA Air", "TPE", "Taipei", "SEA", "Seattle"}, 1);
    s.flights[0].notable = Notable::Widebody;
    render("20b_widebody_abroad", s, st);
    Snapshot d = one({"DAL197", "N510DN", "A359", "Airbus A350-941", 5600, -1100, 205, 3.1f, 20, 160,
                      "Delta Air Lines", "ICN", "Seoul", "SEA", "Seattle"}, 1);
    d.flights[0].notable = Notable::Widebody;
    render("20c_widebody_domestic", d, st);
    Snapshot u = one({"UPS2976", "N607UP", "B748", "Boeing 747-8F", 5600, -1100, 205, 3.1f, 20, 160,
                      "UPS", "ANC", "Anchorage", "SEA", "Seattle"}, 1);
    u.flights[0].notable = Notable::Widebody;
    render("20d_widebody_747", u, st);
  }
  // 21_quiet_skies retired: something is always shown while anything is in range.
  {  // After dusk: warm palette (the backlight also dims, not shown here)
    UiStatus night = st;
    night.now.tm_hour = 21;
    night.warmth = 1;
    night.sunElevDeg = -25;
    night.sunAzDeg = 20;
    render("22_night_warm", one({"DAL197", "N510DN", "A359", "Airbus A350-941", 5600, -1100, 205, 3.1f, 20, 160,
                                 "Delta Air Lines", "ICN", "Seoul", "SEA", "Seattle"}, 1), night);
  }
  for (int deg = 0; deg < 360; deg += 20) {  // the moon's phases
    UiStatus night = st;
    night.now.tm_hour = 21;
    night.sunElevDeg = -25;
    night.cloudCover = 60;
    night.moonDeg = deg;
    char name[24];
    snprintf(name, sizeof name, "moon_%03d", deg);
    render(name, one({"EVA26", "B-16703", "B77W", "Boeing 777-35E/ER", 6900, -1000, 220, 2.4f, 150, 165,
                      "EVA Air", "TPE", "Taipei", "SEA", "Seattle"}, 1), night);
  }
  {
    Snapshot s{};
    s.ok = false;
    s.updatedMs = 1000;
    strcpy(s.error, "adsb.lol is rate limiting");
    render("23_cant_reach", s, st);
  }
  outName = "24_hold_setup.ppm";
  uiRenderHold(3400, st);
  outName = "25_hold_reset.ppm";
  uiRenderHold(7200, st);
  {
    NetInfo on{};
    on.mode = NetMode::Online;
    strcpy(on.ip, "192.168.1.42");
    outName = "26_settings_link.ppm";
    uiRenderSettingsLink(on, st);
  }
#if CARD_UI
  {
    static Stats all[STAT_RANGES];
    struct tm tn = st.now;
    const uint32_t now = (uint32_t)mktime(&tn), DAY = 86400;
    auto c565 = [](const char* op) {
      char cs[8];
      snprintf(cs, sizeof cs, "%s1", op);
      const Airline* a = airlineFor(cs);
      return (uint16_t)(a ? (a->rgb >> 8 & 0xF800) | (a->rgb >> 5 & 0x07E0) | (a->rgb >> 3 & 0x1F) : 0);
    };
    struct A { const char* op; const char* name; uint32_t n, was; } air[] = {
        {"ASA", "Alaska Airlines", 412, 388}, {"DAL", "Delta Air Lines", 176, 181}, {"SWA", "Southwest Airlines", 88, 88},
        {"UAL", "United Airlines", 74, 61}, {"AAL", "American Airlines", 45, 49}};
    struct T { const char* name; uint32_t n, was; } typ[] = {
        {"Boeing 737", 521, 498}, {"Embraer 175", 230, 244}, {"Airbus A320", 142, 139}, {"Cessna", 97, 64}, {"Dash 8", 64, 70}};
    struct L { const char *op, *name, *type; uint16_t n; float ago; };
    static const L intl[] = {{"ACA", "Air Canada", "BCS3", 22, 0.1f}, {"KAL", "Korean Air", "B789", 9, 0.3f},
                             {"EVA", "EVA Air", "B77W", 7, 1.1f}, {"DLH", "Lufthansa", "B748", 4, 2.2f},
                             {"BAW", "British Airways", "A388", 1, 5.2f}};
    static const L rare[] = {{"", "Military", "C17", 1, 0.2f}, {"DLH", "Lufthansa", "A343", 2, 1.0f},
                             {"", "", "BLCF", 1, 3.1f}, {"ASA", "Alaska Airlines", "B789", 2, 6.0f},
                             {"GTI", "Atlas Air", "B744", 1, 16.0f}};
    for (int r = 0; r < STAT_RANGES; r++) {
      Stats& ss = all[r];
      for (auto& x : air) {
        StatRow& w = ss.airlines[ss.nAirlines++];
        strcpy(w.op, x.op), strcpy(w.label, x.name), w.count = x.n, w.before = x.was, w.color = c565(x.op);
      }
      for (auto& x : typ) {
        StatRow& w = ss.types[ss.nTypes++];
        strcpy(w.label, x.name), w.count = x.n, w.before = x.was;
      }
      auto fill = [&](const L* in, TailRow* out, uint8_t& n) {
        for (int i = 0; i < 5; i++) {
          TailRow& w = out[n++];
          strcpy(w.op, in[i].op), strcpy(w.name, in[i].name), strcpy(w.type, in[i].type);
          w.color = c565(in[i].op), w.count = in[i].n, w.last = now - (uint32_t)(in[i].ago * DAY);
        }
      };
      fill(intl, ss.tail.intl, ss.tail.nIntl);
      fill(rare, ss.tail.rare, ss.tail.nRare);
      ss.total = 1204, ss.firstAt = now - 30 * DAY, ss.hasBefore = r < STAT_MONTH;
    }
    static PastFlight past[5];
    const Spec seen[5] = {
        {"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", 4200, -900, 182, 1.8f, 305, 162, "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"},
        {"DAL197", "N510DN", "A359", "Airbus A350-941", 5600, -1100, 205, 3.1f, 20, 160, "Delta Air Lines", "ICN", "Seoul", "SEA", "Seattle"},
        {"N8412K", "N8412K", "C172", "Cessna 172", 1500, 0, 95, 1.0f, 20, 160, "", nullptr, nullptr, nullptr, nullptr},
        {"RFS714", "N501RF", "C172", "Cessna 172", 1500, 0, 95, 1.0f, 20, 160, "Rainier Flight Service", nullptr, nullptr, nullptr, nullptr},
        {"DLH490", "D-ABYA", "B748", "Boeing 747-830", 8000, -900, 250, 2.0f, 20, 160, "Lufthansa", "FRA", "Frankfurt am Main", "SEA", "Seattle"}};
    const uint32_t ago[5] = {0, 4 * 60, 31 * 60, 3 * 3600, 20 * 3600};
    StatsPage pg{};
    pg.stats = all, pg.range = STAT_WEEK, pg.rangeAt = STAT_WEEK, pg.haveLog = true;
    for (int i = 0; i < 5; i++) {
      past[i].f = make(seen[i]), past[i].at = now - ago[i], pg.recent[i] = &past[i];
    }
    auto shot = [&](const char* name, uint8_t view) {
      pg.view = view, pg.tabAt = view, outName = name;
      uiRenderStats(pg, st);
    };
    shot("26b_stats_recent.ppm", VIEW_RECENT);
    shot("26c_stats_common.ppm", VIEW_COMMON);
    shot("26d_stats_intl.ppm", VIEW_INTL);
    shot("26e_stats_rare.ppm", VIEW_RARE);
    pg.view = VIEW_INTL, pg.tabAt = 1.6f, pg.range = STAT_MONTH, pg.rangeAt = 1.5f, outName = "26f_stats_sliding.ppm";
    uiRenderStats(pg, st);
    for (Stats& x : all) x.firstAt = now - 4 * DAY, x.hasBefore = false, x.tail.nRare = 2;
    pg.range = pg.rangeAt = STAT_WEEK;
    shot("26g_stats_common_new_log.ppm", VIEW_COMMON);
    shot("26h_stats_rare_new_log.ppm", VIEW_RARE);
    for (Stats& x : all) x = Stats{};
    shot("26i_stats_empty.ppm", VIEW_INTL);
  }
#endif
  {
    NetInfo m = n;
    m.manual = true;
    strcpy(m.message, "Press the button to close this.");
    outName = "27_change_wifi.ppm";
    uiRenderSetup(m, st);
  }
  {
    UiStatus mt = st;
    mt.units = UNITS_METRIC;
    mt.clock24 = true;
    render("28_metric_24h", one({"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", 4200, -900, 182, 1.8f, 305, 162,
                                 "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"}, 2), mt);
  }
  // Airline with no logo file: brand tile with its code; unknown operator: neutral tile.
  render("29_no_logo_known", one({"ATN3412", "N312AA", "B763", "Boeing 767-338ER(BDSF)", 7200, -600, 240, 3.4f, 15,
                                  165, "Air Transport International", "ANC", "Anchorage", "SEA", "Seattle"}, 1), st);
  render("30_unknown_operator", one({"XYZ204", "N204XY", "C56X", "Cessna Citation Excel", 11000, 1500, 280, 4.1f, 200,
                                     20, "", nullptr, nullptr, nullptr, nullptr}, 0), st);
  // The sky: clear, broken and overcast, by day and by night, plus low sun.
  {
    struct SkyCase {
      const char* name;
      int cover;
      float elev, az;
    } cases[] = {
        {"31_sky_overcast_day", 98, 18, 180},  {"32_sky_partly_day", 45, 18, 180},
        {"33_sky_clear_day", 0, 18, 180},      {"34_sky_overcast_night", 98, -25, 20},
        {"35_sky_partly_night", 45, -25, 20},  {"36_sky_clear_night", 0, -25, 20},
        {"37_sky_sunset_overcast", 92, 1.5f, 235}, {"38_sky_sunset_partly", 45, 1.5f, 235},
        {"39_sky_dusk", 60, -4, 245},
    };
    for (const SkyCase& k : cases) {
      UiStatus sk = st;
      sk.cloudCover = k.cover;
      sk.sunElevDeg = k.elev;
      sk.sunAzDeg = k.az;
      sk.warmth = k.elev < -6 ? 1 : 0;
      render(k.name, one({"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", 4200, -900, 182, 1.8f, 305, 162,
                          "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"}, 2), sk);
    }
  }

  // Over places you'd know: a light, broken sky so the ground shows.
  {
    struct Place {
      const char* name;
      float lat, lon, track;
    } places[] = {
        {"40_over_space_needle", 47.6205f, -122.3493f, 162},
        {"41_over_downtown_waterfront", 47.6062f, -122.3425f, 162},
        {"42_over_lake_union", 47.6390f, -122.3340f, 162},
        {"43_over_husky_stadium", 47.6503f, -122.3016f, 200},
        {"44_over_sodo_stadiums", 47.5940f, -122.3320f, 162},
        {"45_over_boeing_field", 47.5300f, -122.3020f, 135},
        {"46_over_sea_runways", 47.4490f, -122.3093f, 162},
        {"47_over_alki_point", 47.5763f, -122.4200f, 90},
        {"48_over_mercer_island_i90", 47.5880f, -122.2450f, 270},
    };
    for (const Place& p : places) {
      UiStatus sk = st;
      sk.cloudCover = 20;
      sk.sunElevDeg = 18;
      sk.sunAzDeg = 180;
      Snapshot snap = one({"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", 4200, -900, 182, 1.8f, 305, p.track,
                           "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"}, 2);
      snap.flights[0].lat = p.lat;
      snap.flights[0].lon = p.lon;
      render(p.name, snap, sk);
    }
  }

  // The same spot from different heights: the ground zooms with altitude.
  {
    struct Alt {
      const char* name;
      int alt;
    } alts[] = {{"49_alt_1500ft_sodo", 1500}, {"50_alt_4000ft_sodo", 4000}, {"51_alt_12000ft_sodo", 12000},
                {"52_alt_35000ft_sodo", 35000}};
    for (const Alt& a : alts) {
      UiStatus sk = st;
      sk.cloudCover = 10;
      sk.sunElevDeg = 40;
      sk.sunAzDeg = 190;
      Snapshot snap = one({"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", a.alt, -900, 182, 1.8f, 305, 162,
                           "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"}, 2);
      snap.flights[0].lat = 47.5940f;
      snap.flights[0].lon = -122.3320f;
      render(a.name, snap, sk);
    }
  }

  // San Francisco's Nob Hill at 4,000 ft, night and day: do the lights follow the streets?
  {
    struct Nb {
      const char* name;
      float elev;
    } nbs[] = {{"58_nob_hill_4000ft_night", -25}, {"58b_nob_hill_4000ft_day", 40}};
    for (const Nb& n : nbs) {
      UiStatus sk = st;
      sk.cloudCover = 0;
      sk.sunElevDeg = n.elev;
      sk.sunAzDeg = n.elev < 0 ? 20 : 190;
      sk.warmth = n.elev < -6 ? 1 : 0;
      Snapshot snap = one({"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", 4000, -900, 182, 1.8f, 305, 162,
                           "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"}, 2);
      snap.flights[0].lat = 37.7930f;
      snap.flights[0].lon = -122.4161f;
      render(n.name, snap, sk);
    }
  }

  // San Francisco's west coast at night: the ocean and Ocean Beach, low and high.
  {
    struct Ob {
      const char* name;
      int alt;
      bool day;
    } obs[] = {{"59_ocean_beach_4000ft_night", 4000, false},
               {"59b_ocean_beach_10000ft_night", 10000, false},
               {"59c_ocean_beach_10000ft_day", 10000, true}};
    for (const Ob& o : obs) {
      UiStatus sk = st;
      sk.cloudCover = 0;
      sk.sunElevDeg = o.day ? 40 : -25;
      sk.sunAzDeg = o.day ? 190 : 20;
      sk.warmth = o.day ? 0 : 1;
      Snapshot snap = one({"UAL837", "N2645U", "B789", "Boeing 787-9", o.alt, -900, 300, 1.8f, 285, 162,
                           "United Airlines", "SFO", "San Francisco", "NRT", "Tokyo Narita"}, 2);
      snap.flights[0].lat = 37.7600f;
      snap.flights[0].lon = -122.5100f;
      render(o.name, snap, sk);
    }
  }

  // Clear-sky ground shadows: where the sun puts them.
  {
    struct Sh {
      const char* name;
      int alt;
      float elev, az;
      int cover;
    } shs[] = {{"53_shadow_summer_noon_3000ft", 3000, 62, 180, 0},
               {"54_shadow_summer_afternoon_2000ft", 2000, 42, 245, 5},
               {"55_shadow_summer_10000ft", 10000, 60, 160, 0},
               {"56_shadow_winter_noon_4000ft_offscreen", 4000, 18, 180, 0},
               {"57_shadow_overcast_cloud_tops", 4000, 18, 180, 95}};
    for (const Sh& h : shs) {
      UiStatus sk = st;
      sk.cloudCover = h.cover;
      sk.sunElevDeg = h.elev;
      sk.sunAzDeg = h.az;
      Snapshot snap = one({"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", h.alt, -900, 182, 1.8f, 305, 162,
                           "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"}, 2);
      snap.flights[0].lat = 47.5940f;
      snap.flights[0].lon = -122.3320f;
      render(h.name, snap, sk);
    }
  }

  UiStatus off = st;
  off.wifi = false;
  outName = "14_connecting.ppm";
  uiRender(nullptr, off, true);
  off.cloudCover = 20;
  off.sunElevDeg = 30;
  off.sunAzDeg = 210;
  outName = "14b_connecting_clear.ppm";
  uiRender(nullptr, off, true);

  UiStatus dl = st;  // first boot, or home moved: downloading the ground
  dl.groundLoading = true;
  dl.groundHave = 412;
  dl.groundWant = 1187;
  dl.cloudCover = 20;
  dl.sunElevDeg = 30;
  dl.sunAzDeg = 210;
  outName = "14c_downloading_ground.ppm";
  uiRender(nullptr, dl, true);
}

// Frames for the review GIF: flight, loading, nothing nearby; 10 fps.
static void animate() {
  uiBegin();
  logosBegin();
  sceneBegin();
  Snapshot fl = one({"ASA331", "N915AK", "B39M", "Boeing 737 MAX 9", 4200, -900, 182, 1.8f, 305, 162,
                     "Alaska Airlines", "LAX", "Los Angeles", "SEA", "Seattle"}, 2);
  Snapshot empty{};
  empty.ok = true;
  empty.updatedMs = 1000;
  UiStatus st{};
  st.wifi = true;
  st.timeValid = true;
  st.now.tm_hour = 17;
  st.now.tm_min = 42;
  static char path[64];
  for (int scene = 0; scene < 3; scene++) {
    for (int i = 0; i < 60; i++) {
      st.nowMs = 1000 + i * 100;
      snprintf(path, sizeof path, "anim/%d_%02d.ppm", scene, i);
      outName = path;
      if (scene == 0) uiRender(&fl, st, true);
      if (scene == 1) {
        UiStatus ld = st;
        ld.timeValid = i >= 30;  // pips advance halfway through
        uiRender(nullptr, ld, true);
      }
      if (scene == 2) uiRender(&empty, st, true);
    }
  }
}
