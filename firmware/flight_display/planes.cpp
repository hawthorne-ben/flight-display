// Rasterising a plane (4x4 supersampled fills, many layers) takes most of a second
// at -Os when the shown flight changes: this file is built for speed.
#pragma GCC optimize("O2")

#include "planes.h"

#include <math.h>
#include <string.h>

// ---------------------------------------------------------------- type -> family

static bool startsWith(const char* s, const char* p) { return !strncmp(s, p, strlen(p)); }

static bool anyPrefix(const char* t, const char* const* list) {
  for (; *list; list++)
    if (startsWith(t, *list)) return true;
  return false;
}

using F = PlaneFamily;

// Real dimensions (m) of the types that make up most traffic, so each draws with
// its own proportions. Anything not listed falls back to a family by prefix, at
// that family's reference size (below). Length, span, fuselage width.
struct TypeDims {
  char code[5];
  F family;
  float len, span, width;
  uint8_t engines;
};
static const TypeDims kTypes[] = {
    // Airbus and Boeing narrowbodies
    {"A318", F::Narrowbody, 31.4f, 34.1f, 3.95f, 0}, {"A319", F::Narrowbody, 33.8f, 35.8f, 3.95f, 0},
    {"A320", F::Narrowbody, 37.6f, 35.8f, 3.95f, 0}, {"A321", F::Narrowbody, 44.5f, 35.8f, 3.95f, 0},
    {"A19N", F::Narrowbody, 33.8f, 35.8f, 3.95f, 0}, {"A20N", F::Narrowbody, 37.6f, 35.8f, 3.95f, 0},
    {"A21N", F::Narrowbody, 44.5f, 35.8f, 3.95f, 0}, {"B732", F::Narrowbody, 30.5f, 28.4f, 3.76f, 0},
    {"B733", F::Narrowbody, 33.4f, 28.9f, 3.76f, 0}, {"B734", F::Narrowbody, 36.4f, 28.9f, 3.76f, 0},
    {"B735", F::Narrowbody, 31.0f, 28.9f, 3.76f, 0}, {"B736", F::Narrowbody, 31.2f, 35.8f, 3.76f, 0},
    {"B737", F::Narrowbody, 33.6f, 35.8f, 3.76f, 0}, {"B738", F::Narrowbody, 39.5f, 35.8f, 3.76f, 0},
    {"B739", F::Narrowbody, 42.1f, 35.8f, 3.76f, 0}, {"B37M", F::Narrowbody, 35.6f, 35.9f, 3.76f, 0},
    {"B38M", F::Narrowbody, 39.5f, 35.9f, 3.76f, 0}, {"B39M", F::Narrowbody, 42.2f, 35.9f, 3.76f, 0},
    {"B3XM", F::Narrowbody, 43.8f, 35.9f, 3.76f, 0}, {"P8", F::Narrowbody, 39.5f, 37.6f, 3.76f, 0},
    {"B752", F::Narrowbody, 47.3f, 38.0f, 3.76f, 0}, {"B753", F::Narrowbody, 54.4f, 38.0f, 3.76f, 0},
    // Widebodies
    {"A306", F::Widebody, 54.1f, 44.8f, 5.64f, 0}, {"A310", F::Widebody, 46.7f, 43.9f, 5.64f, 0},
    {"A332", F::Widebody, 58.8f, 60.3f, 5.64f, 0}, {"A333", F::Widebody, 63.7f, 60.3f, 5.64f, 0},
    {"A339", F::Widebody, 63.7f, 64.0f, 5.64f, 0}, {"A359", F::Widebody, 66.8f, 64.8f, 5.96f, 0},
    {"A35K", F::Widebody, 73.8f, 64.8f, 5.96f, 0}, {"B762", F::Widebody, 48.5f, 47.6f, 5.03f, 0},
    {"B763", F::Widebody, 54.9f, 50.0f, 5.03f, 0}, {"B764", F::Widebody, 61.4f, 51.9f, 5.03f, 0},
    {"B772", F::Widebody, 63.7f, 60.9f, 6.19f, 0}, {"B77L", F::Widebody, 63.7f, 64.8f, 6.19f, 0},
    {"B77W", F::Widebody, 73.9f, 64.8f, 6.19f, 0}, {"B778", F::Widebody, 70.9f, 71.8f, 6.19f, 0},
    {"B779", F::Widebody, 76.7f, 71.8f, 6.19f, 0}, {"B788", F::Widebody, 56.7f, 60.1f, 5.77f, 0},
    {"B789", F::Widebody, 62.8f, 60.1f, 5.77f, 0}, {"B78X", F::Widebody, 68.3f, 60.1f, 5.77f, 0},
    {"MD11", F::Widebody, 61.6f, 51.7f, 6.0f, 0},  {"DC10", F::Widebody, 55.5f, 47.3f, 6.0f, 0},
    {"KC46", F::Widebody, 50.5f, 48.1f, 5.03f, 0},
    // Four engines
    {"B744", F::Quad, 70.7f, 64.4f, 6.5f, 0}, {"B748", F::Quad, 76.3f, 68.4f, 6.5f, 0},
    {"A388", F::Quad, 72.7f, 79.8f, 7.14f, 0}, {"A343", F::Quad, 63.7f, 60.3f, 5.64f, 0},
    {"A346", F::Quad, 75.3f, 63.5f, 5.64f, 0}, {"C17", F::Quad, 53.0f, 51.8f, 6.85f, 0},
    {"K35R", F::Quad, 41.5f, 39.9f, 3.7f, 0},  {"B52", F::Quad, 48.5f, 56.4f, 3.0f, 0},
    // Regional jets, wing-mounted engines
    {"E170", F::Regional, 29.9f, 26.0f, 3.0f, 0}, {"E75L", F::Regional, 31.7f, 26.0f, 3.0f, 0},
    {"E75S", F::Regional, 31.7f, 26.0f, 3.0f, 0}, {"E190", F::Regional, 36.2f, 28.7f, 3.0f, 0},
    {"E195", F::Regional, 38.7f, 28.7f, 3.0f, 0}, {"E290", F::Regional, 36.2f, 33.7f, 3.0f, 0},
    {"E295", F::Regional, 41.5f, 35.1f, 3.0f, 0}, {"BCS1", F::Regional, 35.0f, 35.1f, 3.7f, 0},
    {"BCS3", F::Regional, 38.7f, 35.1f, 3.7f, 0},
    // Rear-engined: regional jets, old twins, business jets
    {"CRJ2", F::RearJet, 26.8f, 21.2f, 2.7f, 0},  {"CRJ7", F::RearJet, 32.5f, 23.2f, 2.7f, 0},
    {"CRJ9", F::RearJet, 36.2f, 24.9f, 2.7f, 0},  {"CRJX", F::RearJet, 39.1f, 26.2f, 2.7f, 0},
    {"E135", F::RearJet, 26.3f, 20.0f, 2.25f, 0}, {"E145", F::RearJet, 29.9f, 20.0f, 2.25f, 0},
    {"MD88", F::RearJet, 45.1f, 32.9f, 3.35f, 0}, {"MD90", F::RearJet, 46.5f, 32.9f, 3.35f, 0},
    {"B712", F::RearJet, 37.8f, 28.4f, 3.35f, 0}, {"GLF4", F::RearJet, 26.9f, 23.7f, 2.4f, 0},
    {"GLF5", F::RearJet, 29.4f, 28.5f, 2.5f, 0},  {"GLF6", F::RearJet, 30.4f, 30.4f, 2.6f, 0},
    {"GA5C", F::RearJet, 27.7f, 26.3f, 2.5f, 0},  {"GA6C", F::RearJet, 30.4f, 28.8f, 2.5f, 0},
    {"G280", F::RearJet, 20.4f, 19.2f, 2.2f, 0},  {"GLEX", F::RearJet, 30.3f, 28.6f, 2.7f, 0},
    {"GL5T", F::RearJet, 29.5f, 28.6f, 2.7f, 0},  {"GL7T", F::RearJet, 33.8f, 31.7f, 2.8f, 0},
    {"CL30", F::RearJet, 20.9f, 19.5f, 2.2f, 0},  {"CL35", F::RearJet, 20.9f, 19.5f, 2.2f, 0},
    {"CL60", F::RearJet, 20.9f, 19.6f, 2.7f, 0},  {"C25A", F::RearJet, 13.0f, 14.3f, 1.5f, 0},
    {"C25B", F::RearJet, 15.6f, 16.3f, 1.5f, 0},  {"C25C", F::RearJet, 16.3f, 15.5f, 1.5f, 0},
    {"C56X", F::RearJet, 15.8f, 17.2f, 1.7f, 0},  {"C68A", F::RearJet, 19.4f, 22.0f, 1.9f, 0},
    {"C700", F::RearJet, 22.3f, 21.0f, 2.0f, 0},  {"LJ45", F::RearJet, 17.7f, 14.6f, 1.6f, 0},
    {"LJ75", F::RearJet, 17.7f, 15.5f, 1.6f, 0},  {"E50P", F::RearJet, 12.8f, 12.3f, 1.6f, 0},
    {"E55P", F::RearJet, 15.6f, 16.2f, 1.8f, 0},  {"PC24", F::RearJet, 16.9f, 17.0f, 1.7f, 0},
    {"HDJT", F::RearJet, 13.0f, 12.1f, 1.4f, 0},  {"F2TH", F::RearJet, 20.2f, 19.3f, 2.3f, 0},
    {"F900", F::RearJet, 20.2f, 19.3f, 2.3f, 0},  {"FA7X", F::RearJet, 23.2f, 26.2f, 2.4f, 0},
    {"FA8X", F::RearJet, 24.5f, 26.3f, 2.4f, 0},  {"H25B", F::RearJet, 15.6f, 15.7f, 1.8f, 0},
    // Propellers on the wing: airliners, military twins and fours, light twins
    {"DH8A", F::Turboprop, 22.3f, 25.9f, 2.7f, 0}, {"DH8C", F::Turboprop, 25.7f, 27.4f, 2.7f, 0},
    {"DH8D", F::Turboprop, 32.8f, 28.4f, 2.7f, 0}, {"AT45", F::Turboprop, 22.7f, 24.6f, 2.8f, 0},
    {"AT72", F::Turboprop, 27.2f, 27.1f, 2.8f, 0}, {"AT75", F::Turboprop, 27.2f, 27.1f, 2.8f, 0},
    {"AT76", F::Turboprop, 27.2f, 27.1f, 2.8f, 0}, {"SF34", F::Turboprop, 19.7f, 21.4f, 2.3f, 0},
    {"DHC6", F::Turboprop, 15.8f, 19.8f, 1.6f, 0}, {"B190", F::Turboprop, 17.6f, 17.7f, 1.4f, 0},
    {"SW4", F::Turboprop, 18.1f, 17.4f, 1.6f, 0},  {"C295", F::Turboprop, 24.5f, 25.8f, 2.7f, 0},
    {"C27J", F::Turboprop, 22.7f, 28.7f, 2.9f, 0}, {"C130", F::Turboprop, 29.8f, 40.4f, 4.3f, 2},
    {"C30J", F::Turboprop, 34.4f, 40.4f, 4.3f, 2}, {"P3", F::Turboprop, 35.6f, 30.4f, 3.5f, 2},
    {"BE10", F::Turboprop, 12.2f, 14.0f, 1.4f, 0}, {"BE20", F::Turboprop, 13.3f, 16.6f, 1.4f, 0},
    {"BE30", F::Turboprop, 14.2f, 17.7f, 1.4f, 0}, {"B350", F::Turboprop, 14.2f, 17.7f, 1.4f, 0},
    {"BE9L", F::Turboprop, 10.8f, 15.3f, 1.4f, 0}, {"BE9T", F::Turboprop, 10.8f, 15.3f, 1.4f, 0},
    {"BE55", F::Turboprop, 8.5f, 11.5f, 1.2f, 0},  {"BE58", F::Turboprop, 9.1f, 11.5f, 1.2f, 0},
    {"BE76", F::Turboprop, 8.9f, 11.6f, 1.2f, 0},  {"PA23", F::Turboprop, 8.4f, 11.3f, 1.2f, 0},
    {"PA27", F::Turboprop, 8.4f, 11.3f, 1.2f, 0},  {"PA30", F::Turboprop, 7.7f, 10.9f, 1.2f, 0},
    {"PA31", F::Turboprop, 9.9f, 12.4f, 1.3f, 0},  {"PA34", F::Turboprop, 8.7f, 11.9f, 1.2f, 0},
    {"PA44", F::Turboprop, 8.4f, 11.8f, 1.2f, 0},  {"C310", F::Turboprop, 9.7f, 11.3f, 1.2f, 0},
    {"C340", F::Turboprop, 10.5f, 11.6f, 1.3f, 0}, {"C402", F::Turboprop, 11.1f, 13.5f, 1.3f, 0},
    {"C414", F::Turboprop, 11.1f, 13.5f, 1.3f, 0}, {"C421", F::Turboprop, 11.1f, 12.5f, 1.3f, 0},
    {"C441", F::Turboprop, 11.9f, 15.0f, 1.4f, 0}, {"DA42", F::Turboprop, 8.6f, 13.4f, 1.1f, 0},
    {"DA62", F::Turboprop, 9.2f, 14.6f, 1.2f, 0},  {"P68", F::Turboprop, 9.4f, 12.0f, 1.2f, 0},
    {"TWEN", F::Turboprop, 8.7f, 11.4f, 1.2f, 0},  // Tecnam P2006T
    // Light singles
    {"C150", F::LightProp, 7.3f, 10.1f, 1.0f, 0},  {"C152", F::LightProp, 7.3f, 10.1f, 1.0f, 0},
    {"C172", F::LightProp, 8.3f, 11.0f, 1.16f, 0}, {"C182", F::LightProp, 8.8f, 11.0f, 1.16f, 0},
    {"C82T", F::LightProp, 8.8f, 11.0f, 1.16f, 0}, {"C206", F::LightProp, 8.6f, 11.0f, 1.2f, 0},
    {"C210", F::LightProp, 8.6f, 11.2f, 1.2f, 0},  {"C208", F::LightProp, 11.5f, 15.9f, 1.6f, 0},
    {"P28A", F::LightProp, 7.3f, 10.7f, 1.1f, 0},  {"P28B", F::LightProp, 7.5f, 10.7f, 1.1f, 0},
    {"PA32", F::LightProp, 8.4f, 11.0f, 1.2f, 0},  {"SR20", F::LightProp, 7.9f, 11.7f, 1.2f, 0},
    {"SR22", F::LightProp, 7.9f, 11.7f, 1.2f, 0},  {"M20P", F::LightProp, 7.5f, 10.7f, 1.1f, 0},
    {"BE35", F::LightProp, 8.4f, 10.2f, 1.2f, 0},  {"BE36", F::LightProp, 8.4f, 10.2f, 1.2f, 0},
    {"DA40", F::LightProp, 8.0f, 11.9f, 1.1f, 0},  {"PC12", F::LightProp, 14.4f, 16.3f, 1.6f, 0},
    {"TBM9", F::LightProp, 10.7f, 12.8f, 1.3f, 0}, {"TBM7", F::LightProp, 10.6f, 12.8f, 1.3f, 0},
    {"KODI", F::LightProp, 10.4f, 13.7f, 1.5f, 0},
    // Helicopters: rotor diameter
    {"R22", F::Helicopter, 7.7f, 7.7f, 0, 0},    {"R44", F::Helicopter, 10.1f, 10.1f, 0, 0},
    {"R66", F::Helicopter, 10.1f, 10.1f, 0, 0},  {"B06", F::Helicopter, 10.2f, 10.2f, 0, 0},
    {"B407", F::Helicopter, 10.7f, 10.7f, 0, 0}, {"B429", F::Helicopter, 11.0f, 11.0f, 0, 0},
    {"B212", F::Helicopter, 14.6f, 14.6f, 0, 0}, {"B412", F::Helicopter, 14.0f, 14.0f, 0, 0},
    {"EC35", F::Helicopter, 10.2f, 10.2f, 0, 0}, {"EC45", F::Helicopter, 11.0f, 11.0f, 0, 0},
    {"AS50", F::Helicopter, 10.7f, 10.7f, 0, 0}, {"AS65", F::Helicopter, 11.9f, 11.9f, 0, 0},
    {"A139", F::Helicopter, 13.8f, 13.8f, 0, 0}, {"A169", F::Helicopter, 12.1f, 12.1f, 0, 0},
    {"S76", F::Helicopter, 13.4f, 13.4f, 0, 0},  {"S92", F::Helicopter, 17.2f, 17.2f, 0, 0},
    {"H60", F::Helicopter, 16.4f, 16.4f, 0, 0},  {"H47", F::Helicopter, 18.3f, 18.3f, 0, 0},
};

