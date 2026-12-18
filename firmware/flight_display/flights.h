// Nearby-aircraft data: a background task polls adsb.lol for aircraft within
// RADIUS_NM of HOME_LAT/HOME_LON, enriches the closest few with route and
// airframe details from adsbdb.com, and publishes immutable snapshots.
#pragma once
#include <stdint.h>
#include <time.h>

#include "config.h"

enum class Lookup : uint8_t { Pending, Known, Unknown };

// "Worth a look" reasons, lowest to highest priority. Any of them keeps a
// flight on screen for as long as it's in range; a higher one takes over.
enum class Notable : uint8_t {
  None,
  Widebody,     // A330/A350/767/777/787/747/A380, or ADS-B category "heavy"
  RareAirline,  // airline callsign this display hasn't shown before
  FirstType,    // aircraft type this display hasn't shown before (not light GA)
  Unusual,      // gliders, balloons, drones; or flagged interesting by adsb.lol
  Military,
  Emergency,    // squawk 7500/7600/7700 or an emergency status
};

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
  float lat, lon;     // aircraft position (NAN if unknown)
  uint32_t posMs;     // millis() when that position was true (the feed's position age taken off)
  char category[3];   // ADS-B emitter category, "A3" = large, "A5" = heavy, "A1" = light
  uint16_t squawk;    // transponder code as written (7700 = 7700), 0 if none
  Notable notable;

  Lookup route;
  char airline[40];
  char origin[5], dest[5];  // IATA, or ICAO when there is no IATA code
  char originCity[28], destCity[28];
  float originLat, originLon, destLat, destLon;  // NAN if unknown

  Lookup type;
  char typeName[48];  // "Embraer EMB-175 LR"

  // Contract regionals that fly for several brands (SkyWest): the brand painted
  // on this airframe, as a callsign prefix ("ASA"), from its registered owner.
  // Empty when the callsign's own prefix is the brand.
  char brand[4];
};

// The callsign to pick logo, colours and livery by: the brand's prefix with the
// flight number for a contract regional, else the callsign. out: 9 bytes.
void brandCallsign(const Flight& f, char* out);

struct Snapshot {
  Flight flights[MAX_FLIGHTS];  // [0] is the one to show, the rest by relevance
  uint8_t count;
  uint16_t totalInRange;        // airborne aircraft in the circle, may exceed count
  uint16_t withDesc;            // of those, how many came with a type description
  bool ok;                      // last poll succeeded
  char error[48];               // why it didn't, when !ok
  uint32_t updatedMs;           // millis() of the last successful poll (0 = never)
};

void flightsBegin();
// millis() of the last poll that got flight data, 0 if none since it started.
uint32_t flightsLastGoodMs();
// Latest cloud cover at home, 0-100 %, or -1 if unknown (not fetched yet, or stale).
int weatherCloudCover();
// millis() of the flight task's last completed poll attempt (success or not), 0 before the first.
uint32_t flightsHeartbeatMs();
// Quiet hours (screen dimmed, nobody watching): poll less often. A worth-a-look
// flight still wakes the screen, at most QUIET_FETCH_INTERVAL_MS late.
void flightsSetQuiet(bool quiet);
// Copies the newest snapshot into `out` if it differs from `seenSeq`.
bool flightsLatest(Snapshot& out, uint32_t& seenSeq);
