#include "scene.h"

#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"  // SKY_STEP_MS; includes board.h

#ifdef ARDUINO_ARCH_ESP32
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_rom_crc.h>
#include <esp_task_wdt.h>
#ifdef GROUND_ON_SD
// Sprites live on the SD card and load when a flight needs one: the SD bus
// doesn't stall the RGB panel the way flash reads do, and PSRAM holds only a few.
#define SPRITES_ON_SD 1
#include <SD.h>
#include <SPI.h>
#endif
static void* bigAlloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
#else
static void* bigAlloc(size_t n) { return malloc(n); }
#endif

// ---------------------------------------------------------------- geometry
// Drawn in 2x2 blocks, like the rest of the sky: one sprite pixel per block.
static int BW, BH;     // block resolution of the panel
static float FOC, CY;  // focal length and view centre row, in blocks
static float CX;       // view centre column, in blocks: the plane sits on it
static int HY;         // horizon row
static constexpr float PITCH = 12 * (float)M_PI / 180;    // the sprites' camera looks down 12 degrees
static constexpr float HEADING = 47 * (float)M_PI / 180;  // ...at a plane heading 47 degrees toward it
static constexpr float CAM_H = 3;                          // camera height above the deck
static constexpr float Z0 = 3.5f, Z1 = 70;                 // deck rows drawn, near to far
static constexpr float TILE = 12;                          // deck width the puffs repeat across

// ---------------------------------------------------------------- palettes
struct Rgb {
  float r, g, b;
};
struct Palette {
  Rgb sky[4];                 // top band to horizon band
  Rgb sun;                    // sun or moon disc
  float sunX, sunY, sunR;     // as fractions of the panel width and the sky's height; radius in blocks
  Rgb far, farLit, near, nearLit, snow;
  Rgb lit, mid, shade, gap;   // cloud tops, bodies, bases, and the deep sky between clouds
  Rgb wisp;
  Rgb plane;                  // multiplies the sprite
  float stars;                // 0..1
};

static const Palette NOON = {
    {{46, 104, 178}, {66, 128, 198}, {96, 154, 212}, {138, 186, 226}},
    {255, 246, 214}, 0.84f, 0.14f, 9,
    {122, 150, 186}, {150, 176, 206}, {92, 120, 160}, {118, 146, 182}, {236, 244, 250},
    {232, 240, 250}, {204, 220, 240}, {160, 184, 216}, {104, 144, 196},
    {236, 244, 252}, {1, 1, 1}, 0};
static const Palette SUNSET = {
    {{52, 58, 118}, {112, 76, 132}, {196, 104, 112}, {246, 160, 104}},
    {255, 222, 150}, 0.72f, 0.9f, 11,
    {150, 96, 124}, {196, 120, 118}, {104, 70, 108}, {150, 90, 108}, {252, 196, 160},
    {244, 190, 160}, {214, 144, 140}, {156, 100, 128}, {104, 72, 116},
    {255, 196, 160}, {1.0f, 0.86f, 0.76f}, 0};
static const Palette NIGHT = {
    {{8, 12, 30}, {14, 20, 44}, {22, 30, 60}, {34, 44, 78}},
    {240, 238, 222}, 0.8f, 0.22f, 6,
    {30, 38, 66}, {40, 50, 82}, {20, 26, 48}, {28, 36, 60}, {96, 108, 140},
    {96, 108, 144}, {70, 80, 114}, {46, 54, 86}, {24, 30, 54},
    {70, 82, 118}, {0.66f, 0.7f, 0.84f}, 1};

