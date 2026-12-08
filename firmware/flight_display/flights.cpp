#include "flights.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ctype.h>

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
static int getJson(const char* url, JsonDocument& doc, const JsonDocument* filter) {
  WiFiClientSecure client;
  client.setInsecure();  // public, read-only data; skip certificate pinning
  HTTPClient http;
  // HTTP/1.1 (adsb.lol answers HTTP/1.0 with 426 Upgrade Required). 1.1 replies may be
  // chunked, which getStream() doesn't decode, so read the body with getString(): it
  // de-chunks, and the few tens of KB land in PSRAM.
  http.setConnectTimeout(8000);
  http.setTimeout(10000);
  if (!http.begin(client, url)) return -1;
  int code = http.GET();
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

static void insertByDistance(Snapshot& s, const Flight& f) {
  uint8_t i = s.count;
  while (i > 0 && s.flights[i - 1].distNm > f.distNm) i--;
  if (i >= MAX_FLIGHTS) return;
  uint8_t last = s.count < MAX_FLIGHTS ? s.count : MAX_FLIGHTS - 1;
  for (uint8_t j = last; j > i; j--) s.flights[j] = s.flights[j - 1];
  s.flights[i] = f;
  if (s.count < MAX_FLIGHTS) s.count++;
}

// Fills s.flights/count/totalInRange. On failure sets s.error and leaves the
// flight list in an unspecified state (the caller keeps its previous one).
static bool fetchAircraft(Snapshot& s) {
  static JsonDocument filter;
  if (filter.isNull()) {
    for (const char* k : {"hex", "flight", "r", "t", "alt_baro", "baro_rate", "gs", "track", "dst", "dir"}) {
      filter["ac"][0][k] = true;
    }
  }

  Settings cfg = settingsGet();  // read per poll so a location change applies without a restart
  char url[112];
  snprintf(url, sizeof url, "https://api.adsb.lol/v2/point/%.4f/%.4f/%d", cfg.lat, cfg.lon, (int)cfg.radiusNm);
  JsonDocument doc;
  int code = getJson(url, doc, &filter);
  if (code != 200) {
    if (code == -1) snprintf(s.error, sizeof s.error, "can't connect to adsb.lol");
    else if (code == -2) snprintf(s.error, sizeof s.error, "bad response from adsb.lol");
    else snprintf(s.error, sizeof s.error, "adsb.lol HTTP %d", code);
    return false;
  }

  s.count = 0;
  s.totalInRange = 0;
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
    insertByDistance(s, f);
  }
  return true;
}

// ---------------------------------------------------------------- routes

