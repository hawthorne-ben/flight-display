#include "portal.h"
#include "ota.h"
#include "logbook.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>

#include "config.h"
#include "flights.h"
#include "ground.h"
#include "health.h"
#include "net.h"
#include "portal_fonts.h"
#include "portal_page.h"
#include "settings.h"

static WebServer server(80);
static DNSServer dns;
static bool captive;

// Cached scan results so repeated page loads don't each start a scan.
static JsonDocument scanResults;
static uint32_t scanAtMs;
static bool haveScan;

static void sendJson(const JsonDocument& doc, int code = 200) {
  String out;
  serializeJson(doc, out);
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json", out);
}

static void sendError(const char* msg) {
  JsonDocument doc;
  doc["ok"] = false;
  doc["error"] = msg;
  sendJson(doc, 400);
}

static void handlePage() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html", PORTAL_PAGE);
}

template <size_t N>
static void sendFont(const uint8_t (&font)[N]) {
  server.sendHeader("Cache-Control", "max-age=31536000");
  server.send_P(200, "font/woff2", (PGM_P)font, N);
}

static void handleState() {
  NetInfo n = netInfo();
  Settings s = settingsGet();
  JsonDocument doc;
  doc["mode"] = n.mode == NetMode::Online ? "online" : n.mode == NetMode::Setup ? "setup" : "connecting";
  doc["ssid"] = s.ssid;  // never the password
  WifiNet nets[WIFI_NETS];
  const int saved = settingsNets(nets);
  JsonArray names = doc["nets"].to<JsonArray>();
  for (int i = 0; i < saved; i++) names.add(nets[i].ssid);
  doc["ip"] = n.ip;
  doc["joining"] = n.joining;
  doc["message"] = n.message;
  doc["lat"] = serialized(String(s.lat, 5));
  doc["lon"] = serialized(String(s.lon, 5));
  doc["radius"] = s.radiusNm;
  doc["tz"] = s.tz;
  doc["place"] = s.place;
  JsonObject pr = doc["prefs"].to<JsonObject>();
  pr["clock24"] = s.clock24;
  pr["units"] = s.units;
  pr["brightDay"] = s.brightDay;
  pr["brightNight"] = s.brightNight;
  pr["quietMode"] = s.quietMode;
  pr["quietStart"] = s.quietStart;
  pr["quietEnd"] = s.quietEnd;
  pr["notable"] = s.notable;
  GroundStatus g = groundStatus();
  JsonObject gr = doc["ground"].to<JsonObject>();
  gr["have"] = g.have;
  gr["want"] = g.want;
  gr["full"] = g.full;
  gr["loading"] = g.loading;
  doc["cloudCover"] = weatherCloudCover();
  doc["version"] = FW_VERSION;
  otaStateJson(doc["ota"].to<JsonObject>());
  healthStateJson(doc["health"].to<JsonObject>());
  doc["host"] = HOSTNAME;
  sendJson(doc);
}

