#include "flights.h"
#include "overhead.h"
#include "ota.h"
#include "logbook.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ctype.h>

#include "airlines.h"
#include "config.h"
#include "geo.h"
#include "planes.h"
#include "seen.h"
#include "ground.h"
#include "health.h"
#include "settings.h"

static SemaphoreHandle_t lock;
static Snapshot shared;      // guarded by lock
static uint32_t sharedSeq;   // guarded by lock
static Snapshot work;        // fetch task only

static void copyStr(char* dst, size_t n, const char* src) {
  strlcpy(dst, src ? src : "", n);
}

static void trimRight(char* s) {
  size_t n = strlen(s);
  while (n && s[n - 1] == ' ') s[--n] = 0;
}

// GET a URL and parse the JSON body. Returns the HTTP status (body parsed only
// on 200), -1 if the connection failed, -2 if the body wasn't valid JSON.
// retryAfterS, if given, receives the server's Retry-After (seconds, 0 if none).
static int getJson(const char* url, JsonDocument& doc, const JsonDocument* filter, uint32_t* retryAfterS = nullptr) {
  WiFiClientSecure client;
  client.setInsecure();  // public, read-only data; skip certificate pinning
  HTTPClient http;
  // HTTP/1.1 (adsb.lol answers HTTP/1.0 with 426 Upgrade Required). 1.1 replies may be
  // chunked, which getStream() doesn't decode, so read the body with getString(): it
  // de-chunks, and the few tens of KB land in PSRAM.
  http.setConnectTimeout(8000);
  http.setTimeout(10000);
  if (!http.begin(client, url)) return -1;
  static const char* hdrs[] = {"Retry-After"};
  http.collectHeaders(hdrs, 1);
  int code = http.GET();
  if (retryAfterS) *retryAfterS = code > 0 ? (uint32_t)http.header("Retry-After").toInt() : 0;
  if (code == 200) {
    String body = http.getString();
    DeserializationError err = filter
        ? deserializeJson(doc, body, DeserializationOption::Filter(*filter))
        : deserializeJson(doc, body);
    if (err) {
      Serial.printf("json: %s from %s\n", err.c_str(), url);
      code = -2;
    }
  }
  http.end();
  return code;
}

// ---------------------------------------------------------------- aircraft

// Everything near enough this poll, closest first; the pick and the snapshot come from here.
static Flight* seenNow;  // MAX_TRACKED, PSRAM
static uint8_t seenCount;

static void insertByDistance(Flight* list, uint8_t& count, uint8_t cap, const Flight& f) {
  uint8_t i = count;
  while (i > 0 && list[i - 1].distNm > f.distNm) i--;
  if (i >= cap) return;
  uint8_t last = count < cap ? count : cap - 1;
  for (uint8_t j = last; j > i; j--) list[j] = list[j - 1];
  list[i] = f;
  if (count < cap) count++;
}

// Same readsb-style JSON from both: adsb.fi is primary, adsb.lol the fallback.
// adsb.lol allows only 500 requests per IP per rolling 24 h (its
// X-RateLimit headers), about 2 hours of polling, so it's the backup.
struct Source {
  const char* name;
  const char* fmt;  // lat, lon, radius
};
static const Source kSources[] = {
    {"adsb.fi", "https://opendata.adsb.fi/api/v3/lat/%.4f/lon/%.4f/dist/%d"},
    {"adsb.lol", "https://api.adsb.lol/v2/point/%.4f/%.4f/%d"},
};

// Fills seenNow/seenCount and s.totalInRange. On failure sets s.error and
// returns the HTTP status (or -1/-2, see getJson); the caller keeps its previous list.
// "BOEING 737 MAX 9" -> "Boeing 737 MAX 9": words of 4+ letters in title case;
// short ones (MAX, ATR, ERJ) and anything with digits stay as they are.
static void typeTitle(const char* in, char* out, size_t n) {
  size_t o = 0;
  const char* p = in;
  while (*p && o + 1 < n) {
    const char* w = p;
    while (*p && *p != ' ') p++;
    size_t len = p - w;
    bool alpha = true, upper = true;
    for (size_t i = 0; i < len; i++) {
      if (!isalpha((unsigned char)w[i])) alpha = false;
      if (islower((unsigned char)w[i])) upper = false;
    }
    bool title = alpha && upper && len >= 4;
    for (size_t i = 0; i < len && o + 1 < n; i++)
      out[o++] = title && i ? (char)tolower((unsigned char)w[i]) : w[i];
    while (*p == ' ' && o + 1 < n) out[o++] = *p++;
  }
  out[o] = 0;
}

