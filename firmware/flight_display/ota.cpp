#include "ota.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <string.h>
#include <time.h>

#include "board.h"
#include "config.h"
#include "settings.h"

// ---------------------------------------------------------------- diagnostics
// The last DIAG_N boots and update events, in NVS: the serial log is gone after a
// remote reboot, and this shows up on the settings page.
namespace {
enum class Diag : uint8_t { Boot, Installed, Confirmed, RolledBack, BadChecksum, Failed };
const char* const DIAG_NAMES[] = {"boot", "installed", "confirmed", "rolled back", "checksum mismatch", "update failed"};
constexpr int DIAG_N = 8;
struct DiagEntry {
  uint32_t at;     // unix time, 0 if the clock wasn't set yet
  uint8_t kind;
  uint8_t reason;  // esp_reset_reason() for boots
  char ver[14];
};
DiagEntry ring[DIAG_N];
uint8_t head;           // next slot
int8_t bootSlot = -1;   // this boot's entry, stamped once the clock is set
int8_t rollSlot = -1;   // and a rollback found at boot (the reset that caused it can clear the clock)

void diagSave() {
  Preferences p;
  if (!p.begin("diag", false)) return;
  p.putBytes("ring", ring, sizeof ring);
  p.putUChar("head", head);
  p.end();
}

void diagLoad() {
  Preferences p;
  if (!p.begin("diag", true)) return;
  if (p.getBytesLength("ring") == sizeof ring) p.getBytes("ring", ring, sizeof ring);
  head = p.getUChar("head", 0) % DIAG_N;
  p.end();
}

time_t wallNow() {
  time_t t = time(nullptr);
  return t > 1700000000 ? t : 0;
}

int diagAdd(Diag kind, uint8_t reason, const char* ver) {
  int slot = head;
  DiagEntry& e = ring[slot];
  e.at = (uint32_t)wallNow();
  e.kind = (uint8_t)kind;
  e.reason = reason;
  strlcpy(e.ver, ver, sizeof e.ver);
  head = (head + 1) % DIAG_N;
  diagSave();
  return slot;
}

const char* resetName(uint8_t r) {
  switch ((esp_reset_reason_t)r) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "restart";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_EXT: return "reset pin";
    default: return "other";
  }
}
}  // namespace

const char* otaResetReason() { return resetName((uint8_t)esp_reset_reason()); }

#if defined(BOARD_ES3C43P)
// ---------------------------------------------------------------- updates
#include <WiFi.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>
#include <SHA2Builder.h>  // software SHA-256 (mbedtls hides its own behind PSA in this core)

// With rollback enabled the Arduino core would confirm every image before setup();
// returning true leaves it pending until otaConfirmIfPending().
extern "C" bool verifyRollbackLater() { return true; }

namespace {
char urlOverride[200];             // serial "ota url": until the next reboot
volatile bool checkAsked;
volatile bool goodPoll;           // the flight task has had real flight data
bool pending;                      // this image hasn't been confirmed
uint32_t nextCheckMs = OTA_FIRST_CHECK_MS;
OtaStatus status;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

void setStatus(OtaPhase ph, uint8_t pct, const char* ver, const char* msg) {
  portENTER_CRITICAL(&mux);
  status.phase = ph;
  status.pct = pct;
  if (ver) strlcpy(status.version, ver, sizeof status.version);
  if (msg) strlcpy(status.message, msg, sizeof status.message);
  portEXIT_CRITICAL(&mux);
}

String nvsStr(const char* key) {
  Preferences p;
  if (!p.begin("ota", true)) return String();
  String v = p.getString(key, "");
  p.end();
  return v;
}

void nvsPut(const char* key, const char* v) {
  Preferences p;
  if (!p.begin("ota", false)) return;
  p.putString(key, v);
  p.end();
}

// "1.2.3" > "1.2.10"? Numeric per part; missing parts count as 0.
int compareVersions(const char* a, const char* b) {
  for (int i = 0; i < 3; i++) {
    long x = strtol(a, (char**)&a, 10), y = strtol(b, (char**)&b, 10);
    if (x != y) return x < y ? -1 : 1;
    if (*a == '.') a++;
    if (*b == '.') b++;
  }
  return 0;
}

// Open a GET, following redirects (GitHub sends release assets elsewhere).
// Returns the client with its headers read, or null.
esp_http_client_handle_t openGet(const char* url, int& status, int64_t& length) {
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.timeout_ms = 15000;
  cfg.buffer_size = 4096;   // GitHub's signed redirect URLs are long
  cfg.buffer_size_tx = 2048;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  status = -1;
  if (!c) return nullptr;
  for (int hop = 0; hop < 6; hop++) {
    if (esp_http_client_open(c, 0) != ESP_OK) break;
    length = esp_http_client_fetch_headers(c);
    status = esp_http_client_get_status_code(c);
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
      int n;
      esp_http_client_flush_response(c, &n);
      if (esp_http_client_set_redirection(c) != ESP_OK) break;
      continue;
    }
    if (status == 200) return c;
    break;
  }
  esp_http_client_cleanup(c);
  return nullptr;
}

