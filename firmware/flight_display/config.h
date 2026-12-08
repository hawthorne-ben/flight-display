// Behaviour knobs that aren't secret and aren't board-specific.
#pragma once

#define FW_VERSION "0.2.0"
#define HOSTNAME "flightdisplay"  // -> http://flightdisplay.local

// First-boot defaults when NVS is empty and there's no secrets.h: downtown Seattle.
// The real location is set on the setup page and only ever stored on the device.
#define DEFAULT_LAT 47.6062
#define DEFAULT_LON -122.3321
#define DEFAULT_RADIUS_NM 6
#define DEFAULT_TZ "PST8PDT,M3.2.0,M11.1.0"

// Wi-Fi recovery
#define UI_FPS 10                // cloud animation; frames are ~panel-only pushes
#define WIFI_RETRY_MS 30000         // re-kick the station connection this often while it's down
#define SETUP_AFTER_BOOT_MS 30000   // not online yet since boot: show setup this soon
#define SETUP_AFTER_MS (5UL * 60 * 1000)  // was online, then lost it: wait longer (router reboots)
#define SETUP_RETRY_MS 60000        // in setup mode, retry the old network this often (only when no phone is joined)
#define JOIN_TIMEOUT_MS 20000       // how long to try new credentials from the setup page
#define FACTORY_RESET_HOLD_MS 10000

#define FETCH_INTERVAL_MS 15000  // adsb.lol poll period; be polite to the free API
#define MAX_FLIGHTS 6            // closest N kept per poll
#define HOLD_MAX_MS 20000        // longest a new flight waits for its route/type before showing anyway
#define ENRICH_COUNT 3           // route/type lookups only for the flights on screen
#define MAX_LOOKUPS_PER_POLL 4   // bound adsbdb calls per cycle; the rest wait for the next poll
#define MIN_ALT_FT 300           // ignore aircraft on or near the ground
#define STALE_AFTER_MS 90000     // header dot turns amber when data is older than this

#define ROUTE_CACHE 24
#define TYPE_CACHE 24
#define ROUTE_TTL_MS (6UL * 3600 * 1000)    // callsign -> route
#define UNKNOWN_TTL_MS (1UL * 3600 * 1000)  // re-ask about unknown callsigns/airframes after this

// Backlight (0-255). Night = [NIGHT_START_HOUR, NIGHT_END_HOUR) local time.
#define BRIGHT_DAY 255
#define BRIGHT_NIGHT 40
#define NIGHT_START_HOUR 22
#define NIGHT_END_HOUR 7
