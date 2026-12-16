# Flight display: product requirements

Status: v0.3, 2026-12-08, firmware 0.3.0. Sections 4.1–4.5 are built and running on the
development board. OTA (4.6) is deferred pending a hosting and pull-vs-push decision. Each
MVP section below now opens with a **Status** line. Where the build deliberately differs
from the original spec, section 4.7 records what changed and why.
Ship date: **2026-12-25** (gift). Later versions ship as over-the-air updates.

## 1. What it is

A small, quiet desk object that tells you about the plane you can hear right now. The
recipient is design-minded and lives under the approach to Seattle–Tacoma International
(SEA), so a steady stream of arrivals passes overhead. It should feel like a piece of
furniture that happens to know about aviation, not like a gadget.

### Who it's for
- **Owner (recipient):** design-oriented, not necessarily an aviation enthusiast. Glances
  at it many times a day and occasionally interacts. Never has to read a manual.
- **Maintainer (builder):** pushes updates remotely and supports it without visiting.

### What the market gets wrong (and why this one is different)
Commercial units (FlightTrackerLED, FlightWall, NearestPlane, PlaneTicker, BBBRadar) assume
that a plane overhead is an occasional event, so they show the nearest one. Under a busy
approach the nearest plane changes every couple of minutes and is usually a routine
737. **This product's core job is curation:** stay calm for routine traffic and get
attention only when something is worth looking up for.

## 2. Principles
1. **Calm by default.** Nothing blinks or scrolls. The only constant motion is a slow,
   dithered cloud deck drifting under the aircraft at 10 fps or less, which reads as
   ambient rather than busy. A new flight replaces the old one only once all its details
   are loaded, so the screen never shows a half-filled card. Colour and the edge glow are
   used rarely, so they mean something when they do appear.
2. **Story over numbers.** Lead with where the plane came from and when it lands. Altitude
   and speed are secondary.
3. **Curate, don't list.** The display decides what matters. The owner can tune it but
   never has to.
4. **No app, no account, no subscription.** Everything works from a phone camera and a
   web page the device serves itself.
5. **Recoverable without the builder.** A Wi-Fi change, power cut, or bad update must not
   leave a dead box on the shelf.

## 3. Hardware

| | Development | Final |
|---|---|---|
| MCU | Feather ESP32 V2 (8 MB flash, 2 MB PSRAM) | ESP32-S3 N16R8 (16 MB flash, 8 MB PSRAM) |
| Board | | LCD Wiki ES3C43P (sold by Hosyond), arrived 2026-12-08 |
| Display | Adafruit 3.5" 480x320 HX8357D (SPI) | 4.3" 800x480 IPS, RGB parallel, ST7262-family, 15.5 MHz pixel clock |
| Input | none | capacitive touch (GT911), BOOT button |
| Enclosure | none | 3D-printed body with a wooden facade (`hardware/`) |

### Flash budget

| Build | Feather V2 (3.19 MB OTA slot) | ESP32-S3 16 MB (3.0 MB OTA slot) |
|---|---|---|
| Firmware 0.3.0 (portal, mDNS, QR, fonts, planes, clouds, PNG logos), 2026-12-08 | 1.43 MB (42%), arduino-esp32 3.3.6 | not yet built |
| + satellite ground, 1.5x fonts, 2026-12-09 | 1.53 MB (45%), arduino-esp32 3.3.6 | 1.65 MB (53%), pioarduino core 4.0.0 |
| + web upload, HTTPS pull update (estimate) | ~1.5 MB (45%) | |

Both boards use partition tables with two OTA app slots (`default_8MB`, and
`app3M_fat9M_16MB` with a 9.9 MB FAT partition for assets). On the Feather, airline
logos live in LittleFS on the 1.5 MB `spiffs` partition, flashed separately with
`tools/fs/flash.sh`; on the final board they're on the 9.9 MB data partition (formatted
LittleFS) and read into PSRAM at boot, so drawing never waits on flash. The ground
imagery is on the SD card: USGS aerial photos (public domain, US only) at z12-z14 and a
USGS road map for the night lights, all downloaded for the watch radius on first boot or
when home or the radius changes, behind a "Downloading the ground" progress screen. The
Feather keeps Sentinel-2 tiles at z12 on its flash. About 1.4 MB is left per slot
for the planned features (LVGL or extra fonts, a JPEG decoder for photos, map data). Large
assets such as fonts, map outlines and airline colours go on the FAT partition, not in
the app image.