void closeGet(esp_http_client_handle_t c) {
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
}

struct Manifest {
  char version[16];
  char url[256];
  char sha256[65];
  uint32_t size;
};

bool fetchManifest(Manifest& m, char* why, size_t whyLen) {
  const char* url = *urlOverride ? urlOverride : OTA_MANIFEST_URL;
  int st;
  int64_t len;
  esp_http_client_handle_t c = openGet(url, st, len);
  if (!c) {
    snprintf(why, whyLen, st == 404 ? "No releases published yet" : "Couldn't reach the update server (%d)", st);
    return false;
  }
  char buf[1024];
  int got = 0, n;
  while (got < (int)sizeof buf - 1 && (n = esp_http_client_read(c, buf + got, sizeof buf - 1 - got)) > 0) got += n;
  buf[got] = 0;
  closeGet(c);
  JsonDocument doc;
  if (deserializeJson(doc, buf)) {
    snprintf(why, whyLen, "Update manifest unreadable");
    return false;
  }
  strlcpy(m.version, doc["version"] | "", sizeof m.version);
  strlcpy(m.url, doc["url"] | "", sizeof m.url);
  strlcpy(m.sha256, doc["sha256"] | "", sizeof m.sha256);
  m.size = doc["size"] | 0;
  if (!*m.version || !*m.url || strlen(m.sha256) != 64 || !m.size) {
    snprintf(why, whyLen, "Update manifest incomplete");
    return false;
  }
  return true;
}

// A version that rolled back is skipped for OTA_REJECT_DAYS, then tried once more.
bool rejected(const char* ver) {
  Preferences p;
  if (!p.begin("ota", false)) return false;
  String bad = p.getString("bad", "");
  uint32_t at = p.getUInt("badAt", 0);
  bool skip = false;
  if (bad == ver) {
    time_t now = wallNow();
    if (!at && now) p.putUInt("badAt", (uint32_t)now), at = (uint32_t)now;  // date it once the clock is known
    skip = !at || (uint32_t)now - at < OTA_REJECT_DAYS * 86400UL;
  }
  p.end();
  return skip;
}

// Download, check and install; restarts on success.
void install(const Manifest& m) {
  const esp_partition_t* part = esp_ota_get_next_update_partition(nullptr);
  if (!part || part->size < m.size) {
    setStatus(OtaPhase::Idle, 0, m.version, "No room for the update");
    return;
  }
  Serial.printf("ota: installing %s (%lu bytes) into %s\n", m.version, (unsigned long)m.size, part->label);
  setStatus(OtaPhase::Downloading, 0, m.version, "Downloading");
  int st;
  int64_t len;
  esp_http_client_handle_t c = openGet(m.url, st, len);
  if (!c) {
    Serial.printf("ota: download failed (%d)\n", st);
    setStatus(OtaPhase::Idle, 0, m.version, "Download failed");
    diagAdd(Diag::Failed, 0, m.version);
    return;
  }
  esp_ota_handle_t h;
  if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK) {  // erases as it goes
    closeGet(c);
    setStatus(OtaPhase::Idle, 0, m.version, "Couldn't start the update");
    return;
  }
  SHA256Builder sha;
  sha.begin();
  static uint8_t chunk[4096];
  uint32_t total = 0;
  bool ok = true;
  int n;
  while ((n = esp_http_client_read(c, (char*)chunk, sizeof chunk)) > 0) {
    if (total + n > m.size || esp_ota_write(h, chunk, n) != ESP_OK) {
      ok = false;
      break;
    }
    sha.add(chunk, n);
    total += n;
    setStatus(OtaPhase::Downloading, (uint8_t)(total * 100ULL / m.size), nullptr, nullptr);
    // A fast TLS download is all CPU on core 0, shared with the scene helper: without a
    // pause the idle task starves and the watchdog restarts the board.
    vTaskDelay(pdMS_TO_TICKS(2));
  }
  closeGet(c);
  sha.calculate();
  char hex[65];
  sha.getChars(hex);
  if (n < 0 || total != m.size) ok = false;
  bool shaOk = ok && strcasecmp(hex, m.sha256) == 0;
  if (!shaOk) {
    esp_ota_abort(h);
    Serial.printf("ota: %s after %lu of %lu bytes%s\n", ok ? "checksum mismatch" : "download incomplete",
                  (unsigned long)total, (unsigned long)m.size, ok ? "" : "");
    setStatus(OtaPhase::Idle, 0, m.version, ok ? "Update didn't match its checksum" : "Download interrupted");
    diagAdd(ok ? Diag::BadChecksum : Diag::Failed, 0, m.version);
    return;
  }
  if (esp_ota_end(h) != ESP_OK || esp_ota_set_boot_partition(part) != ESP_OK) {  // end() validates the image
    Serial.println("ota: image rejected by esp_ota_end");
    setStatus(OtaPhase::Idle, 0, m.version, "Update image invalid");
    diagAdd(Diag::Failed, 0, m.version);
    return;
  }
  nvsPut("try", m.version);  // the next boot checks it's running this, or that it rolled back
  diagAdd(Diag::Installed, 0, m.version);
  Serial.printf("ota: %s installed, restarting\n", m.version);
  setStatus(OtaPhase::Rebooting, 100, m.version, "Restarting");
  delay(1500);  // let the screen show it
  ESP.restart();
}

