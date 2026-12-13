// The long tail of what flew overhead, for the stats page: airlines from abroad,
// and airline + aircraft pairs (and unusual aircraft) seen only once or twice.
// Counts alone barely change from week to week; who turned up, and when, does.
// Plain C++ with no card or clock access, so it also runs on a desktop.
#pragma once
#include <stdint.h>

struct TailRow {
  char op[4];        // ICAO callsign prefix, for the logo; "" for military and other one-offs
  char name[28];     // "Lufthansa"; "Military"; "" = show the aircraft alone
  char type[5];      // ICAO designator of the aircraft (International: the latest one)
  uint16_t color;    // brand accent (RGB565), 0 = none known
  uint16_t count;    // International: passes in the range. Rare: in the last month
  uint32_t last;     // latest pass, unix time
};
struct Tail {
  static constexpr int ROWS = 14;
  TailRow intl[ROWS];              // fewest passes first, then newest
  TailRow rare[ROWS];              // newest first
  uint8_t nIntl, nRare;
  uint16_t intlAll, rareAll;       // how many there are in all
};
constexpr uint16_t RARE_MAX = 2;   // seen at most this often in a month: rare

constexpr int TAIL_RANGES = 3;
void tailReset();
// One logged pass; in[r]: it falls in range r. The last range is the longest
// and is what rarity is judged by.
void tailAdd(const char* op, const char* type, uint32_t at, const bool in[TAIL_RANGES]);
// Fills out[] and lets go of the tally.
void tailFinish(Tail* const out[TAIL_RANGES]);