static int fetchAircraft(const Source& src, Snapshot& s, uint32_t& retryAfterS) {
  static JsonDocument filter;
  if (filter.isNull()) {
    for (const char* k : {"hex", "flight", "r", "t", "alt_baro", "baro_rate", "gs", "track", "dst", "dir", "lat",
                          "lon", "seen_pos", "desc", "category", "squawk", "emergency", "dbFlags"}) {
      filter["ac"][0][k] = true;
    }
  }

  Settings cfg = settingsGet();  // read per poll so a location change applies without a restart
  char url[112];
  snprintf(url, sizeof url, src.fmt, cfg.lat, cfg.lon, (int)cfg.radiusNm);
  JsonDocument doc;
  int code = getJson(url, doc, &filter, &retryAfterS);
  if (code != 200) {
    if (code == -1) snprintf(s.error, sizeof s.error, "can't connect to %s", src.name);
    else if (code == -2) snprintf(s.error, sizeof s.error, "bad response from %s", src.name);
    else if (code == 429) snprintf(s.error, sizeof s.error, "%s is rate limiting", src.name);
    else snprintf(s.error, sizeof s.error, "%s HTTP %d", src.name, code);
    return code;
  }

  seenCount = 0;
  s.totalInRange = 0;
  s.withDesc = 0;
  for (JsonObject a : doc["ac"].as<JsonArray>()) {
    JsonVariant alt = a["alt_baro"];
    if (!alt.is<float>() || !a["dst"].is<float>()) continue;  // "ground", or no position
    int32_t altFt = alt.as<int32_t>();
    if (altFt < MIN_ALT_FT) continue;
    s.totalInRange++;

    Flight f{};
    copyStr(f.hex, sizeof f.hex, a["hex"] | "");
    copyStr(f.callsign, sizeof f.callsign, a["flight"] | "");
    trimRight(f.callsign);
    copyStr(f.reg, sizeof f.reg, a["r"] | "");
    copyStr(f.typeCode, sizeof f.typeCode, a["t"] | "");
    f.altFt = altFt;
    f.vertRateFpm = a["baro_rate"] | 0;
    f.speedKt = a["gs"] | 0.0f;
    f.trackDeg = a["track"] | 0.0f;
    f.distNm = a["dst"].as<float>();
    f.bearingDeg = a["dir"] | 0.0f;
    f.lat = a["lat"] | NAN;
    f.lon = a["lon"] | NAN;
    f.posMs = millis() - (uint32_t)((a["seen_pos"] | 0.0f) * 1000);
    copyStr(f.category, sizeof f.category, a["category"] | "");
    f.squawk = (uint16_t)atoi(a["squawk"] | "0");
    const char* em = a["emergency"] | "none";
    uint8_t flags = a["dbFlags"] | 0;
    // Emergency/military/interesting straight from the feed; the rest is decided
    // per poll in classify(), once cached details are filled in.
    if (f.squawk == 7500 || f.squawk == 7600 || f.squawk == 7700 || (strcmp(em, "none") && *em)) f.notable = Notable::Emergency;
    else if (flags & 1) f.notable = Notable::Military;
    else if (flags & 2) f.notable = Notable::Unusual;
    f.originLat = f.originLon = f.destLat = f.destLon = NAN;
    // The feed's own type description ("BOEING 737 MAX 9") saves an adsbdb
    // lookup per airframe; adsbdb only for the ones without it.
    if (const char* desc = a["desc"]) {
      if (*desc) {
        typeTitle(desc, f.typeName, sizeof f.typeName);
        f.type = Lookup::Known;
        s.withDesc++;
      }
    }
    insertByDistance(seenNow, seenCount, MAX_TRACKED, f);
  }
  return 200;
}

// ---------------------------------------------------------------- routes

struct RouteEntry {
  bool used, known;
  uint32_t at;
  char callsign[9];
  char airline[40];
  char origin[5], dest[5];
  char originCity[28], destCity[28];
  float oLat, oLon, dLat, dLon;  // NAN if unknown
};
static RouteEntry routes[ROUTE_CACHE];
static uint8_t routeNext;

static const RouteEntry* cachedRoute(const char* cs) {
  for (RouteEntry& r : routes) {
    if (!r.used || strcmp(r.callsign, cs) != 0) continue;
    if (millis() - r.at < (r.known ? ROUTE_TTL_MS : UNKNOWN_TTL_MS)) return &r;
    r.used = false;  // expired
    return nullptr;
  }
  return nullptr;
}

static void airportCode(JsonObject ap, char* out, size_t n) {
  const char* iata = ap["iata_code"] | "";
  copyStr(out, n, *iata ? iata : (ap["icao_code"] | ""));
}

// adsbdb keys routes by callsign, and airlines reuse a flight number across a
// day's legs (Southwest especially), so it can return a leg on the other side of
// the country. Keep a route only if home is near one end, or roughly under the
// great circle between them (loosely: airways aren't great circles); otherwise treat it as unknown.
static constexpr float NEAR_END_NM = 60, OFF_PATH_NM = 80;
// Airways wander off the great circle, more so on long legs, so allow 20% of the route length.
static constexpr float OFF_PATH_FRACTION = 0.2f;

static float bearingRad(float lat1, float lon1, float lat2, float lon2) {
  float dLon = lon2 - lon1;
  return atan2f(sinf(dLon) * cosf(lat2), cosf(lat1) * sinf(lat2) - sinf(lat1) * cosf(lat2) * cosf(dLon));
}