void check() {
  setStatus(OtaPhase::Checking, 0, nullptr, "Checking for updates");
  Manifest m;
  char why[64];
  if (!fetchManifest(m, why, sizeof why)) {
    Serial.printf("ota: %s\n", why);
    setStatus(OtaPhase::Idle, 0, nullptr, why);
    return;
  }
  char msg[64];
  if (compareVersions(m.version, FW_VERSION) <= 0) {
    snprintf(msg, sizeof msg, "Up to date (newest is %s)", m.version);
    Serial.printf("ota: %s\n", msg);
    setStatus(OtaPhase::Idle, 0, m.version, msg);
    return;
  }
  if (rejected(m.version)) {
    snprintf(msg, sizeof msg, "Skipping %s: it rolled back", m.version);
    Serial.printf("ota: %s\n", msg);
    setStatus(OtaPhase::Idle, 0, m.version, msg);
    return;
  }
  install(m);
}

// Next 03:00 local, plus up to 30 minutes of jitter, as a millis() deadline.
uint32_t nextNightly() {
  time_t now = wallNow();
  if (!now) return millis() + 3600UL * 1000;  // no clock yet: look again in an hour
  struct tm t;
  localtime_r(&now, &t);
  t.tm_hour = OTA_CHECK_HOUR;
  t.tm_min = (int)(esp_random() % 31);
  t.tm_sec = 0;
  time_t at = mktime(&t);
  if (at <= now + 60) at += 86400;
  return millis() + (uint32_t)(at - now) * 1000UL;
}
}  // namespace

static void confirm();

