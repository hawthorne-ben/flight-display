#include "logbook.h"

#include <Arduino.h>
#include <string.h>

#include "airlines.h"
#include "board.h"
#include "config.h"

#ifndef LOGBOOK_DAYS
#define LOGBOOK_DAYS 31
#endif

// ---------------------------------------------------------------- passes (fetch task -> loop)

namespace {
struct PassRec {     // 16 bytes on the card
  uint32_t at;       // unix time
  char op[4];        // airline callsign prefix ("ASA"), "" for tail numbers
  char type[4];      // ICAO type designator, not NUL-terminated when 4 long
  char cat[2];       // ADS-B emitter category ("A3")
  uint8_t pad[2];
};
static_assert(sizeof(PassRec) == 16, "PassRec is a file format");

constexpr int RECENT = 160;  // aircraft remembered for de-duplicating passes
struct Recent {
  char hex[8];
  uint32_t at;
};
Recent recent[RECENT];
constexpr int QUEUE = 64;
PassRec queue[QUEUE];
volatile int qHead, qTail;   // written by the flight task / loop() respectively
portMUX_TYPE qMux = portMUX_INITIALIZER_UNLOCKED;
constexpr uint32_t NEW_PASS_S = 3600;  // not seen for an hour: a new pass

// "ABC123": an airline-style callsign.
bool airlineCallsign(const char* cs) {
  return strlen(cs) >= 4 && isalpha((unsigned char)cs[0]) && isalpha((unsigned char)cs[1]) &&
         isalpha((unsigned char)cs[2]) && isdigit((unsigned char)cs[3]);
}
}  // namespace

void logbookObserve(const Flight* fs, int n, time_t now) {
  if (now < 1700000000) return;
  for (int i = 0; i < n; i++) {
    const Flight& f = fs[i];
    if (!*f.hex) continue;
    int slot = -1, oldest = 0;
    for (int r = 0; r < RECENT; r++) {
      if (!strcmp(recent[r].hex, f.hex)) {
        slot = r;
        break;
      }
      if (recent[r].at < recent[oldest].at) oldest = r;
    }
    bool fresh = slot < 0 || (uint32_t)now - recent[slot].at > NEW_PASS_S;
    if (slot < 0) slot = oldest, strlcpy(recent[slot].hex, f.hex, sizeof recent[slot].hex);
    recent[slot].at = (uint32_t)now;
    if (!fresh) continue;
    PassRec p{};
    p.at = (uint32_t)now;
    char cs[9];
    brandCallsign(f, cs);
    if (airlineCallsign(cs)) memcpy(p.op, cs, 3);  // SkyWest counts under the brand it flies for
    memcpy(p.type, f.typeCode, strnlen(f.typeCode, 4));
    memcpy(p.cat, f.category, strnlen(f.category, 2));
    portENTER_CRITICAL(&qMux);
    int next = (qHead + 1) % QUEUE;
    if (next != qTail) queue[qHead] = p, qHead = next;  // full: drop it (loop() is stuck anyway)
    portEXIT_CRITICAL(&qMux);
  }
}

// ---------------------------------------------------------------- type families

