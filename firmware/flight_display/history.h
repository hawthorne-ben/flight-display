// Flights that have been on screen, newest first, each as it was at its
// closest to home and when that was. Kept in memory only (lost on restart).
#pragma once
#include <time.h>

#include "flights.h"

struct PastFlight {
  Flight f;       // as it was at its closest
  time_t at;      // when that was
  uint32_t id;    // stays with the entry as newer ones arrive
};

// Note the flight on screen now (call with each new snapshot that shows one).
void historyNote(const Flight& f, time_t now);
int historyCount();
// 0 = the newest. Null past the end.
const PastFlight* historyAt(int i);
// Index of the entry with this id, or -1 once it has dropped off the end.
int historyFind(uint32_t id);
// Testing: a made-up Lufthansa 747 from four hours before `now`, so there is
// something to swipe to straight after boot (HISTORY_DEMO in config.h).
void historySeedDemo(time_t now);
