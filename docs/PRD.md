# Flight display: product requirements

Status: draft v0.2, 2026-12-08. The setup page (4.5) is built. OTA (4.6) is deferred pending a hosting and pull-vs-push decision.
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
1. **Calm by default.** Nothing blinks or scrolls. Changes cross-fade. Movement and colour
   are used rarely, so they mean something when they do appear.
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
| Display | Adafruit 3.5" 480x320 HX8357D (SPI) | 4.3" 800x480 IPS, RGB parallel, ST7262-family |
| Input | none | capacitive touch (GT911), BOOT button |
| Enclosure | none | 3D-printed body with a wooden facade (`hardware/`) |

### Flash budget (measured 2026-12-08, arduino-esp32 3.3.6)

| Build | Feather V2 (3.19 MB OTA slot) | ESP32-S3 16 MB (3.0 MB OTA slot) |
|---|---|---|
| Current firmware | 1.16 MB (34%) | 1.12 MB (35%) |
| + setup portal, mDNS, QR, web upload, HTTPS pull update | 1.25 MB (37%) | 1.21 MB (38%) |

Both boards use partition tables with two OTA app slots (`default_8MB`, and
`app3M_fat9M_16MB` with a 9.9 MB FAT partition for assets). About 1.8 MB is left per slot
for the planned features (LVGL or extra fonts, a JPEG decoder for photos, map data). Large
assets such as fonts, map outlines and airline colours go on the FAT partition, not in
the app image.

Vertex had to drop OTA because Bluedroid BLE on a 4 MB board needed the `huge_app`
single-slot layout. Neither condition applies here: no BLE, and 8 to 16 MB of flash.

## 4. MVP (ships 2026-12-25)

### 4.1 Overhead view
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
The one moment the display deliberately asks for attention: a soft accent glow on the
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
Score = closeness + low altitude + heading toward home + "worth a look" bonus. Hold
each pick for a minimum dwell time so the display doesn't flicker between two planes at
similar distances.

### 4.4 Night behaviour
Sunrise and sunset are computed from the configured location. At night the backlight
dims (it doesn't go off by default) and the palette shifts warmer. Optional quiet hours
turn it off entirely.

### 4.5 Setup and connectivity (no app)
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
  airplanes.live and adsb.fi are drop-in fallbacks with the same response format.
- **Routes and airframes:** adsbdb.com, cached on the device (routes for 6 h, airframes
  indefinitely). Callsign-based routes are sometimes stale or missing, which is shown
  honestly as "Route not listed".
- **Rate:** about 4 adsbdb lookups per poll at most. Stay well under any published limit
  and back off on HTTP 429.
- **Privacy:** the home location lives only in device NVS and in queries to the position
  API, never in the firmware image or the update host.

## 9. Open questions
1. ~~Where is home relative to the approach?~~ **Answered:** central Seattle, under
   the **south-flow** final (arrivals to 16L/C/R pass overhead).
   In north flow it's mostly quiet, so the flow indicator should explain why.
2. Is the bootloader in arduino-esp32 3.3.6 built with app rollback enabled? If not,
   use a custom partition and bootloader config, or rely on a "safe boot" counter in NVS.
3. OTA design (deferred for discussion): where to host the images (public GitHub
   releases, or a static bucket), and whether to pull on a schedule, push from the
   settings page, or both.
4. Does the final board's ST7262 variant need any panel-timing changes from the Sunton
   8048S043 defaults? Reviews mention horizontal glitching, so use bounce buffers and tune
   the pixel clock.
5. Final enclosure button access: is BOOT reachable for factory reset through a pinhole?

## 10. Milestones
| Date | Milestone |
|---|---|
| Dec 8 | Dev firmware running on the breadboard screen |
| ~Dec 14 | MVP logic done on the breadboard: ranking, "worth a look", setup portal, OTA |
| On board arrival | Final-board display backend + 800x480 layout |
| ~Dec 20 | Enclosure printed and assembled, burn-in run for 48 h on real SEA traffic |
| Dec 25 | Ships with Wi-Fi and location preloaded, OTA live |
| January | Section 5 features via OTA |
