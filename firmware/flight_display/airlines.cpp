#include "airlines.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

// Roughly what lands at SEA and SFO, plus big international carriers. Add freely.
static const Airline kAirlines[] = {
    // US mainline and low-cost
    {"ASA", "AS", 0x2FA8E0},  // Alaska
    {"QXE", "QX", 0x2FA8E0},  // Horizon (Alaska)
    {"DAL", "DL", 0xE3263E},  // Delta
    {"UAL", "UA", 0x4C8BF5},  // United
    {"AAL", "AA", 0x2F8FE0},  // American
    {"SWA", "WN", 0xF9B612},  // Southwest
    {"JBU", "B6", 0x4A7FE8},  // JetBlue
    {"FFT", "F9", 0x3FA27A},  // Frontier
    {"NKS", "NK", 0xFFE14D},  // Spirit
    {"HAL", "HA", 0xD3268F},  // Hawaiian
    {"AAY", "G4", 0xF5A623},  // Allegiant
    {"SCX", "SY", 0xF28C28},  // Sun Country
    {"MXY", "MX", 0x5DB8E8},  // Breeze
    {"JSX", "XE", 0xE8473F},  // JSX
    // US regionals (fly under partner brands)
    {"SKW", "OO", 0x7FA6D6},  // SkyWest
    {"RPA", "YX", 0x7FA6D6},  // Republic
    {"ENY", "MQ", 0x2F8FE0},  // Envoy (American)
    {"ASH", "YV", 0x4C8BF5},  // Mesa (United)
    {"EDV", "9E", 0xE3263E},  // Endeavor (Delta)
    {"CPZ", "C5", 0x7FA6D6},  // CommutAir
    {"GJS", "G7", 0x4C8BF5},  // GoJet (United Express)
    {"AWI", "ZW", 0x4C8BF5},  // Air Wisconsin (United Express)
    {"PDT", "PT", 0x2F8FE0},  // Piedmont (American Eagle)
    {"JIA", "OH", 0x2F8FE0},  // PSA (American Eagle)
    // Canada, Mexico
    {"ACA", "AC", 0xF0283C},  // Air Canada
    {"JZA", "QK", 0xF0283C},  // Jazz (Air Canada Express)
    {"WJA", "WS", 0x20B8CF},  // WestJet
    {"WEN", "WR", 0x20B8CF},  // WestJet Encore
    {"ROU", "RV", 0xF0283C},  // Air Canada Rouge
    {"POE", "PD", 0x8C9BB0},  // Porter
    {"TSC", "TS", 0x3FA8E8},  // Air Transat
    {"FLE", "F8", 0xF26B5B},  // Flair
    {"AMX", "AM", 0x6A8FD8},  // Aeromexico
    {"VOI", "Y4", 0xB0478E},  // Volaris
    {"VIV", "VB", 0x7DC242},  // Viva Aerobus
    // Europe
    {"BAW", "BA", 0x5C8BD6},  // British Airways
    {"VIR", "VS", 0xE5174A},  // Virgin Atlantic
    {"DLH", "LH", 0xFFAD00},  // Lufthansa
    {"AFR", "AF", 0x5C7ED6},  // Air France
    {"KLM", "KL", 0x00A1DE},  // KLM
    {"ICE", "FI", 0x5C8BD6},  // Icelandair
    {"SAS", "SK", 0x6D8BD9},  // SAS
    {"CFG", "DE", 0xFFC000},  // Condor
    {"EIN", "EI", 0x3FAE6A},  // Aer Lingus
    {"THY", "TK", 0xE81932},  // Turkish
    {"SWR", "LX", 0xE8253A},  // Swiss
    // Middle East, Asia, Pacific
    {"UAE", "EK", 0xE0323C},  // Emirates
    {"QTR", "QR", 0xB8477A},  // Qatar
    {"ETD", "EY", 0xC9A36A},  // Etihad
    {"CPA", "CX", 0x2EA38E},  // Cathay Pacific
    {"ANA", "NH", 0x4F7FD0},  // ANA
    {"JAL", "JL", 0xE3262E},  // JAL
    {"KAL", "KE", 0x57A9D8},  // Korean Air
    {"AAR", "OZ", 0xB8A07A},  // Asiana
    {"EVA", "BR", 0x2FA37A},  // EVA Air
    {"CAL", "CI", 0xD982A8},  // China Airlines
    {"SIA", "SQ", 0xF5B335},  // Singapore
    {"SJX", "JX", 0xC4A27A},  // Starlux
    {"CHH", "HU", 0xE3263E},  // Hainan
    {"PAL", "PR", 0x4C7FD6},  // Philippine
    {"HVN", "VN", 0xD4A84B},  // Vietnam
    {"CCA", "CA", 0xE3263E},  // Air China
    {"CES", "MU", 0x5C8BD6},  // China Eastern
    {"CSN", "CZ", 0x4FA8E0},  // China Southern
    {"QFA", "QF", 0xE8202A},  // Qantas
    {"ANZ", "NZ", 0xC8C8C8},  // Air New Zealand
    {"FJI", "FJ", 0x4FA8C8},  // Fiji
    // Cargo
    {"FDX", "FX", 0x9B6BDB},  // FedEx
    {"UPS", "5X", 0xFFB500},  // UPS
    {"GTI", "5Y", 0xE3263E},  // Atlas
    {"ABX", "GB", 0x6D9BD9},  // ABX
    {"CKS", "K4", 0x5C8BD6},  // Kalitta
    {"ATN", "8C", 0x7FA6D6},  // Air Transport International
    {"CJT", "W8", 0xE3263E},  // Cargojet
    // Business aviation
    {"EJA", "1I", 0xA0A6B0},  // NetJets
    {"LXJ", "", 0xA0A6B0},    // Flexjet
};

const Airline* airlineFor(const char* cs) {
  if (!cs || strlen(cs) < 4 || !isdigit((unsigned char)cs[3])) return nullptr;
  for (const Airline& a : kAirlines)
    if (!strncmp(cs, a.icao, 3)) return &a;
  return nullptr;
}

void flightNumber(const char* cs, char* out, size_t n) {
  const Airline* a = airlineFor(cs);
  if (a && *a->iata) snprintf(out, n, "%s %s", a->iata, cs + 3);
  else snprintf(out, n, "%s", cs);
}