// Grouped so a 737-800 and a 737 MAX 9 count together.
static void familyOf(const char* t, const char* cat, char* out, size_t n) {
  struct Fam {
    const char* prefix;
    const char* name;
  };
  static const Fam kFams[] = {
      {"B37M", "Boeing 737"}, {"B38M", "Boeing 737"}, {"B39M", "Boeing 737"}, {"B3XM", "Boeing 737"},
      {"B73", "Boeing 737"},  {"B74", "Boeing 747"},  {"B75", "Boeing 757"},  {"B76", "Boeing 767"},
      {"B77", "Boeing 777"},  {"B78", "Boeing 787"},  {"A31", "Airbus A320"}, {"A32", "Airbus A320"},
      {"A19N", "Airbus A320"}, {"A20N", "Airbus A320"}, {"A21N", "Airbus A320"}, {"BCS", "Airbus A220"},
      {"A22", "Airbus A220"}, {"A33", "Airbus A330"}, {"A35", "Airbus A350"}, {"A38", "Airbus A380"},
      {"E17", "Embraer 175"}, {"E75", "Embraer 175"}, {"E19", "Embraer 190"}, {"E29", "Embraer 190"},
      {"DH8", "Dash 8"},      {"CRJ", "Bombardier CRJ"}, {"AT4", "ATR"},     {"AT7", "ATR"},
      {"C17", "Cessna"},      {"C130", "C-130 Hercules"}, {"C30J", "C-130 Hercules"}, {"C5M", "C-5 Galaxy"}, {"C18", "Cessna"},      {"C20", "Cessna"},      {"C21", "Cessna"},
      {"C15", "Cessna"},      {"P28", "Piper"},       {"PA", "Piper"},        {"SR2", "Cirrus"},
      {"DHC2", "Beaver"},     {"DHC3", "Otter"},      {"DHC6", "Twin Otter"}, {"C208", "Caravan"},
      {"PC12", "Pilatus PC-12"}, {"GLF", "Gulfstream"}, {"GL", "Bombardier Global"}, {"CL", "Challenger"},
      {"C25", "Citation"},    {"C5", "Citation"},     {"C6", "Citation"},     {"C68", "Citation"},
      {"E55", "Embraer Praetor"}, {"E50", "Phenom"},  {"E54", "Phenom"},
  };
  if (!strcmp(cat, "A7")) {  // rotorcraft
    strlcpy(out, "Helicopter", n);
    return;
  }
  if (!strcmp(t, "C17")) {  // the airlifter, not a C172
    strlcpy(out, "C-17", n);
    return;
  }
  if (!*t) {
    strlcpy(out, "Unknown type", n);
    return;
  }
  // Longest matching prefix wins (C208 before C20).
  const Fam* best = nullptr;
  size_t bestLen = 0;
  for (const Fam& f : kFams) {
    size_t l = strlen(f.prefix);
    if (l > bestLen && !strncmp(t, f.prefix, l)) best = &f, bestLen = l;
  }
  if (best) strlcpy(out, best->name, n);
  else strlcpy(out, t, n);
}

// ---------------------------------------------------------------- the card

#if defined(GROUND_ON_SD)
#include <SD.h>

static bool sdOk() { return SD.cardType() != CARD_NONE; }

static void dayPath(char* out, size_t n, char kind, time_t t) {
  struct tm g;
  gmtime_r(&t, &g);
  snprintf(out, n, "/log/%c%04d%02d%02d.bin", kind, g.tm_year + 1900, g.tm_mon + 1, g.tm_mday);
}

static void appendRec(char kind, time_t at, const void* rec, size_t len) {
  char path[32];
  dayPath(path, sizeof path, kind, at);
  File f = SD.open(path, FILE_APPEND);
  if (!f) {
    SD.mkdir("/log");
    f = SD.open(path, FILE_APPEND);
  }
  if (!f) return;
  f.write((const uint8_t*)rec, len);
  f.close();
}

void logbookSaveShown(const PastFlight& p) {
  if (!sdOk() || p.at < 1700000000 || !strncmp(p.f.hex, "~demo", 5)) return;
  appendRec('f', p.at, &p, sizeof p);
}

void logbookBegin() {
  if (!sdOk()) {
    Serial.println("logbook: no SD card; history won't survive a restart");
    return;
  }
  SD.mkdir("/log");
  time_t now = time(nullptr);
  if (now < 1700000000) {
    // No clock yet: take the newest day file there is.
    now = 0;
    File dir = SD.open("/log");
    while (File e = dir.openNextFile()) {
      const char* nm = strrchr(e.name(), '/') ? strrchr(e.name(), '/') + 1 : e.name();
      int y, m, d;
      if (nm[0] == 'f' && sscanf(nm + 1, "%4d%2d%2d", &y, &m, &d) == 3) {
        struct tm t{};
        t.tm_year = y - 1900, t.tm_mon = m - 1, t.tm_mday = d, t.tm_hour = 12;
        time_t at = mktime(&t);
        if (at > now) now = at;
      }
      e.close();
    }
    dir.close();
    if (!now) return;
  }
  // The newest HISTORY_CAP on-screen flights, oldest first into history.
  constexpr int WANT = 50;
  static PastFlight got[WANT];  // ~17 KB: static, not on the setup() stack
  int have = 0;
  for (int day = 0; day < LOGBOOK_DAYS && have < WANT; day++) {
    char path[32];
    dayPath(path, sizeof path, 'f', now - day * 86400);
    File f = SD.open(path, FILE_READ);
    if (!f) continue;
    // Written by a build with another record layout: skip it rather than misread it.
    if (f.size() % sizeof(PastFlight)) {
      f.close();
      // Set it aside, so today's new records start a clean file.
      char old[40];
      snprintf(old, sizeof old, "%s.old", path);
      SD.remove(old);
      SD.rename(path, old);
      Serial.printf("logbook: set aside %s (old record size)\n", path + 5);
      continue;
    }
    int n = f.size() / sizeof(PastFlight);
    // Newest of this day first, so a busy day doesn't cost reading all of it.
    for (int i = n - 1; i >= 0 && have < WANT; i--) {
      f.seek((size_t)i * sizeof(PastFlight));
      if (f.read((uint8_t*)&got[have], sizeof(PastFlight)) != sizeof(PastFlight)) continue;
      const PastFlight& p = got[have];
      const float kt = p.f.speedKt;
      if (p.at > 1700000000 && p.at <= now + 86400 && isfinite(kt) && kt >= 0 && kt < 800 &&
          memchr(p.f.callsign, 0, sizeof p.f.callsign))
        have++;
    }
    f.close();
  }
  for (int i = have - 1; i >= 0; i--) historyRestore(got[i]);
  Serial.printf("logbook: restored %d past flights\n", have);
}

