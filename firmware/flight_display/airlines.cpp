#include "airlines.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

// Roughly what lands at SEA and SFO, plus big international carriers. Add freely.
// The name saves an adsbdb lookup when adsb.lol already has the route.
static const Airline kAirlines[] = {
    // US mainline and low-cost
    {"ASA", "AS", 0x2FA8E0, "Alaska Airlines"},  // Alaska
    {"QXE", "QX", 0x2FA8E0, "Horizon Air"},  // Horizon (Alaska)
    {"DAL", "DL", 0xE3263E, "Delta Air Lines"},  // Delta
    {"UAL", "UA", 0x4C8BF5, "United Airlines"},  // United
    {"AAL", "AA", 0x2F8FE0, "American Airlines"},  // American
    {"SWA", "WN", 0xF9B612, "Southwest Airlines"},  // Southwest
    {"JBU", "B6", 0x4A7FE8, "JetBlue Airways"},  // JetBlue
    {"FFT", "F9", 0x3FA27A, "Frontier Airlines"},  // Frontier
    {"NKS", "NK", 0xFFE14D, "Spirit Airlines"},  // Spirit
    {"HAL", "HA", 0xD3268F, "Hawaiian Airlines"},  // Hawaiian
    {"AAY", "G4", 0xF5A623, "Allegiant Air"},  // Allegiant
    {"SCX", "SY", 0xF28C28, "Sun Country Airlines"},  // Sun Country
    {"MXY", "MX", 0x5DB8E8, "Breeze Airways"},  // Breeze
    {"JSX", "XE", 0xE8473F, "JSX"},  // JSX
    // US regionals (fly under partner brands)
    {"SKW", "OO", 0x7FA6D6, "SkyWest Airlines"},  // SkyWest
    {"RPA", "YX", 0x7FA6D6, "Republic Airways"},  // Republic
    {"ENY", "MQ", 0x2F8FE0, "Envoy Air"},  // Envoy (American)
    {"ASH", "YV", 0x4C8BF5, "Mesa Airlines"},  // Mesa (United)
    {"EDV", "9E", 0xE3263E, "Endeavor Air"},  // Endeavor (Delta)
    {"CPZ", "C5", 0x7FA6D6, "CommutAir"},  // CommutAir
    {"GJS", "G7", 0x4C8BF5, "GoJet Airlines"},  // GoJet (United Express)
    {"AWI", "ZW", 0x4C8BF5, "Air Wisconsin"},  // Air Wisconsin (United Express)
    {"PDT", "PT", 0x2F8FE0, "Piedmont Airlines"},  // Piedmont (American Eagle)
    {"JIA", "OH", 0x2F8FE0, "PSA Airlines"},  // PSA (American Eagle)
    // Canada, Mexico
    {"ACA", "AC", 0xF0283C, "Air Canada"},  // Air Canada
    {"JZA", "QK", 0xF0283C, "Jazz Aviation"},  // Jazz (Air Canada Express)
    {"WJA", "WS", 0x20B8CF, "WestJet"},  // WestJet
    {"WEN", "WR", 0x20B8CF, "WestJet Encore"},  // WestJet Encore
    {"ROU", "RV", 0xF0283C, "Air Canada Rouge"},  // Air Canada Rouge
    {"POE", "PD", 0x8C9BB0, "Porter Airlines"},  // Porter
    {"TSC", "TS", 0x3FA8E8, "Air Transat"},  // Air Transat
    {"FLE", "F8", 0xF26B5B, "Flair Airlines"},  // Flair
    {"AMX", "AM", 0x6A8FD8, "Aeromexico"},  // Aeromexico
    {"VOI", "Y4", 0xB0478E, "Volaris"},  // Volaris
    {"VIV", "VB", 0x7DC242, "Viva Aerobus"},  // Viva Aerobus
    // Europe
    {"BAW", "BA", 0x5C8BD6, "British Airways"},  // British Airways
    {"VIR", "VS", 0xE5174A, "Virgin Atlantic"},  // Virgin Atlantic
    {"DLH", "LH", 0xFFAD00, "Lufthansa"},  // Lufthansa
    {"AFR", "AF", 0x5C7ED6, "Air France"},  // Air France
    {"KLM", "KL", 0x00A1DE, "KLM"},  // KLM
    {"ICE", "FI", 0x5C8BD6, "Icelandair"},  // Icelandair
    {"SAS", "SK", 0x6D8BD9, "Scandinavian Airlines"},  // SAS
    {"CFG", "DE", 0xFFC000, "Condor"},  // Condor
    {"EIN", "EI", 0x3FAE6A, "Aer Lingus"},  // Aer Lingus
    {"THY", "TK", 0xE81932, "Turkish Airlines"},  // Turkish
    {"SWR", "LX", 0xE8253A, "Swiss"},  // Swiss
    {"EDW", "WK", 0xE8253A, "Edelweiss Air"},  // Edelweiss
    {"FIN", "AY", 0x6D8BD9, "Finnair"},  // Finnair
    {"IBE", "IB", 0xE8452A, "Iberia"},  // Iberia
    {"TAP", "TP", 0x3FAE6A, "TAP Air Portugal"},  // TAP
    {"AUA", "OS", 0xE8253A, "Austrian Airlines"},  // Austrian
    {"LOT", "LO", 0x5C8BD6, "LOT Polish Airlines"},  // LOT
    // Middle East, Asia, Pacific
    {"UAE", "EK", 0xE0323C, "Emirates"},  // Emirates
    {"QTR", "QR", 0xB8477A, "Qatar Airways"},  // Qatar
    {"ETD", "EY", 0xC9A36A, "Etihad Airways"},  // Etihad
    {"CPA", "CX", 0x2EA38E, "Cathay Pacific"},  // Cathay Pacific
    {"ANA", "NH", 0x4F7FD0, "All Nippon Airways"},  // ANA
    {"JAL", "JL", 0xE3262E, "Japan Airlines"},  // JAL
    {"KAL", "KE", 0x57A9D8, "Korean Air"},  // Korean Air
    {"AAR", "OZ", 0xB8A07A, "Asiana Airlines"},  // Asiana
    {"EVA", "BR", 0x2FA37A, "EVA Air"},  // EVA Air
    {"CAL", "CI", 0xD982A8, "China Airlines"},  // China Airlines
    {"SIA", "SQ", 0xF5B335, "Singapore Airlines"},  // Singapore
    {"SJX", "JX", 0xC4A27A, "Starlux Airlines"},  // Starlux
    {"CHH", "HU", 0xE3263E, "Hainan Airlines"},  // Hainan
    {"PAL", "PR", 0x4C7FD6, "Philippine Airlines"},  // Philippine
    {"HVN", "VN", 0xD4A84B, "Vietnam Airlines"},  // Vietnam
    {"CCA", "CA", 0xE3263E, "Air China"},  // Air China
    {"CES", "MU", 0x5C8BD6, "China Eastern Airlines"},  // China Eastern
    {"CSN", "CZ", 0x4FA8E0, "China Southern Airlines"},  // China Southern
    {"QFA", "QF", 0xE8202A, "Qantas"},  // Qantas
    {"ANZ", "NZ", 0xC8C8C8, "Air New Zealand"},  // Air New Zealand
    {"CXA", "MF", 0x4FA8E0, "Xiamen Airlines"},  // Xiamen
    {"CSC", "3U", 0xE3263E, "Sichuan Airlines"},  // Sichuan
    {"TZP", "ZG", 0x6FBFA0, "Zipair"},  // Zipair
    {"APZ", "YP", 0xC4A27A, "Air Premia"},  // Air Premia
    {"AIC", "AI", 0xE3263E, "Air India"},  // Air India
    {"THT", "TN", 0x4FA8C8, "Air Tahiti Nui"},  // Air Tahiti Nui
    {"FJI", "FJ", 0x4FA8C8, "Fiji Airways"},  // Fiji
    // Cargo
    {"FDX", "FX", 0x9B6BDB, "FedEx Express"},  // FedEx
    {"UPS", "5X", 0xFFB500, "UPS Airlines"},  // UPS
    {"GTI", "5Y", 0xE3263E, "Atlas Air"},  // Atlas
    {"ABX", "GB", 0x6D9BD9, "ABX Air"},  // ABX
    {"CKS", "K4", 0x5C8BD6, "Kalitta Air"},  // Kalitta
    {"ATN", "8C", 0x7FA6D6, "Air Transport International"},  // Air Transport International
    {"CLX", "CV", 0xE3263E, "Cargolux"},  // Cargolux
    {"NCA", "KZ", 0x4C8BF5, "Nippon Cargo Airlines"},  // Nippon Cargo
    {"PAC", "PO", 0x5C8BD6, "Polar Air Cargo"},  // Polar
    {"BOX", "3S", 0xFFC000, "AeroLogic"},  // AeroLogic
    {"CKK", "CK", 0xE3263E, "China Cargo Airlines"},  // China Cargo
    {"CJT", "W8", 0xE3263E, "Cargojet"},  // Cargojet
    // Business aviation
    {"EJA", "1I", 0xA0A6B0, "NetJets"},  // NetJets
    {"LXJ", "", 0xA0A6B0, "Flexjet"},    // Flexjet
    // Flight schools
    {"RFS", "", 0x7FA6D6, "Rainier Flight Service"},  // Boeing Field; Cessnas, many times a day
};