static bool routePlausible(float oLatD, float oLonD, float dLatD, float dLonD) {
  if (isnan(oLatD) || isnan(dLatD)) return true;  // can't tell, trust it
  Settings cfg = settingsGet();
  float hLatD = cfg.lat, hLonD = cfg.lon;
  float toO = geoDistNm(oLatD, oLonD, hLatD, hLonD), toD = geoDistNm(dLatD, dLonD, hLatD, hLonD);
  if (toO < NEAR_END_NM || toD < NEAR_END_NM) return true;
  // Cross-track distance from home to the origin->dest great circle, and home must lie between them.
  float route = geoDistNm(oLatD, oLonD, dLatD, dLonD);
  float oLat = geoRad(oLatD), oLon = geoRad(oLonD), hLat = geoRad(hLatD), hLon = geoRad(hLonD);
  float dLat = geoRad(dLatD), dLon = geoRad(dLonD);
  float xt = asinf(sinf(toO / GEO_EARTH_NM) *
                   sinf(bearingRad(oLat, oLon, hLat, hLon) - bearingRad(oLat, oLon, dLat, dLon))) * GEO_EARTH_NM;
  return fabsf(xt) < fmaxf(OFF_PATH_NM, OFF_PATH_FRACTION * route) && toO < route && toD < route;
}

// nullptr on a network error (try again next poll); otherwise a cache entry,
// which may record that adsbdb doesn't know the callsign.
// adsbdb trouble (down, rate limiting): stop asking for a while so polls stay quick.
static uint32_t lookupPausedUntil;
static bool lookupsPaused() { return lookupPausedUntil && (int32_t)(millis() - lookupPausedUntil) < 0; }
static void lookupFailed(int code, uint32_t retryAfterS) {
  uint32_t ms = retryAfterS ? retryAfterS * 1000 : LOOKUP_PAUSE_MS;
  if (ms > MAX_BACKOFF_MS) ms = MAX_BACKOFF_MS;
  lookupPausedUntil = millis() + ms;
  Serial.printf("adsbdb: %d, pausing lookups %lu s\n", code, (unsigned long)(ms / 1000));
}

static RouteEntry& newRoute(const char* cs) {
  RouteEntry& r = routes[routeNext];
  routeNext = (routeNext + 1) % ROUTE_CACHE;
  r = RouteEntry{};
  r.used = true;
  r.at = millis();
  r.oLat = r.oLon = r.dLat = r.dLon = NAN;
  copyStr(r.callsign, sizeof r.callsign, cs);
  return r;
}

// adsb.lol's copy of the Virtual Radar Server standing data: routes/<first 2>/<callsign>.json
// with every stop and its coordinates. Kept fresher than adsbdb (which, for example, still had
// AS532 as LAX-PDX when it flies ANC-SEA). Fills r's airports from the first leg that passes
// near home. Returns the HTTP status (404 = callsign not listed).
static int vrsRoute(const char* cs, RouteEntry& r) {
  static JsonDocument filter;
  if (filter.isNull()) {
    for (const char* k : {"iata", "icao", "location", "lat", "lon"}) filter["_airports"][0][k] = true;
  }
  char url[96];
  snprintf(url, sizeof url, "https://vrs-standing-data.adsb.lol/routes/%.2s/%s.json", cs, cs);
  JsonDocument doc;
  int code = getJson(url, doc, &filter);
  if (code != 200) return code;
  JsonArray ap = doc["_airports"].as<JsonArray>();
  for (size_t i = 0; i + 1 < ap.size(); i++) {
    JsonObject o = ap[i], d = ap[i + 1];
    float oLat = o["lat"] | NAN, oLon = o["lon"] | NAN, dLat = d["lat"] | NAN, dLon = d["lon"] | NAN;
    if (isnan(oLat) || isnan(dLat) || !routePlausible(oLat, oLon, dLat, dLon)) continue;
    const char* oi = o["iata"] | "";
    const char* di = d["iata"] | "";
    copyStr(r.origin, sizeof r.origin, *oi ? oi : (o["icao"] | ""));
    copyStr(r.dest, sizeof r.dest, *di ? di : (d["icao"] | ""));
    copyStr(r.originCity, sizeof r.originCity, o["location"] | "");
    copyStr(r.destCity, sizeof r.destCity, d["location"] | "");
    r.oLat = oLat;
    r.oLon = oLon;
    r.dLat = dLat;
    r.dLon = dLon;
    return 200;
  }
  Serial.printf("route: %s (adsb.lol) has no leg near here\n", cs);
  return 200;
}