Vertex had to drop OTA because Bluedroid BLE on a 4 MB board needed the `huge_app`
single-slot layout. Neither condition applies here: no BLE, and 8 to 16 MB of flash.

## 4. MVP (ships 2026-12-25)

### 4.1 Overhead view
**Status: built, with design changes (see 4.7).** The headline is the city pair
("Los Angeles → Seattle") rather than "origin + time cue". The time cue is a progress
timeline under it: origin code, a line in the brand colour for the distance flown, a
white dot for the aircraft, the destination code, and "lands 4:03 PM · 4 min". This works
for any route, not just SEA arrivals. The landing countdown uses remaining great-circle
distance and ground speed; it hasn't yet been checked against real touchdowns.

Original spec:
- Shows the **most relevant** aircraft (see 4.3), not simply the nearest.
- Headline: origin city and a time cue. For arrivals into SEA, "lands in 2 min" is
  calculated from distance to SEA and ground speed. Otherwise: "from Tokyo · 9 h 40 m
  flight".
- Secondary: airline, flight number, aircraft name ("Boeing 737 MAX 9"), registration,
  altitude, speed.
- Airline colour appears as a single accent stripe, using a table of the common SEA
  carriers with a neutral fallback.
- Up to two other aircraft listed compactly underneath.
- The idle state is a clock plus "Clear skies". There is never a "Scanning..." message.

Acceptance: a typical SEA arrival shows origin city, landing countdown, airline and
aircraft type within one poll of entering range. Counted from the moment the aircraft
data arrives, the countdown is accurate to ±1 minute for aircraft on final approach.

### 4.2 "Worth a look" signal
**Status: built.** The criteria, highest priority first:
1. **Emergency:** squawk 7700/7600/7500 or an emergency status. Red tag and glow.
2. **Military:** adsb.lol database flag.
3. **Rare sight:** gliders, balloons, drones or space vehicles (ADS-B category), or
   adsb.lol's "interesting" flag.
4. **First [type] seen here:** a type this display has never shown. Light aircraft and
   helicopters are excluded because they tend to loiter.
5. **Rare visitor:** an airline callsign prefix this display has never shown.
6. **Widebody:** the type families above, or ADS-B category A5 (heavy).

"Seen" types and airlines persist in NVS, pre-seeded with everyday North American
traffic so the first week isn't all firsts. Widebody types aren't seeded, so each gets
one "first" early on. The signal is a filled tag under the airline name plus a soft
glow around the screen edge.

**Change from spec:** a worth-a-look flight stays on screen for as long as it's in range,
with no timeout, and only a higher-priority one takes over. There's no "one signal every
few minutes" limit. Not yet measured: how often it fires over a typical SEA hour.

Original spec: the one moment the display deliberately asks for attention: a soft accent glow on the
frame edge, plus a short label such as "Widebody", "First time seen" or "Rare visitor".
It fires for:
- widebodies (A330/A350/B767/B777/B787/B747/A380)
- airlines outside the everyday SEA set
- an aircraft type not seen before on this device
- military and government aircraft
- emergency squawks (7500/7600/7700), which use a distinct red treatment

At most one signal every few minutes. Routine traffic never triggers it.

Acceptance: over a typical hour of SEA arrivals, the signal fires a handful of times,
not on every plane. The thresholds can be tuned in `config.h`.

### 4.3 Relevance ranking
**Status: built.** Score = worth-a-look class (dominant) + interest + closeness + low
altitude + heading toward home. *Interest* (0–1) measures how much there is to show:
a known airline, a known route, a known type, and size. Light aircraft are capped low.
Each pick's dwell time scales with interest, from 1 min (an unidentified light aircraft)
to 5 min (a fully identified airliner). When dwell runs out, the display moves to the
best plane not shown in the last 10 minutes, or to the best of the rest if all were
shown recently. A plane that is alone in range stays until it leaves, so something is
always on screen while anything is nearby. Knobs: `DWELL_MIN_MS`, `DWELL_MAX_MS`,
`COOLDOWN_MS` in `config.h`.

