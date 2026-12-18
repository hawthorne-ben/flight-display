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
static uint32_t lastRetryMs;     // last begin()
static uint32_t retryDelayMs = WIFI_RETRY_MIN_MS;
// Set by the Wi-Fi event task: a begin() is still scanning / authenticating.
static volatile bool attempting;
static volatile uint32_t attemptEndedMs;
static uint8_t tryNext;          // which saved network to try next; 0 = a new round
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

static void beginAttempt(const char* ssid, const char* pass) {
  // disconnect() on an idle radio only queues a stray "left" event; skip it then.
  if (attempting || WiFi.status() == WL_CONNECTED) WiFi.disconnect();
  attempting = true;
  lastRetryMs = millis();
  WiFi.begin(ssid, pass);
}

static void beginStation() {
  WifiNet nets[WIFI_NETS];
  const int n = settingsNets(nets);
  if (!n) return;
  const WifiNet& w = nets[tryNext % n];
  tryNext = (tryNext + 1) % n;
  if (strcmp(info.trying, w.ssid)) {
    strlcpy(info.trying, w.ssid, sizeof info.trying);
    changed();
  }
  beginAttempt(w.ssid, w.pass);
}

// Down and not in setup: try again once the last attempt has failed and the
// back-off has passed; restart an attempt that has hung.
static void stationRetry(uint32_t now) {
  if (attempting) {
    if (now - lastRetryMs > WIFI_ATTEMPT_STUCK_MS) beginStation();
    return;
  }
  // The other saved networks straight away; back off between rounds.
  const bool newRound = tryNext == 0;
  if (now - attemptEndedMs < (newRound ? retryDelayMs : WIFI_RETRY_MIN_MS)) return;
  beginStation();
  if (newRound) retryDelayMs = min<uint32_t>(retryDelayMs * 2, WIFI_RETRY_MAX_MS);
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
  tryNext = 0;
  // Came up on one of the others: it goes first from now on.
  WifiNet nets[WIFI_NETS];
  const int n = settingsNets(nets);
  const String on = WiFi.SSID();
  for (int i = 1; i < n; i++)
    if (on == nets[i].ssid) settingsNetAdd(nets[i].ssid, nets[i].pass, true);
  strlcpy(info.ip, WiFi.localIP().toString().c_str(), sizeof info.ip);
  info.message[0] = 0;
  if (!mdnsStarted && MDNS.begin(HOSTNAME)) {
    MDNS.addService("http", "tcp", 80);
    mdnsStarted = true;
  }
  Serial.printf("net: online as %s (http://%s.local)\n", info.ip, HOSTNAME);
  changed();
}

// Why the station link dropped or a join failed (esp_wifi reason codes), and the
// access point picked, so flaky joins can be told apart from weak signal.
static void onWifiEvent(arduino_event_id_t event, arduino_event_info_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    uint8_t r = info.wifi_sta_disconnected.reason;
    if (r == WIFI_REASON_ASSOC_LEAVE) return;  // our own disconnect()
    attempting = false;
    attemptEndedMs = millis();
    Serial.printf("net: wifi disconnected, reason %u (%s), rssi %d\n", r, WiFi.disconnectReasonName((wifi_err_reason_t)r),
                  info.wifi_sta_disconnected.rssi);
  } else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    attempting = false;
    retryDelayMs = WIFI_RETRY_MIN_MS;
  } else if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
    Serial.printf("net: wifi associated on channel %u, rssi %d\n", info.wifi_sta_connected.channel, WiFi.RSSI());
  }
}

void netBegin() {
  WiFi.onEvent(onWifiEvent);
  uint64_t mac = ESP.getEfuseMac();
  snprintf(info.apSsid, sizeof info.apSsid, "Flight Display-%02X%02X", (unsigned)((mac >> 32) & 0xFF),
           (unsigned)((mac >> 40) & 0xFF));
  strlcpy(info.apPass, settingsSetupPassword(), sizeof info.apPass);

  WiFi.persistent(false);  // our credentials live in our own NVS namespace
  WiFi.setHostname(HOSTNAME);
  // Scan every channel and join the strongest access point for the name, not the
  // first one heard: the fast default missed the router (NO_AP_FOUND) on some boots
  // and would pick a far mesh node over a near one.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  lostSinceMs = millis();

  // Pick the radio mode once. Switching STA -> AP_STA immediately after bringing the
  // radio up hung the ESP32 (interrupt-watchdog reset loop on every boot).
  if (settingsHaveWifi()) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);  // mains powered; modem sleep only costs join and latency
    WiFi.setAutoReconnect(false);
    info.mode = NetMode::Connecting;
    beginStation();
  } else {
    WiFi.setAutoReconnect(false);
    startSetup();
    WiFi.setSleep(false);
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
  beginAttempt(joinSsid, joinPass);
  return true;
}

static void pollJoin(uint32_t now) {
  if (!joinActive) return;
  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == joinSsid) {
    settingsNetAdd(joinSsid, joinPass, true);  // the ones before it stay saved
    joinActive = false;
    setMessage("Connected to \"%s\". Restarting...", joinSsid);
    restartAtMs = now + 4000;  // long enough to read, and for the page to see it
  } else if (now - joinStartMs <= JOIN_TIMEOUT_MS) {
    // Routers often refuse the first try; keep at it until the timeout.
    if (!attempting && now - attemptEndedMs > WIFI_RETRY_MIN_MS) beginAttempt(joinSsid, joinPass);
  } else {
    joinActive = false;
    info.joining = false;
    setMessage("Couldn't join \"%s\". Check the password and try again.", joinSsid);
    WiFi.disconnect();
    tryNext = 0;
    beginStation();  // back to the saved networks, if any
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
      stationRetry(now);
      if (now - lostSinceMs > (everOnline ? SETUP_AFTER_MS : SETUP_AFTER_BOOT_MS)) {
        startSetup();
        WifiNet nets[WIFI_NETS];
        if (settingsNets(nets) > 1) setMessage("Can't reach any saved network.");
        else setMessage("Can't reach \"%s\".", settingsGet().ssid);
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
      // A round of the saved networks every so often, one after another.
      if (settingsHaveWifi() && clients == 0 &&
          (now - lastRetryMs > SETUP_RETRY_MS || (tryNext && !attempting && now - attemptEndedMs > WIFI_RETRY_MIN_MS)))
        beginStation();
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
