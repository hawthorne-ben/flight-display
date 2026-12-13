// Flights that have been on screen, newest first, each as it was at its
// closest to home and when that was. The newest 50 in memory; logbook.cpp keeps
// a month of them on the SD card and puts them back after a restart.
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
// logbook.cpp, at boot: add an older entry (call oldest first).
void historyRestore(const PastFlight& p);
// Forget every entry (the settings page's "Clear history").
void historyClear();
// 0 = the newest. Null past the end.
const PastFlight* historyAt(int i);
// Index of the entry with this id, or -1 once it has dropped off the end.
int historyFind(uint32_t id);
// Testing: a made-up Lufthansa 747 from four hours before `now`, so there is
// something to swipe to straight after boot (HISTORY_DEMO in config.h).
void historySeedDemo(time_t now);