void logbookLoop(time_t now) {
  if (qHead == qTail) return;
  if (!sdOk()) {
    qTail = qHead;
    return;
  }
  // Drain into one append per day file (normally one).
  static PassRec batch[QUEUE];
  int n = 0;
  portENTER_CRITICAL(&qMux);
  while (qTail != qHead) batch[n++] = queue[qTail], qTail = (qTail + 1) % QUEUE;
  portEXIT_CRITICAL(&qMux);
  for (int i = 0; i < n;) {
    int j = i;
    char pi[32], pj[32];
    dayPath(pi, sizeof pi, 's', batch[i].at);
    while (j < n && (dayPath(pj, sizeof pj, 's', batch[j].at), !strcmp(pi, pj))) j++;
    appendRec('s', batch[i].at, &batch[i], (j - i) * sizeof(PassRec));
    i = j;
  }
  // Once a day: drop days past the window.
  static int prunedDay = -1;
  if (now > 1700000000 && now / 86400 != prunedDay) {
    prunedDay = now / 86400;
    File dir = SD.open("/log");
    char doomed[8][32];
    int nd = 0;
    while (File e = dir.openNextFile()) {
      const char* nm = strrchr(e.name(), '/') ? strrchr(e.name(), '/') + 1 : e.name();
      int y, m, d;
      if ((nm[0] == 'f' || nm[0] == 's') && sscanf(nm + 1, "%4d%2d%2d", &y, &m, &d) == 3 && nd < 8) {
        struct tm t{};
        t.tm_year = y - 1900, t.tm_mon = m - 1, t.tm_mday = d, t.tm_hour = 12;
        if (now - mktime(&t) > (LOGBOOK_DAYS + 1) * 86400L) snprintf(doomed[nd++], 32, "/log/%s", nm);
      }
      e.close();
    }
    dir.close();
    for (int i = 0; i < nd; i++) SD.remove(doomed[i]);
  }
}

