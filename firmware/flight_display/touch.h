// The touch screen (GT911 on the ES3C43P), read as gestures: a horizontal
// swipe or a tap. Boards without touch compile this as a stub that never fires.
#pragma once
#include <stdint.h>

enum class Gesture : uint8_t { None, SwipeLeft, SwipeRight, Tap };

struct TouchEvent {
  Gesture gesture;
  int16_t x, y;  // screen pixels: where a tap landed, where a swipe started
};

// Finds the controller and starts a small task that polls it. False if there's no touch.
bool touchBegin();
// The next gesture since the last call, if any.
bool touchNext(TouchEvent& e);
// Counters since boot, for the serial status line.
#include <stddef.h>
void touchStats(char* out, size_t n);
