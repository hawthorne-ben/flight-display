// Copy to secrets.h (gitignored) and fill in. ESP32 is 2.4 GHz only.
#pragma once
#define WIFI_SSID "your-network"
#define WIFI_PASS "your-password"

// Centre of the search circle (decimal degrees) and its radius in nautical miles.
// The example point is JFK, handy for testing because there is always traffic.
#define HOME_LAT 40.6413
#define HOME_LON -73.7781
#define RADIUS_NM 15

// POSIX TZ string for the clock and night dimming, e.g.
// "PST8PDT,M3.2.0,M11.1.0"  "EST5EDT,M3.2.0,M11.1.0"  "CST6CDT,M3.2.0,M11.1.0"
#define TZ_INFO "EST5EDT,M3.2.0,M11.1.0"
