// Board-independent display interface. The UI renders a full RGB565 frame
// into RAM and hands it here; each board supplies one backend .cpp.
#pragma once
#include <stdint.h>

bool displayBegin();
void displayPush(uint16_t* pixels);  // SCREEN_W * SCREEN_H, row-major RGB565
void displaySetBrightness(uint8_t level);  // 0 = off, 255 = full
