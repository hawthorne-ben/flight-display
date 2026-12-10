// What this display has already shown, so "first time seen" and "rare visitor"
// mean something. Kept in NVS (survives power cuts and updates), seeded with
// everyday North American traffic so the first week isn't all firsts.
#pragma once

void seenBegin();
bool seenType(const char* typeCode);      // ICAO type designator, e.g. "A388"
void seenAddType(const char* typeCode);
bool seenAirline(const char* prefix);     // 3-letter ICAO callsign prefix, e.g. "ASA"
void seenAddAirline(const char* prefix);
// Save anything learned since the last save, if it's a good time: quiet hours,
// or it's been waiting too long. Call regularly (the main loop does).
void seenFlush(bool quiet);
