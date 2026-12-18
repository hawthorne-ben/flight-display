#pragma once
// Over-the-air updates from GitHub Releases, with bootloader rollback (docs/ota_proposal.md),
// and a small reboot/update history kept in NVS for remote diagnosis.
#include <ArduinoJson.h>
#include <stdint.h>

enum class OtaPhase : uint8_t { Idle, Checking, Downloading, Rebooting };

struct OtaStatus {
  OtaPhase phase;
  uint8_t pct;          // while downloading
  bool pending;         // running a new image that isn't confirmed yet
  char version[16];     // the version being installed, or the newest one seen
  char message[64];     // the last check's result, for the settings page
};

// setup(), early: works out whether the last update rolled back, and logs this boot.
void otaBegin();
// loop(): the confirmation deadline.
void otaLoop(uint32_t nowMs);
// The flight task, between polls: checks on schedule (or when asked) and installs.
void otaPoll();
// After a good flight poll. loop() confirms a new image once it has also kept running
// OTA_CONFIRM_AFTER_MS.
void otaConfirmIfPending();
// The settings page's "Check for updates".
void otaRequestCheck();
OtaStatus otaStatus();
// Why it last started: "power on", "restart", "crash"...
const char* otaResetReason();
// Serial: "ota url <manifest>", "ota check", "ota status".
void otaCommand(const char* args);
// History and update state for /api/state.
void otaStateJson(JsonObject out);