// nullptr on a network error (try again next poll); otherwise a cache entry, which
// may record that neither source knows the callsign. The route comes from adsb.lol's
// standing data when it has a leg near here, else adsbdb; the airline name from adsbdb.
static const RouteEntry* lookupRoute(const char* cs) {
  static RouteEntry vrs;
  vrs = RouteEntry{};
  vrs.oLat = vrs.dLat = NAN;
  int vcode = vrsRoute(cs, vrs);
  bool vrsLeg = vcode == 200 && *vrs.origin;

  // adsb.lol has the route and we know the airline: no need to ask adsbdb.
  const Airline* al = airlineFor(cs);
  if (vrsLeg && al) {
    RouteEntry& r = newRoute(cs);
    r = vrs;
    r.used = r.known = true;
    r.at = millis();
    copyStr(r.callsign, sizeof r.callsign, cs);
    copyStr(r.airline, sizeof r.airline, al->name);
    return &r;
  }

  char url[80];
  snprintf(url, sizeof url, "https://api.adsbdb.com/v0/callsign/%s", cs);
  JsonDocument doc;
  uint32_t retryAfter = 0;
  int code = getJson(url, doc, nullptr, &retryAfter);
  if (code != 200 && code != 404) {  // adsbdb answers 404 for unknown callsigns
    lookupFailed(code, retryAfter);
    if (!vrsLeg) return nullptr;     // nothing to show yet; ask again next poll
  }

  RouteEntry& r = newRoute(cs);
  JsonObject fr = doc["response"]["flightroute"];
  bool dbKnown = code == 200 && !fr.isNull();
  if (dbKnown) copyStr(r.airline, sizeof r.airline, fr["airline"]["name"] | "");
  r.known = dbKnown || vrsLeg;
  if (vrsLeg) {
    copyStr(r.origin, sizeof r.origin, vrs.origin);
    copyStr(r.dest, sizeof r.dest, vrs.dest);
    copyStr(r.originCity, sizeof r.originCity, vrs.originCity);
    copyStr(r.destCity, sizeof r.destCity, vrs.destCity);
    r.oLat = vrs.oLat;
    r.oLon = vrs.oLon;
    r.dLat = vrs.dLat;
    r.dLon = vrs.dLon;
    return &r;
  }
  if (!dbKnown) return &r;
  float oLat = fr["origin"]["latitude"] | NAN, oLon = fr["origin"]["longitude"] | NAN;
  float dLat = fr["destination"]["latitude"] | NAN, dLon = fr["destination"]["longitude"] | NAN;
  if (!routePlausible(oLat, oLon, dLat, dLon)) {
    Serial.printf("route: %s %s-%s (adsbdb) is nowhere near here, ignoring it\n", cs,
                  fr["origin"]["iata_code"] | "?", fr["destination"]["iata_code"] | "?");
    return &r;  // known airline, no airports
  }
  airportCode(fr["origin"], r.origin, sizeof r.origin);
  airportCode(fr["destination"], r.dest, sizeof r.dest);
  copyStr(r.originCity, sizeof r.originCity, fr["origin"]["municipality"] | "");
  copyStr(r.destCity, sizeof r.destCity, fr["destination"]["municipality"] | "");
  r.oLat = oLat;
  r.oLon = oLon;
  r.dLat = dLat;
  r.dLon = dLon;
  return &r;
}

// ---------------------------------------------------------------- airframes

struct TypeEntry {
  bool used, known;
  uint32_t at;
  char hex[7];
  char name[48];
  char brand[4];  // from the registered owner, for SkyWest ("" if none recognised)
};
static TypeEntry types[TYPE_CACHE];
static uint8_t typeNext;

static const TypeEntry* cachedType(const char* hex) {
  for (TypeEntry& t : types) {
    if (!t.used || strcmp(t.hex, hex) != 0) continue;
    if (t.known || millis() - t.at < UNKNOWN_TTL_MS) return &t;  // airframe types don't change
    t.used = false;
    return nullptr;
  }
  return nullptr;
}

static const TypeEntry* lookupType(const char* hex) {
  char url[80];
  snprintf(url, sizeof url, "https://api.adsbdb.com/v0/aircraft/%s", hex);
  JsonDocument doc;
  uint32_t retryAfter = 0;
  int code = getJson(url, doc, nullptr, &retryAfter);
  if (code != 200 && code != 404) {
    lookupFailed(code, retryAfter);
    return nullptr;
  }

  TypeEntry& t = types[typeNext];
  typeNext = (typeNext + 1) % TYPE_CACHE;
  t = TypeEntry{};
  t.used = true;
  t.at = millis();
  copyStr(t.hex, sizeof t.hex, hex);

  JsonObject ac = doc["response"]["aircraft"];
  t.known = code == 200 && !ac.isNull();
  if (t.known) {
    snprintf(t.name, sizeof t.name, "%s %s", ac["manufacturer"] | "", ac["type"] | "");
    trimRight(t.name);
    // "Alaska Airlines", "United Express", "Delta Connection", "American Eagle"
    const char* owner = ac["registered_owner"] | "";
    static const char* const kBrands[][2] = {{"Alaska", "ASA"}, {"Delta", "DAL"}, {"United", "UAL"}, {"American", "AAL"}};
    for (auto& b : kBrands)
      if (strstr(owner, b[0])) copyStr(t.brand, sizeof t.brand, b[1]);
  }
  return &t;
}

// Callsign prefixes that fly in several partners' colours.
static bool multiBrand(const char* cs) { return !strncmp(cs, "SKW", 3); }

void brandCallsign(const Flight& f, char* out) {
  if (*f.brand && strlen(f.callsign) > 3) snprintf(out, 9, "%s%s", f.brand, f.callsign + 3);
  else snprintf(out, 9, "%s", f.callsign);
}

// ---------------------------------------------------------------- enrichment

static bool safeKey(const char* s) {
  if (!*s) return false;
  for (; *s; s++) if (!isalnum((unsigned char)*s)) return false;
  return true;
}

static void applyRoute(Flight& f, const RouteEntry* r) {
  f.route = r->known ? Lookup::Known : Lookup::Unknown;
  copyStr(f.airline, sizeof f.airline, r->airline);
  copyStr(f.origin, sizeof f.origin, r->origin);
  copyStr(f.dest, sizeof f.dest, r->dest);
  copyStr(f.originCity, sizeof f.originCity, r->originCity);
  copyStr(f.destCity, sizeof f.destCity, r->destCity);
  f.originLat = r->oLat;
  f.originLon = r->oLon;
  f.destLat = r->dLat;
  f.destLon = r->dLon;
}

