// Backend: Adafruit 3.5" HX8357D breakout (#2050) over SPI on a Feather ESP32 V2.
#include "board.h"
#if defined(BOARD_FEATHER_V2_HX8357)

#include <Adafruit_HX8357.h>
#include <Arduino.h>
#include <SPI.h>

#include "display.h"

static Adafruit_HX8357 tft(PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST);

bool displayBegin() {
  ledcAttach(PIN_TFT_LITE, 5000, 8);
  ledcWrite(PIN_TFT_LITE, 255);

  tft.begin(TFT_SPI_HZ);
  tft.setRotation(1);  // landscape, header pins on the left
  tft.fillScreen(HX8357_BLACK);

  // Read-back needs MISO wired. 0x00 or 0xFF usually means MISO is missing or
  // the IM2 jumper is still open (panel in 8-bit mode, ignoring SPI).
  uint8_t pm = tft.readcommand8(HX8357_RDPOWMODE);
  Serial.printf("display: HX8357 power mode 0x%02X (%s), %dx%d\n", pm,
                pm == 0x00 || pm == 0xFF ? "no reply: check MISO / IM2" : "SPI ok", tft.width(), tft.height());
  return tft.width() == SCREEN_W && tft.height() == SCREEN_H;
}

void displayPush(uint16_t* pixels) {
  tft.drawRGBBitmap(0, 0, pixels, SCREEN_W, SCREEN_H);
}

void displayPushRect(const uint16_t* pixels, int16_t x, int16_t y, int16_t w, int16_t h) {
  tft.startWrite();
  tft.setAddrWindow(x, y, w, h);
  for (int16_t r = 0; r < h; r++) tft.writePixels((uint16_t*)pixels + (y + r) * SCREEN_W + x, w);
  tft.endWrite();
}

uint16_t* displayDrawBuffer(int16_t, int16_t, int16_t, int16_t) { return nullptr; }
const uint16_t* displayShownBuffer() { return nullptr; }  // SPI: the UI keeps its own

void displaySetBrightness(uint8_t level) {
  ledcWrite(PIN_TFT_LITE, level);
}

#endif
