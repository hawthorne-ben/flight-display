// A month of what flew overhead, on the SD card: every aircraft pass in range
// (for the stats page), and the flights that were on screen (so swiping back
// through history survives a restart). One file per UTC day of each, in /log;
// days older than LOGBOOK_DAYS are deleted. Without an SD card (the Feather),
// nothing is kept and the stats are empty.
#pragma once
#include <stdint.h>
#include <time.h>

#include "flights.h"
#include "history.h"
#include "tail.h"

// setup(), after the scene has mounted the SD card: reloads recent on-screen
// history into history.cpp.
void logbookBegin();
// The flight task, after each good poll: aircraft in range. Each new pass
// (an aircraft not seen in the last hour) is queued for loop() to write.
void logbookObserve(const Flight* fs, int n, time_t now);
// loop(): writes queued passes; once a day, deletes old days.
void logbookLoop(time_t now);
// history.cpp: an on-screen entry is final (a newer one has replaced it).
void logbookSaveShown(const PastFlight& p);

struct StatRow {
  char label[28];
  char op[4];       // airline rows: ICAO callsign prefix, for the logo
  uint16_t color;   // airline rows: brand accent (RGB565), 0 = none known
  uint32_t count;
  uint32_t before;  // the same length of time before that (Stats::hasBefore)
};
struct Stats {
  static constexpr int ROWS = 5;
  StatRow airlines[ROWS], types[ROWS];
  uint8_t nAirlines, nTypes;
  uint32_t total;      // passes in the window
  uint32_t firstAt;    // earliest pass on record (0 if none)
  bool hasBefore;      // the log goes back far enough to compare with the time before
  Tail tail;           // International and Rare
};
// Recent and Rare read newest first; Common and Intl busiest first, over a range.
enum StatView : uint8_t { VIEW_RECENT, VIEW_COMMON, VIEW_INTL, VIEW_RARE, STAT_VIEWS };
static inline bool statViewRanged(uint8_t v) { return v == VIEW_COMMON || v == VIEW_INTL; }
enum StatRange : uint8_t { STAT_DAY, STAT_WEEK, STAT_MONTH, STAT_RANGES };
// Tallies the last day, week and month in one pass over the files.
// Returns false without an SD card.
bool logbookStats(time_t now, Stats out[STAT_RANGES]);
// The settings page: deletes every log file and empties the swipe-back history.
// Returns the number of files deleted. loop() only (it uses the SD card).
int logbookClear();