// Each family's reference aircraft, the proportions its airframe below is drawn
// at: A320, 787-9, 747-400, E175, a mid-size bizjet, Q400, C172, a light helicopter.
static PlaneType familyDefault(F f) {
  switch (f) {
    case F::Widebody: return {f, 62.8f, 57.8f, 5.77f, 0};
    case F::Quad: return {f, 70.7f, 64.4f, 6.5f, 0};
    case F::Regional: return {f, 31.7f, 26.0f, 3.0f, 0};
    case F::RearJet: return {f, 25.0f, 20.0f, 2.1f, 0};
    case F::Turboprop: return {f, 32.8f, 28.4f, 2.7f, 0};
    case F::LightProp: return {f, 8.3f, 11.0f, 1.16f, 0};
    case F::Helicopter: return {f, 11.0f, 11.0f, 0, 0};
    default: return {F::Narrowbody, 37.6f, 35.8f, 3.95f, 0};
  }
}

// Family by prefix, for types not in the table. Order matters: bizjets before
// the Cessna singles (C25A vs C172), H25B before helicopters. Returns false if
// nothing matches.
static bool familyByPrefix(const char* t, F& out) {
  static const char* const quad[] = {"B74", "A34", "A38", "IL96", "B52", "K35", nullptr};
  static const char* const wide[] = {"B76", "B77", "B78", "A30", "A310", "A33", "A35", "MD11", "DC10",
                                     "KC46", nullptr};
  static const char* const rear[] = {"CRJ", "E135", "E145", "E45X", "MD8", "MD9", "B712", "DC9", "F100",
                                     "GLF", "GLEX", "GL5T", "GL7T", "GA5", "GA6", "GA7", "GA8", "G150",
                                     "G200", "G280", "C25", "C5", "C6", "C7", "LJ", "CL3", "CL6", "FA",
                                     "F2TH", "F900", "E50P", "E55P", "E545", "E550", "PC24", "HDJT", "PRM1",
                                     "H25", "BE40", "SF50", "EA50", nullptr};
  static const char* const regional[] = {"E17", "E19", "E29", "E75", "BCS", "A22", "RJ", "B46", nullptr};
  static const char* const turboprop[] = {"DH8", "AT4", "AT7", "SF34", "B190", "D328", "J41", "DHC6", "C130",
                                          "C30J", "BE10", "BE20", "BE30", "BE9", "BE5", "BE6", "BE7", "B35", "PA31", "C4", "C3",
                                          nullptr};
  static const char* const heli[] = {"EC", "R22", "R44", "R66", "AS3", "AS5", "AS6", "B06", "B407", "B429",
                                     "B412", "B212", "B505", "S76", "S92", "A109", "A119", "A139", "A169",
                                     "H60", "H47", "UH", "H125", "H130", "H135", "H145", "H160", "MD50",
                                     "MD52", "MD60", "BK17", nullptr};
  static const char* const light[] = {"C1", "C2", "P28", "PA", "SR2", "BE", "M20", "DA4", "DA2", "RV",
                                      "PC12", "TBM", "C208", "KODI", "G36", "AA5", nullptr};
  if (anyPrefix(t, quad) || !strcmp(t, "C17")) out = F::Quad;  // C17 exactly, not C172
  else if (anyPrefix(t, wide)) out = F::Widebody;
  else if (anyPrefix(t, rear)) out = F::RearJet;
  else if (anyPrefix(t, regional)) out = F::Regional;
  else if (anyPrefix(t, turboprop)) out = F::Turboprop;
  else if (anyPrefix(t, heli)) out = F::Helicopter;
  else if (anyPrefix(t, light)) out = F::LightProp;
  else if (startsWith(t, "A3") || startsWith(t, "B73") || startsWith(t, "B75") || startsWith(t, "A2"))
    out = F::Narrowbody;
  else return false;
  return true;
}