**Overhead comes first.** A plane below 10,000 ft whose path crosses within half a mile of
home takes the screen from 30 s before it arrives to 45 s after, ahead of any rarer one;
only an emergency outranks it. A worth-a-look flight it interrupts comes back afterwards
with its tag. The path is predicted from track and speed, because an arrival crosses that
circle in about 20 s and polls are 15 s apart. Knobs: `OVERHEAD_*` in `config.h`.

Original spec: score = closeness + low altitude + heading toward home + "worth a look" bonus. Hold
each pick for a minimum dwell time so the display doesn't flicker between two planes at
similar distances.

### 4.4 Night behaviour
**Status: built, quiet hours dim rather than switch off.** Brightness follows the sun's
elevation at the configured location. It's full above +6°, falls to `BRIGHT_NIGHT` (40)
below −6° (civil dusk), and eases between geometrically. The palette warms by the same
curve, applied as a channel tint just before each push. Quiet hours (23:00–06:00 by
default) drop the backlight to `BRIGHT_QUIET` (8) and stop the cloud animation; a
worth-a-look flight lifts it back to night level. Setting `BRIGHT_QUIET` to 0 gives the
"off entirely" behaviour. The hours are compile-time settings until the settings page
grows them.

Original spec: sunrise and sunset are computed from the configured location. At night the backlight
dims (it doesn't go off by default) and the palette shifts warmer. Optional quiet hours
turn it off entirely.

### 4.5 Setup and connectivity (no app)
**Status: built.** Done: the QR code, captive portal, per-device AP password, NVS-only
credentials and location, background retry of the old network, and factory reset.

The settings page (`http://flightdisplay.local` or the IP address) has:
- **Location:** address search (OpenStreetMap Nominatim, run in the phone's browser),
  which also sets the time zone (Open-Meteo), plus a coordinates fallback and a radius
  slider (1-13 nm, i.e. up to 15 miles; the ground download grows with its square).
- **Display:** 12- or 24-hour clock, units (ft/kt/nm or m/km/h/km), day and night
  brightness, quiet hours (off, dim, or screen off, with start and end hours), and the
  "worth a look" switch. Emergencies always show.

The button (the Feather's user button, a long press on touch later):
- Hold 1 s: a QR code for the settings page.
- Hold 3 s: the setup hotspot opens with the saved network kept. It closes on a button
  press, or after 10 min with no phone joined.
- Hold 10 s: factory reset.

A screen shows what letting go will do while the button is held.

Differences from the spec:
- Setup mode opens 30 s after boot if the device has never got online, or after 5 min
  offline if it has been online. The quick first case suits unboxing.
- Address search needs internet, so it isn't available on the setup hotspot. The page
  says so and offers coordinates there.

Not done: worth-a-look *sensitivity* (it's on or off), and touch.

**Ships preconfigured.** The builder enters the recipient's Wi-Fi details and location
through the setup page before wrapping, so it works when unboxed. These are stored in
NVS, **not compiled into the firmware**. That keeps public firmware images free of
secrets and means updates never overwrite them.

**Setup mode** starts when there are no stored Wi-Fi details, or when the stored network
has been unreachable for 5 minutes:
1. The device brings up its own access point, `Flight Display-XXXX`, with a random
   WPA2 password generated per device and stored in NVS.
2. The screen shows **"Scan to set up"** and a QR code in the standard
   `WIFI:T:WPA;S:<ssid>;P:<pass>;;` format. iOS and Android cameras join a network from
   this natively.
3. The phone's captive-portal check opens the setup page automatically (DNS catch-all).
   The page lists nearby networks, asks for the password, and confirms the location
   (pre-filled).
4. On save, the device joins the network, shows "Connected", and drops the access point.

It keeps retrying the old network in the background while in setup mode, so a router
reboot recovers on its own without anyone scanning anything.

**Settings page during normal use:** the device serves `http://flightdisplay.local` and
its IP address. A long press on the screen shows a QR code for the IP URL, since `.local`
is unreliable on Android. Settings: location and radius, units, night and quiet hours,
brightness, "worth a look" sensitivity, and Wi-Fi.

**Factory reset:** hold BOOT for 10 s. This clears Wi-Fi and settings and opens setup mode.

Acceptance: a person with only a phone can move the device to a new Wi-Fi network in
under 2 minutes with no instructions beyond what's on the screen.

### 4.6 Updates over the air
**Status: not started; deferred** (see open question 3). The version is shown in the
serial log and on the settings page's state API.

- **Pull (primary):** once a night during quiet hours, the device fetches a small JSON
  manifest over HTTPS: `{version, url, sha256, min_version}`. If the version is newer,
  it downloads the image to the inactive slot, verifies the SHA-256, switches slots and
  reboots. The builder publishes by uploading a release. The host must be reachable
  without auth, so use a public repo or a static host; firmware contains no secrets per
  4.5.
- **Push (fallback):** the settings page has a firmware upload form, so an update can be
  installed from a laptop on the same network.
- **Safety:** the new image must reach "Wi-Fi connected + first poll succeeded" within 2
  minutes and mark itself valid. Otherwise the bootloader rolls back to the previous slot.
  Rollback support in the Arduino core build still needs confirming; see the open
  questions.
- The current version is shown on the settings page and in the serial log.

### 4.7 Built differently from the spec, or beyond it
| Spec | As built | Why |
|---|---|---|
| Airline colour as a single accent stripe | Airline logo tile (from flash), flight number and route arrow in the brand colour, branded tail fin on the aircraft | Stronger brand recognition at a glance; logos aren't in the public repo (trademarks) |
| Text-only card | Top-down vector aircraft (8 families picked from the ICAO type) taking ~38% of the screen, rotated to its track, inside a ring with a dot at the bearing from home | Plane-first visual identity |
| Idle: clock plus "Clear skies" | Drifting two-layer dithered clouds plus "Nothing nearby"; the clock is always top-left | Delight; matches the headlands-lamp style |
| Never show "Scanning..." | A small jet crossing the clouds, "Looking up..." with progress pips for Wi-Fi, clock and flights | Boot takes 10–20 s; an honest animated wait beats a blank screen |
| Cross-fades between flights | The current flight is held until the next one's route and type have loaded (up to 20 s) | Avoids a bare callsign appearing and then jumping |
| — | Route plausibility filter: an adsbdb route is used only if home is near an endpoint or roughly under the path | adsbdb keys routes by callsign, and reused flight numbers produced e.g. "Tampa → New Orleans" over Seattle |
| — | "Unidentified aircraft" for targets with no callsign or registration (TIS-B `~` addresses) | The raw hex means nothing to anyone |
| Distance and direction as separate stats | One row: "1.8 nm away NW" and an arrow pointing that way | Reads as a sentence |
| Fonts unspecified | Crimson Pro (words) and JetBrains Mono (numbers), 4-bit antialiased | Shared visual language with Vertex |

## 5. Planned (January, via OTA)
- **Landing-direction indicator.** SEA runs south flow (landing 16L/C/R) or north flow
  (34L/C/R) depending on wind. The current flow is inferred from arrivals' tracks and shown
  as a small mark. It explains quiet days, since one flow passes overhead and the other
  doesn't, and works as an ambient weather hint. Runway assignment comes later.
- **Seattle specials.** Boeing test and delivery flights from Boeing Field (BFI) and Paine
  Field (PAE), the 747 Dreamlifter, Kenmore Air floatplanes, special liveries.
  Recognised from callsign, operator and registration patterns that must be verified
  against real traffic.
- **Approach map view.** A line drawing of the Puget Sound shoreline, SEA runway
  centrelines and the home location, with live aircraft as dots and short trails. It
  fills the 800x480 screen and is the visual centrepiece. Rotates in occasionally, or on
  tap.
- **Evening summary.** After sunset, one card: "Today: 312 arrivals from 41 cities.
  Farthest: Singapore. New type: A350-1000."
- **Collection.** A running list of aircraft types and airlines seen, with first-seen
  dates, on the device and on the settings page.
- **Touch.** Tap the current aircraft for details (photo if available, full route, age of
  airframe). Swipe through the queue. Long press for the settings QR.
- **Photos** in the detail view, via adsbdb's thumbnail URLs and on-device JPEG decode.

## 6. Later / maybe
- Follow a specific flight entered on the settings page ("Mum's flight"), with progress
  and ETA, then back to local skies.
- Airport weather at SEA.
- A seasonal or ambient idle animation (only if it can be done tastefully).

## 7. Not doing
- **Sounds.** Grating with a constant stream of traffic.
- **Scrolling text.** It reads as a gadget. Text fits or gets truncated cleanly.
- **Departure boards and airport views.** This is about the sky above the house, not the
  airport.
- **Rocket launches.** Not relevant here.
- **A companion app or account.**

## 8. Data sources and limits
- **Positions:** adsb.lol (`/v2/point/{lat}/{lon}/{nm}`), no key, polled every 15 s.
  After two failures in a row the device falls back to adsb.fi
  (`opendata.adsb.fi/api/v3/lat/{lat}/lon/{lon}/dist/{nm}`, same format) and leads with it
  for 10 minutes. airplanes.live now requires an API key (HTTP 403), so it's not used.
- **Routes and airframes:** adsbdb.com, cached on the device (routes for 6 h, airframes
  indefinitely). Callsign-based routes are sometimes stale or missing, which is shown
  honestly as "Route not listed".
- **Rate:** about 4 adsbdb lookups per poll at most, only for the shown flight and the next
  likely picks. On failures, polling backs off by doubling up to 5 min, or as long as
  `Retry-After` asks. adsbdb trouble pauses lookups for a minute.
- **Resilience:**
  - After 5 minutes without data, the display says "Can't reach flight data" instead of
    showing an old plane.
  - It reboots itself after 20 minutes online with no data, or if the flight task goes
    silent for 5 minutes.
- **Privacy:** the home location lives only in device NVS and in queries to the position
  API, never in the firmware image or the update host.

## 9. Open questions
1. ~~Where is home relative to the approach?~~ **Answered:** central Seattle, under
   the **south-flow** final (arrivals to 16L/C/R pass overhead).
   In north flow it's mostly quiet, so the flow indicator should explain why.
2. Is the bootloader in arduino-esp32 3.3.6 built with app rollback enabled? If not,
   use a custom partition and bootloader config, or rely on a "safe boot" counter in NVS.
   The final board now builds with pioarduino and a custom sdkconfig, so
   `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` can simply be turned on there.
3. OTA design (deferred for discussion): where to host the images (public GitHub
   releases, or a static bucket), and whether to pull on a schedule, push from the
   settings page, or both.
4. ~~Does the final board's ST7262 variant need any panel-timing changes from the Sunton
   8048S043 defaults?~~ **Answered:** the vendor demo's timing works (4/8/8 porches, falling
   edge, 15.5 MHz); below about 15 MHz the panel falls into its own colour test. The
   reviewed "horizontal glitching" was flash access stalling the panel's PSRAM reads; it's
   fixed by building with pioarduino and running code from PSRAM (see README).
5. Final enclosure button access: is BOOT reachable for factory reset through a pinhole?

## 10. Milestones
| Date | Milestone |
|---|---|
| Dec 8 | Dev firmware running on the breadboard screen |
| ~Dec 14 | MVP logic done on the breadboard: ranking, "worth a look", setup portal, OTA. **Done Dec 8 except OTA.** |
| On board arrival | Final-board display backend + 800x480 layout. **Done Dec 9.** |
| ~Dec 20 | Enclosure printed and assembled, burn-in run for 48 h on real SEA traffic |
| Dec 25 | Ships with Wi-Fi and location preloaded, OTA live |
| January | Section 5 features via OTA |
