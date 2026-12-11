#include "touch.h"

#include <Arduino.h>

#include "board.h"

#if defined(PIN_TOUCH_SDA) && defined(ARDUINO_ARCH_ESP32)
#include <Wire.h>

// GT911 registers.
static constexpr uint16_t REG_PRODUCT = 0x8140;  // "911"
static constexpr uint16_t REG_XMAX = 0x8048;     // configured resolution, 2 bytes each
static constexpr uint16_t REG_STATUS = 0x814E;   // bit 7: a report is ready; low nibble: points
static constexpr uint16_t REG_POINTS = 0x814F;   // 8 bytes per point: id, x, y, size, reserved

static uint8_t addr;
static volatile uint32_t nRead, nFail, nReady, nPoints, nGest;  // for touchStats()
static uint16_t xMax = SCREEN_W, yMax = SCREEN_H;

static bool readReg(uint16_t reg, uint8_t* out, size_t n) {
  Wire.beginTransmission(addr);
  Wire.write(reg >> 8);
  Wire.write(reg & 0xFF);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)addr, (int)n) != (int)n) return false;
  for (size_t i = 0; i < n; i++) out[i] = Wire.read();
  return true;
}

static void writeReg(uint16_t reg, uint8_t v) {
  Wire.beginTransmission(addr);
  Wire.write(reg >> 8);
  Wire.write(reg & 0xFF);
  Wire.write(v);
  Wire.endTransmission();
}

// Gestures waiting for the loop: a short ring, written by the touch task only.
static TouchEvent ring[8];
static volatile uint8_t head, tail;
static void push(Gesture g, int16_t x, int16_t y) {
  uint8_t next = (head + 1) % 8;
  if (next == tail) return;  // the loop isn't keeping up: drop it
  nGest++;
  ring[head] = {g, x, y};
  head = next;
  static const char* const names[] = {"", "swipe left", "swipe right", "tap"};
  Serial.printf("touch: %s at %d,%d\n", names[(int)g], x, y);
}

bool touchNext(TouchEvent& e) {
  if (tail == head) return false;
  e = ring[tail];
  tail = (tail + 1) % 8;
  return true;
}

// A finger down then up: far and mostly sideways is a swipe; barely moving is a tap.
static void touchTask(void*) {
  bool down = false, fired = false;
  int16_t sx = 0, sy = 0, lx = 0, ly = 0;
  uint32_t downMs = 0, lastSeenMs = 0;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(10));
    uint8_t status;
    nRead++;
    if (!readReg(REG_STATUS, &status, 1)) {
      nFail++;
      continue;
    }
    const uint32_t now = millis();
    bool touching = false;
    if (status & 0x80) {
      nReady++;
      uint8_t n = status & 0x0F;
      if (n) nPoints++;
      if (n) {
        uint8_t p[8];
        if (readReg(REG_POINTS, p, 8)) {
          int16_t x = (int16_t)((int32_t)(p[1] | p[2] << 8) * SCREEN_W / xMax);
          int16_t y = (int16_t)((int32_t)(p[3] | p[4] << 8) * SCREEN_H / yMax);
          if (!down) down = true, fired = false, sx = x, sy = y, downMs = now;
          lx = x, ly = y;
          // A swipe counts as soon as it has gone far enough: no waiting for the lift.
          const int dx = x - sx, dy = y - sy;
          if (!fired && abs(dx) > SCREEN_W / 10 && abs(dx) > 2 * abs(dy) && now - downMs < 1500) {
            fired = true;
            push(dx < 0 ? Gesture::SwipeLeft : Gesture::SwipeRight, sx, sy);
          }
          touching = true;
          lastSeenMs = now;
        }
      }
      writeReg(REG_STATUS, 0);
    }
    // Lifted: a report with no points, or reports stopped coming.
    if (down && !touching && ((status & 0x80) || now - lastSeenMs > 120)) {
      down = false;
      const int dx = lx - sx, dy = ly - sy;
      if (!fired && abs(dx) < 24 && abs(dy) < 24 && now - downMs < 800)
        push(Gesture::Tap, sx, sy);
    }
  }
}

bool touchBegin() {
  // Reset with INT held low: the controller answers at 0x5D.
  pinMode(PIN_TOUCH_RST, OUTPUT);
  pinMode(PIN_TOUCH_INT, OUTPUT);
  digitalWrite(PIN_TOUCH_RST, LOW);
  digitalWrite(PIN_TOUCH_INT, LOW);
  delay(10);
  digitalWrite(PIN_TOUCH_RST, HIGH);
  delay(10);
  pinMode(PIN_TOUCH_INT, INPUT);
  delay(50);
  Wire.begin(PIN_TOUCH_SDA, PIN_TOUCH_SCL, 400000);
  uint8_t id[4] = {0};
  for (uint8_t a : {0x5D, 0x14}) {
    addr = a;
    if (readReg(REG_PRODUCT, id, 4)) break;
    addr = 0;
  }
  if (!addr) {
    Serial.println("touch: no GT911 found");
    return false;
  }
  uint8_t r[4];
  if (readReg(REG_XMAX, r, 4)) {
    uint16_t x = r[0] | r[1] << 8, y = r[2] | r[3] << 8;
    if (x > 0 && y > 0) xMax = x, yMax = y;
  }
  Serial.printf("touch: GT%c%c%c at 0x%02X, %ux%u\n", id[0], id[1], id[2], addr, xMax, yMax);
  // Core 0, beside the flight task; light work every 10 ms.
  // Above the flight task, so a TLS handshake doesn't delay a swipe; it sleeps between polls.
  xTaskCreatePinnedToCore(touchTask, "touch", 3072, nullptr, 3, nullptr, 0);
  return true;
}

void touchStats(char* out, size_t n) {
  snprintf(out, n, "reads %u (failed %u), reports %u, with points %u, gestures %u", (unsigned)nRead,
           (unsigned)nFail, (unsigned)nReady, (unsigned)nPoints, (unsigned)nGest);
}

#else
void touchStats(char* out, size_t n) { if (n) *out = 0; }
bool touchBegin() { return false; }
bool touchNext(TouchEvent&) { return false; }
#endif