bool logbookStats(time_t now, Stats out[STAT_RANGES]) {
  for (int r = 0; r < STAT_RANGES; r++) out[r] = Stats{};
  if (!sdOk() || now < 1700000000) return false;
  static const uint32_t spans[STAT_RANGES] = {86400, 7 * 86400, 30 * 86400};
  // Tallies: airline prefixes and type families, counts per range.
  struct Tally {
    char key[28];
    uint32_t n[STAT_RANGES], before[STAT_RANGES];
  };
  constexpr int MAXA = 96, MAXT = 64;
  // In PSRAM, and kept: internal memory is short while a fetch is under way.
  static Tally* air = (Tally*)ps_malloc((MAXA + MAXT) * sizeof(Tally));
  if (!air) return false;
  Tally* typ = air + MAXA;
  int na = 0, nt = 0;
  static_assert(TAIL_RANGES == STAT_RANGES, "day, week, month");
  tailReset();
  auto bump = [](Tally* t, int& count, int cap, const char* key, const bool in[STAT_RANGES],
                 const bool was[STAT_RANGES]) {
    int i = 0;
    while (i < count && strcmp(t[i].key, key)) i++;
    if (i == count) {
      if (count == cap) return;
      memset(&t[i], 0, sizeof t[i]);
      strlcpy(t[i].key, key, sizeof t[i].key);
      count++;
    }
    for (int r = 0; r < STAT_RANGES; r++) t[i].n[r] += in[r], t[i].before[r] += was[r];
  };
  uint32_t firstAt = 0;
  static PassRec buf[64];
  for (int day = 0; day <= 31; day++) {
    char path[32];
    dayPath(path, sizeof path, 's', now - day * 86400);
    File f = SD.open(path, FILE_READ);
    if (!f) continue;
    int got;
    while ((got = f.read((uint8_t*)buf, sizeof buf)) >= (int)sizeof(PassRec)) {
      for (int k = 0; k < got / (int)sizeof(PassRec); k++) {
        const PassRec& p = buf[k];
        uint32_t age = (uint32_t)now - p.at;
        if (p.at > (uint32_t)now + 600) continue;
        bool in[STAT_RANGES], was[STAT_RANGES];
        bool any = false;
        for (int r = 0; r < STAT_RANGES; r++) any |= in[r] = age < spans[r], was[r] = !in[r] && age < 2 * spans[r];
        if (!any) continue;
        if (!firstAt || p.at < firstAt) firstAt = p.at;
        for (int r = 0; r < STAT_RANGES; r++) out[r].total += in[r];
        char type[5] = {}, cat[3] = {}, fam[28];
        memcpy(type, p.type, 4);
        memcpy(cat, p.cat, 2);
        familyOf(type, cat, fam, sizeof fam);
        bump(typ, nt, MAXT, fam, in, was);
        char op[4] = {};
        memcpy(op, p.op, 3);
        // Airlines only: not flight schools, charters, or codes it can't put a name to.
        char cs[8];
        snprintf(cs, sizeof cs, "%s1", op);
        if (*op && airlineFor(cs) && !airlineCharter(op)) bump(air, na, MAXA, op, in, was);
        tailAdd(op, type, p.at, in);
      }
    }
    f.close();
  }
  Tail* const tails[TAIL_RANGES] = {&out[0].tail, &out[1].tail, &out[2].tail};
  tailFinish(tails);
  // Top rows per range.
  for (int r = 0; r < STAT_RANGES; r++) {
    Stats& s = out[r];
    s.firstAt = firstAt;
    // A month before this one isn't kept, so the longest range has nothing to compare with.
    s.hasBefore = r < STAT_MONTH && firstAt && (uint32_t)now - firstAt > 2 * spans[r] - spans[r] / 8;
    auto top = [r](Tally* t, int count, StatRow* rows, uint8_t& nRows, bool airline) {
      bool used[MAXA] = {};
      nRows = 0;
      while (nRows < Stats::ROWS) {
        int best = -1;
        for (int i = 0; i < count; i++)
          if (!used[i] && t[i].n[r] && (best < 0 || t[i].n[r] > t[best].n[r])) best = i;
        if (best < 0) break;
        used[best] = true;
        StatRow& row = rows[nRows++];
        row = StatRow{};
        row.count = t[best].n[r], row.before = t[best].before[r];
        if (airline) {
          strlcpy(row.op, t[best].key, sizeof row.op);
          char cs[8];
          snprintf(cs, sizeof cs, "%s1", t[best].key);
          const Airline* a = airlineFor(cs);
          strlcpy(row.label, a ? a->name : t[best].key, sizeof row.label);
          if (a) {
            uint32_t v = a->rgb;
            row.color = ((v >> 16 & 0xF8) << 8) | ((v >> 8 & 0xFC) << 3) | ((v & 0xFF) >> 3);
          }
        } else {
          strlcpy(row.label, t[best].key, sizeof row.label);
        }
      }
    };
    top(air, na, s.airlines, s.nAirlines, true);
    top(typ, nt, s.types, s.nTypes, false);
  }
  return true;
}

int logbookClear() {
  qTail = qHead;  // drop queued passes too
  int n = 0;
  if (sdOk()) {
    // Collect names first: deleting while walking the directory skips entries.
    static char names[80][40];
    int k;
    do {
      k = 0;
      File dir = SD.open("/log");
      if (!dir) break;
      while (File e = dir.openNextFile()) {
        if (k < 80) snprintf(names[k++], sizeof names[0], "/log/%s", strrchr(e.name(), '/') ? strrchr(e.name(), '/') + 1 : e.name());
        e.close();
      }
      dir.close();
      for (int i = 0; i < k; i++) n += SD.remove(names[i]);
    } while (k == 80);
  }
  historyClear();
  Serial.printf("logbook: cleared %d files\n", n);
  return n;
}

#else  // no SD card on this board

int logbookClear() {
  qTail = qHead;
  historyClear();
  return 0;
}

void logbookBegin() {}
void logbookLoop(time_t) {
  qTail = qHead;
}
void logbookSaveShown(const PastFlight&) {}
bool logbookStats(time_t, Stats out[STAT_RANGES]) {
  for (int r = 0; r < STAT_RANGES; r++) out[r] = Stats{};
  return false;
}
#endif
