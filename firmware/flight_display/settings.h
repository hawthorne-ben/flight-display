// User settings, stored in NVS so they survive firmware updates and never live in the
// firmware image. On first boot (empty NVS) the defaults come from secrets.h if that
// file exists (handy on the bench), otherwise from config.h.
#pragma once
#include <stdint.h>

struct Settings {
  char ssid[33];
  char pass[65];
  double lat, lon;     // centre of the search circle
  uint16_t radiusNm;
  char tz[64];         // POSIX TZ string
};

void settingsLoad();
Settings settingsGet();                    // thread-safe copy
bool settingsSave(const Settings& s);      // persists and replaces the live copy
void settingsFactoryReset();               // clears Wi-Fi and settings (not the setup password)
bool settingsHaveWifi();
const char* settingsSetupPassword();       // per-device password for the setup hotspot
