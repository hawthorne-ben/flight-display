#include "seen.h"

#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

// Fixed-width records in a ring: when full, the oldest learned entry goes.
template <int W, int N>
struct SeenSet {
  const char* key;
  char rec[N][W];
  uint16_t count, next;

  bool has(const char* s) const {
    for (int i = 0; i < count; i++)
      if (!strncmp(rec[i], s, W)) return true;
    return false;
  }
  void load(Preferences& p) {
    size_t n = p.getBytes(key, rec, sizeof rec);
    count = n / W;
    next = count % N;
  }
  void add(const char* s) {
    if (has(s)) return;
    strncpy(rec[next], s, W);
    next = (next + 1) % N;
    if (count < N) count++;
    dirty = true;  // saved later in a batch: see seenFlush()
  }
  bool dirty = false;
  void save(Preferences& p) {
    if (!dirty) return;
    p.putBytes(key, rec, count * W);
    dirty = false;
  }
};

static SeenSet<4, 128> types{"types"};
static SeenSet<3, 128> airlines{"airlines"};
static SemaphoreHandle_t lock;

// Everyday traffic: mainline and regional jets, turboprops and the bizjets that
// are everywhere. Light GA never counts as a first (see flights.cpp).
static const char* const kCommonTypes[] = {
    "A319", "A320", "A321", "A20N", "A21N", "BCS1", "BCS3", "B712", "B737", "B738", "B739", "B38M", "B39M",
    "B3XM", "B752", "B753", "E170", "E175", "E75L", "E75S", "E190", "E195", "E290", "CRJ2", "CRJ7", "CRJ9",
    "DH8A", "DH8B", "DH8C", "DH8D", "AT43", "AT45", "AT72", "AT75", "AT76", "C208", "PC12", "PC24", "C25A",
    "C25B", "C25C", "C510", "C525", "C550", "C560", "C56X", "C680", "C68A", "C700", "C750", "CL30", "CL35",
    "CL60", "E50P", "E55P", "E545", "E550", "GLF4", "GLF5", "GLF6", "GLEX", "GL5T", "GL7T", "LJ35", "LJ45",
    "LJ60", "LJ75", "F2TH", "FA7X", "FA50", "H25B", "BE40", "B350", "BE20", "BE9L", "SF50", "HDJT",
};
static const char* const kCommonAirlines[] = {
    "AAL", "ASA", "DAL", "UAL", "SWA", "JBU", "FFT", "NKS", "AAY", "SKW", "QXE", "RPA", "ENY", "EDV", "ASH",
    "PDT", "PSA", "JIA", "GJS", "AWI", "CPZ", "ACA", "JZA", "WJA", "WEN", "ROU", "FDX", "UPS", "GTI", "ABX",
    "ATN", "ASQ", "SCX", "MXY", "VXP", "EJA", "LXJ", "XOJ", "TWY", "VJA", "JSX", "KAP", "AMX", "VOI", "VIV",
};

static bool inList(const char* const* list, size_t n, const char* s, size_t w) {
  for (size_t i = 0; i < n; i++)
    if (!strncmp(list[i], s, w)) return true;
  return false;
}

void seenBegin() {
  lock = xSemaphoreCreateMutex();
  Preferences p;
  if (p.begin("seen", true)) {
    types.load(p);
    airlines.load(p);
    p.end();
  }
  Serial.printf("seen: %u types, %u airlines learned\n", types.count, airlines.count);
}

bool seenType(const char* t) {
  if (inList(kCommonTypes, sizeof kCommonTypes / sizeof *kCommonTypes, t, 4)) return true;
  xSemaphoreTake(lock, portMAX_DELAY);
  bool r = types.has(t);
  xSemaphoreGive(lock);
  return r;
}

void seenAddType(const char* t) {
  if (!*t || seenType(t)) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  types.add(t);
  xSemaphoreGive(lock);
}

bool seenAirline(const char* a) {
  if (inList(kCommonAirlines, sizeof kCommonAirlines / sizeof *kCommonAirlines, a, 3)) return true;
  xSemaphoreTake(lock, portMAX_DELAY);
  bool r = airlines.has(a);
  xSemaphoreGive(lock);
  return r;
}

// Writing NVS touches flash, which stalls the RGB panel, so learned entries are
// kept in RAM and saved together: in quiet hours (the screen is dim and still),
// or after SEEN_SAVE_MAX_MS whatever the time. A power cut loses at most that much.
static constexpr uint32_t SEEN_SAVE_MAX_MS = 6UL * 60 * 60 * 1000;
void seenFlush(bool quiet) {
  static uint32_t dirtySince;
  xSemaphoreTake(lock, portMAX_DELAY);
  bool dirty = types.dirty || airlines.dirty;
  xSemaphoreGive(lock);
  if (!dirty) {
    dirtySince = 0;
    return;
  }
  if (!dirtySince) dirtySince = millis() | 1;
  if (!quiet && millis() - dirtySince < SEEN_SAVE_MAX_MS) return;
  Preferences p;
  if (!p.begin("seen", false)) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  types.save(p);
  airlines.save(p);
  uint16_t nt = types.count, na = airlines.count;
  xSemaphoreGive(lock);
  p.end();
  dirtySince = 0;
  Serial.printf("seen: saved (%u types, %u airlines)\n", nt, na);
}

void seenAddAirline(const char* a) {
  if (!*a || seenAirline(a)) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  airlines.add(a);
  xSemaphoreGive(lock);
}