struct RouteEntry {
  bool used, known;
  uint32_t at;
  char callsign[9];
  char airline[40];
  char origin[5], dest[5];
  char originCity[28], destCity[28];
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
static constexpr float EARTH_NM = 3440.065f, NEAR_END_NM = 60, OFF_PATH_NM = 80;
// Airways wander off the great circle, more so on long legs, so allow 20% of the route length.
static constexpr float OFF_PATH_FRACTION = 0.2f;

static float rad(double deg) { return (float)(deg * M_PI / 180.0); }

static float distNm(float lat1, float lon1, float lat2, float lon2) {
  float dLat = lat2 - lat1, dLon = lon2 - lon1;
  float a = sinf(dLat / 2) * sinf(dLat / 2) + cosf(lat1) * cosf(lat2) * sinf(dLon / 2) * sinf(dLon / 2);
  return 2 * EARTH_NM * asinf(fminf(1.0f, sqrtf(a)));
}

static float bearingRad(float lat1, float lon1, float lat2, float lon2) {
  float dLon = lon2 - lon1;
  return atan2f(sinf(dLon) * cosf(lat2), cosf(lat1) * sinf(lat2) - sinf(lat1) * cosf(lat2) * cosf(dLon));
}

static bool routePlausible(JsonObject origin, JsonObject dest) {
  if (origin["latitude"].isNull() || dest["latitude"].isNull()) return true;  // can't tell, trust it
  Settings cfg = settingsGet();
  float hLat = rad(cfg.lat), hLon = rad(cfg.lon);
  float oLat = rad(origin["latitude"].as<double>()), oLon = rad(origin["longitude"].as<double>());
  float dLat = rad(dest["latitude"].as<double>()), dLon = rad(dest["longitude"].as<double>());
  float toO = distNm(oLat, oLon, hLat, hLon), toD = distNm(dLat, dLon, hLat, hLon);
  if (toO < NEAR_END_NM || toD < NEAR_END_NM) return true;
  // Cross-track distance from home to the origin->dest great circle, and home must lie between them.
  float route = distNm(oLat, oLon, dLat, dLon);
  float xt = asinf(sinf(toO / EARTH_NM) *
                   sinf(bearingRad(oLat, oLon, hLat, hLon) - bearingRad(oLat, oLon, dLat, dLon))) * EARTH_NM;
  return fabsf(xt) < fmaxf(OFF_PATH_NM, OFF_PATH_FRACTION * route) && toO < route && toD < route;
}

// nullptr on a network error (try again next poll); otherwise a cache entry,
// which may record that adsbdb doesn't know the callsign.
static const RouteEntry* lookupRoute(const char* cs) {
  char url[80];
  snprintf(url, sizeof url, "https://api.adsbdb.com/v0/callsign/%s", cs);
  JsonDocument doc;
  int code = getJson(url, doc, nullptr);
  if (code != 200 && code != 404) return nullptr;  // adsbdb answers 404 for unknown callsigns

  RouteEntry& r = routes[routeNext];
  routeNext = (routeNext + 1) % ROUTE_CACHE;
  r = RouteEntry{};
  r.used = true;
  r.at = millis();
  copyStr(r.callsign, sizeof r.callsign, cs);

  JsonObject fr = doc["response"]["flightroute"];
  r.known = code == 200 && !fr.isNull();
  if (r.known) {
    copyStr(r.airline, sizeof r.airline, fr["airline"]["name"] | "");
    if (!routePlausible(fr["origin"], fr["destination"])) {
      Serial.printf("route: %s %s-%s is nowhere near here, ignoring it\n", cs,
                    fr["origin"]["iata_code"] | "?", fr["destination"]["iata_code"] | "?");
      return &r;  // known airline, no airports
    }
    airportCode(fr["origin"], r.origin, sizeof r.origin);
    airportCode(fr["destination"], r.dest, sizeof r.dest);
    copyStr(r.originCity, sizeof r.originCity, fr["origin"]["municipality"] | "");
    copyStr(r.destCity, sizeof r.destCity, fr["destination"]["municipality"] | "");
  }
  return &r;
}

// ---------------------------------------------------------------- airframes

struct TypeEntry {
  bool used, known;
  uint32_t at;
  char hex[7];
  char name[48];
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
  int code = getJson(url, doc, nullptr);
  if (code != 200 && code != 404) return nullptr;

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
  }
  return &t;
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
}

static void applyType(Flight& f, const TypeEntry* t) {
  f.type = t->known ? Lookup::Known : Lookup::Unknown;
  copyStr(f.typeName, sizeof f.typeName, t->name);
}

// Fill details from cache; with allowNetwork, also look up misses (bounded).
// Returns true if anything changed.
static bool enrich(Snapshot& s, bool allowNetwork) {
  bool changed = false;
  int budget = allowNetwork ? MAX_LOOKUPS_PER_POLL : 0;
  uint8_t n = s.count < ENRICH_COUNT ? s.count : ENRICH_COUNT;
  for (uint8_t i = 0; i < n; i++) {
    Flight& f = s.flights[i];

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

static void fetchTask(void*) {
  static Snapshot next;
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    startClock();
    uint32_t start = millis();

    next = Snapshot{};
    if (fetchAircraft(next)) {
      enrich(next, false);  // cached details only, so the new positions show at once
      next.ok = true;
      next.updatedMs = millis();
      work = next;
      publish();
      if (enrich(work, true)) publish();  // then fill in whatever was missing
    } else {
      work.ok = false;  // keep showing the last good list, flagged
      copyStr(work.error, sizeof work.error, next.error);
      publish();
    }
    Serial.printf("poll: %s, %u in range, %u shown, %lu ms\n", work.ok ? "ok" : work.error,
                  work.totalInRange, work.count, (unsigned long)(millis() - start));

    uint32_t elapsed = millis() - start;
    if (elapsed < FETCH_INTERVAL_MS) vTaskDelay(pdMS_TO_TICKS(FETCH_INTERVAL_MS - elapsed));
  }
}

void flightsBegin() {
  lock = xSemaphoreCreateMutex();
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
