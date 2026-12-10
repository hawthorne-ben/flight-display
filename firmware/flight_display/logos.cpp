#include "logos.h"

#include <Arduino.h>
#include <PNGdec.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "board.h"

#ifdef ARDUINO_ARCH_ESP32
#include <LittleFS.h>
#include <esp_heap_caps.h>
#endif

// Regional operators flying under a mainline brand show that brand's logo.
// SkyWest and Republic fly for several, so they keep their own.
static const char* const kAliases[][2] = {
    {"QXE", "ASA"},  // Horizon -> Alaska
    {"ENY", "AAL"},  // Envoy -> American Eagle
    {"EDV", "DAL"},  // Endeavor -> Delta Connection
    {"ASH", "UAL"},  // Mesa -> United Express
    {"CPZ", "UAL"},  // CommutAir -> United Express
    {"JZA", "ACA"},  // Jazz -> Air Canada Express
    {"ROU", "ACA"},  // Air Canada Rouge
    {"WEN", "WJA"},  // WestJet Encore
    {"GJS", "UAL"},  // GoJet -> United Express
    {"AWI", "UAL"},  // Air Wisconsin -> United Express
    {"PDT", "AAL"},  // Piedmont -> American Eagle
    {"JIA", "AAL"},  // PSA -> American Eagle
};

static bool mounted;
static PNG* png;            // ~45 KB of decoder state; lives in PSRAM
static uint16_t pixels[LOGO_PX * LOGO_PX];
static char cachedKey[4];   // ICAO of what's in `pixels`, "" = nothing, "-" = known missing
static char missingKey[4];
static uint32_t cachedBg;

#if defined(ARDUINO_ARCH_ESP32) && defined(ASSETS_IN_PSRAM)
// Every logo's PNG bytes, read once at boot: on the RGB panel any flash access
// stalls the screen, so lookups while it's running never touch flash.
struct Preloaded {
  char key[4];
  uint8_t* data;
  size_t n;
};
static Preloaded* preloaded;
static int preloadedCount = -1;  // -1 = not preloaded, use flash

static void preloadLogos() {
  File dir = LittleFS.open("/logos");
  int n = 0;
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) n++;
  dir.close();
  preloaded = (Preloaded*)heap_caps_calloc(n ? n : 1, sizeof(Preloaded), MALLOC_CAP_SPIRAM);
  if (!preloaded) return;
  size_t bytes = 0;
  int i = 0;
  dir = LittleFS.open("/logos");
  for (File f = dir.openNextFile(); f && i < n; f = dir.openNextFile()) {
    const char* name = f.name();  // "ASA.png"
    if (strlen(name) != 7 || strcmp(name + 3, ".png")) continue;
    size_t len = f.size();
    uint8_t* buf = (uint8_t*)heap_caps_malloc(len, MALLOC_CAP_SPIRAM);
    if (!buf) break;
    if (f.read(buf, len) != len) {
      free(buf);
      continue;
    }
    memcpy(preloaded[i].key, name, 3);
    preloaded[i].key[3] = 0;
    preloaded[i].data = buf;
    preloaded[i].n = len;
    bytes += len;
    i++;
  }
  dir.close();
  preloadedCount = i;
  Serial.printf("logos: %d in PSRAM (%u KB)\n", i, (unsigned)(bytes / 1024));
}
#endif