static void applyType(Flight& f, const TypeEntry* t) {
  f.type = t->known ? Lookup::Known : Lookup::Unknown;
  copyStr(f.typeName, sizeof f.typeName, t->name);
}

// Fill details for list[0..n) from cache; with allowNetwork, also look up
// misses (bounded). Returns true if anything changed.
static bool enrich(Flight* list, uint8_t n, bool allowNetwork) {
  bool changed = false;
  int budget = allowNetwork ? MAX_LOOKUPS_PER_POLL : 0;
  for (uint8_t i = 0; i < n; i++) {
    Flight& f = list[i];
    if (lookupsPaused()) budget = 0;

    if (f.route == Lookup::Pending) {
      if (!safeKey(f.callsign)) {
        f.route = Lookup::Unknown;
        changed = true;
      } else if (const RouteEntry* r = cachedRoute(f.callsign)) {
        applyRoute(f, r);
        changed = true;
      } else if (budget > 0) {
        budget--;
        if (const RouteEntry* r2 = lookupRoute(f.callsign)) {
          applyRoute(f, r2);
          changed = true;
        }
      }
    }

    // SkyWest: whose colours? The airframe's registered owner says (cached with its type).
    if (!*f.brand && multiBrand(f.callsign) && safeKey(f.hex)) {
      const TypeEntry* t = cachedType(f.hex);
      if (!t && budget > 0) budget--, t = lookupType(f.hex);
      if (t && *t->brand) {
        copyStr(f.brand, sizeof f.brand, t->brand);
        changed = true;
      }
    }

    if (f.type == Lookup::Pending) {
      if (!safeKey(f.hex)) {
        f.type = Lookup::Unknown;
        changed = true;
      } else if (const TypeEntry* t = cachedType(f.hex)) {
        applyType(f, t);
        changed = true;
      } else if (budget > 0) {
        budget--;
        if (const TypeEntry* t2 = lookupType(f.hex)) {
          applyType(f, t2);
          changed = true;
        }
      }
    }
  }
  return changed;
}

// ---------------------------------------------------------------- relevance

static volatile bool quiet;  // quiet hours: polls are further apart

static bool isLight(const Flight& f) {
  if (!strcmp(f.category, "A1") || !strcmp(f.category, "A7")) return true;  // light, rotorcraft
  if (!*f.typeCode) return f.speedKt < 150;
  PlaneFamily fam = planeFamily(f.typeCode);
  return fam == PlaneFamily::LightProp || fam == PlaneFamily::Helicopter;
}

// "ASA1234" -> "ASA"; empty for tail numbers and anything else.
static void airlinePrefix(const char* cs, char out[4]) {
  out[0] = 0;
  if (strlen(cs) < 4) return;
  for (int i = 0; i < 3; i++)
    if (!isalpha((unsigned char)cs[i])) return;
  if (!isdigit((unsigned char)cs[3])) return;
  memcpy(out, cs, 3);
  out[3] = 0;
}

// Feed flags (emergency, military, interesting) are set at fetch; this adds the rest.
static Notable classify(const Flight& f) {
  if (f.notable != Notable::None) return f.notable;
  if (!strcmp(f.category, "B1") || !strcmp(f.category, "B2") || !strcmp(f.category, "B6") ||
      !strcmp(f.category, "B7"))
    return Notable::Unusual;  // glider, balloon, drone, space
  bool light = isLight(f);
  if (*f.typeCode && !light && !seenType(f.typeCode)) return Notable::FirstType;
  char pre[4];
  airlinePrefix(f.callsign, pre);
  if (*pre && !seenAirline(pre)) return Notable::RareAirline;
  if (!strcmp(f.category, "A5")) return Notable::Widebody;
  if (*f.typeCode) {
    PlaneFamily fam = planeFamily(f.typeCode);
    if (fam == PlaneFamily::Widebody || fam == PlaneFamily::Quad) return Notable::Widebody;
  }
  return Notable::None;
}

// 0..1: how much there is to show. Drives dwell time and part of the pick.
static float interest(const Flight& f) {
  float v = 0;
  if (airlineFor(f.callsign)) v += 0.25f;
  else if (*f.callsign || *f.reg) v += 0.1f;
  if (f.route == Lookup::Known && *f.origin && *f.dest) v += 0.3f;
  if (*f.typeCode) v += 0.1f;
  if (f.type == Lookup::Known) v += 0.05f;
  if (isLight(f)) return fminf(v, 0.2f);  // a Cessna circling is never the main event
  return fminf(v + 0.25f, 1.0f);
}

static uint32_t dwellMs(const Flight& f) { return DWELL_MIN_MS + (uint32_t)((DWELL_MAX_MS - DWELL_MIN_MS) * interest(f)); }