PlaneType planeType(const char* t, int speedKt) {
  if (t && *t && strcmp(t, "ZZZZ")) {
    for (const TypeDims& d : kTypes)
      if (!strcmp(t, d.code)) return {d.family, d.len, d.span, d.width, d.engines};
    F f;
    if (familyByPrefix(t, f)) return familyDefault(f);
  }
  // No type, or one we don't know: guess from speed. Slow is almost always a
  // light plane; fast and unknown, an airliner. Without a speed, the airliner.
  if (speedKt >= 0 && speedKt < 170) return familyDefault(F::LightProp);
  return familyDefault(F::Narrowbody);
}

PlaneFamily planeFamily(const char* t) { return planeType(t).family; }

float planeSizeFrac(const PlaneType& t) {
  float m = fmaxf(t.lengthM, t.spanM);
  float f = 0.5f + 0.5f * logf(fmaxf(m, 10.0f) / 10.0f) / logf(75.0f / 10.0f);
  return fminf(1.0f, f);
}

// ---------------------------------------------------------------- airframes
// Model space: y runs 0 (nose) to 1 (tail), x is lateral, both in fuselage lengths.

struct Airframe {
  float span;                                    // half wingspan
  float fuse;                                    // half fuselage width
  float wingY, rootChord, tipChord, sweep;       // sweep = tip LE y - root LE y
  float tailY, tailRoot, tailTip, tailSpan, tailSweep;
  uint8_t engines;                               // per side, under the wing
  float engPos[2];                               // fraction of half span
  float engLen, engW;
  bool rearEngines, props, noseProp;
  float propR;
};