// Whole file into a PSRAM buffer. Returns length, 0 if absent. Caller frees.
static size_t readAsset(const char* path, uint8_t** out) {
#ifdef ARDUINO_ARCH_ESP32
  if (!mounted) return 0;
#ifdef ASSETS_IN_PSRAM
  if (preloadedCount >= 0) {  // "/logos/ASA.png"
    const char* key = path + 7;
    for (int i = 0; i < preloadedCount; i++)
      if (!strncmp(preloaded[i].key, key, 3) && key[3] == '.') {
        *out = (uint8_t*)heap_caps_malloc(preloaded[i].n, MALLOC_CAP_SPIRAM);
        if (!*out) return 0;
        memcpy(*out, preloaded[i].data, preloaded[i].n);
        return preloaded[i].n;
      }
    return 0;  // not on flash either
  }
#endif
  File f = LittleFS.open(path, "r");
  if (!f) return 0;
  size_t n = f.size();
  *out = (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
  if (!*out) return 0;
  n = f.read(*out, n);
  f.close();
  return n;
#else  // host preview: ASSET_ROOT points at assets/fs/<size>
  char full[256];
  snprintf(full, sizeof full, "%s%s", ASSET_ROOT, path);
  FILE* f = fopen(full, "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END);
  size_t n = ftell(f);
  fseek(f, 0, SEEK_SET);
  *out = (uint8_t*)malloc(n);
  n = fread(*out, 1, n, f);
  fclose(f);
  return n;
#endif
}

bool logosBegin() {
#ifdef ARDUINO_ARCH_ESP32
  // Don't format on failure: an empty filesystem would hide that it was never flashed.
  mounted = LittleFS.begin(false, "/fs", 4, FS_PARTITION);
  if (!mounted) {
    Serial.println("logos: no filesystem (run tools/fs/flash.sh)");
    return false;
  }
  size_t n = 0;
  File dir = LittleFS.open("/logos");
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) n++;
  Serial.printf("logos: %u on flash, %u KB free\n", (unsigned)n,
                (unsigned)((LittleFS.totalBytes() - LittleFS.usedBytes()) / 1024));
  void* mem = heap_caps_malloc(sizeof(PNG), MALLOC_CAP_SPIRAM);
  if (mem) png = new (mem) PNG();
#ifdef ASSETS_IN_PSRAM
  preloadLogos();
#endif
  return n > 0 && png;
#else
  mounted = true;
  png = new PNG();
  return true;
#endif
}

struct DrawCtx {
  uint32_t bg;
};

static int drawLine(PNGDRAW* d) {
  DrawCtx* ctx = (DrawCtx*)d->pUser;
  if (d->y >= LOGO_PX) return 0;
  uint16_t line[LOGO_PX * 2];
  png->getLineAsRGB565(d, line, PNG_RGB565_LITTLE_ENDIAN, ctx->bg);
  memcpy(&pixels[d->y * LOGO_PX], line, LOGO_PX * sizeof(uint16_t));
  return 1;
}

const uint16_t* logoFor(const char* callsign, uint32_t bg) {
  if (!png || !callsign || strlen(callsign) < 4) return nullptr;
  char key[4];
  memcpy(key, callsign, 3);
  key[3] = 0;
  for (auto& a : kAliases)
    if (!strcmp(key, a[0])) strcpy(key, a[1]);

  if (!strcmp(key, missingKey)) return nullptr;
  if (!strcmp(key, cachedKey) && bg == cachedBg) return pixels;

  char path[24];
  snprintf(path, sizeof path, "/logos/%s.png", key);
  uint8_t* data = nullptr;
  size_t n = readAsset(path, &data);
  bool ok = false;
  if (n && png->openRAM(data, n, drawLine) == PNG_SUCCESS) {
    if (png->getWidth() == LOGO_PX && png->getHeight() == LOGO_PX) {
      // PNGdec wants the background as 0x00BBGGRR.
      DrawCtx ctx{((bg & 0xFF) << 16) | (bg & 0xFF00) | ((bg >> 16) & 0xFF)};
      ok = png->decode(&ctx, 0) == PNG_SUCCESS;
    } else {
      Serial.printf("logos: %s is %dx%d, want %d\n", path, png->getWidth(), png->getHeight(), LOGO_PX);
    }
    png->close();
  }
  free(data);
  if (!ok && isdigit((unsigned char)callsign[3])) {
    // An airline without a logo: say so once per airline, so the serial log over a
    // week of real traffic shows which ones are worth adding (tools/logos/build.py).
    static char logged[24][4];
    static uint8_t loggedNext;
    bool seen = false;
    for (auto& l : logged) seen |= !strcmp(l, key);
    if (!seen) {
      strcpy(logged[loggedNext], key);
      loggedNext = (loggedNext + 1) % 24;
      Serial.printf("logos: no logo for %s\n", key);
    }
  }
  if (!ok) {
    strcpy(missingKey, key);  // remember one miss so a GA-heavy sky doesn't hit flash every frame
    cachedKey[0] = 0;
    return nullptr;
  }
  strcpy(cachedKey, key);
  cachedBg = bg;
  return pixels;
}
