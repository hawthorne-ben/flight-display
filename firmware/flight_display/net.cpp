#include "net.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>

#include "config.h"
#include "portal.h"
#include "settings.h"

// Everything here runs on the loop() task (the web server is polled from loop too), so no locking.
static NetInfo info;
static uint32_t version = 1;

static uint32_t lostSinceMs;     // last time the station link was up (or boot)
static uint32_t lastRetryMs;
static bool mdnsStarted;
static bool everOnline;          // since boot

static bool joinActive;
static char joinSsid[33], joinPass[65];
static uint32_t joinStartMs;
static uint32_t restartAtMs;     // 0 = none

static bool manualSetup;         // hotspot opened from the button
static uint32_t manualIdleSince; // last time a phone was joined (or when it opened)

static void changed() { version++; }

static void setMessage(const char* fmt, const char* arg = "") {
  snprintf(info.message, sizeof info.message, fmt, arg);
  Serial.printf("net: %s\n", info.message);
  changed();
}

static void beginStation() {
  Settings s = settingsGet();
  if (!s.ssid[0]) return;
  WiFi.disconnect();
  WiFi.begin(s.ssid, s.pass);
  lastRetryMs = millis();
}

static void startSetup() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(info.apSsid, info.apPass);
  portalSetCaptive(true);
  info.mode = NetMode::Setup;
  info.apClients = 0;
  Serial.printf("net: setup hotspot \"%s\" up at %s\n", info.apSsid, WiFi.softAPIP().toString().c_str());
  changed();
}

static void stopSetup() {
  manualSetup = false;
  info.manual = false;
  portalSetCaptive(false);
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  Serial.println("net: setup hotspot down");
}

static void goOnline() {
  info.mode = NetMode::Online;
  everOnline = true;
  strlcpy(info.ip, WiFi.localIP().toString().c_str(), sizeof info.ip);
  info.message[0] = 0;
  if (!mdnsStarted && MDNS.begin(HOSTNAME)) {
    MDNS.addService("http", "tcp", 80);
    mdnsStarted = true;
  }
  Serial.printf("net: online as %s (http://%s.local)\n", info.ip, HOSTNAME);
  changed();
}

void netBegin() {
  uint64_t mac = ESP.getEfuseMac();
  snprintf(info.apSsid, sizeof info.apSsid, "Flight Display-%02X%02X", (unsigned)((mac >> 32) & 0xFF),
           (unsigned)((mac >> 40) & 0xFF));
  strlcpy(info.apPass, settingsSetupPassword(), sizeof info.apPass);

  WiFi.persistent(false);  // our credentials live in our own NVS namespace
  WiFi.setHostname(HOSTNAME);
  lostSinceMs = millis();

  // Pick the radio mode once. Switching STA -> AP_STA immediately after bringing the
  // radio up hung the ESP32 (interrupt-watchdog reset loop on every boot).
  if (settingsHaveWifi()) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    info.mode = NetMode::Connecting;
    beginStation();
  } else {
    WiFi.setAutoReconnect(true);
    startSetup();
  }
}

bool netJoin(const char* ssid, const char* pass) {
  if (!ssid || !*ssid || strlen(ssid) > 32 || strlen(pass) > 64) return false;
  strlcpy(joinSsid, ssid, sizeof joinSsid);
  strlcpy(joinPass, pass, sizeof joinPass);
  joinActive = true;
  joinStartMs = millis();
  info.joining = true;
  setMessage("Joining \"%s\"...", joinSsid);
  WiFi.disconnect();
  WiFi.begin(joinSsid, joinPass);
  return true;
}

static void pollJoin(uint32_t now) {
  if (!joinActive) return;
  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == joinSsid) {
    Settings s = settingsGet();
    strlcpy(s.ssid, joinSsid, sizeof s.ssid);
    strlcpy(s.pass, joinPass, sizeof s.pass);
    settingsSave(s);
    joinActive = false;
    setMessage("Connected to \"%s\". Restarting...", joinSsid);
    restartAtMs = now + 4000;  // long enough to read, and for the page to see it
  } else if (now - joinStartMs > JOIN_TIMEOUT_MS) {
    joinActive = false;
    info.joining = false;
    setMessage("Couldn't join \"%s\". Check the password and try again.", joinSsid);
    WiFi.disconnect();
    beginStation();  // back to the saved network, if any
  }
}

void netLoop() {
  uint32_t now = millis();
  if (restartAtMs && (int32_t)(now - restartAtMs) >= 0) ESP.restart();
  pollJoin(now);
  if (joinActive || restartAtMs) return;  // let the attempt play out

  bool up = WiFi.status() == WL_CONNECTED;

  switch (info.mode) {
    case NetMode::Connecting:
    case NetMode::Online:
      if (up) {
        lostSinceMs = now;
        if (info.mode != NetMode::Online) goOnline();
        break;
      }
      if (info.mode == NetMode::Online) {
        info.mode = NetMode::Connecting;
        Serial.println("net: lost the network");
        changed();
      }
      // Auto-reconnect sometimes wedges after a long outage; kick it.
      if (now - lostSinceMs > WIFI_RETRY_MS && now - lastRetryMs > WIFI_RETRY_MS) beginStation();
      if (now - lostSinceMs > (everOnline ? SETUP_AFTER_MS : SETUP_AFTER_BOOT_MS)) {
        startSetup();
        setMessage("Can't reach \"%s\".", settingsGet().ssid);
      }
      break;

    case NetMode::Setup: {
      uint8_t clients = WiFi.softAPgetStationNum();
      if (clients != info.apClients) {
        info.apClients = clients;
        changed();
      }
      if (manualSetup) {  // opened by hand: the station link carries on; close when idle
        if (clients) manualIdleSince = now;
        if (now - manualIdleSince > MANUAL_SETUP_IDLE_MS) netCloseSetup();
        break;
      }
      if (up && settingsHaveWifi()) {  // the old network came back on its own
        stopSetup();
        goOnline();
        break;
      }
      if (settingsHaveWifi() && clients == 0 && now - lastRetryMs > SETUP_RETRY_MS) beginStation();
      break;
    }
  }
}

void netOpenSetup() {
  if (info.mode == NetMode::Setup || joinActive || restartAtMs) return;
  startSetup();
  manualSetup = true;
  info.manual = true;
  manualIdleSince = millis();
  setMessage("Press the button to close this.");
}

void netCloseSetup() {
  if (info.mode != NetMode::Setup || !settingsHaveWifi() || joinActive || restartAtMs) return;
  stopSetup();
  info.message[0] = 0;
  lostSinceMs = millis();
  if (WiFi.status() == WL_CONNECTED) {
    goOnline();
  } else {
    info.mode = NetMode::Connecting;
    beginStation();
    changed();
  }
}

NetInfo netInfo() { return info; }
uint32_t netVersion() { return version; }
