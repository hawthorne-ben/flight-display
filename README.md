# Flight display

A desk display that shows the aircraft closest to you: callsign, airline, route,
airframe, altitude, speed, distance and which way to look, plus the next two
nearest flights.

- Positions come from [adsb.lol](https://api.adsb.lol), a free community ADS-B feed
  with no API key, polled every 15 s.
- Routes and airframe names come from [adsbdb.com](https://www.adsbdb.com), cached
  on the device. Routes are looked up by callsign, so they are occasionally stale
  or missing (shown as "Route not listed").

## Layout

```
firmware/platformio.ini       build for the final board (ES3C43P)
firmware/bringup_es3c43p/     panel bring-up and stress test sketch for the ES3C43P
firmware/flight_display/
  flight_display.ino          setup/loop: Wi-Fi, clock, redraw, night dimming
  board.h                     pick the board/screen + its pins, UI scale
  config.h                    poll rate, cache sizes, brightness schedule
  secrets.example.h           optional bench defaults (Wi-Fi, location, time zone)
  settings.{h,cpp}            Wi-Fi + location in NVS (survives updates, not in the firmware)
  net.{h,cpp}                 Wi-Fi state machine: connect, recover, fall back to setup hotspot
  portal.{h,cpp}, portal_page.h  the device's own web page (setup + settings)
  display.h                   3-function display interface
  display_feather_hx8357.cpp  backend for the Adafruit 3.5" HX8357D breakout
  display_es3c43p_rgb.cpp     backend for the ES3C43P's 4.3" 800x480 RGB panel
  flights.{h,cpp}             background fetch task + route/type caches
  ui.{h,cpp}                  renders whole frames into a PSRAM canvas
tools/preview/                renders the UI on the Mac with fake flights
```

The UI draws into an off-screen RGB565 framebuffer of `SCREEN_W` x `SCREEN_H` and calls
`displayPush()`. The layout is designed at 480x320 and scaled by `UI_SCALE_NUM/DEN` from
`board.h` (1x on the Feather, 1.5x on the ES3C43P, with fonts pre-rendered at each scale
in `fonts/` and `fonts/x15/` by `tools/fonts/convert.py`). Moving to another screen means
writing one `display_<board>.cpp` with `displayBegin` / `displayPush` /
`displaySetBrightness`, plus a block in `board.h`.

## Breadboard wiring (Feather ESP32 V2 + HX8357D breakout, SPI)

Solder the breakout's **IM2** jumper closed first (it selects SPI mode).

| Breakout | Feather ESP32 V2 |
|---|---|
| Vin | USB (5 V) |
| GND | GND |
| CLK | SCK (GPIO 5) |
| MOSI | MO (GPIO 19) |
| MISO | MI (GPIO 21) |
| CS | GPIO 33 |
| D/C | GPIO 15 |
| RST | GPIO 27 |
| Lite | GPIO 32 |

Leave the touch (X±/Y±) and SD pins unconnected. On boot the serial log prints
the panel's power-mode register; `0x9C` means SPI is talking. `0x00`/`0xFF`
usually means MISO isn't wired or IM2 is still open.

## Wi-Fi and settings

Wi-Fi, location, radius and time zone live in NVS and are edited on the device's own page:

- **Setup mode** (no Wi-Fi saved, or the saved network has been gone for 5 min): the
  screen shows a QR code. Scanning it with a phone camera joins the `Flight Display-XXXX`
  hotspot, and the setup page opens by itself. The hotspot password is per-device and is
  also printed on screen. While in setup mode, the display keeps retrying the old network
  and goes back online on its own if the router returns.
- **Normal use:** `http://flightdisplay.local` (or the IP in the serial log) serves the same
  page for changing Wi-Fi, location and display settings. `tools/preview/portal.py` previews it
  on a computer with a pretend display behind it.
- **Factory reset:** hold the user button for 10 s (GPIO 38 on the Feather, BOOT on the ES3C43P).

`secrets.h` is optional. If present, it seeds NVS on first boot (and again after a factory
reset). Leave it out of builds you ship or publish.

## Build and flash

### Final board (ES3C43P), PlatformIO

```sh
uv tool install platformio
cd firmware
pio run -e es3c43p -t upload --upload-port /dev/cu.usbserial-*
pio device monitor -p /dev/cu.usbserial-*
```

`platformio.ini` uses [pioarduino](https://github.com/pioarduino/platform-espressif32)
(Arduino core 4, ESP-IDF 6) and rebuilds the core with a few ESP-IDF settings the stock
Arduino package can't change. Without them, any flash read or write (tiles, logos, NVS,
OTA) stalls the RGB panel and tears the screen, because the panel's DMA reads its frame
buffer through the same cache as flash. The first build compiles the whole core and
takes 10 to 30 minutes and about 4 GB of disk; after that, rebuilds take under a minute.

ES3C43P notes:
- The pixel clock must stay at 15 MHz or above (it's 15.5 MHz, the vendor demo's clock).
  At 12 MHz the panel runs for a while, then drops into its own colour-cycling self-test
  until reflashed with a faster clock.
- The USB port is a CH340C serial bridge: opening it resets the board, and large
  high-speed flash reads drop bytes. Writes at 460800 are reliable.
- The bring-up sketch builds with `PLATFORMIO_SRC_DIR=bringup_es3c43p pio run ...` and
  has stress toggles (Wi-Fi, PSRAM, flash) for checking the panel.
- The sky animates at about 12 fps: the UI draws straight into the hidden one of two
  frame buffers, which swap between scans (no tearing), and the per-pixel blend runs on
  both cores. It's limited by PSRAM bandwidth, not the CPU. Add `-DPROFILE` to
  `build_flags` for per-stage frame timings in the serial log.
- Internal RAM is the scarce kind (TLS, Wi-Fi, DMA). TLS allocates with plain `malloc`,
  so its large buffers land in PSRAM; the status line's `heap ... (min, block)` is
  internal RAM, normally about 96 KB at its lowest.

### Feather (dev board), arduino-cli

Libraries: Adafruit GFX, Adafruit HX8357, ArduinoJson 7, JPEGDEC, PNGdec.

```sh
cd firmware/flight_display
cp secrets.example.h secrets.h   # optional: bench Wi-Fi/location defaults
arduino-cli compile --fqbn esp32:esp32:adafruit_feather_esp32_v2 .
arduino-cli upload  --fqbn esp32:esp32:adafruit_feather_esp32_v2:UploadSpeed=460800 -p /dev/cu.usbserial-* .
arduino-cli monitor -p /dev/cu.usbserial-* -c baudrate=115200
```

The Feather V2 needs `UploadSpeed=460800`. Uploads at the default 921600 fail.

## Previewing the UI without hardware

```sh
tools/preview/run.sh                 # 480x320 (Feather), writes tools/preview/out/*.png
BOARD=es3c43p tools/preview/run.sh   # 800x480
```

It compiles `ui.cpp` against small Arduino stubs and renders the sample snapshots
in `tools/preview/render.cpp`. Edit those to try out edge cases. The ground comes from
`tools/ground/fetch.py`, which downloads only what's missing: Sentinel-2 tiles for the
Feather, and for the ES3C43P the same USGS photos and road maps the board plans for
(around a generic Seattle home, plus Nob Hill in San Francisco). Keep them out of git.

`python3 tools/preview/review.py` serves the samples at http://localhost:8765 for
review and comments.

## Airline logos

Logo tiles live on the flash filesystem as `/logos/<ICAO>.png`, sized for the panel
(44 px on the Feather, 72 px on the 800x480 board). The ES3C43P reads them all into PSRAM
at boot.

- Sources: `assets/logos/src/<IATA>.png` (70 px square airline icons).
- `tools/logos/build.py` normalizes them onto rounded white tiles into `assets/fs/<size>/`.
- `tools/fs/flash.sh feather` (or `s3`) rebuilds them and writes the LittleFS image to the data
  partition. It doesn't touch the firmware or saved settings.
- Airlines without a logo get a brand-colour tile with the IATA code.

Logos are airline trademarks: keep `assets/logos` and `assets/fs` out of public repos.
