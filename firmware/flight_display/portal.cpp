#include "portal.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>

#include "config.h"
#include "net.h"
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

static void handleState() {
  NetInfo n = netInfo();
  Settings s = settingsGet();
  JsonDocument doc;
  doc["mode"] = n.mode == NetMode::Online ? "online" : n.mode == NetMode::Setup ? "setup" : "connecting";
  doc["ssid"] = s.ssid;  // never the password
  doc["ip"] = n.ip;
  doc["joining"] = n.joining;
  doc["message"] = n.message;
  doc["lat"] = serialized(String(s.lat, 5));
  doc["lon"] = serialized(String(s.lon, 5));
  doc["radius"] = s.radiusNm;
  doc["tz"] = s.tz;
  doc["version"] = FW_VERSION;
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
  sendJson(doc);  // reply before the radio leaves this network
  delay(100);
  netJoin(ssid.c_str(), pass.c_str());
}

static void handleSettings() {
  double lat = server.arg("lat").toDouble(), lon = server.arg("lon").toDouble();
  long radius = server.arg("radius").toInt();
  String tz = server.arg("tz");
  if (!server.hasArg("lat") || !server.hasArg("lon") || lat < -90 || lat > 90 || lon < -180 || lon > 180)
    return sendError("Those coordinates don't look right.");
  if (radius < 1 || radius > 50) return sendError("Radius must be 1 to 50 nm.");
  if (tz.isEmpty() || tz.length() >= sizeof(Settings::tz)) return sendError("Choose a time zone.");

  Settings s = settingsGet();
  s.lat = lat;
  s.lon = lon;
  s.radiusNm = (uint16_t)radius;
  strlcpy(s.tz, tz.c_str(), sizeof s.tz);
  bool ok = settingsSave(s);
  configTzTime(s.tz, "pool.ntp.org", "time.nist.gov");  // the flight task picks up the location on its next poll
  Serial.printf("portal: saved location %.5f,%.5f r=%u tz=%s\n", s.lat, s.lon, s.radiusNm, s.tz);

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
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/scan", HTTP_GET, handleScan);
  server.on("/api/wifi", HTTP_POST, handleWifi);
  server.on("/api/settings", HTTP_POST, handleSettings);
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