// Real proportions, rounded: A320, 787, 747, E175, CRJ900/G650, Q400, C172.
static const Airframe kNarrow = {.475f, .053f, .36f, .17f, .045f, .17f, .82f, .10f, .04f, .17f, .08f,
                                 1, {.34f, 0}, .10f, .045f, false, false, false, 0};
static const Airframe kWide = {.46f, .045f, .35f, .16f, .035f, .19f, .84f, .09f, .035f, .16f, .08f,
                               1, {.32f, 0}, .10f, .055f, false, false, false, 0};
static const Airframe kQuad = {.45f, .05f, .33f, .17f, .035f, .20f, .84f, .09f, .035f, .16f, .08f,
                               2, {.40f, .68f}, .08f, .04f, false, false, false, 0};
static const Airframe kRegional = {.41f, .048f, .38f, .16f, .05f, .13f, .82f, .11f, .05f, .17f, .09f,
                                   1, {.32f, 0}, .10f, .05f, false, false, false, 0};
static const Airframe kRear = {.40f, .042f, .44f, .15f, .045f, .11f, .88f, .08f, .04f, .15f, .06f,
                               0, {0, 0}, .13f, .042f, true, false, false, 0};
static const Airframe kTurboprop = {.435f, .045f, .38f, .10f, .055f, .01f, .86f, .08f, .05f, .15f, .03f,
                                    1, {.30f, 0}, .17f, .045f, false, true, false, .065f};
static const Airframe kLight = {.66f, .07f, .30f, .18f, .15f, 0, .85f, .12f, .09f, .20f, .02f,
                                0, {0, 0}, 0, 0, false, false, true, .11f};

static const Airframe& airframe(PlaneFamily f) {
  switch (f) {
    case PlaneFamily::Widebody: return kWide;
    case PlaneFamily::Quad: return kQuad;
    case PlaneFamily::Regional: return kRegional;
    case PlaneFamily::RearJet: return kRear;
    case PlaneFamily::Turboprop: return kTurboprop;
    case PlaneFamily::LightProp: return kLight;
    default: return kNarrow;
  }
}

// The family's airframe stretched to a type's real proportions. Everything here
// is in fuselage lengths, so a longer fuselage on the same wing (A321 vs A320)
// means a relatively smaller wing, tail and engines, and a slimmer body.
static Airframe shaped(const PlaneType& t) {
  Airframe a = airframe(t.family);
  if (t.family == PlaneFamily::Helicopter || t.lengthM <= 0) return a;
  float k = t.spanM / t.lengthM / 2 / a.span;  // wing size relative to the reference
  a.span *= k;
  a.rootChord *= k;
  a.tipChord *= k;
  a.sweep *= k;
  a.tailRoot *= k;
  a.tailTip *= k;
  a.tailSpan *= k;
  a.tailSweep *= k;
  a.engLen *= k;
  a.engW *= k;
  a.propR *= k;
  if (t.widthM > 0) a.fuse = t.widthM / t.lengthM / 2;
  if (t.enginesPerSide == 2 && a.engines < 2) {  // C-130, P-3: two props per side
    a.engines = 2;
    a.engPos[0] = .28f;
    a.engPos[1] = .56f;
    a.propR *= .7f;
  }
  return a;
}

// ---------------------------------------------------------------- polygons

static constexpr int MAX_PTS = 32, MAX_POLYS = 16;

struct Poly {
  float x[MAX_PTS], y[MAX_PTS];
  uint8_t n;
};

struct Shape {
  Poly p[MAX_POLYS];
  uint8_t n;
  Poly& add() {
    Poly& q = p[n < MAX_POLYS - 1 ? n++ : n];
    q.n = 0;
    return q;
  }
};

static void pt(Poly& p, float x, float y) {
  if (p.n < MAX_PTS) {
    p.x[p.n] = x;
    p.y[p.n] = y;
    p.n++;
  }
}

static void rect(Shape& s, float cx, float y0, float halfW, float len) {
  Poly& p = s.add();
  pt(p, cx - halfW, y0);
  pt(p, cx + halfW, y0);
  pt(p, cx + halfW, y0 + len);
  pt(p, cx - halfW, y0 + len);
}

// Wing or tailplane: both sides as one polygon through the centreline.
static void wing(Shape& s, float y, float root, float tip, float span, float sweep) {
  Poly& p = s.add();
  pt(p, 0, y);
  pt(p, span, y + sweep);
  pt(p, span, y + sweep + tip);
  pt(p, 0, y + root);
  pt(p, -span, y + sweep + tip);
  pt(p, -span, y + sweep);
}

