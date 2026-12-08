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
firmware/flight_display/
  flight_display.ino          setup/loop: Wi-Fi, clock, redraw, night dimming
  board.h                     pick the board/screen + its pins
  config.h                    poll rate, cache sizes, brightness schedule
  secrets.example.h           optional bench defaults (Wi-Fi, location, time zone)
  settings.{h,cpp}            Wi-Fi + location in NVS (survives updates, not in the firmware)
  net.{h,cpp}                 Wi-Fi state machine: connect, recover, fall back to setup hotspot
  portal.{h,cpp}, portal_page.h  the device's own web page (setup + settings)
  display.h                   3-function display interface
  display_feather_hx8357.cpp  backend for the Adafruit 3.5" HX8357D breakout
  flights.{h,cpp}             background fetch task + route/type caches
  ui.{h,cpp}                  renders whole frames into a PSRAM canvas
tools/preview/                renders the UI on the Mac with fake flights
```

The UI draws into an off-screen 480x320 RGB565 framebuffer and calls
`displayPush()`. Moving to another screen means writing one `display_<board>.cpp`
with `displayBegin` / `displayPush` / `displaySetBrightness`, plus a block in `board.h`.
If the new panel isn't 480x320, the layout in `ui.cpp` needs adjusting.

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
  page for changing Wi-Fi or location.
- **Factory reset:** hold the Feather's user button (GPIO 38) for 10 s.

`secrets.h` is optional. If present, it seeds NVS on first boot (and again after a factory
reset). Leave it out of builds you ship or publish.

## Build and flash

Libraries: Adafruit GFX, Adafruit HX8357, ArduinoJson 7.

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
tools/preview/run.sh   # writes tools/preview/out/*.png
```

It compiles `ui.cpp` against small Arduino stubs and renders the sample snapshots
in `tools/preview/render.cpp`. Edit those to try out edge cases.

## Airline logos

Logo tiles live on the flash filesystem (SD card on the final board, later) as
`/logos/<ICAO>.png`, sized for the panel (44 px here, 72 px on the 800x480 board).

- Sources: `assets/logos/src/<IATA>.png` (70 px square airline icons).
- `tools/logos/build.py` normalizes them onto rounded white tiles into `assets/fs/<size>/`.
- `tools/fs/flash.sh feather` rebuilds them and writes the LittleFS image to the data
  partition. It doesn't touch the firmware or saved settings.
- Airlines without a logo get a brand-colour tile with the IATA code.

Logos are airline trademarks: keep `assets/logos` and `assets/fs` out of public repos.
