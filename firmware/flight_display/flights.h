// Nearby-aircraft data: a background task polls adsb.lol for aircraft within
// RADIUS_NM of HOME_LAT/HOME_LON, enriches the closest few with route and
// airframe details from adsbdb.com, and publishes immutable snapshots.
#pragma once
#include <stdint.h>
#include <time.h>

#include "config.h"

enum class Lookup : uint8_t { Pending, Known, Unknown };

struct Flight {
  char hex[8];        // ICAO 24-bit address, lowercase hex; "~" prefix = not a real ICAO address (TIS-B)
  char callsign[9];   // e.g. "DAL1", may be empty
  char reg[12];       // registration, e.g. "N216JQ", may be empty
  char typeCode[5];   // ICAO type designator, e.g. "E75L"
  int32_t altFt;      // barometric altitude
  int16_t vertRateFpm;
  float speedKt;      // ground speed
  float trackDeg;     // direction of travel
  float distNm;       // from home
  float bearingDeg;   // from home to aircraft, 0 = north

  Lookup route;
  char airline[40];
  char origin[5], dest[5];  // IATA, or ICAO when there is no IATA code
  char originCity[28], destCity[28];

  Lookup type;
  char typeName[48];  // "Embraer EMB-175 LR"
};

struct Snapshot {
  Flight flights[MAX_FLIGHTS];  // sorted closest first
  uint8_t count;
  uint16_t totalInRange;        // airborne aircraft in the circle, may exceed count
  bool ok;                      // last poll succeeded
  char error[48];               // why it didn't, when !ok
  uint32_t updatedMs;           // millis() of the last successful poll (0 = never)
};

void flightsBegin();
// Copies the newest snapshot into `out` if it differs from `seenSeq`.
bool flightsLatest(Snapshot& out, uint32_t& seenSeq);