// Fuselage as a half profile mirrored. Profile is (y, fraction of width).
static void fuselage(Shape& s, float halfW, float noseBluntness) {
  static const float prof[][2] = {{0, 0},      {.008f, .38f}, {.025f, .68f}, {.05f, .88f}, {.09f, 1},
                                  {.68f, 1},   {.80f, .82f},  {.90f, .55f},  {.97f, .3f},  {1, .18f}};
  constexpr int N = sizeof prof / sizeof prof[0];
  Poly& p = s.add();
  for (int i = 0; i < N; i++) pt(p, halfW * fmaxf(prof[i][1], i ? noseBluntness : 0), prof[i][0]);
  for (int i = N - 1; i >= 0; i--) pt(p, -halfW * fmaxf(prof[i][1], i ? noseBluntness : 0), prof[i][0]);
}

// One side's outer band of the fuselage: from `inner` (fraction of the half
// width) out to the skin, on side -1 or +1. For shading the round body.
static void fuselageBand(Shape& s, float halfW, float noseBluntness, int side, float inner) {
  static const float prof[][2] = {{0, 0},      {.008f, .38f}, {.025f, .68f}, {.05f, .88f}, {.09f, 1},
                                  {.68f, 1},   {.80f, .82f},  {.90f, .55f},  {.97f, .3f},  {1, .18f}};
  constexpr int N = sizeof prof / sizeof prof[0];
  Poly& p = s.add();
  for (int i = 0; i < N; i++) pt(p, side * halfW * fmaxf(prof[i][1], i ? noseBluntness : 0), prof[i][0]);
  for (int i = N - 1; i >= 0; i--) pt(p, side * halfW * inner * fmaxf(prof[i][1], i ? noseBluntness : 0), prof[i][0]);
}

static void ellipse(Shape& s, float cx, float cy, float rx, float ry, int n = 24) {
  Poly& p = s.add();
  for (int i = 0; i < n; i++) {
    float a = i * 2 * (float)M_PI / n;
    pt(p, cx + rx * cosf(a), cy + ry * sinf(a));
  }
}

static float wingLE(const Airframe& a, float x) { return a.wingY + a.sweep * fabsf(x) / a.span; }

// ---------------------------------------------------------------- rasteriser
// Union of polygons with 4x4 supersampling: each sub-scanline marks covered
// sub-pixels (OR across polygons), so overlapping parts don't double up.

struct Xf {
  float cx, cy, scale, c, s, pivotY;
};

static void toScreen(const Xf& t, float mx, float my, float& sx, float& sy) {
  float x = mx * t.scale, y = (my - t.pivotY) * t.scale;
  sx = t.cx + x * t.c - y * t.s;
  sy = t.cy + x * t.s + y * t.c;
}

static uint8_t* gAlpha;  // sprite mode: coverage buffer alongside fb (see drawPlane)

static void fill(uint16_t* fb, int16_t w, int16_t h, const Xf& t, const Shape& shape, uint16_t color,
                 uint8_t opacity = 255) {
  static float sx[MAX_POLYS][MAX_PTS], sy[MAX_POLYS][MAX_PTS];
  float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
  for (int k = 0; k < shape.n; k++)
    for (int i = 0; i < shape.p[k].n; i++) {
      toScreen(t, shape.p[k].x[i], shape.p[k].y[i], sx[k][i], sy[k][i]);
      minX = fminf(minX, sx[k][i]);
      maxX = fmaxf(maxX, sx[k][i]);
      minY = fminf(minY, sy[k][i]);
      maxY = fmaxf(maxY, sy[k][i]);
    }
  int x0 = (int)fmaxf(0, floorf(minX)), x1 = (int)fminf(w - 1, ceilf(maxX));
  int y0 = (int)fmaxf(0, floorf(minY)), y1 = (int)fminf(h - 1, ceilf(maxY));
  if (x1 < x0 || y1 < y0) return;
  constexpr int SS = 4, MAXW = 400;
  if (x1 - x0 + 1 > MAXW) x1 = x0 + MAXW - 1;
  static uint8_t sub[MAXW * SS], cov[MAXW];
  const int span = x1 - x0 + 1;

  for (int py = y0; py <= y1; py++) {
    memset(cov, 0, span);
    for (int ss = 0; ss < SS; ss++) {
      float yy = py + (ss + 0.5f) / SS;
      memset(sub, 0, span * SS);
      for (int k = 0; k < shape.n; k++) {
        const int n = shape.p[k].n;
        float xs[MAX_PTS];
        int m = 0;
        for (int i = 0, j = n - 1; i < n; j = i++) {
          float ya = sy[k][j], yb = sy[k][i];
          if ((ya <= yy) == (yb <= yy)) continue;
          xs[m++] = sx[k][j] + (yy - ya) / (yb - ya) * (sx[k][i] - sx[k][j]);
        }
        for (int a = 1; a < m; a++)  // insertion sort, m is tiny
          for (int b = a; b > 0 && xs[b - 1] > xs[b]; b--) {
            float tmp = xs[b];
            xs[b] = xs[b - 1];
            xs[b - 1] = tmp;
          }
        for (int a = 0; a + 1 < m; a += 2) {
          int from = (int)ceilf((xs[a] - x0) * SS - 0.5f), to = (int)floorf((xs[a + 1] - x0) * SS - 0.5f);
          if (from < 0) from = 0;
          if (to >= span * SS) to = span * SS - 1;
          for (int q = from; q <= to; q++) sub[q] = 1;
        }
      }
      for (int q = 0; q < span * SS; q++) cov[q / SS] += sub[q];
    }
    uint16_t* row = fb + py * w + x0;
    uint8_t* arow = gAlpha ? gAlpha + py * w + x0 : nullptr;
    for (int q = 0; q < span; q++) {
      if (!cov[q]) continue;
      uint8_t a = (uint8_t)(cov[q] * opacity / (SS * SS));
      row[q] = blend565(row[q], color, a);  // over black this is premultiplied colour
      if (arow) arow[q] = a + arow[q] * (255 - a) / 255;
    }
  }
}

// ---------------------------------------------------------------- drawing

// ~4 KB, so one static scratch shape rather than several on the stack: Arduino's
// loop task has 8 KB, and overflowing it corrupts the heap next to it.
static Shape scratch;