// Higher is better: worth-a-look first, then interest, nearness, low altitude,
// and heading our way.
static float score(const Flight& f, float radiusNm) {
  float v = (float)f.notable * 1000 + interest(f) * 100;
  v += 40 * fmaxf(0, 1 - f.distNm / radiusNm);
  v += 10 * fmaxf(0, 1 - f.altFt / 10000.0f);
  float toward = fabsf(fmodf(f.trackDeg - (f.bearingDeg + 180) + 540, 360) - 180);  // 0 = straight at us
  if (toward < 45) v += 10;
  return v;
}

struct Cooldown {
  char hex[8];
  uint32_t until;
};
static Cooldown cooldowns[16];
static uint8_t coolNext;

static bool coolingDown(const char* hex) {
  for (Cooldown& c : cooldowns)
    if (*c.hex && !strcmp(c.hex, hex) && (int32_t)(millis() - c.until) < 0) return true;
  return false;
}

static void coolDown(const char* hex) {
  Cooldown& c = cooldowns[coolNext];
  coolNext = (coolNext + 1) % (sizeof cooldowns / sizeof *cooldowns);
  copyStr(c.hex, sizeof c.hex, hex);
  c.until = millis() + COOLDOWN_MS;
}

// The flight on screen, and why it's there.
static struct {
  char hex[8];
  uint32_t since;
  Notable reason;  // sticky: a first sighting stays "first" for its whole visit
} lead;

// A worth-a-look flight that made way for one overhead: it keeps its reason (its
// type or airline counts as seen by now) and comes back afterwards.
static struct {
  char hex[8];
  Notable reason;
} paused;

static void setLead(const Flight* f) {
  if (*lead.hex && (!f || strcmp(lead.hex, f->hex))) coolDown(lead.hex);
  if (!f) {
    lead.hex[0] = 0;
    return;
  }
  if (!strcmp(lead.hex, f->hex)) return;
  copyStr(lead.hex, sizeof lead.hex, f->hex);
  lead.since = millis();
  lead.reason = f->notable;
  // Remember it, so the same type or airline isn't a "first" again.
  seenAddType(f->typeCode);
  char pre[4];
  airlinePrefix(f->callsign, pre);
  seenAddAirline(pre);
  if (f->notable != Notable::None)
    Serial.printf("pick: %s %s (%s), worth a look (%d): while in range\n", f->hex, f->callsign, f->typeCode, (int)f->notable);
  else
    Serial.printf("pick: %s %s (%s) for %lu s\n", f->hex, f->callsign, f->typeCode, (unsigned long)(dwellMs(*f) / 1000));
}

// Choose what to show from seenNow and build the snapshot: [0] the pick, then
// the next best.
static void pick(Snapshot& s) {
  Settings cfg = settingsGet();
  float radius = fmaxf(1, cfg.radiusNm);
  int cur = -1, best = -1, anyBest = -1;  // best not recently shown; best of the rest regardless
  float scores[MAX_TRACKED];
  float overS[MAX_TRACKED];  // seconds until it's overhead, NAN if it won't be
  int over = -1;             // the one to show as overhead
  bool emergency = false, pausedSeen = false;
  const float leadS = quiet ? OVERHEAD_LEAD_S + (QUIET_FETCH_INTERVAL_MS - FETCH_INTERVAL_MS) / 1000.0f : OVERHEAD_LEAD_S;
  for (uint8_t i = 0; i < seenCount; i++) {
    Flight& f = seenNow[i];
    f.notable = classify(f);
    if (!cfg.notable && f.notable != Notable::Emergency) f.notable = Notable::None;  // turned off on the settings page
    if (!strcmp(f.hex, lead.hex)) {
      cur = i;
      if (f.notable < lead.reason && (cfg.notable || lead.reason == Notable::Emergency))
        f.notable = lead.reason;  // stays a "first" all visit
      lead.reason = f.notable;                                // and can escalate (squawk 7700)
    } else if (*paused.hex && !strcmp(f.hex, paused.hex)) {
      pausedSeen = true;
      if (f.notable < paused.reason && cfg.notable) f.notable = paused.reason;
    }
    if (f.notable == Notable::Emergency) emergency = true;
    scores[i] = score(f, radius);
    overS[i] = f.altFt > OVERHEAD_MAX_FT
                   ? NAN
                   : overheadIn(f.distNm, f.bearingDeg, f.trackDeg, f.speedKt, (int32_t)(millis() - f.posMs) / 1000.0f);
    if (overheadNow(overS[i], leadS) && (over < 0 || fabsf(overS[i]) < fabsf(overS[over]))) over = i;
    if (cur == i) continue;
    if (anyBest < 0 || scores[i] > scores[anyBest]) anyBest = i;
    if (f.notable == Notable::None && coolingDown(f.hex)) continue;  // worth-a-look ignores cooldown
    if (best < 0 || scores[i] > scores[best]) best = i;
  }
  // Everything else had a turn recently: rotate through them anyway rather than
  // sit on one plane. Something is always shown while anything is in range.
  if (best < 0) best = anyBest;

  int show = cur;
  if (cur < 0) {
    show = best;
  } else if (seenNow[cur].notable != Notable::None) {
    if (best >= 0 && seenNow[best].notable > seenNow[cur].notable) show = best;  // only something rarer takes over
  } else if (best >= 0 && seenNow[best].notable != Notable::None) {
    show = best;  // worth a look: don't wait out the dwell
  } else if (best >= 0 && millis() - lead.since >= dwellMs(seenNow[cur])) {
    show = best;  // had its turn; with nothing else around it just stays
  }
  // What you can hear comes first, whatever else is around.
  if (over >= 0 && !emergency) {
    show = cur >= 0 && overheadNow(overS[cur], leadS) && !overheadBeats(overS[over], overS[cur]) ? cur : over;
    if (cur >= 0 && show != cur && seenNow[cur].notable != Notable::None && !overheadNow(overS[cur], leadS)) {
      copyStr(paused.hex, sizeof paused.hex, seenNow[cur].hex);
      paused.reason = seenNow[cur].notable;
      pausedSeen = true;
    }
    if (show != cur) Serial.printf("pick: overhead in %.0f s\n", overS[show]);
  }
  if (!pausedSeen || (show >= 0 && !strcmp(seenNow[show].hex, paused.hex))) paused.hex[0] = 0;
  setLead(show >= 0 ? &seenNow[show] : nullptr);

  s.count = 0;
  if (show < 0) return;
  s.flights[s.count++] = seenNow[show];
  // The rest by score, for the "also" line and so the likely next pick is already looked up.
  // Anything due overhead in the next few minutes goes ahead of them, soonest first.
  for (uint8_t i = 0; i < seenCount; i++)
    if (overS[i] > 0 && overS[i] < 180) scores[i] += 10000 - overS[i];
  bool used[MAX_TRACKED] = {};
  used[show] = true;
  while (s.count < MAX_FLIGHTS) {
    int b = -1;
    for (uint8_t i = 0; i < seenCount; i++)
      if (!used[i] && (b < 0 || scores[i] > scores[b])) b = i;
    if (b < 0) break;
    used[b] = true;
    s.flights[s.count++] = seenNow[b];
  }
}

