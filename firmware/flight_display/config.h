// Behaviour knobs that aren't secret and aren't board-specific.
#pragma once

#ifndef FW_VERSION  // release.sh and test builds can override it
#define FW_VERSION "0.4.5"
#endif

// ---- OTA (ota.cpp, docs/ota_proposal.md)
#define OTA_MANIFEST_URL "https://github.com/hawthorne-ben/flight-display/releases/latest/download/manifest.json"
#define OTA_FIRST_CHECK_MS (10UL * 60 * 1000)      // first check this long after boot
#define OTA_CHECK_HOUR 3                            // then nightly at 03:00 local, plus up to 30 min
#define OTA_CONFIRM_AFTER_MS (30UL * 1000)          // loop() must run this long (and data arrive) to confirm
#define OTA_CONFIRM_DEADLINE_MS (3UL * 60 * 1000)   // a new image unconfirmed this long rolls back
#define OTA_REJECT_DAYS 7                           // a version that rolled back is skipped this long
#define HOSTNAME "flightdisplay"  // -> http://flightdisplay.local

// First-boot defaults when NVS is empty and there's no secrets.h: downtown Seattle.
// The real location is set on the setup page and only ever stored on the device.
#define DEFAULT_LAT 47.6062
#define DEFAULT_LON -122.3321
#define DEFAULT_RADIUS_NM 6
// 15 statute miles. Farther planes are specks, and the ground imagery to cover the
// radius grows with its square (~1,200 tiles at 13 nm).
#define MAX_RADIUS_NM 13
#define DEFAULT_TZ "PST8PDT,M3.2.0,M11.1.0"

// Wi-Fi recovery
#ifndef SKY_SCENE
#define SKY_SCENE 1              // sky panel: 1 = above the clouds (scene.h), 0 = the ground below (clouds.h, ground.h)
#endif
// Sky scene on a wide screen: the scene runs the full width and the text sits on a
// translucent rounded card over it. The SPI screen can't push full frames that
// often, so it keeps the separate text column.
#if SKY_SCENE && defined(BOARD_ES3C43P)
#define CARD_UI 1
#else
#define CARD_UI 0
#endif
#define UI_FPS 10                // loading animation; frames are ~panel-only pushes
#include "board.h"  // may set SKY_STEP_MS
#ifndef SKY_STEP_MS                // boards that draw faster set their own in board.h
#define SKY_STEP_MS 1000         // ground and clouds move this often once there's data
#endif
// Station retries: one loop of our own (the library's auto-reconnect is off, it
// fought ours), waiting this long after a failed attempt, doubling up to the max.
// Routers often refuse the first try or two (AUTH_FAIL / ASSOC_FAIL at full signal).
#define WIFI_RETRY_MIN_MS 2000
#define WIFI_RETRY_MAX_MS 15000
#define WIFI_ATTEMPT_STUCK_MS 20000 // an attempt that hasn't finished by now is restarted
#define SETUP_AFTER_BOOT_MS 60000   // not online yet since boot: show setup this soon
#define SETUP_AFTER_MS (5UL * 60 * 1000)  // was online, then lost it: wait longer (router reboots)
#define SETUP_RETRY_MS 60000        // in setup mode, retry the old network this often (only when no phone is joined)
#define JOIN_TIMEOUT_MS 30000       // how long to try new credentials from the setup page (retrying)
#define FACTORY_RESET_HOLD_MS 10000

#define FETCH_INTERVAL_MS 15000  // feed poll period; be polite to the free API
#define QUIET_FETCH_INTERVAL_MS 60000  // ...and during quiet hours
// Testing touch history: seed one made-up past flight at the first poll. Set to 0 to ship.
#define HISTORY_DEMO 0
#define MAX_FLIGHTS 6            // shown flight + best others, per snapshot
#define MAX_TRACKED 40           // aircraft considered per poll (closest first)
#define HOLD_MAX_MS 20000        // longest a new flight waits for its route/type before showing anyway
#define ENRICH_COUNT 3           // route/type lookups only for the flights on screen
#define MAX_LOOKUPS_PER_POLL 4   // bound adsbdb calls per cycle; the rest wait for the next poll
#define MIN_ALT_FT 300           // ignore aircraft on or near the ground
#define STALE_AFTER_MS 90000     // header dot turns amber when data is older than this
#define DROP_STALE_MS (5UL * 60 * 1000)  // stop showing a flight when data is older than this

