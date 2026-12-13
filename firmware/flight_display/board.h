// Which screen/MCU this build targets. Exactly one BOARD_* must be defined.
// Each display_*.cpp backend compiles only when its BOARD_* is set, so adding
// a new screen means: add a block here + one new display_<board>.cpp.
#pragma once

// Pick one here, or pass -DBOARD_... on the command line (see README / tools).
#if !defined(BOARD_FEATHER_V2_HX8357) && !defined(BOARD_ES3C43P)
#define BOARD_FEATHER_V2_HX8357  // Feather ESP32 V2 + Adafruit 3.5" HX8357D breakout (#2050), SPI
// #define BOARD_ES3C43P          // LCD Wiki ES3C43P: ESP32-S3 N16R8 + 4.3" 800x480 IPS, RGB parallel
#endif

#if defined(BOARD_FEATHER_V2_HX8357)
#define SCREEN_W 480
#define SCREEN_H 320
#define UI_SCALE_NUM 1  // the layout is drawn for 480x320; see ui.cpp U()
#define UI_SCALE_DEN 1
// SPI uses the Feather's default bus: SCK=5, MOSI=19, MISO=21.
// The breakout's IM2 jumper must be soldered closed for SPI mode.
#define PIN_TFT_CS 33
#define PIN_TFT_DC 15
#define PIN_TFT_RST 27
#define PIN_TFT_LITE 32     // backlight PWM; the breakout pulls it high (on) by default
#define TFT_SPI_HZ 24000000 // Adafruit's ESP32 default; try 40 MHz once it works
#define PIN_RESET_BUTTON 38 // Feather V2 user button (active low); hold 10 s for factory reset
#define PIN_RESET_BUTTON_MODE INPUT  // GPIO38 has no internal pull-up; the board has one
#define FS_PARTITION "spiffs" // default_8MB's 1.5 MB data partition, formatted LittleFS (tools/fs/flash.sh)
#define LOGO_PX 44            // airline logo tiles in /logos/<ICAO>.png are this size

#elif defined(BOARD_ES3C43P)
// Pins: LCD Wiki ES3C43P spec V1.0, table 4.2 (same map as the Sunton 8048S043).
// Build with PlatformIO (firmware/platformio.ini), not arduino-cli: the panel needs
// ESP-IDF settings the stock Arduino package can't change (see platformio.ini).
// USB is a CH340C serial bridge; GPIO19/20 (the S3's own USB) carry touch I2C.
#define SCREEN_W 800
#define SCREEN_H 480
// The 480x320 layout at 1.5x (720x480); the extra 80 px widen the sky panel.
#define UI_SCALE_NUM 3
#define UI_SCALE_DEN 2
#define PIN_LCD_DE 40
#define PIN_LCD_VSYNC 41
#define PIN_LCD_HSYNC 39
#define PIN_LCD_PCLK 42
// RGB565 data lines in bit order: B0..B4, G0..G5, R0..R4.
#define PIN_LCD_DATA {8, 3, 46, 9, 1, 5, 6, 7, 15, 16, 4, 45, 48, 47, 21, 14}
#define LCD_PCLK_HZ 15500000  // the vendor demo's clock. 12 MHz is below what the panel accepts: it worked for hours, then the panel dropped into its own colour test (both boards)
#define PIN_TFT_LITE 2        // backlight PWM (not in the vendor docs: confirmed on the board)
#define PIN_TOUCH_SDA 19      // GT911 (touch.cpp)
#define PIN_TOUCH_SCL 20
#define PIN_TOUCH_INT 18
#define PIN_TOUCH_RST 38
#define PIN_SD_CS 10
#define PIN_SD_MOSI 11
#define PIN_SD_SCLK 12
#define PIN_SD_MISO 13
#define PIN_RESET_BUTTON 0    // BOOT button (active low); hold 10 s for factory reset
#define PIN_RESET_BUTTON_MODE INPUT_PULLUP
#define FS_PARTITION "ffat"   // app3M_fat9M_16MB's 9.9 MB data partition, formatted LittleFS
#define LOGO_PX 72
#define SPRITE_FULLRES 1      // plane sprites drawn 1:1 over the half-resolution sky
#define GROUND_SLOTS 12           // decoded tiles, 128 KB each in PSRAM
// Assets are read from flash once, into PSRAM, so drawing never waits on flash. On the
// stock build any flash access tore the panel; the PlatformIO build fixes that at the
// root (code runs from PSRAM), and these keep flash traffic down regardless.
#define GROUND_JPEG_CACHE_KB 1024 // compressed tiles kept in PSRAM, all of home preloaded
#define ASSETS_IN_PSRAM           // logos read into PSRAM at boot
#define SKY_STEP_MS 66            // ~15 fps: drawn straight into a second frame buffer, blended on both cores
// Ground imagery: USGS aerial photos (public domain, US only) at z12-z14, on the SD
// card, all three levels preloaded for the watch radius. (The Feather keeps EOX
// Sentinel-2 at z12 on flash.)
#define GROUND_USGS
#define GROUND_ON_SD
#define GROUND_MAX_ZOOM 14
#define GROUND_ROADS  // USGS road map too, for the night lights

#else
#error "No BOARD_* selected in board.h"
#endif

#ifndef SPRITE_FULLRES
#define SPRITE_FULLRES 0      // plane sprites drawn 2x2 with the sky
#endif