static Rgb mixc(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
static Palette mixp(const Palette& a, const Palette& b, float t) {
  Palette p;
  for (int i = 0; i < 4; i++) p.sky[i] = mixc(a.sky[i], b.sky[i], t);
  // The sun and moon don't slide across the sky: whichever is nearer wins.
  const Palette& s = t < 0.5f ? a : b;
  p.sun = s.sun, p.sunX = s.sunX, p.sunY = s.sunY, p.sunR = s.sunR;
  p.far = mixc(a.far, b.far, t), p.farLit = mixc(a.farLit, b.farLit, t);
  p.near = mixc(a.near, b.near, t), p.nearLit = mixc(a.nearLit, b.nearLit, t), p.snow = mixc(a.snow, b.snow, t);
  p.lit = mixc(a.lit, b.lit, t), p.mid = mixc(a.mid, b.mid, t), p.shade = mixc(a.shade, b.shade, t);
  p.gap = mixc(a.gap, b.gap, t), p.wisp = mixc(a.wisp, b.wisp, t), p.plane = mixc(a.plane, b.plane, t);
  p.stars = a.stars + (b.stars - a.stars) * t;
  return p;
}
// Night below -8 degrees, sunset around the horizon, full day from 15.
static Palette paletteFor(float el) {
  if (el >= 15) return NOON;
  if (el >= 2) return mixp(SUNSET, NOON, (el - 2) / 13);
  if (el >= -8) return mixp(NIGHT, SUNSET, (el + 8) / 10);
  return NIGHT;
}
static inline uint16_t to565(Rgb c) {
  int r = c.r < 0 ? 0 : c.r > 255 ? 255 : (int)c.r, g = c.g < 0 ? 0 : c.g > 255 ? 255 : (int)c.g,
      b = c.b < 0 ? 0 : c.b > 255 ? 255 : (int)c.b;
  return (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
}

// ---------------------------------------------------------------- fixed scenery
static uint32_t rngState = 12345;
static float frand() {
  rngState = rngState * 1664525u + 1013904223u;
  return (rngState >> 8) / 16777216.0f;
}

static int16_t* ridges[2];  // 3 panel widths each, so they can scroll and wrap
static void makeRidge(int16_t* out, int base, int amp, uint32_t seed) {
  rngState = seed;
  const int n = 3 * BW;
  static float ph[3];
  for (float& p : ph) p = frand() * 6.283f;
  const int m = BW > 267 ? (int)lroundf(BW / 178.0f) : 1;  // peaks keep their size on a wider scene
  float lo = 1e9f, hi = -1e9f;
  float* tmp = (float*)malloc(n * sizeof(float));
  for (int x = 0; x < n; x++) {
    // a few broad peaks with smaller shoulders; whole periods across 3 widths, so it wraps
    const float u = 6.2832f * x / n * m;  // 3, 7 and 17 periods per 3 narrow-panel widths
    float y = sinf(3 * u + ph[0]) + 0.4f * sinf(7 * u + ph[1]) + 0.16f * sinf(17 * u + ph[2]);
    tmp[x] = y;
    lo = fminf(lo, y), hi = fmaxf(hi, y);
  }
  for (int x = 0; x < n; x++) out[x] = (int16_t)(base - amp * powf((tmp[x] - lo) / (hi - lo), 1.7f));
  free(tmp);
}

// Mount Rainier, behind the ridges. It's far enough off never to move. One byte a
// block: 0 sky, 1 rock in shade, 2 lit rock, 3 snow in shade, 4 lit snow.
static uint8_t* rainier;
static int rainierW, rainierH;
static void makeRainier() {
  // Height along the skyline, as seen from Seattle: Little Tahoma is the shoulder on the left.
  static const float prof[][2] = {{-1, 0}, {-0.82f, 0.08f}, {-0.68f, 0.22f}, {-0.58f, 0.40f}, {-0.51f, 0.59f},
      {-0.48f, 0.60f}, {-0.41f, 0.46f}, {-0.31f, 0.60f}, {-0.22f, 0.82f}, {-0.15f, 0.94f}, {-0.06f, 1}, {0.04f, 1},
      {0.12f, 0.95f}, {0.17f, 0.94f}, {0.27f, 0.78f}, {0.38f, 0.58f}, {0.52f, 0.38f}, {0.68f, 0.20f}, {0.84f, 0.08f}, {1, 0}};
  const float k = BH / 240.0f;
  rainierW = (int)(156 * k), rainierH = (int)(42 * k);
  rainier = (uint8_t*)bigAlloc(rainierW * rainierH);
  if (!rainier) return;
  memset(rainier, 0, rainierW * rainierH);
  for (int x = 0; x < rainierW; x++) {
    const float u = 2 * (x + 0.5f) / rainierW - 1;
    int i = 0;
    while (u > prof[i + 1][0]) i++;
    const float h = prof[i][1] + (prof[i + 1][1] - prof[i][1]) * (u - prof[i][0]) / (prof[i + 1][0] - prof[i][0]);
    const float snow = 0.30f + 0.08f * sinf(u * 29) + 0.05f * sinf(u * 61 + 1);  // glaciers reach down in tongues
    for (int y = rainierH - (int)lroundf(h * rainierH); y < rainierH; y++) {
      const float e = 1 - (y + 0.5f) / rainierH, down = 1 - e;  // height, and distance below the summit
      // Ribs fan out from the broad summit; the sun is to the right.
      const float fan = (u - 0.02f) / (0.22f + 0.8f * down);
      const bool lit = fan + 0.32f * sinf(fan * 11 + 2.5f * down) > -0.12f;
      const bool rib = down > 0.28f && sinf(fan * 13 + 1.1f) > 1.25f - 0.75f * down;  // rock shows through lower down
      rainier[y * rainierW + x] = (e > snow && !rib ? 3 : 1) + lit;
    }
  }
}

struct Star {
  int16_t x, y;
  uint8_t bright;
};
static Star stars[70];

// The cloud deck: puffs at fixed spots on a tile of deck that wraps. `rank`
// decides which show: more of them as the cover fills in, so it changes smoothly.
static constexpr int NPUFF = 3300;
struct Puff {
  float u, v, size, rank;
};
static Puff* puffs;

struct Inst {
  float x, y, r;
};
static Inst* inst;  // this frame's puffs in view, one per repeat, far to near
static int instN;
static constexpr int MAXINST = 6 * NPUFF;

static int byV(const void* a, const void* b) {
  const float va = ((const Puff*)a)->v, vb = ((const Puff*)b)->v;
  return va < vb ? -1 : va > vb ? 1 : 0;
}

// The panel is drawn in bands of rows into a small buffer in internal RAM (the
// clouds overdraw a lot, and PSRAM is slow to write), then each band goes out to
// the screen. blk is offset so blk[y * BW + x] addresses row y of the band Y0..Y1.
// Bands are shared out between both cores (a helper task on core 0); each core
// keeps its own buffer, coverage bits and current band, hence thread_local.
static constexpr int BAND = 24;
static constexpr int COVW = 13;  // coverage words per row: up to 416 blocks across
static uint16_t* bandBuf[2];
static uint32_t covMem[2][BAND][COVW];
static thread_local uint16_t* blk;
static thread_local uint32_t (*cov)[COVW];
static thread_local int Y0, Y1, worker;  // thread_local stays tiny: every task's stack reserves it
static uint32_t lineMem[2][416];         // a doubled row per core, for the copy out
static bool ready;

static void setup(int16_t w, int16_t h) {
  BW = w / 2, BH = h / 2;
  FOC = BH / (2 * tanf(22.5f * (float)M_PI / 180));
  CY = BH * 0.5f;
  HY = (int)(CY - FOC * tanf(PITCH));
  for (auto& b : bandBuf) {
#ifdef ARDUINO_ARCH_ESP32
    b = (uint16_t*)heap_caps_malloc(BW * BAND * sizeof(uint16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#else
    b = (uint16_t*)malloc(BW * BAND * sizeof(uint16_t));
#endif
  }
  inst = (Inst*)bigAlloc(MAXINST * sizeof(Inst));
  puffs = (Puff*)bigAlloc(NPUFF * sizeof(Puff));
  for (auto& r : ridges) r = (int16_t*)bigAlloc(3 * BW * sizeof(int16_t));
  if (!bandBuf[0] || !inst || !puffs || !ridges[0] || !ridges[1]) {
    Serial.println("scene: allocation failed");
    return;
  }
  makeRidge(ridges[0], HY + 1, BH * 30 / 240, 4);
  makeRidge(ridges[1], HY + 2, BH * 16 / 240, 2);
  makeRainier();
  rngState = 5;
  for (int i = 0; i < NPUFF; i++) puffs[i] = {frand() * 2 - 1, frand(), 0.35f + frand() * 0.45f, frand()};
  qsort(puffs, NPUFF, sizeof(Puff), byV);  // by depth on the deck tile: drawn in order without sorting
  rngState = 3;
  for (auto& s : stars) s = {(int16_t)(frand() * BW), (int16_t)(frand() * (HY - 30 * BH / 240)), (uint8_t)(frand() < 0.7f ? 2 : 1)};
  ready = true;
}

// ---------------------------------------------------------------- sprites
// Each /sprites/<NAME>.spr (tools/sprites/build.py): "SPR1", u16 w, h, flags, pad;
// per row u16 first and last+1 covered column; then per row its colours (RGB565,
// premultiplied) and alphas. Read into memory at boot: on the RGB panel any flash
// access stalls the screen, so drawing never touches flash.
struct SpriteFile {
  char name[16];
  const uint8_t* data;  // null until loaded, where they live on the SD card
  size_t n;
  uint32_t used;        // frame it was last drawn, for evicting
  uint32_t failedMs;    // when it last failed to load, 0 if it didn't
};
static SpriteFile* sprites;
static int spriteCount;
static char (*aliasPairs)[2][8];  // type code -> the type with sprites; operator -> the brand it flies for
static int aliasCount;

static uint8_t* readAll(const char* path, size_t* n) {
#ifdef ARDUINO_ARCH_ESP32
  File f = LittleFS.open(path, "r");
  if (!f) return nullptr;
  *n = f.size();
  uint8_t* buf = (uint8_t*)bigAlloc(*n + 1);
  if (buf && f.read(buf, *n) != *n) {
    free(buf);
    buf = nullptr;
  }
  f.close();
  if (buf) buf[*n] = 0;
  return buf;
#else
  char full[256];
  snprintf(full, sizeof full, "%s%s", ASSET_ROOT, path);
  FILE* f = fopen(full, "rb");
  if (!f) return nullptr;
  fseek(f, 0, SEEK_END);
  *n = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t* buf = (uint8_t*)malloc(*n + 1);
  *n = fread(buf, 1, *n, f);
  buf[*n] = 0;
  fclose(f);
  return buf;
#endif
}

#ifndef ARDUINO_ARCH_ESP32
#include <dirent.h>
#endif

// aliases.txt: "B39M B738" or "QXE ASA" (Horizon flies in Alaska's colours) per line
static void loadAliases() {
  size_t len = 0;
  if (char* txt = (char*)readAll("/sprites/aliases.txt", &len)) {
    int lines = 1;
    for (char* p = txt; *p; p++) lines += *p == '\n';
    aliasPairs = (char(*)[2][8])calloc(lines, sizeof *aliasPairs);
    for (char* line = strtok(txt, "\n"); line && aliasPairs; line = strtok(nullptr, "\n"))
      if (sscanf(line, "%7s %7s", aliasPairs[aliasCount][0], aliasPairs[aliasCount][1]) == 2) aliasCount++;
    free(txt);
  }
}

#ifdef SPRITES_ON_SD
#if SPRITE_FULLRES
static constexpr int CACHED = 5;  // sprites kept loaded at once (~80 KB each at full resolution)
#else
static constexpr int CACHED = 8;  // sprites kept loaded at once (~20 KB each)
#endif
static uint32_t frameNo;

static bool mountSd() {
  SPI.begin(PIN_SD_SCLK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
  return SD.begin(PIN_SD_CS, SPI, 20000000) || SD.begin(PIN_SD_CS, SPI, 4000000);
}

// The filesystem image carries the sprites and an index (name, size, CRC per
// line). Copy each one whose index line isn't already on the card, at boot only:
// flash reads stall the panel, and nothing is on screen yet.
static bool syncToSd(const char* index) {
  if (!mountSd()) return false;
  SD.mkdir("/sprites");
  size_t oldLen = 0;
  char* old = nullptr;
  if (File f = SD.open("/sprites/index.txt", "r")) {
    oldLen = f.size();
    old = (char*)bigAlloc(oldLen + 1);
    if (old) old[f.read((uint8_t*)old, oldLen)] = 0;
    f.close();
  }
  int copied = 0, failed = 0;
  const char* line = index;
  while (*line) {
    const char* end = strchr(line, '\n');
    size_t len = end ? end - line : strlen(line);
    char entry[64], name[16];
    if (len < sizeof entry) {
      memcpy(entry, line, len);
      entry[len] = 0;
      if (sscanf(entry, "%15s", name) == 1 && !(old && strstr(old, entry))) {
        char path[48];
        snprintf(path, sizeof path, "/sprites/%s.spr", name);
        size_t n = 0;
        uint8_t* data = readAll(path, &n);
        File out = data ? SD.open(path, "w") : File();
        if (out && out.write(data, n) == n) copied++;
        else failed++;
        if (out) out.close();
        free(data);
      }
    }
    line += len + (end ? 1 : 0);
  }
  free(old);
  if (!failed) {
    if (File f = SD.open("/sprites/index.txt", "w")) {
      f.print(index);
      f.close();
    }
  }
  if (copied || failed) Serial.printf("scene: copied %d sprites to the SD card (%d failed)\n", copied, failed);
  return !failed;
}

// Load a sprite from the card if it isn't already, evicting the least recently
// drawn when the cache is full. False if it can't be read.
static bool ensureLoaded(SpriteFile* s) {
  s->used = ++frameNo;
  if (s->data) return true;
  const uint32_t t0 = millis();
  if (s->failedMs && t0 - s->failedMs < 5000) return false;  // try again in a while, not every frame
  int loaded = 0;
  for (int i = 0; i < spriteCount; i++) loaded += sprites[i].data != nullptr;
  auto evict = [&] {
    SpriteFile* oldest = nullptr;
    for (int i = 0; i < spriteCount; i++)
      if (sprites[i].data && (!oldest || sprites[i].used < oldest->used)) oldest = &sprites[i];
    if (!oldest) return false;
    free((void*)oldest->data);
    oldest->data = nullptr;
    loaded--;
    return true;
  };
  while (loaded >= CACHED && evict()) {}
  char path[48];
  snprintf(path, sizeof path, "/sprites/%s.spr", s->name);
  File f = SD.open(path, "r");
  const size_t n = f ? f.size() : 0;
  uint8_t* buf = nullptr;
  if (n > 12)
    do buf = (uint8_t*)bigAlloc(n);
    while (!buf && evict());  // short of memory: the other planes make room
  const bool ok = buf && f.read(buf, n) == n && !memcmp(buf, "SPR1", 4);
  if (f) f.close();
  if (ok) {
    s->n = n;
    s->data = buf;
    s->failedMs = 0;
    Serial.printf("scene: loaded %s, %u KB in %lu ms\n", s->name, (unsigned)(n / 1024), (unsigned long)(millis() - t0));
    return true;
  }
  Serial.printf("scene: can't load %s: %s (%u KB; PSRAM %u KB free, largest piece %u KB)\n", s->name,
                n <= 12 ? "can't open it" : buf ? "bad read" : "no memory", (unsigned)(n / 1024),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
  free(buf);
  s->failedMs = millis() | 1;
  return false;
}
#endif

// Every sprite on the card against the size and CRC in the filesystem's index.
void sceneCheckSprites() {
#ifdef SPRITES_ON_SD
  size_t len = 0;
  char* index = (char*)readAll("/sprites/index.txt", &len);
  if (!index) return;
  int good = 0, bad = 0;
  char* save = nullptr;
  for (char* line = strtok_r(index, "\n", &save); line; line = strtok_r(nullptr, "\n", &save)) {
    char name[16], path[48];
    unsigned size = 0, want = 0;
    if (sscanf(line, "%15s %u %x", name, &size, &want) != 3) continue;
    snprintf(path, sizeof path, "/sprites/%s.spr", name);
    File f = SD.open(path, "r");
    const size_t n = f ? f.size() : 0;
    uint8_t* buf = n ? (uint8_t*)bigAlloc(n) : nullptr;
    const size_t got = buf ? f.read(buf, n) : 0;
    esp_task_wdt_reset();  // all of them take longer than the watchdog allows
    const uint32_t crc = buf ? esp_rom_crc32_le(0, buf, got) : 0;
    if (f) f.close();
    free(buf);
    if (n == size && got == size && crc == want) good++;
    else bad++, Serial.printf("scene: BAD %s: size %u of %u, read %u, crc %08x, should be %08x\n", name, (unsigned)n, size,
                              (unsigned)got, (unsigned)crc, want);
  }
  free(index);
  Serial.printf("scene: checked the card: %d sprites good, %d bad\n", good, bad);
#endif
}

void sceneBegin() {
#ifdef SPRITES_ON_SD
  size_t idxLen = 0;
  if (char* index = (char*)readAll("/sprites/index.txt", &idxLen)) {
    if (syncToSd(index)) {
      int lines = 0;
      for (char* p = index; *p; p++) lines += *p == '\n';
      sprites = (SpriteFile*)calloc(lines ? lines : 1, sizeof(SpriteFile));
      for (char* line = strtok(index, "\n"); line && sprites && spriteCount < lines; line = strtok(nullptr, "\n")) {
        unsigned size = 0;
        if (sscanf(line, "%15s %u", sprites[spriteCount].name, &size) == 2) sprites[spriteCount++].n = size;
      }
    } else {
      Serial.println("scene: no SD card for the sprites; loading them from flash");
    }
    free(index);
  }
  if (spriteCount) {
    loadAliases();
    Serial.printf("scene: %d sprites on the SD card, %d type aliases\n", spriteCount, aliasCount);
    return;
  }
#endif
  char (*names)[16] = (char(*)[16])bigAlloc(256 * 16);  // off the loop task's stack
  if (!names) return;
  int n = 0;
#ifdef ARDUINO_ARCH_ESP32
  File dir = LittleFS.open("/sprites");
  if (dir)
    for (File f = dir.openNextFile(); f && n < 256; f = dir.openNextFile()) {
      const char* nm = f.name();
      size_t l = strlen(nm);
      if (l > 4 && l < 20 && !strcmp(nm + l - 4, ".spr")) {
        memcpy(names[n], nm, l - 4);
        names[n++][l - 4] = 0;
      }
    }
#else
  char d[256];
  snprintf(d, sizeof d, "%s/sprites", ASSET_ROOT);
  if (DIR* dir = opendir(d)) {
    while (dirent* e = readdir(dir)) {
      size_t l = strlen(e->d_name);
      if (n < 256 && l > 4 && l < 20 && !strcmp(e->d_name + l - 4, ".spr")) {
        memcpy(names[n], e->d_name, l - 4);
        names[n++][l - 4] = 0;
      }
    }
    closedir(dir);
  }
#endif
  sprites = (SpriteFile*)calloc(n ? n : 1, sizeof(SpriteFile));
  size_t bytes = 0;
  for (int i = 0; i < n; i++) {
    char path[48];
    snprintf(path, sizeof path, "/sprites/%s.spr", names[i]);
    size_t len = 0;
    if (const uint8_t* data = readAll(path, &len)) {
      if (len > 12 && !memcmp(data, "SPR1", 4)) {
        strlcpy(sprites[spriteCount].name, names[i], sizeof sprites[0].name);
        sprites[spriteCount].data = data;
        sprites[spriteCount++].n = len;
        bytes += len;
      }
    }
  }
  free(names);
  loadAliases();
  Serial.printf("scene: %d sprites (%u KB), %d type aliases\n", spriteCount, (unsigned)(bytes / 1024), aliasCount);
}

static const SpriteFile* findSprite(const char* name) {
  for (int i = 0; i < spriteCount; i++)
    if (!strcmp(sprites[i].name, name)) {
      if (!sprites[i].n) return nullptr;
#ifdef SPRITES_ON_SD
      if (!ensureLoaded(&sprites[i])) return nullptr;
#endif
      return &sprites[i];
    }
  return nullptr;
}

static const char* familyType(PlaneFamily f) {
  switch (f) {
    case PlaneFamily::Widebody: return "B789";
    case PlaneFamily::Quad: return "B748";
    case PlaneFamily::Regional:
    case PlaneFamily::RearJet: return "E175";
    case PlaneFamily::Turboprop: return "DH8D";
    case PlaneFamily::LightProp: return "C172";
    case PlaneFamily::Helicopter: return "HELI";
    default: return "A320";
  }
}

static const char* aliasOf(const char* code) {
  for (int i = 0; i < aliasCount; i++)
    if (!strcmp(aliasPairs[i][0], code)) return aliasPairs[i][1];
  return nullptr;
}

// The airline's livery for the type (or its alias), else the house livery (DFLT),
// else the white airframe; then the same for a stand-in of the plane's family.
static const SpriteFile* pickSprite(const char* type, const char* icao, PlaneFamily family) {
  const char* brand = aliasOf(icao);
  const char* types[3] = {type, aliasOf(type), familyType(family)};
  const char* paints[3] = {brand ? brand : icao, "DFLT", "WHITE"};
  char name[24];
  for (int t = 0; t < 3; t++) {
    if (!types[t] || !*types[t]) continue;
    for (int p = 0; p < 3; p++) {
      if (!*paints[p] || (t == 2 && p == 0)) continue;  // a stand-in never wears the airline's paint
      snprintf(name, sizeof name, "%s_%s", types[t], paints[p]);
      if (const SpriteFile* s = findSprite(name)) return s;
    }
  }
  return nullptr;
}

static const uint8_t *tintG, *tintB;  // the night tint (sceneSetTint)

// Over the block buffer, centred at (cx, cy) blocks, lit by the palette.
[[maybe_unused]] static void drawSprite(const SpriteFile* s, int cx, int cy, Rgb tint) {
  const uint8_t* d = s->data;
  uint16_t w, h;
  memcpy(&w, d + 4, 2);
  memcpy(&h, d + 6, 2);
  const uint8_t* rows = d + 12;
  const uint8_t* body = rows + 4 * h;
  const int kr = (int)(tint.r * 256), kg = (int)(tint.g * 256), kb = (int)(tint.b * 256);
  const int ox = cx - w / 2, oy = cy - h / 2;
  for (int y = 0; y < h; y++) {
    uint16_t x0, x1;
    memcpy(&x0, rows + 4 * y, 2);
    memcpy(&x1, rows + 4 * y + 2, 2);
    const int n = x1 - x0;
    if (n <= 0) continue;
    const uint8_t* col = body;
    const uint8_t* alp = body + 2 * n;
    body += 3 * n;
    const int by = oy + y;
    if (by < Y0 || by >= Y1) continue;
    uint16_t* row = blk + by * BW;
    for (int i = 0; i < n; i++) {
      const int bx = ox + x0 + i;
      if (bx < 0 || bx >= BW) continue;
      const int a = alp[i];
      if (!a) continue;
      uint16_t c;
      memcpy(&c, col + 2 * i, 2);
      int sr = ((c >> 11) << 3) * kr >> 8, sg = (((c >> 5) & 63) << 2) * kg >> 8, sb = ((c & 31) << 3) * kb >> 8;
      const uint16_t dst = row[bx];
      const int dr = (dst >> 11) << 3, dg = ((dst >> 5) & 63) << 2, db = (dst & 31) << 3;
      int r = sr + dr * (255 - a) / 255, g = sg + dg * (255 - a) / 255, b = sb + db * (255 - a) / 255;
      r = r > 255 ? 255 : r, g = g > 255 ? 255 : g, b = b > 255 ? 255 : b;
      row[bx] = (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
    }
  }
}

#if SPRITE_FULLRES
// Over the screen itself, one sprite pixel per screen pixel, centred at (cx, cy)
// screen pixels, for screen rows [ya, yb) only (this band's).
static void drawSpriteFull(const SpriteFile* s, uint16_t* fb, int16_t fbW, int16_t w, int cx, int cy, Rgb tint,
                           int ya, int yb) {
  const uint8_t* d = s->data;
  uint16_t sw, sh;
  memcpy(&sw, d + 4, 2);
  memcpy(&sh, d + 6, 2);
  const uint8_t* rows = d + 12;
  const uint8_t* body = rows + 4 * sh;
  const int kr = (int)(tint.r * 256), kg = (int)(tint.g * 256), kb = (int)(tint.b * 256);
  const int ox = cx - sw / 2, oy = cy - sh / 2;
  for (int y = 0; y < sh; y++) {
    uint16_t x0, x1;
    memcpy(&x0, rows + 4 * y, 2);
    memcpy(&x1, rows + 4 * y + 2, 2);
    const int n = x1 - x0;
    if (n <= 0) continue;
    const uint8_t* col = body;
    const uint8_t* alp = body + 2 * n;
    body += 3 * n;
    const int sy = oy + y;
    if (sy < ya) continue;
    if (sy >= yb) break;
    uint16_t* row = fb + sy * fbW;
    for (int i = 0; i < n; i++) {
      const int sx = ox + x0 + i;
      if (sx < 0 || sx >= w) continue;
      const int a = alp[i];
      if (!a) continue;
      uint16_t c;
      memcpy(&c, col + 2 * i, 2);
      int sr = ((c >> 11) << 3) * kr >> 8, sg = (((c >> 5) & 63) << 2) * kg >> 8, sb = ((c & 31) << 3) * kb >> 8;
      uint16_t v;
      if (a == 255) {
        v = (uint16_t)(((sr > 255 ? 255 : sr) & 0xF8) << 8 | ((sg > 255 ? 255 : sg) & 0xFC) << 3 | (sb > 255 ? 255 : sb) >> 3);
      } else {
        const uint16_t dst = row[sx];  // edge pixel: over the (already tinted) sky
        const int dr = (dst >> 11) << 3, dg = ((dst >> 5) & 63) << 2, db = (dst & 31) << 3;
        int r = sr + dr * (255 - a) / 255, g = sg + dg * (255 - a) / 255, b = sb + db * (255 - a) / 255;
        r = r > 255 ? 255 : r, g = g > 255 ? 255 : g, b = b > 255 ? 255 : b;
        v = (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
      }
      if (tintG) v = (v & 0xF800) | (tintG[(v >> 5) & 63] << 5) | tintB[v & 31];
      row[sx] = v;
    }
  }
}
#endif

// ---------------------------------------------------------------- lights
// After dark: green and red at the wingtips (the near wing is the right one), white
// strobes beside them, and a red beacon on the spine. Positions are in 312ths of the
// sprite, one row per airframe: a livery has its white airframe's outline.
#define SKY_FLASHES (SKY_STEP_MS <= 100)  // frames come fast enough to show a flash
struct Lights {
  char type[5];
  int16_t nearX, nearY, farX, farY, beaconX, beaconY;  // nearX < 0: no wings
};
static const Lights LIGHTS[] = {
    {"A320", 17, 202, 301, 150, 160, 158}, {"A321", 17, 202, 301, 150, 160, 158}, {"A333", 15, 188, 278, 138, 150, 156},
    {"A343", 15, 190, 276, 140, 150, 156},
    {"A359", 15, 189, 281, 139, 150, 157}, {"A388", 5, 202, 261, 137, 160, 158},  {"B38M", 33, 198, 293, 147, 160, 159},
    {"B39M", 22, 202, 301, 150, 160, 158}, {"B738", 33, 199, 293, 149, 165, 162}, {"B748", 3, 191, 260, 138, 150, 157},
    {"B752", 33, 194, 293, 144, 155, 158}, {"B763", 28, 186, 291, 136, 155, 155}, {"B77W", 3, 203, 260, 131, 150, 154},
    {"B789", 3, 178, 281, 131, 155, 154},  {"BCS3", 20, 198, 296, 147, 160, 159}, {"C172", 8, 167, 309, 121, 44, 86},
    {"C17_", 26, 202, 300, 148, 158, 163},
    {"CRJ9", 58, 204, 264, 166, 150, 170}, {"DH8D", 47, 212, 309, 164, 115, 175}, {"E175", 17, 202, 301, 150, 160, 158},
    {"HELI", -1, 0, 0, 0, 12, 67},
};

// A light at (cx, cy) screen pixels: a solid core, then a glow fading out to radius r.
// Added to what's there, for rows [ya, yb) and columns [0, xb).
static void drawLight(uint16_t* fb, int16_t fbW, int xb, int ya, int yb, float cx, float cy, Rgb c, float core, float r,
                      float k) {
  if (k <= 0.02f) return;
  const int y0 = (int)ceilf(cy - r), y1 = (int)floorf(cy + r), x0 = (int)ceilf(cx - r), x1 = (int)floorf(cx + r);
  for (int y = y0 < ya ? ya : y0; y <= y1 && y < yb; y++)
    for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < xb; x++) {
      const float d = hypotf(x - cx, y - cy);
      if (d >= r) continue;
      const float g = 1 - (d - core) / (r - core);
      const float a = k * (d <= core ? 1 : 0.55f * g * g);
      uint16_t& dst = fb[y * fbW + x];
      int lr = (int)(c.r * a) >> 3, lg = (int)(c.g * a) >> 2, lb = (int)(c.b * a) >> 3;
      if (tintG) lg = tintG[lg > 63 ? 63 : lg], lb = tintB[lb > 31 ? 31 : lb];
      lr += dst >> 11, lg += (dst >> 5) & 63, lb += dst & 31;
      dst = (uint16_t)((lr > 31 ? 31 : lr) << 11 | (lg > 63 ? 63 : lg) << 5 | (lb > 31 ? 31 : lb));
    }
}

// The plane's lights, for a sprite whose top-left is at (left, top) and drawn `size`
// screen pixels across. night: 0 (off) to 1.
static void drawLights(const SpriteFile* s, uint16_t* fb, int16_t fbW, int xb, int ya, int yb, float left, float top,
                       float size, float night, uint32_t ms) {
  if (night <= 0) return;
  const Lights* l = nullptr;
  for (const Lights& e : LIGHTS)
    if (!strncmp(s->name, e.type, 4)) l = &e;
  if (!l) return;
  const float u = size / 312, g = fminf(fmaxf(u, 0.7f), 3);  // glows grow with the plane, within reason
  auto at = [&](int x, int y, Rgb c, float core, float r, float k) {
    drawLight(fb, fbW, xb, ya, yb, left + x * u, top + y * u, c, core * g, r * g, k * night);
  };
#if SKY_FLASHES
  // Each flash outlasts a frame, so none is missed. Airbus strobes flash twice, the rest once.
  const uint32_t b = ms % 1300, f = ms % 1150;
  const float beacon = b < 260 ? 1 - fabsf((float)b - 130) / 260 : 0;
  const bool strobe = f < 90 || (s->name[0] == 'A' && f >= 210 && f < 300);
#else
  // Drawn once a second: flashes would come and go at random, so the beacon just stays on.
  const float beacon = 0.7f;
  const bool strobe = false;
  (void)ms;
#endif
  at(l->beaconX, l->beaconY, {255, 40, 24}, 2.2f, 15, beacon);
  if (l->nearX < 0) return;
  at(l->nearX, l->nearY, {40, 255, 110}, 1.3f, 6, 0.8f);
  at(l->farX, l->farY, {255, 50, 40}, 1.3f, 6, 0.8f);
  if (strobe) {
    at(l->nearX, l->nearY, {255, 255, 255}, 2.2f, 15, 1);
    at(l->farX, l->farY, {255, 255, 255}, 2.0f, 13, 1);
  }
}

// ---------------------------------------------------------------- drawing
static inline void hspan(int y, int a, int b, uint16_t c) {
  if (y < Y0 || y >= Y1) return;
  a = a < 0 ? 0 : a;
  b = b > BW ? BW : b;

  uint16_t* row = blk + y * BW;
  for (int x = a; x < b; x++) row[x] = c;
}

static void drawSky(const Palette& p, double t) {
  uint16_t band[4];
  for (int i = 0; i < 4; i++) band[i] = to565(p.sky[i]);
  for (int y = Y0; y < HY && y < Y1; y++) {
    const float f = powf((float)y / HY, 1.3f) * 4;
    const int i = f >= 3.999f ? 3 : (int)f;
    hspan(y, 0, BW, band[i]);
    if (i < 3 && f - i > 0.85f)  // a one-row checker at the seam
      for (int x = y & 1; x < BW; x += 2) blk[y * BW + x] = band[i + 1];
  }
  if (p.stars > 0.05f)
    for (const Star& s : stars) {
      Rgb c = mixc(p.sky[0], s.bright == 2 ? Rgb{200, 210, 240} : Rgb{120, 130, 170}, p.stars);
      if (s.y >= Y0 && s.y < Y1) blk[s.y * BW + s.x] = to565(c);
    }
  // Sun or moon: a flat disc with a faint halo.
  const float cx = p.sunX * fminf(BW, 2 * CX), cy = p.sunY * HY, r = p.sunR * BH / 240;
  const uint16_t disc = to565(p.sun);
  for (int y = (int)(cy - r - 3); y <= (int)(cy + r + 3); y++) {
    if (y < Y0 || y >= HY || y >= Y1) continue;
    for (int x = (int)(cx - r - 3); x <= (int)(cx + r + 3); x++) {
      if (x < 0 || x >= BW) continue;
      const float d = hypotf(x - cx, y - cy);
      if (d < r) blk[y * BW + x] = disc;
      else if (d < r + 3) {
        const uint16_t o = blk[y * BW + x];
        Rgb oc = {(float)((o >> 11) << 3), (float)(((o >> 5) & 63) << 2), (float)((o & 31) << 3)};
        blk[y * BW + x] = to565(mixc(oc, p.sun, 0.25f));
      }
    }
  }
  // High wisps drifting by.
  const uint16_t wc = to565(p.wisp);
  const float wy[2] = {HY * 0.16f, HY * 0.7f}, wl[2] = {26.f * BH / 240, 18.f * BH / 240}, ws[2] = {1.0f, 1.6f};
  for (int k = 0; k < 2; k++) {
    const float span = BW + wl[k];
    const float x = fmodf((float)fmod(BW * (0.2 + 0.5 * k) - t * ws[k], span) + span, span) - wl[k];
    for (int j = 0; j < 2; j++) hspan((int)wy[k] + j, (int)(x + j * 6), (int)(x + wl[k] - j * 4), wc);
  }
}

static void drawRainier(const Palette& p) {
  if (!rainier) return;
  // Hazier than the ridges in front of it.
  const Rgb air = p.sky[3], snow = mixc(p.snow, air, 0.12f);
  const uint16_t c[5] = {0, to565(mixc(p.far, air, 0.25f)), to565(mixc(p.farLit, air, 0.3f)),
                         to565(mixc(snow, p.far, 0.5f)), to565(snow)};
  const int x0 = (int)(0.36f * fminf(BW, 2 * CX)) - rainierW / 2, y0 = HY + 1 - rainierH;
  for (int y = y0 < Y0 ? Y0 : y0; y <= HY && y < Y1; y++) {
    const uint8_t* m = rainier + (y - y0) * rainierW;
    uint16_t* row = blk + y * BW + x0;
    for (int x = x0 < 0 ? -x0 : 0; x < rainierW && x0 + x < BW; x++)
      if (m[x]) row[x] = c[m[x]];
  }
}

static void drawMountains(const Palette& p, double t) {
  const bool sunRight = p.sunX > 0.5f;
  for (int k = 0; k < 2; k++) {
    const int16_t* r = ridges[k];
    const int n = 3 * BW;
    const int off = (int)fmod(t * (0.08 + 0.12 * k), n);
    const uint16_t dark = to565(k ? p.near : p.far), lit = to565(k ? p.nearLit : p.farLit), snow = to565(p.snow);
    const int snowLine = HY + 1 - (BH * 30 / 240) * 62 / 100;
    for (int x = 0; x < BW; x++) {
      const int top = r[(x + off) % n];
      const int ahead = r[(x + off + 2) % n], behind = r[(x + off - 2 + n) % n];
      const bool faceRight = ahead >= behind;  // the ground falls to the right
      const uint16_t c = faceRight == sunRight ? lit : dark;
      for (int y = top < Y0 ? Y0 : top; y <= HY && y < Y1; y++) blk[y * BW + x] = c;
      if (k == 0 && top < snowLine)
        for (int y = top < Y0 ? Y0 : top; y < snowLine + (x % 3 == 0) && y < Y1; y++) blk[y * BW + x] = snow;
    }
  }
}

// One puff at deck depth Z (zz from the near edge), across all its repeats in view.
static void addPuff(const Puff& q, float zz, float keep, float xoff, float cp, float sp) {
  const float Z = Z0 + zz;
  // Thinner with distance: far off, packed puffs merge into a flat sheet, so fewer
  // of them keeps separate clouds visible toward the horizon.
  static float thin[65];
  if (!thin[0])
    for (int i = 0; i <= 64; i++) thin[i] = 1 - 0.85f * powf(i / 64.0f, 0.6f);
  if (q.rank > keep * thin[(int)(zz * (64 / (Z1 - Z0)))]) return;
  // A fixed spot on the deck, repeated every TILE across: it moves only with the
  // plane, so it drifts sideways as well as away (radial spreading would cancel that).
  float X0 = (q.u + 1) * 0.5f * TILE + xoff;
  if (X0 >= TILE) X0 -= TILE;
  const float depth = Z * cp + CAM_H * sp, yc = -Z * sp + CAM_H * cp;
  const float sy = CY + FOC * yc / depth, r = q.size * FOC / depth;
  if (sy - r > BH) return;
  const float k = depth / FOC;  // deck units per block at this depth
  const float left = (CX + 2 * r) * k, right = (BW - CX + 2 * r) * k;
  for (float X = X0 - TILE * ceilf((left + X0) / TILE); X < right && instN < MAXINST; X += TILE)
    inst[instN++] = {CX + X / k, sy, r};
}

// Front to back: a bit per pixel of the band says it's already covered, so each
// deck pixel is written once however many puffs overlap there.
static inline void hspanFront(int y, int a, int b, uint16_t c) {
  if (y < Y0 || y >= Y1) return;
  a = a < 0 ? 0 : a;
  b = b > BW ? BW : b;
  uint32_t* m = cov[y - Y0];
  uint16_t* row = blk + y * BW;
  for (int x = a; x < b;) {
    const int wi = x >> 5, end = b < (wi + 1) << 5 ? b : (wi + 1) << 5, n = end - x;
    const uint32_t bits = (n == 32 ? 0xFFFFFFFFu : (1u << n) - 1) << (x & 31);
    uint32_t todo = bits & ~m[wi];
    m[wi] |= bits;
    while (todo) {
      row[(wi << 5) + __builtin_ctz(todo)] = c;
      todo &= todo - 1;
    }
    x = end;
  }
}

// The deck rows of this band: the horizon line, every puff instance that reaches
// into it near to far, then the gap colour wherever none did.
static void drawCloudBand(const Palette& p, float cover) {
  const Rgb base = cover >= 0.99f ? mixc(p.gap, p.shade, 0.5f) : p.gap;
  const uint16_t gap = to565(base), lit = to565(p.lit), mid = to565(p.mid), shade = to565(p.shade);
  if (Y1 <= HY || BW > 32 * COVW) return;
  memset(cov, 0, sizeof(uint32_t) * BAND * COVW);
  // A soft line where the deck meets the sky.
  const uint16_t edge = to565(mixc(base, p.mid, 0.5f));
  for (int y = HY; y < HY + 2; y++) hspanFront(y, 0, BW, edge);
  for (int i = instN - 1; i >= 0; i--) {
    const Inst& d = inst[i];
    int top = (int)(d.y - d.r * 0.9f), bot = (int)(d.y + d.r * 0.3f);
    if (bot < Y0 || top >= Y1) continue;
    if (top < Y0) top = Y0;
    if (top < HY) top = HY;
    if (bot >= Y1) bot = Y1 - 1;
    static float dome[65];  // sqrt(1 - dy^2) for dy in -1..0
    if (!dome[0])
      for (int k = 0; k <= 64; k++) dome[k] = sqrtf(1 - (k / 64.0f) * (k / 64.0f));
    const float inv = 1 / (d.r * 0.9f), w = d.r * 1.5f;
    for (int y = top; y <= bot; y++) {
      const float dy = (y - d.y) * inv;  // -1 at the top of the dome
      float half;
      if (dy < 0) half = dy <= -1 ? 0 : w * dome[(int)(-dy * 64)];
      else half = w * (1 - dy * 1.2f);  // a flat, shaded base
      if (half <= 0) continue;
      hspanFront(y, (int)(d.x - half), (int)(d.x + half) + 1, dy < -0.5f ? lit : dy < 0 ? mid : shade);
    }
  }
  for (int y = Y0 > HY ? Y0 : HY; y < Y1; y++) hspanFront(y, 0, BW, gap);
}

// This frame's puff instances, far to near.
static void buildClouds(float cover, double t) {
  instN = 0;
  const float keep = 0.12f + 0.6f * cover;
  const float cp = cosf(PITCH), sp = sinf(PITCH);
  const float range = Z1 - Z0;
  // How far the deck has moved, wrapped once here in double; per puff it's float.
  double zo = fmod(sinf(HEADING) * t, range), xo = fmod(-cosf(HEADING) * t, TILE);
  const float zoff = (float)(zo < 0 ? zo + range : zo), xoff = (float)(xo < 0 ? xo + TILE : xo);
  // Puffs are sorted by v, so depth runs in order with one wrap at k: far to near
  // without sorting, from k-1 down to 0, then from the end down to k.
  int lo = 0, hi = NPUFF;
  const float split = 1 - zoff / range;
  while (lo < hi) {
    const int m = (lo + hi) / 2;
    if (puffs[m].v < split) lo = m + 1;
    else hi = m;
  }
  for (int i = lo - 1; i >= 0; i--) addPuff(puffs[i], puffs[i].v * range + zoff, keep, xoff, cp, sp);
  for (int i = NPUFF - 1; i >= lo; i--) addPuff(puffs[i], fmaxf(0, puffs[i].v * range + zoff - range), keep, xoff, cp, sp);
}

static int16_t glX, glY, glW, glH, glR;
static uint16_t glBg;  // bg at 75%, added to a quarter of the scene
void sceneSetGlass(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t bg) {
  glX = x, glY = y, glW = w, glH = h, glR = r;
  glBg = ((bg >> 1) & 0x7BEF) + ((bg >> 2) & 0x39E7);
}
void sceneSetTint(const uint8_t* g, const uint8_t* b) { tintG = g, tintB = b; }

static float flyS;
static const SpriteFile* flySprite;  // the last frame's plane and its light
static Rgb flyTint{1, 1, 1};
static int flyBob;
static float flyNight;  // its lights: how dark it is, and the time
static uint32_t flyMs;
void sceneSetFly(float s) { flyS = s; }

bool sceneDrawFlyer(uint16_t* fb, int16_t fbW, int16_t fbH) {
  if (!flyS || !flySprite || !flySprite->data) return false;
  // The plane sits on the view axis at distance D; its track heads HEADING toward
  // the camera on a level deck, seen PITCH down.
  constexpr float D = 10;
  const float ch = cosf(HEADING), sh = sinf(HEADING), cp = cosf(PITCH), sp = sinf(PITCH);
  float depth = D - flyS * ch * cp;
  if (depth < 0.5f) depth = 0.5f;
  const float k = D / depth;  // size relative to where it sits
  const float cx = 2 * (CX + FOC * flyS * sh / depth), cy = 2 * (CY + flyBob + FOC * flyS * ch * sp / depth);
  const uint8_t* d = flySprite->data;
  uint16_t w, h;
  memcpy(&w, d + 4, 2);
  memcpy(&h, d + 6, 2);
  const float px = (SPRITE_FULLRES ? 1 : 2) * k;  // screen pixels per sprite pixel
  const float left = cx - w * px / 2, top = cy - h * px / 2;
  if (left > fbW || top > fbH || left + w * px < 0 || top + h * px < 0) return false;
  const int kr = (int)(flyTint.r * 256), kg = (int)(flyTint.g * 256), kb = (int)(flyTint.b * 256);
  const uint8_t* rows = d + 12;
  const uint8_t* body = rows + 4 * h;
  for (int y = 0; y < h; y++) {
    uint16_t x0, x1;
    memcpy(&x0, rows + 4 * y, 2);
    memcpy(&x1, rows + 4 * y + 2, 2);
    const int n = x1 - x0;
    if (n <= 0) continue;
    const uint8_t* col = body;
    const uint8_t* alp = body + 2 * n;
    body += 3 * n;
    int ya = (int)ceilf(top + y * px - 0.5f), yb = (int)ceilf(top + (y + 1) * px - 0.5f);
    ya = ya < 0 ? 0 : ya, yb = yb > fbH ? fbH : yb;
    if (ya >= yb) continue;
    int xa = (int)ceilf(left + x0 * px - 0.5f), xb = (int)ceilf(left + x1 * px - 0.5f);
    xa = xa < 0 ? 0 : xa, xb = xb > fbW ? fbW : xb;
    for (int sx = xa; sx < xb; sx++) {
      int i = (int)((sx + 0.5f - left) / px) - x0;
      i = i < 0 ? 0 : i >= n ? n - 1 : i;
      const int a = alp[i];
      if (!a) continue;
      uint16_t c;
      memcpy(&c, col + 2 * i, 2);
      int sr = ((c >> 11) << 3) * kr >> 8, sg = (((c >> 5) & 63) << 2) * kg >> 8, sb = ((c & 31) << 3) * kb >> 8;
      for (int yy = ya; yy < yb; yy++) {
        uint16_t& dst = fb[yy * fbW + sx];
        const int dr = (dst >> 11) << 3, dg = ((dst >> 5) & 63) << 2, db = (dst & 31) << 3;
        int r = sr + dr * (255 - a) / 255, g = sg + dg * (255 - a) / 255, b = sb + db * (255 - a) / 255;
        r = r > 255 ? 255 : r, g = g > 255 ? 255 : g, b = b > 255 ? 255 : b;
        uint16_t v = (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
        if (tintG) v = (v & 0xF800) | (tintG[(v >> 5) & 63] << 5) | tintB[v & 31];
        dst = v;
      }
    }
  }
  drawLights(flySprite, fb, fbW, fbW, 0, fbH, left, top, w * px, flyNight, flyMs);
  return true;
}

// Out to the screen, each block as 2x2 pixels: tinted, darkened under the glass,
// written two pixels at a time.
static void outBand(uint16_t* fb, int16_t fbW, int16_t w) {
  for (int by = Y0; by < Y1; by++) {
    uint16_t* src = blk + by * BW;
    if (tintG)
      for (int bx = 0; bx < BW; bx++) {
        const uint16_t v = src[bx];
        src[bx] = (v & 0xF800) | (tintG[(v >> 5) & 63] << 5) | tintB[v & 31];
      }
    const int py = 2 * by + 1 - glY;  // the block's lower pixel row, from the glass top
    if (glW && py >= 0 && py < glH) {
      const int d = py < glR ? glR - py : py >= glH - glR ? py - (glH - glR - 1) : 0;
      int in = 0;
      if (d) {
        const float e = d - 0.5f;
        in = (int)lroundf(glR - sqrtf(fmaxf(0, glR * glR - e * e)));
      }
      const int x0 = (glX + in + 1) / 2, x1 = (glX + glW - in) / 2;
      for (int bx = x0 < 0 ? 0 : x0; bx < x1 && bx < BW; bx++) src[bx] = ((src[bx] >> 2) & 0x39E7) + glBg;
    }
    if (!((uintptr_t)fb & 3) && !(fbW & 1) && !(w & 1) && BW <= 416) {
      // Doubled in internal RAM, then two straight copies out to the frame buffer.
      uint32_t* line = lineMem[worker];
      for (int bx = 0; bx < BW; bx++) line[bx] = src[bx] * 0x10001u;
      memcpy(fb + (2 * by) * fbW, line, BW * 4);
      memcpy(fb + (2 * by + 1) * fbW, line, BW * 4);
    } else {
      uint16_t* p0 = fb + (2 * by) * fbW;
      uint16_t* p1 = p0 + fbW;
      for (int bx = 0; bx < BW; bx++) p0[2 * bx] = p0[2 * bx + 1] = p1[2 * bx] = p1[2 * bx + 1] = src[bx];
      if (w & 1) p0[w - 1] = p1[w - 1] = src[BW - 1];
    }
  }
}

// One frame's work, shared by both cores band by band.
static struct {
  const Palette* p;
  float cover;
  double t;
  const SpriteFile* sprite;
  int bob;
  uint16_t* fb;
  int16_t fbW, w;
  float night;  // the plane's lights: 0 off, 1 full
  uint32_t ms;
} job;
static int nextBand;  // shared between the cores: taken with an atomic add

static void runBands(int w) {
  worker = w;
  cov = covMem[worker];
  for (;;) {
    const int y0 = __atomic_fetch_add(&nextBand, 1, __ATOMIC_RELAXED) * BAND;
    if (y0 >= BH) break;
    Y0 = y0, Y1 = y0 + BAND < BH ? y0 + BAND : BH;
    blk = bandBuf[worker] - Y0 * BW;
    drawSky(*job.p, job.t);
    drawRainier(*job.p);
    drawMountains(*job.p, job.t);
    drawCloudBand(*job.p, job.cover);
#if SPRITE_FULLRES
    outBand(job.fb, job.fbW, job.w);
    if (job.sprite && !flyS)
      drawSpriteFull(job.sprite, job.fb, job.fbW, job.w, (int)lroundf(2 * CX), 2 * ((int)CY + job.bob), job.p->plane,
                     2 * Y0, 2 * Y1);
#else
    if (job.sprite && !flyS) drawSprite(job.sprite, (int)lroundf(CX), (int)CY + job.bob, job.p->plane);
    outBand(job.fb, job.fbW, job.w);
#endif
    if (job.sprite && !flyS && job.night > 0) {
      uint16_t sw, sh;
      memcpy(&sw, job.sprite->data + 4, 2);
      memcpy(&sh, job.sprite->data + 6, 2);
      const int px = SPRITE_FULLRES ? 1 : 2;  // screen pixels per sprite pixel
      const float left = lroundf(2 * CX) - sw * px / 2, top = 2 * ((int)CY + job.bob) - sh * px / 2;
      const int right = glW && glX < job.w ? glX : job.w;  // the glow stops at the card
      drawLights(job.sprite, job.fb, job.fbW, right, 2 * Y0, 2 * Y1, left, top, sw * px, job.night, job.ms);
    }
  }
}

#ifdef ARDUINO_ARCH_ESP32
static TaskHandle_t helper;
static SemaphoreHandle_t helperGo, helperDone;
static void helperTask(void*) {
  for (;;) {
    xSemaphoreTake(helperGo, portMAX_DELAY);
    runBands(1);
    xSemaphoreGive(helperDone);
  }
}
static void startHelper() {
  if (!bandBuf[1]) return;
  helperGo = xSemaphoreCreateBinary();
  helperDone = xSemaphoreCreateBinary();
  // Core 0, above the flight fetch task (1) and below Wi-Fi. Its stack holds its
  // thread_locals, used per row: internal RAM.
  if (helperGo && helperDone) xTaskCreatePinnedToCore(helperTask, "scene", 3072, nullptr, 2, &helper, 0);
}
#endif

void sceneDraw(uint16_t* fb, int16_t fbW, int16_t w, int16_t h, int16_t planeX, float sunElevDeg, uint32_t nowMs,
               float speedKt, const char* typeCode, const char* operatorIcao, PlaneFamily family) {
  if (!ready) {
    static bool tried;
    if (tried) return;
    tried = true;
    setup(w, h);
    if (!ready) return;
#ifdef ARDUINO_ARCH_ESP32
    startHelper();
#endif
  }
  CX = planeX / 2.0f;
  const Palette p = paletteFor(sunElevDeg);
  const double secs = nowMs / 1000.0;
  // Deck units per second, in proportion to airspeed (the camera is 3 units up):
  // an airliner at 450 kt moves about 1.1, a Cessna at 110 about 0.3; never still.
  // Integrated, so a new flight at another speed doesn't make the deck jump.
  static double t;
  static uint32_t lastMs;
  const float dt = lastMs ? (nowMs - lastMs) / 1000.0f : 0;
  lastMs = nowMs;
  // No flight (speedKt 0): a slow drift. A bad speed (a corrupt record) must not
  // throw t so far that float positions stop resolving and the deck freezes.
  const float v = isfinite(speedKt) ? fminf(fmaxf(speedKt, 0), 700) : 0;
  t += (dt > 0 && dt < 1 ? dt : 0) * (v > 0 ? fmax(0.15, v / 400.0) : 0.04);
  if (!isfinite(t) || t > 1e6) t = 0;
  // Cover drifts between partly and fully covered over about 20 minutes.
  const float cover = 0.55f + 0.45f * (0.5f + 0.5f * sinf((float)fmod(secs / 1200.0, 1.0) * 6.2832f));
  buildClouds(cover, t);
  job = {&p, cover, t, typeCode ? pickSprite(typeCode, operatorIcao ? operatorIcao : "", family) : nullptr,
         (int)lroundf(sinf((float)fmod(secs * 1.3, 6.2832))), fb, fbW, w,
         fminf(fmaxf((p.stars - 0.2f) / 0.4f, 0), 1), nowMs};  // lights come on as the sun sets
  flySprite = job.sprite, flyTint = p.plane, flyBob = job.bob, flyNight = job.night, flyMs = nowMs;
  __atomic_store_n(&nextBand, 0, __ATOMIC_RELAXED);
#ifdef ARDUINO_ARCH_ESP32
  if (helper) xSemaphoreGive(helperGo);
#endif
  runBands(0);
#ifdef ARDUINO_ARCH_ESP32
  if (helper) xSemaphoreTake(helperDone, portMAX_DELAY);
#endif
}

