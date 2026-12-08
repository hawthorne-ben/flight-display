#include "settings.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_random.h>

#include "config.h"
#if __has_include("secrets.h")
#include "secrets.h"  // bench defaults only; leave it out of builds you ship
#endif
// An untouched copy of secrets.example.h counts as no secrets at all, so its
// placeholders ("your-network", the JFK test point) are never used or saved.
#if defined(WIFI_SSID) && __has_builtin(__builtin_strcmp)
#define SECRETS_REAL (__builtin_strcmp(WIFI_SSID, "your-network") != 0 && WIFI_SSID[0] != 0)
#elif defined(WIFI_SSID)
#define SECRETS_REAL (strcmp(WIFI_SSID, "your-network") != 0)
#else
#define SECRETS_REAL false
#endif

static Settings current;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static char setupPass[11];

static void defaults(Settings& s) {
  memset(&s, 0, sizeof s);
  s.lat = DEFAULT_LAT;
  s.lon = DEFAULT_LON;
  s.radiusNm = DEFAULT_RADIUS_NM;
  strlcpy(s.tz, DEFAULT_TZ, sizeof s.tz);
#ifdef WIFI_SSID
  if (SECRETS_REAL) {
    strlcpy(s.ssid, WIFI_SSID, sizeof s.ssid);
    strlcpy(s.pass, WIFI_PASS, sizeof s.pass);
#ifdef HOME_LAT
    s.lat = HOME_LAT;
    s.lon = HOME_LON;
    s.radiusNm = RADIUS_NM;
#endif
#ifdef TZ_INFO
    strlcpy(s.tz, TZ_INFO, sizeof s.tz);
#endif
  }
#endif
}

void settingsLoad() {
  Settings s;
  defaults(s);
  bool complete = false;
  Preferences p;
  if (p.begin("cfg", false)) {
    complete = p.isKey("ssid") && p.isKey("lat") && p.isKey("tz");
    if (p.isKey("ssid")) {
      p.getString("ssid", s.ssid, sizeof s.ssid);
      p.getString("pass", s.pass, sizeof s.pass);
    }
    if (p.isKey("lat")) {
      s.lat = p.getDouble("lat", s.lat);
      s.lon = p.getDouble("lon", s.lon);
      s.radiusNm = p.getUShort("radius", s.radiusNm);
    }
    if (p.isKey("tz")) p.getString("tz", s.tz, sizeof s.tz);
    p.end();
  }
  portENTER_CRITICAL(&mux);
  current = s;
  portEXIT_CRITICAL(&mux);
  // Persist real secrets.h values on first boot, so a later build without secrets.h
  // (e.g. an OTA update) keeps them. Built-in defaults are never written: NVS only
  // ever holds values someone actually chose.
  if (!complete && SECRETS_REAL) settingsSave(s);

  // The setup-hotspot password is generated once per device and kept across factory resets.
  Preferences d;
  d.begin("dev", false);
  if (d.getString("appass", setupPass, sizeof setupPass) == 0) {
    static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";  // no 0/o, 1/l/i
    for (int i = 0; i < 10; i++) setupPass[i] = alphabet[esp_random() % (sizeof alphabet - 1)];
    setupPass[10] = 0;
    d.putString("appass", setupPass);
  }
  d.end();
}

Settings settingsGet() {
  portENTER_CRITICAL(&mux);
  Settings s = current;
  portEXIT_CRITICAL(&mux);
  return s;
}

bool settingsSave(const Settings& s) {
  Preferences p;
  if (!p.begin("cfg", false)) return false;
  bool ok = p.putString("ssid", s.ssid) == strlen(s.ssid) && p.putString("pass", s.pass) == strlen(s.pass) &&
            p.putDouble("lat", s.lat) && p.putDouble("lon", s.lon) && p.putUShort("radius", s.radiusNm) &&
            p.putString("tz", s.tz) == strlen(s.tz);
  p.end();
  portENTER_CRITICAL(&mux);
  current = s;
  portEXIT_CRITICAL(&mux);
  return ok;
}

void settingsFactoryReset() {
  Preferences p;
  if (p.begin("cfg", false)) {
    p.clear();
    p.end();
  }
}

bool settingsHaveWifi() {
  portENTER_CRITICAL(&mux);
  bool have = current.ssid[0] != 0;
  portEXIT_CRITICAL(&mux);
  return have;
}

const char* settingsSetupPassword() {
  return setupPass;
}
