// Airline brand lookup from the callsign's ICAO prefix: IATA code (for "AS 1234"
// style flight numbers and the logo fallback) and an accent colour.
// Colours are each brand's primary, lifted where needed to read on a near-black
// background — they are accents, not brand-guide swatches.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct Airline {
  const char* icao;  // callsign prefix, e.g. "ASA"
  const char* iata;  // "AS"
  uint32_t rgb;      // 0xRRGGBB
  const char* name;  // "Alaska Airlines", as shown under the logo
};

// nullptr if the callsign has no known airline prefix (GA tail numbers, unknown carriers).
const Airline* airlineFor(const char* callsign);

// For a bare prefix ("DLH"): a known airline based outside the US.
bool airlineForeign(const char* op);
// ...a business-jet or charter fleet, or a flight school, rather than an airline.
bool airlineCharter(const char* op);

// "ASA1234" -> "AS 1234" when known, else the callsign as-is.
void flightNumber(const char* callsign, char* out, size_t n);