// ---------------------------------------------------------------- task

static void publish() {
  xSemaphoreTake(lock, portMAX_DELAY);
  shared = work;
  sharedSeq++;
  xSemaphoreGive(lock);
}

// SNTP starts here, on this task, right before the first HTTP request, rather
// than at boot. Core 3.3.6's hostByName() clears lwIP's DNS cache without the
// TCPIP lock the first time it sees an IP; if SNTP's own lookup is pending, its
// callback then runs on this task and lwIP asserts (udp_new_ip_type, "Required
// to lock TCPIP core"). One lookup first settles that state; doing both here
// keeps every DNS call on one task so they can't race each other.
static void startClock() {
  static bool started = false;
  if (started) return;
  IPAddress ip;
  Network.hostByName("pool.ntp.org", ip);
  configTzTime(settingsGet().tz, "pool.ntp.org", "time.nist.gov");
  Serial.println("clock: sntp started");
  started = true;
}

static volatile uint32_t heartbeatMs;
uint32_t flightsHeartbeatMs() { return heartbeatMs; }
static volatile uint32_t lastGoodMs;
uint32_t flightsLastGoodMs() { return lastGoodMs; }

// One poll: adsb.fi, falling back to adsb.lol after repeated failures. Returns
// the delay before the next one: the normal interval, or longer while sources
// are failing or rate limiting (doubling, or as long as Retry-After asks).
void flightsSetQuiet(bool q) { quiet = q; }

static uint32_t pollOnce() {
  static uint8_t failStreak;
  static uint32_t lastOkMs;
  uint32_t start = millis();

  static Snapshot next;
  next = Snapshot{};
  // After FALLBACK_AFTER_FAILS primary failures in a row, try the fallback; once
  // that works, lead with it for a while before giving the primary another go.
  static uint8_t primaryFails;
  static uint32_t fallbackUntil;
  bool fallbackFirst = fallbackUntil && (int32_t)(millis() - fallbackUntil) < 0;
  const Source& first = kSources[fallbackFirst ? 1 : 0];
  const Source& second = kSources[fallbackFirst ? 0 : 1];
  uint32_t retryAfterS = 0;
  int code = fetchAircraft(first, next, retryAfterS);
  const char* from = first.name;
  if (code == 200) {
    if (!fallbackFirst) primaryFails = 0;
  } else {
    if (!fallbackFirst && primaryFails < 255) primaryFails++;
    if (fallbackFirst || primaryFails >= FALLBACK_AFTER_FAILS) {
      char firstError[48];
      copyStr(firstError, sizeof firstError, next.error);
      uint32_t ra2 = 0;
      if (fetchAircraft(second, next, ra2) == 200) {
        code = 200;
        from = second.name;
        retryAfterS = 0;
        fallbackUntil = fallbackFirst ? 0 : millis() + 10UL * 60 * 1000;
        if (fallbackFirst) primaryFails = 0;
      } else {
        copyStr(next.error, sizeof next.error, firstError);
      }
    }
  }

  if (code == 200) {
    otaConfirmIfPending();  // a new image has reached real flight data
    failStreak = 0;
    lastOkMs = lastGoodMs = millis();
    enrich(seenNow, seenCount, false);  // cached details for everything, so the pick can use them
    logbookObserve(seenNow, seenCount, time(nullptr));  // the month log, for the stats page
    pick(next);
    next.ok = true;
    next.updatedMs = millis();
    work = next;
    publish();
    uint8_t n = work.count < ENRICH_COUNT ? work.count : ENRICH_COUNT;
    if (enrich(work.flights, n, true)) publish();  // then look up the pick and the next ones
  } else {
    if (failStreak < 255) failStreak++;
    work.ok = false;  // keep showing the last good list, flagged...
    copyStr(work.error, sizeof work.error, next.error);
    if (work.updatedMs && millis() - work.updatedMs > DROP_STALE_MS) work.count = 0;  // ...until it's too old to mean anything
    publish();
    // Online but nothing has worked for a long time: start over (TLS heap, stuck sockets).
    if (lastOkMs && millis() - lastOkMs > RESTART_AFTER_FAIL_MS) {
      Serial.println("flights: no data for too long, restarting");
      delay(100);
      ESP.restart();
    }
  }
  Serial.printf("poll: %s (%s), %u in range, %u shown, %u with type, %lu ms%s\n", work.ok ? "ok" : work.error, from,
                work.totalInRange, work.count, next.withDesc, (unsigned long)(millis() - start), quiet ? ", quiet" : "");

  uint32_t wait = quiet ? QUIET_FETCH_INTERVAL_MS : FETCH_INTERVAL_MS;
  if (failStreak > 1) wait = FETCH_INTERVAL_MS << (failStreak - 1 < 5 ? failStreak - 1 : 5);
  if (retryAfterS * 1000 > wait) wait = retryAfterS * 1000;
  if (wait > MAX_BACKOFF_MS) wait = MAX_BACKOFF_MS;
  if (!lastOkMs) lastOkMs = start;  // count the restart timer from the first attempt
  return wait;
}

