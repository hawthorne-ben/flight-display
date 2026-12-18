#include "health.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_system.h>

#include "config.h"
#include "flights.h"
#include "ota.h"

static constexpr uint32_t FIRST_MS = 2 * 60 * 1000UL, EVERY_MS = 60 * 60 * 1000UL, RETRY_MS = 5 * 60 * 1000UL;
// Online with no flight data this long is a fault. Under RESTART_AFTER_FAIL_MS, or the restart would hide it.
static constexpr uint32_t NO_DATA_MS = 14 * 60 * 1000UL;

static char address[161];  // guarded by mux: set by loop(), read by the flight task
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t nextMs = FIRST_MS;
static volatile uint32_t sentAt;  // unix time of the last one that got through
static volatile bool lastOk = true;
static bool toldCrash, toldNoData, asked;

void healthBegin() {
  Preferences p;
  if (!p.begin("health", true)) return;  // nothing set yet
  if (p.isKey("url")) p.getString("url", address, sizeof address);
  p.end();
}

bool healthSetUrl(const char* url) {
  if (*url && (strncmp(url, "https://", 8) || strlen(url) < 12 || strlen(url) >= sizeof address || strpbrk(url, " \r\n\t"))) return false;
  Preferences p;
  if (!p.begin("health", false)) return false;
  const bool ok = *url ? p.putString("url", url) == strlen(url) : !p.isKey("url") || p.remove("url");
  p.end();
  if (!ok) return false;
  portENTER_CRITICAL(&mux);
  strlcpy(address, url, sizeof address);
  portEXIT_CRITICAL(&mux);
  sentAt = 0;
  lastOk = true;
  asked = true;
  nextMs = millis();  // the first one straight away, to show it works
  return true;
}

static bool crashed() {
  switch (esp_reset_reason()) {
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
    case ESP_RST_BROWNOUT: return true;
    default: return false;
  }
}

void healthPoll() {
  const uint32_t now = millis();
  const uint32_t good = flightsLastGoodMs(), quietFor = now - good;  // good 0: none since it started
  const bool noData = quietFor > NO_DATA_MS;
  if (!noData) toldNoData = false;
  const bool due = (int32_t)(now - nextMs) >= 0;
  if (!due && !(noData && !toldNoData && lastOk)) return;
  if (WiFi.status() != WL_CONNECTED) return;
  // Just started and no flights yet: wait for some, or for it to count as a fault.
  if (!good && !noData && !asked) return;
  char url[sizeof address + 8];
  portENTER_CRITICAL(&mux);
  strlcpy(url, address, sizeof url);
  portEXIT_CRITICAL(&mux);
  nextMs = now + EVERY_MS;
  if (!*url) return;

  const bool tellCrash = crashed() && !toldCrash;
  // Healthchecks.io emails at once about a report to /fail.
  if ((noData || tellCrash) && !strncmp(url, "https://hc-ping.com/", 20)) strlcat(url, "/fail", sizeof url);

  char flights[48], body[256];
  if (good) snprintf(flights, sizeof flights, "last flight data %lu min ago", (unsigned long)(quietFor / 60000));
  else strlcpy(flights, "no flight data yet", sizeof flights);
  snprintf(body, sizeof body, "version %s\nup %lu d %lu h %lu min, last start: %s\nWi-Fi %d dBm\nmemory %u KB free, lowest %u KB\n%s\n",
           FW_VERSION, (unsigned long)(now / 86400000), (unsigned long)(now / 3600000 % 24), (unsigned long)(now / 60000 % 60),
           otaResetReason(), WiFi.RSSI(), (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMinFreeHeap() / 1024), flights);

  int code = -1;
  {
    WiFiClientSecure client;
    client.setInsecure();  // as the other fetches: nothing in it is private
    HTTPClient http;
    http.setConnectTimeout(8000);
    http.setTimeout(8000);
    if (http.begin(client, url)) {
      http.addHeader("Content-Type", "text/plain");
      code = http.POST((uint8_t*)body, strlen(body));
      http.end();
    }
  }
  lastOk = code >= 200 && code < 300;
  if (lastOk) {
    const time_t t = time(nullptr);
    sentAt = t > 1700000000 ? (uint32_t)t : 0;
    toldCrash = true;
    toldNoData = noData;
    asked = false;
  } else {
    nextMs = millis() + RETRY_MS;
  }
  Serial.printf("health: %s (%d)\n", lastOk ? "sent" : "failed", code);  // never the address
}

void healthStateJson(JsonObject out) {
  out["on"] = address[0] != 0;
  if (!address[0]) return;
  const char* h = address + 8;
  out["host"] = String(h).substring(0, strcspn(h, "/:?@"));
  out["at"] = (uint32_t)sentAt;
  out["ok"] = (bool)lastOk;
}