const Airline* airlineFor(const char* cs) {
  if (!cs || strlen(cs) < 4 || !isdigit((unsigned char)cs[3])) return nullptr;
  for (const Airline& a : kAirlines)
    if (!strncmp(cs, a.icao, 3)) return &a;
  return nullptr;
}

static bool anyOf(const char* op, const char* const* list) {
  for (; *list; list++)
    if (!strcmp(op, *list)) return true;
  return false;
}

bool airlineCharter(const char* op) {
  static const char* const kCharter[] = {"EJA", "LXJ", "JSX", "RFS", nullptr};
  return anyOf(op, kCharter);
}

bool airlineForeign(const char* op) {
  static const char* const kUS[] = {"ASA", "QXE", "DAL", "UAL", "AAL", "SWA", "JBU", "FFT", "NKS", "HAL", "AAY",
                                    "SCX", "MXY", "JSX", "SKW", "RPA", "ENY", "ASH", "EDV", "CPZ", "GJS", "AWI",
                                    "PDT", "JIA", "FDX", "UPS", "GTI", "ABX", "CKS", "ATN", "PAC", "EJA", "LXJ", "RFS", nullptr};
  char cs[8];
  snprintf(cs, sizeof cs, "%s1", op);
  return airlineFor(cs) && !anyOf(op, kUS);
}

void flightNumber(const char* cs, char* out, size_t n) {
  const Airline* a = airlineFor(cs);
  if (a && *a->iata) snprintf(out, n, "%s %s", a->iata, cs + 3);
  else snprintf(out, n, "%s", cs);
}