// ---------------------------------------------------------------- weather
// Cloud cover for the sky behind the plane (Open-Meteo, no key), every 15 min.
// Location rounded to ~1 km: plenty for clouds.
static volatile int8_t cloudCover = -1;
static volatile uint32_t cloudCoverMs;
static uint32_t weatherNextMs;

static void pollWeather() {
  uint32_t now = millis();
  if (weatherNextMs && (int32_t)(now - weatherNextMs) < 0) return;
  Settings cfg = settingsGet();
  char url[160];
  snprintf(url, sizeof url, "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f&current=cloud_cover",
           cfg.lat, cfg.lon);
  JsonDocument doc;
  int code = getJson(url, doc, nullptr);
  if (code == 200 && doc["current"]["cloud_cover"].is<int>()) {
    int c = doc["current"]["cloud_cover"];
    cloudCover = c < 0 ? 0 : c > 100 ? 100 : c;
    cloudCoverMs = now;
    weatherNextMs = now + 15 * 60 * 1000UL;
    Serial.printf("weather: cloud cover %d%%\n", (int)cloudCover);
  } else {
    weatherNextMs = now + 2 * 60 * 1000UL;  // retry sooner
    Serial.printf("weather: failed (%d)\n", code);
  }
}

int weatherCloudCover() {
  if (cloudCover < 0 || millis() - cloudCoverMs > 3 * 3600 * 1000UL) return -1;  // stale after 3 h
  return cloudCover;
}

static void fetchTask(void*) {
  for (;;) {
    heartbeatMs = millis();
    if (WiFi.status() != WL_CONNECTED) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    startClock();
    uint32_t start = millis();
    uint32_t wait = pollOnce();
    heartbeatMs = millis();
    pollWeather();
    heartbeatMs = millis();
    healthPoll();
    heartbeatMs = millis();
    otaPoll();  // between polls: the only TLS session open is this one
    heartbeatMs = millis();
#if !SKY_SCENE  // the sky scene draws no ground: nothing to download or prefetch
    groundDownloadStep();  // a few satellite tiles at a time until home is covered
#endif
    heartbeatMs = millis();
    while (millis() - start < wait) {  // in steps, so the heartbeat shows we're alive while backing off
#if SKY_SCENE
      vTaskDelay(pdMS_TO_TICKS(250));
      otaPoll();  // a check asked for from the settings page
      heartbeatMs = millis();
      if (false) {
#else
      // Downloading the ground for a new home: keep at it between polls.
      if (groundStatus().loading) {
#endif
        groundDownloadStep();
      } else {
        groundPrefetchStep();  // tiles for the view and the way ahead, into memory
        groundRoadPoolStep();
        vTaskDelay(pdMS_TO_TICKS(250));
      }
      heartbeatMs = millis();
    }
  }
}

void flightsBegin() {
  lock = xSemaphoreCreateMutex();
  seenNow = (Flight*)ps_malloc(MAX_TRACKED * sizeof(Flight));
  if (!seenNow) seenNow = (Flight*)malloc(MAX_TRACKED * sizeof(Flight));
  seenBegin();
  // TLS needs a deep stack; core 0 alongside the Wi-Fi stack, leaving loop() on core 1.
  xTaskCreatePinnedToCore(fetchTask, "flights", 16384, nullptr, 1, nullptr, 0);
}

bool flightsLatest(Snapshot& out, uint32_t& seenSeq) {
  if (!lock) return false;
  bool fresh = false;
  xSemaphoreTake(lock, portMAX_DELAY);
  if (sharedSeq != seenSeq) {
    out = shared;
    seenSeq = sharedSeq;
    fresh = true;
  }
  xSemaphoreGive(lock);
  return fresh;
}
