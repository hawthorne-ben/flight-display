// Which screen/MCU this build targets. Exactly one BOARD_* must be defined.
// Each display_*.cpp backend compiles only when its BOARD_* is set, so adding
// a new screen means: add a block here + one new display_<board>.cpp.
#pragma once

#define BOARD_FEATHER_V2_HX8357  // Feather ESP32 V2 + Adafruit 3.5" HX8357D breakout (#2050), SPI
// #define BOARD_NEW_IPS          // TODO: the IPS board, once it arrives

// The UI is laid out for 480x320 landscape.
#define SCREEN_W 480
#define SCREEN_H 320

#if defined(BOARD_FEATHER_V2_HX8357)
// SPI uses the Feather's default bus: SCK=5, MOSI=19, MISO=21.
// The breakout's IM2 jumper must be soldered closed for SPI mode.
#define PIN_TFT_CS 33
#define PIN_TFT_DC 15
#define PIN_TFT_RST 27
#define PIN_TFT_LITE 32     // backlight PWM; the breakout pulls it high (on) by default
#define TFT_SPI_HZ 24000000 // Adafruit's ESP32 default; try 40 MHz once it works
#define PIN_RESET_BUTTON 38 // Feather V2 user button (active low); hold 10 s for factory reset
#define FS_PARTITION "spiffs" // default_8MB's 1.5 MB data partition, formatted LittleFS (tools/fs/flash.sh)
#define LOGO_PX 44            // airline logo tiles in /logos/<ICAO>.png are this size
#else
#error "No BOARD_* selected in board.h"
#endif
