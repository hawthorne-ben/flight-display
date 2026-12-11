// Board-independent display interface. The UI renders a full RGB565 frame
// into RAM and hands it here; each board supplies one backend .cpp.
#pragma once
#include <stdint.h>

bool displayBegin();
void displayPush(uint16_t* pixels);  // SCREEN_W * SCREEN_H, row-major RGB565
// Push just the rectangle x,y,w,h of a full-frame buffer (stride SCREEN_W).
void displayPushRect(const uint16_t* pixels, int16_t x, int16_t y, int16_t w, int16_t h);
void displaySetBrightness(uint8_t level);  // 0 = off, 255 = full
// Backends that can be drawn into directly (double-buffered RGB panels) return
// the hidden frame buffer (stride SCREEN_W), ready for a frame that repaints
// x,y,w,h and is then pushed with that same rectangle. Others return nullptr:
// draw into your own buffer and push that.
uint16_t* displayDrawBuffer(int16_t x, int16_t y, int16_t w, int16_t h);
// The frame buffer on screen now (stride SCREEN_W), or nullptr if the backend has none.
const uint16_t* displayShownBuffer();