// Relevance (PRD 4.3). Each pick stays for a dwell between these, scaled by how
// much there is to say about it (airline, route, type, size): an unidentified
// light aircraft gets the minimum, a fully known airliner close to the maximum.
// Dwell only matters when there's something else to switch to; a lone plane stays.
// "Worth a look" flights (flights.h Notable) stay for as long as they're in range.
#define DWELL_MIN_MS 60000
#define DWELL_MAX_MS (5UL * 60 * 1000)
#define COOLDOWN_MS (10UL * 60 * 1000)  // once rotated off, others go first for this long
// Overhead (overhead.h): low planes whose path crosses this close to home are the ones you hear, so they
// go first, ahead of anything rarer farther off. Only an emergency outranks them.
#define OVERHEAD_NM 0.434f       // 0.5 statute miles, over the ground
#define OVERHEAD_MAX_FT 10000    // higher than this you don't hear it over the arrivals
#define OVERHEAD_LEAD_S 30.0f    // up this long before it arrives: two polls
#define OVERHEAD_AFTER_S 45.0f   // and this long after, while you look up at the screen
#define OVERHEAD_SWITCH_S 5.0f   // two at once: the nearer in time, by at least this much

// Resilience
#define FALLBACK_AFTER_FAILS 2           // primary (adsb.fi) failures in a row before also trying adsb.lol
#define MAX_BACKOFF_MS (5UL * 60 * 1000) // polling slows down to this on repeated failures / 429s
#define LOOKUP_PAUSE_MS 60000            // adsbdb failing: skip route/type lookups for this long
#define RESTART_AFTER_FAIL_MS (20UL * 60 * 1000)  // online but no data this long: reboot
#define TASK_STALL_MS (5UL * 60 * 1000)  // flight task silent this long while online: reboot

#define ROUTE_CACHE 24
#define TYPE_CACHE 48  // also holds SkyWest airframes' brands
#define ROUTE_TTL_MS (6UL * 3600 * 1000)    // callsign -> route
#define UNKNOWN_TTL_MS (1UL * 3600 * 1000)  // re-ask about unknown callsigns/airframes after this

// Night (PRD 4.4). Brightness and palette follow the sun at the configured
// location: day level above SUN_DAY_DEG elevation, night level (and warm) below
// SUN_NIGHT_DEG (civil dusk), eased between. Quiet hours dim to BRIGHT_QUIET
// (or switch the backlight off) and stop the cloud animation; a "worth a look"
// flight lifts it back to night level. Levels and hours are on the settings
// page; these are the first-boot defaults.
#define DEFAULT_BRIGHT_NIGHT_PCT 16  // of full
#define DEFAULT_QUIET_START 23       // local hour
#define DEFAULT_QUIET_END 6
#define SUN_DAY_DEG 6.0f
#define SUN_NIGHT_DEG -6.0f
#define NIGHT_WARMTH 1.0f        // 0 = no shift, 1 = full warm palette at night
#define BRIGHT_QUIET 8           // backlight level (0-255) for "dim" quiet hours

// User button (the Feather's; a long press on the touch screen later).
#define HOLD_SETTINGS_MS 1000    // release after this: show the settings-page QR code
#define HOLD_SETUP_MS 3000       // release after this: open the setup hotspot
#define SETTINGS_QR_MS 60000     // how long the settings QR stays up
#define MANUAL_SETUP_IDLE_MS (10UL * 60 * 1000)  // a setup hotspot opened by hand closes if no phone joins