static void drawHelicopter(uint16_t* fb, int16_t w, int16_t h, const Xf& t, const PlaneStyle& st) {
  Shape& s = scratch;
  s.n = 0;
  ellipse(s, 0, .5f, .46f, .46f, MAX_PTS);  // rotor disc, faint
  fill(fb, w, h, t, s, st.detail, 45);
  s.n = 0;
  ellipse(s, 0, .3f, .1f, .2f);  // cabin
  rect(s, 0, .45f, .022f, .5f);  // tail boom
  rect(s, 0, .9f, .09f, .03f);   // stabiliser
  fill(fb, w, h, t, s, st.body);
  s.n = 0;
  for (int i = 0; i < 2; i++) {  // two blades through the hub, 45 degrees off the boom
    Poly& p = s.add();
    float a = (float)M_PI / 4 + i * (float)M_PI / 2, dx = cosf(a), dy = sinf(a), r = .46f, wd = .012f;
    pt(p, -dx * r - dy * wd, .5f - dy * r + dx * wd);
    pt(p, dx * r - dy * wd, .5f + dy * r + dx * wd);
    pt(p, dx * r + dy * wd, .5f + dy * r - dx * wd);
    pt(p, -dx * r + dy * wd, .5f - dy * r - dx * wd);
  }
  fill(fb, w, h, t, s, st.body, 200);
}

// How much of the nacelle sits ahead of the leading edge. Jet pods hang well
// forward on pylons; turboprop nacelles are mostly over the wing.
static float engAhead(const Airframe& af) { return af.props ? 0.45f : 0.75f; }
// True-to-scale pods vanish at ~130 px, so jets get slightly fat ones.
static float engHalfW(const Airframe& af) { return af.engW * (af.props ? 0.5f : 0.62f); }

// Nacelle as a capsule-ish octagon, front at y0.
static void nacelle(Shape& s, float cx, float y0, float halfW, float len) {
  Poly& p = s.add();
  float r = halfW * 0.6f;
  pt(p, cx - r, y0);
  pt(p, cx + r, y0);
  pt(p, cx + halfW, y0 + r);
  pt(p, cx + halfW, y0 + len - r);
  pt(p, cx + r * 0.6f, y0 + len);
  pt(p, cx - r * 0.6f, y0 + len);
  pt(p, cx - halfW, y0 + len - r);
  pt(p, cx - halfW, y0 + r);
}

static void engines(Shape& s, const Airframe& af, bool intakesOnly) {
  for (int side = -1; side <= 1; side += 2) {
    for (int i = 0; i < af.engines; i++) {
      float x = side * af.engPos[i] * af.span, y0 = wingLE(af, x) - af.engLen * engAhead(af);
      if (intakesOnly) rect(s, x, y0, engHalfW(af) * 0.7f, af.engLen * 0.14f);
      else nacelle(s, x, y0, engHalfW(af), af.engLen);
    }
    if (af.rearEngines) {
      float x = side * (af.fuse + af.engW * 0.6f);
      if (intakesOnly) rect(s, x, .66f, af.engW * 0.32f, af.engLen * 0.1f);
      else nacelle(s, x, .66f, af.engW / 2, af.engLen);
    }
  }
}

// Flap hinge line, root to ~70% span, at 70% chord.
static void flapLines(Shape& s, const Airframe& af) {
  float x0 = af.fuse, x1 = af.span * 0.7f, w = .0045f;
  auto chordAt = [&](float x) { return af.rootChord + (af.tipChord - af.rootChord) * x / af.span; };
  for (int side = -1; side <= 1; side += 2) {
    Poly& p = s.add();
    float ya = wingLE(af, x0) + chordAt(x0) * 0.7f, yb = wingLE(af, x1) + chordAt(x1) * 0.7f;
    pt(p, side * x0, ya);
    pt(p, side * x1, yb);
    pt(p, side * x1, yb + w);
    pt(p, side * x0, ya + w);
  }
}

// Elevator hinge lines on the tailplane, like the flap lines on the wing.
static void elevatorLines(Shape& s, const Airframe& af) {
  float x0 = af.fuse * 0.6f, x1 = af.tailSpan * 0.85f, w = .004f;
  auto at = [&](float x) { return af.tailY + af.tailSweep * x / af.tailSpan + (af.tailRoot + (af.tailTip - af.tailRoot) * x / af.tailSpan) * 0.62f; };
  for (int side = -1; side <= 1; side += 2) {
    Poly& p = s.add();
    pt(p, side * x0, at(x0));
    pt(p, side * x1, at(x1));
    pt(p, side * x1, at(x1) + w);
    pt(p, side * x0, at(x0) + w);
  }
}

// Vertical fin from above: a tapered blade on the centreline, thickest about
// two-thirds back, drawn wider than life so the airline colour reads. `side`
// -1/+1 gives one half, so the lit and shaded halves can differ.
static void finHalf(Shape& s, const Airframe& af, int side) {
  Poly& p = s.add();
  float y0 = af.tailY - .08f, w = af.fuse * 0.42f * side;
  pt(p, 0, y0);
  pt(p, w * 0.7f, y0 + .06f);
  pt(p, w, y0 + .15f);
  pt(p, w * 0.45f, 1.0f);
  pt(p, 0, 1.0f);
}

static uint16_t shade565(uint16_t c, uint8_t keep) { return blend565(0, c, keep); }

void spriteComposite(uint16_t* dst, int16_t dstW, int16_t clipW, int16_t clipH, int16_t x, int16_t y,
                     const uint16_t* spr, const uint8_t* alpha, int16_t w, int16_t h, const int16_t* spans) {
  for (int16_t r = 0; r < h; r++) {
    int16_t dy = y + r;
    if (dy < 0 || dy >= clipH) continue;
    const int16_t c0 = spans ? spans[2 * r] : 0, c1 = spans ? spans[2 * r + 1] : w;
    for (int16_t c = c0; c < c1; c++) {
      int16_t dx = x + c;
      uint8_t a = alpha[r * w + c];
      if (!a || dx < 0 || dx >= clipW) continue;
      uint16_t& d = dst[dy * dstW + dx];
      uint16_t s = spr[r * w + c];
      if (a == 255) {
        d = s;
        continue;
      }
      uint16_t under = blend565(d, 0, a);  // dst * (1 - a)
      uint16_t rr = (under >> 11) + (s >> 11), gg = ((under >> 5) & 63) + ((s >> 5) & 63),
               bb = (under & 31) + (s & 31);
      d = ((rr > 31 ? 31 : rr) << 11) | ((gg > 63 ? 63 : gg) << 5) | (bb > 31 ? 31 : bb);
    }
  }
}

