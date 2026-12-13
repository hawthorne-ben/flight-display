#include "history.h"
#include "logbook.h"

#include <stdlib.h>
#include <string.h>

static constexpr int CAP = 50;
static PastFlight* ring;  // ring[(newest - i) mod CAP] is entry i
static int newest = -1, count;
static uint32_t nextId = 1;

void historyNote(const Flight& f, time_t now) {
  if (!*f.hex) return;
  if (!ring) ring = (PastFlight*)calloc(CAP, sizeof(PastFlight));  // ~15 KB; PSRAM on the S3
  if (!ring) return;
  PastFlight* top = count ? &ring[newest] : nullptr;
  // Same flight still on screen (and not hours later): keep its closest moment,
  // but take route and type details that arrived since.
  if (top && !strcmp(top->f.hex, f.hex) && now - top->at < 3 * 3600) {
    if (!(f.distNm > top->f.distNm)) {  // closer (or distance unknown)
      top->f = f;
      top->at = now;
    } else {
      if (f.route == Lookup::Known && top->f.route != Lookup::Known) {
        top->f.route = f.route;
        memcpy(top->f.airline, f.airline, sizeof f.airline);
        memcpy(top->f.origin, f.origin, sizeof f.origin);
        memcpy(top->f.dest, f.dest, sizeof f.dest);
        memcpy(top->f.originCity, f.originCity, sizeof f.originCity);
        memcpy(top->f.destCity, f.destCity, sizeof f.destCity);
        top->f.originLat = f.originLat, top->f.originLon = f.originLon;
        top->f.destLat = f.destLat, top->f.destLon = f.destLon;
      }
      if (f.type == Lookup::Known && top->f.type != Lookup::Known) {
        top->f.type = f.type;
        memcpy(top->f.typeName, f.typeName, sizeof f.typeName);
      }
    }
    return;
  }
  if (top) logbookSaveShown(*top);  // it's final now
  newest = (newest + 1) % CAP;
  ring[newest] = {f, now, nextId++};
  if (count < CAP) count++;
}

int historyCount() { return count; }

void historyClear() {
  newest = -1;
  count = 0;
}

void historyRestore(const PastFlight& p) {
  if (!ring) ring = (PastFlight*)calloc(CAP, sizeof(PastFlight));
  if (!ring) return;
  newest = (newest + 1) % CAP;
  ring[newest] = p;
  ring[newest].id = nextId++;
  if (count < CAP) count++;
}

const PastFlight* historyAt(int i) {
  if (i < 0 || i >= count) return nullptr;
  return &ring[(newest - i + CAP) % CAP];
}

void historySeedDemo(time_t now) {
  Flight f;
  memset(&f, 0, sizeof f);
  strcpy(f.hex, "~demo");
  strcpy(f.callsign, "DLH490");
  strcpy(f.reg, "D-ABYT");
  strcpy(f.typeCode, "B748");
  strcpy(f.category, "A5");
  f.altFt = 8200;
  f.vertRateFpm = 1600;
  f.speedKt = 290;
  f.trackDeg = 300;
  f.distNm = 3.4f;
  f.bearingDeg = 330;
  f.lat = 47.50f, f.lon = -122.40f;
  f.route = Lookup::Known;
  strcpy(f.airline, "Lufthansa");
  strcpy(f.origin, "SEA"), strcpy(f.originCity, "Seattle");
  strcpy(f.dest, "FRA"), strcpy(f.destCity, "Frankfurt");
  f.originLat = 47.45f, f.originLon = -122.31f;
  f.destLat = 50.03f, f.destLon = 8.57f;
  f.type = Lookup::Known;
  strcpy(f.typeName, "Boeing 747-830");
  historyNote(f, now - 4 * 3600);
}

int historyFind(uint32_t id) {
  for (int i = 0; i < count; i++)
    if (historyAt(i)->id == id) return i;
  return -1;
}