void otaBegin() {
  diagLoad();
  bootSlot = diagAdd(Diag::Boot, (uint8_t)esp_reset_reason(), FW_VERSION);
  const esp_partition_t* run = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  pending = esp_ota_get_state_partition(run, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
  String tried = nvsStr("try");
  if (tried.length() && tried != FW_VERSION) {
    // An update was installed but this isn't it: it rolled back (or never booted).
    Preferences p;
    if (p.begin("ota", false)) {
      p.putString("bad", tried);
      p.putUInt("badAt", (uint32_t)wallNow());
      p.remove("try");
      p.end();
    }
    rollSlot = diagAdd(Diag::RolledBack, 0, tried.c_str());
    Serial.printf("ota: %s rolled back; skipping it for %d days\n", tried.c_str(), OTA_REJECT_DAYS);
  }
  Serial.printf("ota: running %s from %s%s\n", FW_VERSION, run ? run->label : "?",
                pending ? ", pending confirmation" : "");
  status.pending = pending;
  strlcpy(status.message, pending ? "New version: confirming" : "", sizeof status.message);
}

void otaLoop(uint32_t nowMs) {
  // Confirm from loop() itself, once it has kept running a while after real flight
  // data: the flight task alone can't vouch for a loop() that has hung.
  if (pending && goodPoll && nowMs > OTA_CONFIRM_AFTER_MS) confirm();
  // Unconfirmed too long with Wi-Fi configured: something's wrong with this image.
  if (pending && nowMs > OTA_CONFIRM_DEADLINE_MS && settingsHaveWifi()) {
    Serial.println("ota: not confirmed in time, rolling back");  // the next boot records it
    delay(100);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
}

void otaConfirmIfPending() {
#ifndef OTA_TEST_NODATA  // test builds only: an image that never sees flight data
  goodPoll = true;
#endif
}

static void confirm() {
  if (esp_ota_mark_app_valid_cancel_rollback() != ESP_OK) return;
  pending = false;
  status.pending = false;
  Preferences p;
  if (p.begin("ota", false)) {
    p.remove("try");
    p.end();
  }
  diagAdd(Diag::Confirmed, 0, FW_VERSION);
  setStatus(OtaPhase::Idle, 0, nullptr, "Updated to " FW_VERSION);
  Serial.println("ota: image confirmed");
}

// GitHub takes several TLS handshakes in a row: seconds of CPU on core 0 that the scene helper fills the
// gaps of, so the idle task can starve past the watchdog's 5 s and the board restarts mid-check. Let it,
// for this long; loop() is still watched, and a check that never ends trips TASK_STALL_MS.
static void watchdogRelaxed(bool relaxed) {
  esp_task_wdt_config_t c = {};
  c.timeout_ms = relaxed ? 30000 : CONFIG_ESP_TASK_WDT_TIMEOUT_S * 1000;
  c.idle_core_mask = relaxed ? 0 : 1 << 0;  // as in sdkconfig: core 0's idle task only
  c.trigger_panic = true;
  esp_err_t e = esp_task_wdt_reconfigure(&c);
  if (e != ESP_OK) Serial.printf("ota: watchdog: %s\n", esp_err_to_name(e));
}

void otaPoll() {
  if (bootSlot >= 0 && wallNow()) {  // date this boot's entries once the clock is set
    const uint32_t booted = (uint32_t)wallNow() - millis() / 1000;
    for (int8_t s : {bootSlot, rollSlot})
      if (s >= 0 && !ring[s].at) ring[s].at = booted;
    diagSave();
    bootSlot = rollSlot = -1;
  }
  if (pending) return;  // nothing new until this image is confirmed
  if (!checkAsked && (int32_t)(millis() - nextCheckMs) < 0) return;
  bool asked = checkAsked;
  checkAsked = false;
  if (!asked) nextCheckMs = nextNightly();
  if (WiFi.status() != WL_CONNECTED) return;
  watchdogRelaxed(true);
  // Checking GitHub's certificates takes many small pieces of memory, normally all from the
  // little internal RAM, which Wi-Fi also needs: let them go to PSRAM meanwhile.
  heap_caps_malloc_extmem_enable(64);
  check();
  heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
  watchdogRelaxed(false);
}

void otaRequestCheck() { checkAsked = true; }

OtaStatus otaStatus() {
  portENTER_CRITICAL(&mux);
  OtaStatus s = status;
  portEXIT_CRITICAL(&mux);
  return s;
}

void otaCommand(const char* p) {
  while (*p == ' ') p++;
  if (!strncmp(p, "url", 3)) {
    p += 3;
    while (*p == ' ') p++;
    strlcpy(urlOverride, p, sizeof urlOverride);
    Serial.printf("ota: manifest %s\n", *urlOverride ? urlOverride : OTA_MANIFEST_URL);
  } else if (!strncmp(p, "check", 5)) {
    otaRequestCheck();
    Serial.println("ota: checking on the flight task's next pass");
  } else {
    OtaStatus s = otaStatus();
    Serial.printf("ota: %s, phase %d, %s%s\n", FW_VERSION, (int)s.phase, s.message, s.pending ? ", pending" : "");
    for (int i = 1; i <= DIAG_N; i++) {
      const DiagEntry& e = ring[(head + DIAG_N - i) % DIAG_N];
      if (!e.ver[0]) continue;
      Serial.printf("  %lu %s %s%s%s\n", (unsigned long)e.at, e.ver, DIAG_NAMES[e.kind % 6],
                    e.kind == (uint8_t)Diag::Boot ? ": " : "", e.kind == (uint8_t)Diag::Boot ? resetName(e.reason) : "");
    }
  }
}

#else  // no OTA slots on the Feather build (huge_app): history only
void otaBegin() {
  diagLoad();
  bootSlot = diagAdd(Diag::Boot, (uint8_t)esp_reset_reason(), FW_VERSION);
}
void otaLoop(uint32_t) {}
void otaPoll() {}
void otaConfirmIfPending() {}
void otaRequestCheck() {}
OtaStatus otaStatus() { return OtaStatus{}; }
void otaCommand(const char*) { Serial.println("ota: not on this board"); }
#endif

void otaStateJson(JsonObject out) {
  OtaStatus s = otaStatus();
  static const char* const phases[] = {"idle", "checking", "downloading", "restarting"};
  out["phase"] = phases[(int)s.phase % 4];
  out["pct"] = s.pct;
  out["pending"] = s.pending;
  out["latest"] = s.version;
  out["message"] = s.message;
  JsonArray h = out["history"].to<JsonArray>();
  for (int i = 1; i <= DIAG_N; i++) {  // newest first
    const DiagEntry& e = ring[(head + DIAG_N - i) % DIAG_N];
    if (!e.ver[0]) continue;
    JsonObject o = h.add<JsonObject>();
    o["at"] = e.at;
    o["ver"] = e.ver;
    o["what"] = DIAG_NAMES[e.kind % 6];
    if (e.kind == (uint8_t)Diag::Boot) o["why"] = resetName(e.reason);
  }
}