bool drawPlaneFootprint(uint8_t* alpha, uint16_t* buf, int16_t w, int16_t h, float size, float trackDeg,
                        const PlaneType& type, float blurPx) {
  if (type.family == PlaneFamily::Helicopter) return false;
  struct Reset { ~Reset() { gAlpha = nullptr; } } reset;
  gAlpha = alpha;
  float a = trackDeg * (float)M_PI / 180.0f;
  const Airframe af = shaped(type);
  Xf t{w / 2.0f, h / 2.0f, 0, cosf(a), sinf(a), 0.5f};
  t.scale = size / fmaxf(1.0f, 2 * af.span);
  Shape& s = scratch;
  s.n = 0;
  fuselage(s, af.fuse, type.family == PlaneFamily::LightProp ? .5f : 0);
  wing(s, af.wingY, af.rootChord, af.tipChord, af.span, af.sweep);
  wing(s, af.tailY, af.tailRoot, af.tailTip, af.tailSpan, af.tailSweep);
  fill(buf, w, h, t, s, 0xFFFF);
  // Box blur: the penumbra.
  int r = (int)lroundf(blurPx);
  if (r < 1) return true;
  static uint8_t line[256];
  for (int pass = 0; pass < 1; pass++) {
    for (int y = 0; y < h; y++) {  // rows
      uint8_t* row = alpha + y * w;
      int sum = 0;
      for (int x = -r; x <= r; x++) sum += row[x < 0 ? 0 : x >= w ? w - 1 : x];
      for (int x = 0; x < w; x++) {
        line[x] = sum / (2 * r + 1);
        int out = x - r, in = x + r + 1;
        sum += row[in >= w ? w - 1 : in] - row[out < 0 ? 0 : out];
      }
      memcpy(row, line, w);
    }
    for (int x = 0; x < w; x++) {  // columns
      int sum = 0;
      for (int y = -r; y <= r; y++) sum += alpha[(y < 0 ? 0 : y >= h ? h - 1 : y) * w + x];
      for (int y = 0; y < h; y++) {
        line[y] = sum / (2 * r + 1);
        int out = y - r, in = y + r + 1;
        sum += alpha[(in >= h ? h - 1 : in) * w + x] - alpha[(out < 0 ? 0 : out) * w + x];
      }
      for (int y = 0; y < h; y++) alpha[y * w + x] = line[y];
    }
  }
  return true;
}

void shadowComposite(uint16_t* dst, int16_t dstW, int16_t clipW, int16_t clipH, int16_t cx, int16_t cy,
                     const uint8_t* alpha, int16_t w, int16_t h, uint16_t tint, uint8_t opacity) {
  const int x0 = cx - w / 2, y0 = cy - h / 2;
  for (int r = 0; r < h; r++) {
    int dy = y0 + r;
    if (dy < 0 || dy >= clipH) continue;
    for (int c = 0; c < w; c++) {
      int dx = x0 + c;
      uint8_t a = alpha[r * w + c];
      if (!a || dx < 0 || dx >= clipW) continue;
      uint16_t& d = dst[dy * dstW + dx];
      d = blend565(d, tint, (uint8_t)(a * opacity / 255));
    }
  }
}