static void handleScan() {
  JsonDocument doc;
  if (haveScan && millis() - scanAtMs < 30000) {
    sendJson(scanResults);
    return;
  }
  int16_t n = WiFi.scanComplete();
  if (n == WIFI_SCAN_FAILED) {  // not started (or failed): start one
    WiFi.scanNetworks(true);
    doc["scanning"] = true;
    sendJson(doc);
    return;
  }
  if (n == WIFI_SCAN_RUNNING) {
    doc["scanning"] = true;
    sendJson(doc);
    return;
  }
  // Strongest first; the page drops duplicate names.
  scanResults.clear();
  scanResults["scanning"] = false;
  JsonArray arr = scanResults["networks"].to<JsonArray>();
  int order[64];
  int count = n < 64 ? n : 64;
  for (int i = 0; i < count; i++) order[i] = i;
  for (int i = 1; i < count; i++)
    for (int j = i; j > 0 && WiFi.RSSI(order[j]) > WiFi.RSSI(order[j - 1]); j--) std::swap(order[j], order[j - 1]);
  for (int k = 0; k < count; k++) {
    int i = order[k];
    if (WiFi.SSID(i).isEmpty()) continue;  // hidden networks: use "Other network"
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = WiFi.SSID(i);
    o["rssi"] = WiFi.RSSI(i);
    o["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  haveScan = true;
  scanAtMs = millis();
  sendJson(scanResults);
}

static void handleWifi() {
  String ssid = server.arg("ssid"), pass = server.arg("pass");
  if (ssid.isEmpty() || ssid.length() > 32) return sendError("Network name must be 1 to 32 characters.");
  if (!pass.isEmpty() && (pass.length() < 8 || pass.length() > 64))
    return sendError("Wi-Fi passwords are 8 to 64 characters.");
  JsonDocument doc;
  doc["ok"] = true;
  if (server.arg("later") == "1") {  // for another place: saved without trying it
    if (!settingsNetAdd(ssid.c_str(), pass.c_str(), false)) return sendError("It can hold 5 networks. Forget one first.");
    return sendJson(doc);
  }
  if (pass.isEmpty()) {  // a saved one: no need to type its password again
    WifiNet nets[WIFI_NETS];
    const int n = settingsNets(nets);
    for (int i = 0; i < n; i++)
      if (ssid == nets[i].ssid) pass = nets[i].pass;
  }
  sendJson(doc);  // reply before the radio leaves this network
  delay(100);
  netJoin(ssid.c_str(), pass.c_str());
}

static void handleForget() {
  const String ssid = server.arg("ssid");
  if (netInfo().mode == NetMode::Online && ssid == WiFi.SSID()) return sendError("The display is using that network.");
  if (!settingsNetRemove(ssid.c_str())) return sendError("Couldn't forget it.");
  JsonDocument doc;
  doc["ok"] = true;
  sendJson(doc);
}

static void handleHealth() {
  String url = server.arg("url");
  url.trim();
  if (!healthSetUrl(url.c_str())) return sendError("Enter an address that starts with https://");
  JsonDocument doc;
  doc["ok"] = true;
  sendJson(doc);
}

static void handleSettings() {
  double lat = server.arg("lat").toDouble(), lon = server.arg("lon").toDouble();
  long radius = server.arg("radius").toInt();
  String tz = server.arg("tz"), place = server.arg("place");
  if (!server.hasArg("lat") || !server.hasArg("lon") || lat < -90 || lat > 90 || lon < -180 || lon > 180)
    return sendError("Those coordinates don't look right.");
  if (radius < 1 || radius > MAX_RADIUS_NM) return sendError("Radius must be 1 to 13 nm.");  // MAX_RADIUS_NM
  if (tz.isEmpty() || tz.length() >= sizeof(Settings::tz)) return sendError("Choose a time zone.");

  Settings s = settingsGet();
  s.lat = lat;
  s.lon = lon;
  s.radiusNm = (uint16_t)radius;
  strlcpy(s.tz, tz.c_str(), sizeof s.tz);
  strlcpy(s.place, place.c_str(), sizeof s.place);  // label only; cut to fit
  bool ok = settingsSave(s);
  configTzTime(s.tz, "pool.ntp.org", "time.nist.gov");  // the flight task picks up the location on its next poll
  Serial.printf("portal: saved location %.5f,%.5f r=%u tz=%s\n", s.lat, s.lon, s.radiusNm, s.tz);

  JsonDocument doc;
  doc["ok"] = ok;
  if (!ok) doc["error"] = "Couldn't write settings.";
  sendJson(doc, ok ? 200 : 500);
}

static void handlePrefs() {
  auto num = [](const char* k, long lo, long hi, long& out) {
    if (!server.hasArg(k)) return false;
    out = server.arg(k).toInt();
    return out >= lo && out <= hi;
  };
  long day, night, mode, qs, qe;
  if (!num("brightDay", 5, 100, day) || !num("brightNight", 1, 100, night)) return sendError("Brightness must be 1 to 100%.");
  if (!num("quietMode", QUIET_OFF, QUIET_DARK, mode) || !num("quietStart", 0, 23, qs) || !num("quietEnd", 0, 23, qe))
    return sendError("Check the quiet hours.");
  Settings s = settingsGet();
  s.clock24 = server.arg("clock24") == "1";
  long units = server.arg("units").toInt();
  s.units = units >= UNITS_IMPERIAL && units <= UNITS_METRIC ? units : UNITS_IMPERIAL;
  s.notable = server.arg("notable") == "1";
  s.brightDay = day;
  s.brightNight = night;
  s.quietMode = mode;
  s.quietStart = qs;
  s.quietEnd = qe;
  bool ok = settingsSavePrefs(s);
  Serial.printf("portal: saved prefs 24h=%d units=%d bright %ld/%ld quiet %ld %ld-%ld notable=%d\n", s.clock24,
                s.units, day, night, mode, qs, qe, s.notable);
  JsonDocument doc;
  doc["ok"] = ok;
  if (!ok) doc["error"] = "Couldn't write settings.";
  sendJson(doc, ok ? 200 : 500);
}

// Anything unknown: in setup mode, bounce to the setup page so the phone's captive-portal
// check (Apple /hotspot-detect.html, Android /generate_204, Windows /connecttest.txt, ...)
// gets a non-"success" answer and opens the page by itself.
static void handleNotFound() {
  if (captive) {
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
    server.send(302, "text/plain", "");
    return;
  }
  server.send(404, "text/plain", "Not found");
}

void portalBegin() {
  server.on("/", HTTP_GET, handlePage);
  server.on("/f/serif.woff2", HTTP_GET, [] { sendFont(FONT_SERIF); });
  server.on("/f/sans.woff2", HTTP_GET, [] { sendFont(FONT_SANS); });
  server.on("/f/medium.woff2", HTTP_GET, [] { sendFont(FONT_SANS_MEDIUM); });
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/scan", HTTP_GET, handleScan);
  server.on("/api/wifi", HTTP_POST, handleWifi);
  server.on("/api/wifi/forget", HTTP_POST, handleForget);
  server.on("/api/health", HTTP_POST, handleHealth);
  server.on("/api/settings", HTTP_POST, handleSettings);
  server.on("/api/prefs", HTTP_POST, handlePrefs);
  server.on("/api/ota/check", HTTP_POST, [] {  // only asks the board to look on GitHub
    otaRequestCheck();
    JsonDocument doc;
    doc["ok"] = true;
    sendJson(doc);
  });
  server.on("/api/history/clear", HTTP_POST, [] {  // the month log and swipe-back history
    JsonDocument doc;
    doc["ok"] = true;
    doc["files"] = logbookClear();
    sendJson(doc);
  });
  server.onNotFound(handleNotFound);
  server.begin();
}

void portalSetCaptive(bool on) {
  if (on && !captive) {
    dns.setErrorReplyCode(DNSReplyCode::NoError);
    dns.start(53, "*", WiFi.softAPIP());
  } else if (!on && captive) {
    dns.stop();
  }
  captive = on;
}

void portalLoop() {
  if (captive) dns.processNextRequest();
  server.handleClient();
}
