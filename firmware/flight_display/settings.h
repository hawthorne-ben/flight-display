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
  char place[48];      // what the address lookup called the location; display only, may be empty

  // Display preferences (settings page)
  bool clock24;        // 24-hour clock
  uint8_t units;       // UNITS_IMPERIAL (ft, mph, mi), UNITS_AVIATION (ft, kt, nm) or UNITS_METRIC
  uint8_t brightDay;   // backlight percent in daylight, 5-100
  uint8_t brightNight; // backlight percent after dusk, 1-100
  uint8_t quietMode;   // QUIET_OFF, QUIET_DIM or QUIET_DARK
  uint8_t quietStart;  // local hour, 0-23
  uint8_t quietEnd;
  bool notable;        // "worth a look" badges and holds (emergencies always show)
};

enum : uint8_t { QUIET_OFF = 0, QUIET_DIM = 1, QUIET_DARK = 2 };
enum : uint8_t { UNITS_IMPERIAL = 0, UNITS_AVIATION = 1, UNITS_METRIC = 2 };

// Saved networks, in the order they're tried: the one it was last on comes first, and is the
// ssid and pass in Settings. Call these from loop() only.
constexpr int WIFI_NETS = 5;
struct WifiNet {
  char ssid[33];
  char pass[65];
};
int settingsNets(WifiNet out[WIFI_NETS]);  // returns how many
// Adds a network, first or last, or updates its password. First drops the last if full; last refuses.
bool settingsNetAdd(const char* ssid, const char* pass, bool first);
bool settingsNetRemove(const char* ssid);

void settingsLoad();
Settings settingsGet();                    // thread-safe copy
bool settingsSave(const Settings& s);      // persists Wi-Fi + location and replaces the live copy
bool settingsSavePrefs(const Settings& s); // persists display preferences and replaces the live copy
void settingsFactoryReset();               // clears Wi-Fi and settings (not the setup password)
bool settingsHaveWifi();
uint32_t settingsVersion();               // changes on every save, so the screen can re-apply them
const char* settingsSetupPassword();       // per-device password for the setup hotspot