void drawPlane(uint16_t* fb, int16_t w, int16_t h, float cx, float cy, float size, float trackDeg,
               const PlaneType& type, const PlaneStyle& st, uint8_t* alpha) {
  const PlaneFamily fam = type.family;
  struct Reset { ~Reset() { gAlpha = nullptr; } } reset;
  gAlpha = alpha;
  float a = trackDeg * (float)M_PI / 180.0f;
  Xf t{cx, cy, 0, cosf(a), sinf(a), 0.5f};

  if (fam == PlaneFamily::Helicopter) {
    t.scale = size;  // 1.0 = rotor diameter-ish
    drawHelicopter(fb, w, h, t, st);
    return;
  }

  const Airframe af = shaped(type);
  t.scale = size / fmaxf(1.0f, 2 * af.span);
  t.pivotY = 0.5f;
  const bool light = fam == PlaneFamily::LightProp;
  Shape& s = scratch;

  // Drop shadow: the whole footprint, cast away from the sun. Longer and softer
  // (fainter) with the sun low; overhead it sits nearly under the plane. Gone at night.
  const float elev = fmaxf(st.sunElevDeg, 3.0f);
  const float len = fminf(0.24f, fmaxf(0.03f, 0.03f / tanf(elev * (float)M_PI / 180.0f)));
  const float shadowA = st.day * (120 - 200 * (len - 0.03f));
  if (st.castShadow && shadowA > 8) {
    s.n = 0;
    fuselage(s, af.fuse, light ? .5f : 0);
    wing(s, af.wingY, af.rootChord, af.tipChord, af.span, af.sweep);
    wing(s, af.tailY, af.tailRoot, af.tailTip, af.tailSpan, af.tailSweep);
    engines(s, af, false);
    // Four faint copies around the offset make a soft edge (penumbra), wider
    // the further the shadow falls.
    const float blur = 0.8f + size * len * 0.07f;
    static const float jx[4] = {-1, 1, -1, 1}, jy[4] = {-1, -1, 1, 1};
    for (int i = 0; i < 4; i++) {
      Xf sh = t;
      sh.cx -= st.sunX * size * len + jx[i] * blur * 0.7f;
      sh.cy -= st.sunY * size * len + jy[i] * blur * 0.7f;
      fill(fb, w, h, sh, s, st.shadow, (uint8_t)(shadowA * 0.3f));
    }
  }
  // The sun in the plane's own frame (x toward the right wing, y toward the tail),
  // for modelling: which side of the fuselage is lit, where its shadow falls on the wing.
  const float mx = st.sunX * t.c + st.sunY * t.s, my = -st.sunX * t.s + st.sunY * t.c;
  (void)my;
  const int sunSide = mx >= 0 ? 1 : -1;
  const float model = st.day * fminf(1.0f, fabsf(mx) * 1.3f);

  // Underwing engines first, so the wing covers all but the intake end.
  if (af.engines && !af.props) {
    s.n = 0;
    engines(s, af, false);
    fill(fb, w, h, t, s, st.detail);
    s.n = 0;
    engines(s, af, true);
    fill(fb, w, h, t, s, st.dark);
  }

  // Turboprops and light singles here are high-wing: the wing (and the
  // nacelles on it) cover the fuselage. Jets are low-wing: the reverse.
  const bool highWing = af.props || light;
  auto drawWings = [&]() {
    s.n = 0;
    wing(s, af.wingY, af.rootChord, af.tipChord, af.span, af.sweep);
    if (!highWing) wing(s, af.tailY, af.tailRoot, af.tailTip, af.tailSpan, af.tailSweep);
    fill(fb, w, h, t, s, st.wing);
    if (!light) {
      s.n = 0;
      flapLines(s, af);
      if (!highWing && !af.rearEngines) elevatorLines(s, af);
      fill(fb, w, h, t, s, st.detail, 170);
    }
    if (af.props) {
      s.n = 0;
      engines(s, af, false);
      fill(fb, w, h, t, s, st.detail);
    }
  };
  auto drawFuselage = [&]() {
    s.n = 0;
    fuselage(s, af.fuse, light ? .5f : 0);
    fill(fb, w, h, t, s, st.body);
    // Round fuselage: both edges turn away from the light; the side away from
    // the sun more so, by how far the sun is off to that side.
    s.n = 0;
    fuselageBand(s, af.fuse, light ? .5f : 0, -sunSide, .45f);
    fill(fb, w, h, t, s, st.dark, (uint8_t)(40 + 110 * model));
    s.n = 0;
    fuselageBand(s, af.fuse, light ? .5f : 0, sunSide, .75f);
    fill(fb, w, h, t, s, st.dark, (uint8_t)(30 * st.day + 20));
    s.n = 0;  // spine highlight, slid toward the sun
    rect(s, sunSide * af.fuse * 0.28f * model, .07f, af.fuse * 0.28f, .7f);
    fill(fb, w, h, t, s, st.highlight, (uint8_t)(60 + 70 * st.day));
  };
  if (highWing) {
    s.n = 0;  // low-set tailplane still goes under the fuselage
    wing(s, af.tailY, af.tailRoot, af.tailTip, af.tailSpan, af.tailSweep);
    fill(fb, w, h, t, s, st.wing);
    if (!light) {
      s.n = 0;
      elevatorLines(s, af);
      fill(fb, w, h, t, s, st.detail, 170);
    }
    drawFuselage();
    drawWings();
  } else {
    drawWings();
    drawFuselage();
  }

  // The fuselage's shadow across the wing root on the side away from the sun:
  // wider the lower the sun. Low-wing jets only (on high wings the wing is on top).
  if (!highWing && model > 0.05f) {
    s.n = 0;
    float x0 = -sunSide * af.fuse, x1 = -sunSide * (af.fuse + af.fuse * (0.6f + 4 * len));
    auto chordAt = [&](float x) { return af.rootChord + (af.tipChord - af.rootChord) * fabsf(x) / af.span; };
    Poly& p = s.add();
    pt(p, x0, wingLE(af, x0));
    pt(p, x1, wingLE(af, x1));
    pt(p, x1, wingLE(af, x1) + chordAt(x1));
    pt(p, x0, wingLE(af, x0) + chordAt(x0));
    fill(fb, w, h, t, s, st.shadow, (uint8_t)(90 * model));
  }

  // The fin and tail cone shade the tailplane on the side away from the sun.
  // The fin is the tallest thing on the airframe, so its shadow reaches
  // further out than the body's does on the wing. (A T-tail sits on top of the
  // fin: nothing falls on it.)
  if (!af.rearEngines && model > 0.05f) {
    s.n = 0;
    float x0 = -sunSide * af.fuse * 0.5f;
    float reach = fminf(af.tailSpan, af.fuse * (1.4f + 7 * len));
    float x1 = -sunSide * reach;
    auto le = [&](float x) { return af.tailY + af.tailSweep * fabsf(x) / af.tailSpan; };
    auto chordAt = [&](float x) { return af.tailRoot + (af.tailTip - af.tailRoot) * fabsf(x) / af.tailSpan; };
    Poly& p = s.add();
    // Narrower toward its tip (the fin tapers), offset aft a little.
    float mid = (le(x1) + chordAt(x1) * 0.5f);
    pt(p, x0, le(x0) + chordAt(x0) * 0.15f);
    pt(p, x1, mid - chordAt(x1) * 0.2f);
    pt(p, x1, mid + chordAt(x1) * 0.3f);
    pt(p, x0, le(x0) + chordAt(x0));
    fill(fb, w, h, t, s, st.shadow, (uint8_t)(110 * model));
  }

  if (af.rearEngines) {  // beside the fuselage, under the T-tail
    s.n = 0;
    engines(s, af, false);
    fill(fb, w, h, t, s, st.detail);
    s.n = 0;
    engines(s, af, true);
    fill(fb, w, h, t, s, st.dark);
    s.n = 0;
    wing(s, af.tailY, af.tailRoot, af.tailTip, af.tailSpan, af.tailSweep);
    fill(fb, w, h, t, s, st.wing);
    s.n = 0;
    elevatorLines(s, af);
    fill(fb, w, h, t, s, st.detail, 170);
  }

  // Cockpit windows: a shallow chevron just behind the nose.
  if (!light) {
    s.n = 0;
    Poly& p = s.add();
    float fw = af.fuse, y = .045f;
    pt(p, -fw * .7f, y + .012f);
    pt(p, 0, y);
    pt(p, fw * .7f, y + .012f);
    pt(p, fw * .7f, y + .022f);
    pt(p, 0, y + .01f);
    pt(p, -fw * .7f, y + .022f);
    fill(fb, w, h, t, s, st.dark, 220);
  }

  s.n = 0;  // propellers, edge-on
  if (af.props)
    for (int side = -1; side <= 1; side += 2)
      for (int i = 0; i < af.engines; i++) {
        float x = side * af.engPos[i] * af.span;
        rect(s, x, wingLE(af, x) - af.engLen * engAhead(af) - .012f, af.propR, .008f);
      }
  if (af.noseProp) rect(s, 0, -.012f, af.propR, .008f);
  if (s.n) fill(fb, w, h, t, s, st.dark, 180);

  // Fin, lit from the upper left like the shadow: the half facing away is darker.
  float lightX = -mx;  // the fin's +x half faces away from the sun when this is > 0
  s.n = 0;
  finHalf(s, af, -1);
  fill(fb, w, h, t, s, lightX > 0 ? shade565(st.fin, 150) : st.fin);
  s.n = 0;
  finHalf(s, af, 1);
  fill(fb, w, h, t, s, lightX > 0 ? st.fin : shade565(st.fin, 150));

  // Navigation lights after dark: red on the left wingtip, green on the right,
  // white on the tail, each with a little glow.
  if (st.day < 0.6f && fam != PlaneFamily::Helicopter) {
    uint8_t on = (uint8_t)(255 * fminf(1.0f, (0.6f - st.day) / 0.4f));
    struct Nav {
      float x, y;
      uint16_t c;
    } navs[] = {{-af.span, wingLE(af, af.span) + af.tipChord * .3f, 0xF8A3},
                {af.span, wingLE(af, af.span) + af.tipChord * .3f, 0x3FA8},
                {0, 1.0f, 0xFFFF}};
    float r = fmaxf(.012f, 1.6f / t.scale);
    for (const Nav& n : navs) {
      s.n = 0;
      ellipse(s, n.x, n.y, r * 2.6f, r * 2.6f, 12);
      fill(fb, w, h, t, s, n.c, on / 5);
      s.n = 0;
      ellipse(s, n.x, n.y, r, r, 10);
      fill(fb, w, h, t, s, n.c, on);
    }
  }
}
