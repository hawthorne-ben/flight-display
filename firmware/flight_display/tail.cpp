#include "tail.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "airlines.h"

#ifdef ARDUINO_ARCH_ESP32
#include <esp32-hal-psram.h>
#define TAIL_ALLOC ps_malloc
#else
#define TAIL_ALLOC malloc
#endif

namespace {
struct Pair {
  char op[4], type[5];
  bool mil;
  uint16_t n[TAIL_RANGES];
  uint32_t last;
};
constexpr int CAP = 400;
Pair* pairs;  // 10 KB, held only while tallying (in PSRAM where there is any)
int count;

bool in(const char* s, const char* const* list) {
  for (; *list; list++)
    if (!strcmp(s, *list)) return true;
  return false;
}

// Callsigns and aircraft flown only by air forces.
bool military(const char* op, const char* type) {
  static const char* const ops[] = {"RCH", "CNV", "PAT", "RRR", "CFC", "SAM", "ASY", "GAF", "IAM", "JAF", nullptr};
  static const char* const types[] = {"C17", "C5M", "K35R", "K35E", "KC46", "P8",  "P3",   "E3TF", "E3CF", "E6",  "B52",
                                      "B1",  "B2",  "C130", "C30J", "A400", "V22", "F18S", "F18H", "F35",  "F16", "F15",
                                      "F22", "T38", "EUFI", "C2",   "E2",   "H47", "H60",  "H64",  "U2",   "Q4",  nullptr};
  return in(op, ops) || in(type, types);
}

// Worth a row with no airline to name.
bool curious(const char* t) {
  static const char* const types[] = {"BLCF", "A337", "A124", "A225", "MD11", "DC10", "DC3",  "DC6",  "DC4", "DC7",  "B17",
                                      "B29",  "B25",  "P51",  "CONI", "B701", "B722", "A388", "B742", "B743", "B744", "B748",
                                      "B74S", "A342", "A343", "A345", "A346", "CL2T", "IL76", "IL96", "A306", "A310", "B77W",
                                      "B77L", "B772", "B788", "B789", "B78X", "B762", "B763", "B764", "A332", "A333", "A339",
                                      "A359", "A35K", "GLID", "BALL", nullptr};
  return in(t, types);
}

// Regional arms count as the airline painted on the side.
const char* house(const char* op) {
  static const char* const map[][2] = {{"JZA", "ACA"}, {"ROU", "ACA"}, {"WEN", "WJA"}};
  for (auto& m : map)
    if (!strcmp(op, m[0])) return m[1];
  return op;
}

const Airline* known(const char* op) {
  char cs[8];
  snprintf(cs, sizeof cs, "%s1", op);
  return *op ? airlineFor(cs) : nullptr;
}

bool newer(const TailRow& a, const TailRow& b) { return a.last > b.last; }
bool busier(const TailRow& a, const TailRow& b) { return a.count != b.count ? a.count > b.count : newer(a, b); }

// Keeps the first ROWS rows in order, dropping the last when full.
void insert(TailRow* rows, uint8_t& n, const TailRow& row, bool (*before)(const TailRow&, const TailRow&)) {
  int i = n < Tail::ROWS ? n++ : Tail::ROWS;
  if (i == Tail::ROWS && !before(row, rows[--i])) return;
  for (; i > 0 && before(row, rows[i - 1]); i--) rows[i] = rows[i - 1];
  rows[i] = row;
}

TailRow makeRow(const Pair& p, uint16_t n) {
  TailRow r{};
  snprintf(r.type, sizeof r.type, "%s", p.type);
  r.count = n, r.last = p.last;
  const Airline* a = known(p.op);
  if (p.mil) {
    snprintf(r.name, sizeof r.name, "Military");
  } else if (*p.op) {
    snprintf(r.op, sizeof r.op, "%s", p.op);
    snprintf(r.name, sizeof r.name, "%s", a ? a->name : p.op);
    if (a) r.color = (a->rgb >> 8 & 0xF800) | (a->rgb >> 5 & 0x07E0) | (a->rgb >> 3 & 0x1F);
  }
  return r;
}
}  // namespace

void tailReset() {
  count = 0;
  if (!pairs) pairs = (Pair*)TAIL_ALLOC(CAP * sizeof(Pair));
}

void tailAdd(const char* op, const char* type, uint32_t at, const bool inRange[TAIL_RANGES]) {
  if (!pairs || !inRange[TAIL_RANGES - 1] || !*type) return;
  op = house(op);
  const bool mil = military(op, type);
  if (mil) op = "";
  // Leaves out private flying and business jets: nearly every one is a one-off.
  else if (known(op) ? airlineCharter(op) : !curious(type)) return;
  int i = 0;
  while (i < count && (strcmp(pairs[i].op, op) || strcmp(pairs[i].type, type))) i++;
  if (i == count) {
    if (count == CAP) return;
    Pair& p = pairs[count++];
    p = Pair{};
    snprintf(p.op, sizeof p.op, "%s", op);
    snprintf(p.type, sizeof p.type, "%s", type);
    p.mil = mil;
  }
  for (int r = 0; r < TAIL_RANGES; r++) pairs[i].n[r] += inRange[r];
  if (at > pairs[i].last) pairs[i].last = at;
}

void tailFinish(Tail* const out[TAIL_RANGES]) {
  for (int r = 0; r < TAIL_RANGES; r++) {
    Tail& t = *out[r];
    t = Tail{};
    for (int i = 0; i < count; i++) {
      const Pair& p = pairs[i];
      if (!p.n[r]) continue;
      if (p.n[TAIL_RANGES - 1] <= RARE_MAX) t.rareAll++, insert(t.rare, t.nRare, makeRow(p, p.n[TAIL_RANGES - 1]), newer);
      // One row per foreign airline: made from its latest aircraft, counting all of them.
      if (!*p.op || !airlineForeign(p.op)) continue;
      uint32_t n = 0;
      bool latest = true;
      for (int j = 0; j < count; j++) {
        if (strcmp(pairs[j].op, p.op) || !pairs[j].n[r]) continue;
        n += pairs[j].n[r];
        if (pairs[j].last > p.last || (pairs[j].last == p.last && j < i)) latest = false;
      }
      if (latest) t.intlAll++, insert(t.intl, t.nIntl, makeRow(p, n > 65535 ? 65535 : n), busier);
    }
  }
  free(pairs);
  pairs = nullptr, count = 0;
}
