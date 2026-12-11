#include "ground.h"

#include <JPEGDEC.h>
#include <PNGdec.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ARDUINO_ARCH_ESP32
#include <Arduino.h>

#include <algorithm>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <WiFiClientSecure.h>
#ifdef GROUND_ON_SD
#include <SD.h>
#include <SPI.h>
#endif

#include "settings.h"
#endif

// ---------------------------------------------------------------- coordinates

static constexpr double WORLD = 256.0 * (1 << GROUND_ZOOM);  // tile px around the world

void groundLayerPx(double lat, double lon, double& x, double& y) {
  double la = lat * M_PI / 180;
  x = (lon + 180) / 360 * WORLD * 2;
  y = (1 - log(tan(la) + 1 / cos(la)) / M_PI) / 2 * WORLD * 2;
}

float groundMetresPerLayerPx(double lat) {
  return (float)(40075016.686 * cos(lat * M_PI / 180) / WORLD / 2);
}

int groundLevelFor(float scale) {
  int z = GROUND_ZOOM;
  while (z < GROUND_MAX_ZOOM && (float)(1 << (z - GROUND_ZOOM)) < scale * 0.999f) z++;
  return z;
}

static volatile uint32_t version = 1;
// A failed load is remembered so a view over missing ground doesn't hit the card
// every block, but only for a while: a failure for lack of memory or a bad read
// must not leave a hole for the rest of the flight.
static uint32_t nowMs() {
#ifdef ARDUINO_ARCH_ESP32
  return millis();
#else
  return 0;  // preview: a miss stands
#endif
}
static constexpr uint32_t RETRY_ABSENT_MS = 60000, RETRY_FAILED_MS = 3000;
static volatile uint32_t clearGen = 1;  // bumps only when the tiles on flash are wiped
uint32_t groundVersion() { return version; }

// SD (FAT): a folder per column keeps folders small. Flash: one folder per zoom.
static void tilePath(char* out, size_t n, int z, int tx, int ty) {
#ifdef GROUND_ON_SD
  snprintf(out, n, "/ground/%d/%d/%d.jpg", z, tx, ty);
#else
  snprintf(out, n, "/ground/%d/%d_%d.jpg", z, tx, ty);
#endif
}

// Road maps: 2 bits a road px, 128 bytes a row, 64 KB an area. Same layout on SD and in the preview.
static constexpr size_t ROAD_BYTES = ROAD_PX * ROAD_PX / 4;
static void roadPath(char* out, size_t n, int ax, int ay) { snprintf(out, n, "/ground/roads/%d/%d.bin", ax, ay); }
// The same map pooled 2^shift times (ground.cpp roadShrink), saved the first time
// it's made: zoomed out, a new view then reads ~25 small files, not ~25 x 64 KB.
static void roadPathPooled(char* out, size_t n, int shift, int ax, int ay) {
  snprintf(out, n, "/ground/roads/s%d/%d/%d.bin", shift, ax, ay);
}

// ---------------------------------------------------------------- storage

#ifdef ARDUINO_ARCH_ESP32
#ifdef GROUND_ON_SD
static fs::FS& store = SD;
static volatile bool storeReady;  // mounted by the fetch task; the UI reads only after
// The SD card, on its own SPI bus: reading it doesn't touch flash or stall the panel.
static bool storeMount() {
  static bool tried;
  if (storeReady || tried) return storeReady;
  tried = true;
  SPI.begin(PIN_SD_SCLK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
  storeReady = SD.begin(PIN_SD_CS, SPI, 20000000) || SD.begin(PIN_SD_CS, SPI, 4000000);
  if (storeReady)
    Serial.printf("ground: SD card, %u MB free\n", (unsigned)((SD.totalBytes() - SD.usedBytes()) >> 20));
  else
    Serial.println("ground: no SD card, so no imagery");
  return storeReady;
}
#else
static fs::FS& store = LittleFS;
static bool storeReady() { return LittleFS.totalBytes() > 0; }
static bool storeMount() { return storeReady(); }
#define storeReady storeReady()
#endif
#endif

// ---------------------------------------------------------------- reading

#if defined(PROFILE) && defined(ARDUINO_ARCH_ESP32)
#include <esp_timer.h>
static uint32_t pDecodes, pDecodeUs, pSdReads, pSdUs, pPngs, pRoadReads, pRoadUs, pLockWaitUs;
#endif

// Whole file into memory (PSRAM on the board). Returns length, 0 if absent. Caller frees.
#ifdef ARDUINO_ARCH_ESP32
// The UI task (drawing) and the fetch task (prefetch) both read tiles: one at a time.
static SemaphoreHandle_t readLock = xSemaphoreCreateMutex();
static const char* readWhy = "";  // why the last read came back empty, for the log
#endif
static size_t readFile(const char* path, uint8_t** out) {
#ifdef ARDUINO_ARCH_ESP32
  if (!storeReady) {
    readWhy = "no card yet";
    return 0;
  }
#if defined(PROFILE)
  const int64_t _lw = esp_timer_get_time();
  xSemaphoreTake(readLock, portMAX_DELAY);
  if (xTaskGetCurrentTaskHandle() == xTaskGetHandle("loopTask")) pLockWaitUs += (uint32_t)(esp_timer_get_time() - _lw);
#else
  xSemaphoreTake(readLock, portMAX_DELAY);
#endif
  size_t n = 0, want = 0;
  readWhy = "open";
  File f = store.open(path, "r");
  if (f) {
    want = f.size();
    *out = (uint8_t*)heap_caps_malloc(want, MALLOC_CAP_SPIRAM);
    readWhy = "no memory";
    if (*out) {
      n = f.read(*out, want);
      readWhy = n == want ? "" : "short read";
      if (n != want) {
        free(*out);
        *out = nullptr;
        n = 0;
      }
    }
    f.close();
  }
  xSemaphoreGive(readLock);
  return n;
#else  // host preview: GROUND_ROOT holds the same layout as the device
#ifndef GROUND_ROOT
  return 0;
#else
  char full[256];
  snprintf(full, sizeof full, "%s%s", GROUND_ROOT, path);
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
#endif
}

static int drawMcu(JPEGDRAW* d) {
  uint16_t* dst = (uint16_t*)d->pUser;
  for (int r = 0; r < d->iHeight; r++) {
    int y = d->y + r;
    if (y >= GROUND_TILE) break;
    int w = d->iWidthUsed ? d->iWidthUsed : d->iWidth;
    if (d->x + w > GROUND_TILE) w = GROUND_TILE - d->x;
    memcpy(dst + y * GROUND_TILE + d->x, d->pPixels + r * d->iWidth, w * sizeof(uint16_t));
  }
  return 1;
}

// USGS serves PNG for some tiles (those with partly no imagery, it seems); the
// rest, and all of EOX, are JPEG. Stored as served, whatever the file is called.
static bool isPng(const uint8_t* d, size_t n) { return n > 8 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G'; }
static bool isJpeg(const uint8_t* d, size_t n) { return n > 100 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF; }

static PNG* png;  // ~45 KB of decoder state; PSRAM on the board
static int drawPngLine(PNGDRAW* d) {
  if (d->y >= GROUND_TILE || d->iWidth != GROUND_TILE) return 0;
  // Transparent (no imagery): dark water, as the sea would look. PNGdec wants 0x00BBGGRR.
  png->getLineAsRGB565(d, (uint16_t*)d->pUser + d->y * GROUND_TILE, PNG_RGB565_LITTLE_ENDIAN, 0x2D1E0A);
  return 1;
}
static bool decodePng(uint8_t* data, size_t n, uint16_t* px) {
  if (!png) {
#ifdef ARDUINO_ARCH_ESP32
    void* mem = heap_caps_malloc(sizeof(PNG), MALLOC_CAP_SPIRAM);
    if (mem) png = new (mem) PNG();
#else
    png = new PNG();
#endif
  }
  if (!png || png->openRAM(data, (int)n, drawPngLine) != PNG_SUCCESS) return false;
  bool ok = png->getWidth() == GROUND_TILE && png->getHeight() == GROUND_TILE && png->decode(px, 0) == PNG_SUCCESS;
  png->close();
  return ok;
}

// A few decoded tiles (128 KB each); zoomed out, a row of the view crosses up to 3.
// The bigger screen sees more at once, and on the S3 re-reading a tile means a
// flash read, which stalls the RGB panel (see JPEG_CACHE below).
#ifdef GROUND_SLOTS
static constexpr int SLOTS = GROUND_SLOTS;
#else
static constexpr int SLOTS = 6;
#endif
struct Slot {
  int z, tx, ty;
  uint32_t used;
  uint16_t* px;
  bool full;
#ifdef GROUND_ROADS
  uint8_t* wet;  // WET_PX squared: how much of each cell is water, 0..255
  bool hasWet;
#endif
};
static Slot slots[SLOTS];
static uint32_t useClock;
// Recent misses, so a sky over unloaded ground doesn't hit flash every block.
static struct {
  int z, tx, ty;
  uint32_t ver, at, ttl;
} misses[24];
static int missNext;
static JPEGDEC* jpeg;

// Compressed tiles kept in PSRAM after their first read, so flash is touched once
// per tile, not every time a slot is reused. Needed on boards whose display scans
// PSRAM continuously (the ES3C43P): any flash access pauses PSRAM and the panel
// tears. GROUND_JPEG_CACHE_KB 0 turns it off.
#if defined(ARDUINO_ARCH_ESP32) && defined(GROUND_JPEG_CACHE_KB) && GROUND_JPEG_CACHE_KB > 0
#define JPEG_CACHE 1
// Shared by the UI task (groundTile) and the fetch task (preloading).
static SemaphoreHandle_t jpegLock = xSemaphoreCreateMutex();  // before either task runs
// Every planned tile is in the cache (preloaded, nothing evicted): a miss means
// the tile isn't on flash either, so don't touch flash to find that out.
static volatile bool jpegAll;
static volatile uint32_t jpegAllGen;
static constexpr size_t JPEG_BUDGET = (size_t)GROUND_JPEG_CACHE_KB * 1024;
static struct JpegEntry {
  int z, tx, ty;
  uint32_t ver, used;
  uint8_t* data;
  size_t n;
} jpegs[225];  // LRU within JPEG_BUDGET; enough entries for a whole flash plan
static size_t jpegBytes;
static uint32_t jpegClock;

static void jpegDrop(JpegEntry& e) {
  free(e.data);
  jpegBytes -= e.n;
  e = {};
}

// Returns the cached bytes (owned by the cache) or nullptr.
static const uint8_t* jpegGet(int z, int tx, int ty, size_t& n) {
  for (JpegEntry& e : jpegs) {
    if (e.data && e.ver != clearGen) jpegDrop(e);  // home moved, tiles were wiped
    if (e.data && e.z == z && e.tx == tx && e.ty == ty) {
      e.used = ++jpegClock;
      n = e.n;
      return e.data;
    }
  }
  return nullptr;
}

// Takes ownership of data; returns false (caller frees) if it can't be kept.
static bool jpegPut(int z, int tx, int ty, uint8_t* data, size_t n) {
  if (n > JPEG_BUDGET) return false;
  while (jpegBytes + n > JPEG_BUDGET) {
    JpegEntry* old = nullptr;
    for (JpegEntry& e : jpegs)
      if (e.data && (!old || e.used < old->used)) old = &e;
    if (!old) break;
    jpegDrop(*old);
    jpegAll = false;  // something planned no longer fits: misses must go to flash
  }
  for (JpegEntry& e : jpegs)
    if (!e.data) {
      e = {z, tx, ty, clearGen, ++jpegClock, data, n};
      jpegBytes += n;
      return true;
    }
  return false;
}
#endif

#if defined(PROFILE) && defined(ARDUINO_ARCH_ESP32)
void groundProfPrint() {
  Serial.printf("ground prof: %u decodes %u ms (%u png), %u tile reads %u ms, %u road reads %u ms, lock wait %u ms\n",
                (unsigned)pDecodes, (unsigned)(pDecodeUs / 1000), (unsigned)pPngs, (unsigned)pSdReads,
                (unsigned)(pSdUs / 1000), (unsigned)pRoadReads, (unsigned)(pRoadUs / 1000), (unsigned)(pLockWaitUs / 1000));
  pDecodes = pDecodeUs = pSdReads = pSdUs = pPngs = pRoadReads = pRoadUs = pLockWaitUs = 0;
}
#define GP_T0 const int64_t _gp0 = esp_timer_get_time()
#define GP_ADD(cnt, us) (cnt++, us += (uint32_t)(esp_timer_get_time() - _gp0))
#else
void groundProfPrint() {}
#define GP_T0 (void)0
#define GP_ADD(cnt, us) (void)0
#endif

#ifdef GROUND_ROADS
// Water maps: per z13 area, WATER_PX squared cells of 0..255 coverage, from the
// USGS hydrography layer (tools/ground/fetch.py water_map, and the downloader).
// Each decoded tile keeps its own WET_PX squared piece, so the photo's water
// (seams between flight strips, sun glint) can be painted over.
static constexpr int WATER_PX = 128, WET_PX = 64;
static void waterPath(char* out, size_t n, int ax, int ay) { snprintf(out, n, "/ground/water/%d/%d.bin", ax, ay); }

static void loadWet(Slot& s) {
  s.hasWet = false;
  if (!s.wet) {
#ifdef ARDUINO_ARCH_ESP32
    s.wet = (uint8_t*)heap_caps_malloc(WET_PX * WET_PX, MALLOC_CAP_SPIRAM);
#else
    s.wet = (uint8_t*)malloc(WET_PX * WET_PX);
#endif
    if (!s.wet) return;
  }
  // The z13 areas this tile covers, and how many water cells per tile cell.
  const int dz = s.z - ROAD_AREA_ZOOM;  // 1: a quarter of an area, 0: one, -1: four
  const int per = dz >= 0 ? 1 : 1 << -dz;   // areas across the tile
  const int step = WATER_PX * (dz >= 0 ? 1 : per) / ((dz > 0 ? 1 << dz : 1) * WET_PX);  // water cells per wet cell
  for (int ay = 0; ay < per; ay++)
    for (int ax = 0; ax < per; ax++) {
      const int gx = dz >= 0 ? s.tx >> dz : s.tx * per + ax, gy = dz >= 0 ? s.ty >> dz : s.ty * per + ay;
      char path[48];
      waterPath(path, sizeof path, gx, gy);
      uint8_t* data = nullptr;
      const size_t n = readFile(path, &data);
      if (n != WATER_PX * WATER_PX) {
        free(data);
        return;  // any piece missing: no water map for this tile
      }
      // Which part of the area, in water cells, and where it lands in the tile.
      const int span = WATER_PX >> (dz > 0 ? dz : 0);
      const int ox = dz > 0 ? (s.tx & ((1 << dz) - 1)) * span : 0, oy = dz > 0 ? (s.ty & ((1 << dz) - 1)) * span : 0;
      const int cells = WET_PX / per;  // wet cells this area fills, across
      for (int y = 0; y < cells; y++)
        for (int x = 0; x < cells; x++) {
          int sum = 0;
          for (int j = 0; j < step; j++)
            for (int i = 0; i < step; i++) sum += data[(oy + y * step + j) * WATER_PX + ox + x * step + i];
          s.wet[(ay * cells + y) * WET_PX + ax * cells + x] = (uint8_t)(sum / (step * step));
        }
      free(data);
    }
  s.hasWet = true;
}

int groundWetAt(int z, float fx, float fy) {
  const int tx = (int)floorf(fx / GROUND_TILE), ty = (int)floorf(fy / GROUND_TILE);
  static const Slot* last;
  if (!(last && last->full && last->z == z && last->tx == tx && last->ty == ty)) {
    last = nullptr;
    for (const Slot& s : slots)
      if (s.full && s.z == z && s.tx == tx && s.ty == ty) last = &s;
    if (!last) return -1;
  }
  if (!last->hasWet) return -1;
  // Bilinear between cell centres, clamped at the tile's edge.
  const float k = (float)WET_PX / GROUND_TILE;
  float u = (fx - tx * GROUND_TILE) * k - 0.5f, v = (fy - ty * GROUND_TILE) * k - 0.5f;
  u = u < 0 ? 0 : u > WET_PX - 1 ? WET_PX - 1 : u;
  v = v < 0 ? 0 : v > WET_PX - 1 ? WET_PX - 1 : v;
  const int x0 = (int)u, y0 = (int)v, x1 = x0 + 1 < WET_PX ? x0 + 1 : x0, y1 = y0 + 1 < WET_PX ? y0 + 1 : y0;
  const float a = u - x0, b = v - y0;
  const uint8_t* w = last->wet;
  const float top = w[y0 * WET_PX + x0] * (1 - a) + w[y0 * WET_PX + x1] * a;
  const float bot = w[y1 * WET_PX + x0] * (1 - a) + w[y1 * WET_PX + x1] * a;
  return (int)((top * (1 - b) + bot * b) * 256 / 255 + 0.5f);
}
#else
int groundWetAt(int, float, float) { return -1; }
#endif

const uint16_t* groundTile(int z, int tx, int ty) {
  for (Slot& s : slots)
    if (s.full && s.z == z && s.tx == tx && s.ty == ty) {
      s.used = ++useClock;
      return s.px;
    }
  for (auto& m : misses)
    if (m.ver == version && m.z == z && m.tx == tx && m.ty == ty) {
      if (nowMs() - m.at < m.ttl) return nullptr;
      m.ver = 0;  // try again
    }

  Slot* slot = &slots[0];
  for (Slot& s : slots)
    if (!s.full || s.used < slot->used) slot = &s;
  if (!slot->px) {
#ifdef ARDUINO_ARCH_ESP32
    slot->px = (uint16_t*)heap_caps_malloc(GROUND_TILE * GROUND_TILE * 2, MALLOC_CAP_SPIRAM);
#else
    slot->px = (uint16_t*)malloc(GROUND_TILE * GROUND_TILE * 2);
#endif
  }
  if (!jpeg) {
#ifdef ARDUINO_ARCH_ESP32
    void* mem = heap_caps_malloc(sizeof(JPEGDEC), MALLOC_CAP_SPIRAM);
    if (mem) jpeg = new (mem) JPEGDEC();
#else
    jpeg = new JPEGDEC();
#endif
  }
  bool ok = false, gotBytes = false;
  if (slot->px && jpeg) {
    char path[48];
    tilePath(path, sizeof path, z, tx, ty);
    uint8_t* data = nullptr;
    size_t n = 0;
    bool owned = true;
#ifdef JPEG_CACHE
    // Decode straight from the cached bytes while holding the lock, so the
    // fetch task can't evict them mid-decode.
    if (jpegLock) xSemaphoreTake(jpegLock, portMAX_DELAY);
    const uint8_t* hit = jpegGet(z, tx, ty, n);
    bool skipFlash = !hit && jpegAll && jpegAllGen == clearGen;
    if (hit) {
      data = (uint8_t*)hit;
      owned = false;
    } else if (jpegLock) {
      xSemaphoreGive(jpegLock);
    }
    if (!data && !skipFlash) {
      GP_T0;
      n = readFile(path, &data);
      GP_ADD(pSdReads, pSdUs);
    }
#else
    if (!data) n = readFile(path, &data);
#endif
    {
      GP_T0;
      if (n && isPng(data, n)) {
        ok = decodePng(data, n, slot->px);
#if defined(PROFILE) && defined(ARDUINO_ARCH_ESP32)
        pPngs++;
#endif
      } else if (n && jpeg->openRAM(data, (int)n, drawMcu)) {
        jpeg->setPixelType(RGB565_LITTLE_ENDIAN);
        jpeg->setUserPointer(slot->px);
        ok = jpeg->getWidth() == GROUND_TILE && jpeg->getHeight() == GROUND_TILE && jpeg->decode(0, 0, 0);
        jpeg->close();
      }
      if (n) GP_ADD(pDecodes, pDecodeUs);
    }
#ifdef JPEG_CACHE
    if (!owned) {
      if (jpegLock) xSemaphoreGive(jpegLock);
    } else if (ok) {
      if (jpegLock) xSemaphoreTake(jpegLock, portMAX_DELAY);
      if (jpegPut(z, tx, ty, data, n)) owned = false;
      if (jpegLock) xSemaphoreGive(jpegLock);
    }
#endif
    gotBytes = data != nullptr;
    if (owned) free(data);
  }
#ifdef ARDUINO_ARCH_ESP32
  if (!ok && !storeReady) return nullptr;  // not mounted yet: not a miss, ask again later
#endif
  if (!ok) {
#ifdef ARDUINO_ARCH_ESP32
    static uint32_t missLogs;
    const char* why = !slot->px ? "no slot memory" : gotBytes ? "decode" : readWhy;
    if (missLogs++ < 60)
      Serial.printf("ground: z%d tile missed (%s), psram free %u, largest %u\n", z, why,
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    const bool absent = gotBytes ? true : strcmp(readWhy, "open") == 0;  // corrupt or not on the card
#else
    const bool absent = true;
#endif
    misses[missNext] = {z, tx, ty, version, nowMs(), absent ? RETRY_ABSENT_MS : RETRY_FAILED_MS};
    missNext = (missNext + 1) % 24;
    return nullptr;
  }
  slot->z = z;
  slot->tx = tx;
  slot->ty = ty;
  slot->full = true;
  slot->used = ++useClock;
#ifdef GROUND_ROADS
  loadWet(*slot);
#endif
  return slot->px;
}

// A tile's pixels, remembering the last one asked for (ground blocks ask for the
// same tile many times in a row). Valid until the next groundTile call.
static const uint16_t* tilePx(int z, int tx, int ty) {
  static int lastZ, lastTx = INT32_MIN, lastTy;
  static uint32_t lastVer, lastUse;
  static const uint16_t* last;
  // Same tile as last time, and its slot hasn't been reused since.
  if (!(z == lastZ && tx == lastTx && ty == lastTy && lastVer == version && lastUse == useClock)) {
    last = groundTile(z, tx, ty);
    lastZ = z;
    lastTx = tx;
    lastTy = ty;
    lastVer = version;
    lastUse = useClock;
  }
  return last;
}

bool groundPixel(int z, int gx, int gy, uint16_t& out) {
  const uint16_t* t = tilePx(z, gx >> 8, gy >> 8);
  if (!t) return false;
  out = t[(gy & 255) * GROUND_TILE + (gx & 255)];
  return true;
}

bool groundQuad(int z, int gx, int gy, uint16_t out[4]) {
  if ((gx & 255) == 255 || (gy & 255) == 255)  // straddles a tile edge
    return groundPixel(z, gx, gy, out[0]) && groundPixel(z, gx + 1, gy, out[1]) &&
           groundPixel(z, gx, gy + 1, out[2]) && groundPixel(z, gx + 1, gy + 1, out[3]);
  const uint16_t* t = tilePx(z, gx >> 8, gy >> 8);
  if (!t) return false;
  const uint16_t* p = t + (gy & 255) * GROUND_TILE + (gx & 255);
  out[0] = p[0];
  out[1] = p[1];
  out[2] = p[GROUND_TILE];
  out[3] = p[GROUND_TILE + 1];
  return true;
}

// ---------------------------------------------------------------- roads

#ifdef GROUND_ROADS
// Road maps in PSRAM, each kept at the detail the view samples it at (shift 0:
// full, 1: half, 2: quarter, the biggest road class in each cell): zoomed out, a
// view spans up to ~25 areas, and all of them must fit or walking a row of new
// ground reloads them from the card over and over.
static constexpr size_t ROAD_BUDGET = 256 * 1024;
static struct RoadSlot {
  int ax, ay, shift;
  uint32_t ver, used;
  uint8_t* map;  // nullptr: not loaded (or absent: see missing)
  size_t bytes;
  bool missing;
  uint32_t at, ttl;  // when it went missing, and how long that stands
} roadSlots[32];
static size_t roadBytes;
static uint32_t roadClock;

// The full map, max-pooled 2^shift times (a new buffer).
static uint8_t* roadPool(const uint8_t* full, int shift) {
  const int dim = ROAD_PX >> shift, k = 1 << shift;
#ifdef ARDUINO_ARCH_ESP32
  uint8_t* out = (uint8_t*)heap_caps_calloc(dim * dim / 4, 1, MALLOC_CAP_SPIRAM);
#else
  uint8_t* out = (uint8_t*)calloc(dim * dim / 4, 1);
#endif
  if (out)
    for (int y = 0; y < ROAD_PX; y++)
      for (int x = 0; x < ROAD_PX; x++) {
        const int c = (full[y * (ROAD_PX / 4) + (x >> 2)] >> ((x & 3) * 2)) & 3;
        if (!c) continue;
        const int ox = x / k, oy = y / k;
        uint8_t& o = out[oy * (dim / 4) + (ox >> 2)];
        const int sh = (ox & 3) * 2;
        if (c > ((o >> sh) & 3)) o = (o & ~(3 << sh)) | c << sh;
      }
  return out;
}

// As roadPool, taking ownership of full.
static uint8_t* roadShrink(uint8_t* full, int shift) {
  if (!shift) return full;
  uint8_t* out = roadPool(full, shift);
  free(full);
  return out;
}

static void writePooled(int shift, int ax, int ay, const uint8_t* map, size_t n) {
#ifdef ARDUINO_ARCH_ESP32
  if (!storeReady) return;
  char dir[48], path[48];
  snprintf(dir, sizeof dir, "/ground/roads/s%d", shift);
  xSemaphoreTake(readLock, portMAX_DELAY);
  if (!store.exists(dir)) store.mkdir(dir);
  snprintf(dir, sizeof dir, "/ground/roads/s%d/%d", shift, ax);
  if (!store.exists(dir)) store.mkdir(dir);
  roadPathPooled(path, sizeof path, shift, ax, ay);
  File f = store.open(path, "w");
  if (f) {
    const bool ok = f.write(map, n) == n;
    f.close();
    if (!ok) store.remove(path);  // a short file would be re-made next time anyway
  }
  xSemaphoreGive(readLock);
#endif
}

static void roadDrop(RoadSlot& r) {
  free(r.map);
  roadBytes -= r.bytes;
  r = {};
}

static const RoadSlot* roadArea(int ax, int ay, int shift) {
  for (RoadSlot& r : roadSlots)
    if (r.ver && r.ver != version) roadDrop(r);  // tiles were wiped
  for (RoadSlot& r : roadSlots)
    if (r.ver == version && r.ax == ax && r.ay == ay && r.shift == shift) {
      if (r.missing && nowMs() - r.at >= r.ttl) {
        roadDrop(r);  // try again
        break;
      }
      r.used = ++roadClock;
      return &r;
    }
  const size_t need = (size_t)(ROAD_PX >> shift) * (ROAD_PX >> shift) / 4;
  RoadSlot* r = nullptr;
  for (;;) {  // room for it: drop the least recently used until it fits and there's an entry
    RoadSlot* old = nullptr;
    r = nullptr;
    for (RoadSlot& e : roadSlots) {
      if (!e.ver && !r) r = &e;
      if (e.ver && (!old || e.used < old->used)) old = &e;
    }
    if (r && roadBytes + need <= ROAD_BUDGET) break;
    if (!old) break;
    roadDrop(*old);
  }
  *r = {ax, ay, shift, version, ++roadClock, nullptr, 0, true, 0, 0};
  char path[48];
  uint8_t* data = nullptr;
  GP_T0;
  size_t n = 0;
  if (shift) {
    roadPathPooled(path, sizeof path, shift, ax, ay);
    n = readFile(path, &data);
    if (n == need) {
      r->map = data;
    } else {
      free(data);
      data = nullptr;
    }
  }
  if (!r->map) {
    roadPath(path, sizeof path, ax, ay);
    n = readFile(path, &data);
    if (n == ROAD_BYTES) {
      r->map = roadShrink(data, shift);
      if (r->map && shift) writePooled(shift, ax, ay, r->map, need);
    } else {
      free(data);
    }
  }
  GP_ADD(pRoadReads, pRoadUs);
  r->missing = !r->map;
  if (r->missing) {
#ifdef ARDUINO_ARCH_ESP32
    const bool absent = n == 0 && strcmp(readWhy, "open") == 0;  // no road map for this area
    if (!absent) {
      static uint32_t roadLogs;
      if (roadLogs++ < 30)
        Serial.printf("ground: roads missed (%s), psram free %u, largest %u\n", !storeReady ? "no card yet" : n ? "size" : readWhy,
                      (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    }
#else
    const bool absent = true;
#endif
    r->at = nowMs();
    r->ttl = absent ? RETRY_ABSENT_MS : RETRY_FAILED_MS;
  }
  if (r->map) {
    r->bytes = need;
    roadBytes += need;
  }
  return r;
}

int groundRoadAt(int rx, int ry, int shift) {
  static int lastAx = INT32_MIN, lastAy, lastShift;
  static uint32_t lastUse;
  static const RoadSlot* last;
  shift = shift < 0 ? 0 : shift > 2 ? 2 : shift;
  const int ax = rx >> 9, ay = ry >> 9;
  if (!(ax == lastAx && ay == lastAy && shift == lastShift && last && last->used == lastUse &&
        last->ver == version && !(last->missing && nowMs() - last->at >= last->ttl))) {
    last = roadArea(ax, ay, shift);
    lastAx = ax;
    lastAy = ay;
    lastShift = shift;
    lastUse = last->used;
  }
  if (last->missing) return -1;
  const int dim = ROAD_PX >> shift;
  const int x = (rx & (ROAD_PX - 1)) >> shift, y = (ry & (ROAD_PX - 1)) >> shift;
  return (last->map[y * (dim / 4) + (x >> 2)] >> ((x & 3) * 2)) & 3;
}
#else
int groundRoadAt(int, int, int) { return -1; }
#endif

// ---------------------------------------------------------------- downloading

static GroundStatus status;
GroundStatus groundStatus() { return status; }

#ifdef ARDUINO_ARCH_ESP32

static constexpr size_t KEEP_FREE = 96 * 1024;  // leave room on flash for everything else
// The widest view (ui.cpp groundZoom's floor), which needs the most ground around a plane.
static constexpr float MIN_SCALE = 0.36f * UI_SCALE_NUM / UI_SCALE_DEN;

enum : uint8_t { PHOTO, ROADS, WATER };
struct PlanTile {
  uint8_t z;
  uint8_t kind;  // PHOTO, or for a z13 area its ROADS or WATER map
  int32_t x, y;
  float d;  // distance from home, in tiles at its zoom (for ordering)
  bool have;  // stored: checked once at replan, then kept up to date, so walking
              // the plan never goes back to the card
};
struct Plan {
  float lat = NAN, lon = NAN;
  int radiusNm = -1;
  PlanTile* t = nullptr;
  int count, next;
  int failed;        // downloads that failed on this pass
  uint32_t endedMs;  // when a pass with failures ended (0 = not yet)
  uint32_t passMs;   // when this pass started, for the rate in the log
  int passGot;
};
static constexpr uint32_t RETRY_MS = 10UL * 60 * 1000;

static void planPath(char* out, size_t n, const PlanTile& t) {
#ifdef GROUND_ROADS
  if (t.kind == ROADS) return roadPath(out, n, t.x, t.y);
  if (t.kind == WATER) return waterPath(out, n, t.x, t.y);
#endif
  tilePath(out, n, t.z, t.x, t.y);
}
static Plan plan;

#ifndef GROUND_ON_SD
// Flash is small: when home moves, the old tiles go.
static void clearTiles() {
  char dir[24];
  snprintf(dir, sizeof dir, "/ground/%d", GROUND_ZOOM);
  File d = LittleFS.open(dir);
  if (d) {
    String names[64];
    int n;
    do {  // collect then delete: removing while iterating skips entries
      n = 0;
      for (File f = d.openNextFile(); f && n < 64; f = d.openNextFile()) names[n++] = String(dir) + "/" + f.name();
      for (int i = 0; i < n; i++) LittleFS.remove(names[i]);
      d.close();
      d = LittleFS.open(dir);
    } while (n == 64);
    d.close();
  }
  clearGen++;
  version++;
}

static void clearIfHomeMoved(int cx, int cy) {
  char home[48] = "";
  File h = LittleFS.open("/ground/home", "r");
  if (h) {
    h.readBytes(home, sizeof home - 1);
    h.close();
  }
  char want[48];
  snprintf(want, sizeof want, "%d,%d,%d", GROUND_ZOOM, cx, cy);
  if (!strcmp(home, want)) return;
  if (*home) Serial.println("ground: home moved, clearing old tiles");
  LittleFS.mkdir("/ground");
  char dir[24];
  snprintf(dir, sizeof dir, "/ground/%d", GROUND_ZOOM);
  LittleFS.mkdir(dir);
  clearTiles();
  File w = LittleFS.open("/ground/home", "w");
  if (w) {
    w.print(want);
    w.close();
  }
}
#endif

// Which tiles to have: at each zoom, every tile within the watch radius plus the
// ground a view centred on a plane at the edge would show (half the screen's
// diagonal, at the widest scale that zoom is used for). Coarsest zoom first, so
// the map is usable early; nearest first within each.
static void replan(const Settings& cfg) {
  double hx, hy;
  groundLayerPx(cfg.lat, cfg.lon, hx, hy);
#ifndef GROUND_ON_SD
  clearIfHomeMoved((int)(hx / 2 / GROUND_TILE), (int)(hy / 2 / GROUND_TILE));
#endif
  const float mpl = groundMetresPerLayerPx(cfg.lat);  // metres per screen px at scale 1
  const float halfDiag = 0.5f * sqrtf((float)SCREEN_W * SCREEN_W + (float)SCREEN_H * SCREEN_H);
  const float radiusM = cfg.radiusNm * 1852.0f;

  // Count, then fill.
  int count = 0;
  for (int pass = 0; pass < 2; pass++) {
    count = 0;
    for (int z = GROUND_ZOOM; z <= GROUND_MAX_ZOOM; z++) {
      const int k = 1 << (z - GROUND_ZOOM);
      const float scaleMin = z == GROUND_ZOOM ? MIN_SCALE : k / 2.0f;
      const float tileM = mpl * 2 * GROUND_TILE / k;
      const float reach = (radiusM + halfDiag * mpl / scaleMin) / tileM;  // in tiles
      const double cxf = hx / 2 / GROUND_TILE * k, cyf = hy / 2 / GROUND_TILE * k;
      const int r = (int)ceilf(reach) + 1;
      for (int ty = (int)cyf - r; ty <= (int)cyf + r; ty++)
        for (int tx = (int)cxf - r; tx <= (int)cxf + r; tx++) {
          float d = (float)hypot(tx + 0.5 - cxf, ty + 0.5 - cyf);
          if (d > reach + 0.71f) continue;  // tile entirely outside
          if (pass) plan.t[count] = {(uint8_t)z, PHOTO, tx, ty, d};
          count++;
#ifdef GROUND_ROADS
          if (z == ROAD_AREA_ZOOM) {  // and its road and water maps, fetched after all the photos
            if (pass) plan.t[count] = {(uint8_t)z, ROADS, tx, ty, d};
            count++;
            if (pass) plan.t[count] = {(uint8_t)z, WATER, tx, ty, d};
            count++;
          }
#endif
        }
    }
    if (!pass) {
      free(plan.t);
      plan.t = (PlanTile*)heap_caps_malloc(count * sizeof(PlanTile), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (!plan.t) plan.t = (PlanTile*)malloc(count * sizeof(PlanTile));
      if (!plan.t) {
        plan.count = 0;
        return;
      }
    }
  }
  std::sort(plan.t, plan.t + count,
            [](const PlanTile& a, const PlanTile& b) {
              return (a.kind != PHOTO) != (b.kind != PHOTO) ? b.kind != PHOTO : a.z != b.z ? a.z < b.z : a.d < b.d;
            });

  plan.lat = roundf(cfg.lat * 100) / 100;
  plan.lon = roundf(cfg.lon * 100) / 100;
  plan.radiusNm = cfg.radiusNm;
  plan.count = count;
  plan.next = 0;
  plan.failed = 0;
  plan.endedMs = 0;
  plan.passMs = millis();
  plan.passGot = 0;
  status = {0, count, false, false};
  uint32_t t0 = millis();
  char path[48];
  for (int i = 0; i < count; i++) {
    planPath(path, sizeof path, plan.t[i]);
    plan.t[i].have = store.exists(path);
    if (plan.t[i].have) status.have++;
    // The SD driver busy-waits on SPI and this task outranks the idle task: with
    // the blend helper also on this core, ~500 checks starve it past the task
    // watchdog (5 s) and reset the board. Yield now and then.
    if ((i & 7) == 7) vTaskDelay(1);
  }
  status.loading = status.have < status.want;
  Serial.printf("ground: %d of %d tiles (z%d-%d) around home stored, checked in %lu ms\n", status.have, status.want,
                GROUND_ZOOM, GROUND_MAX_ZOOM, (unsigned long)(millis() - t0));
}

enum class Got { Tile, Failed, None };

// One tile, over a connection kept open between tiles: a TLS handshake costs
// far more than a 30 KB tile.
static WiFiClientSecure* client;
static HTTPClient* http;
static void httpInit() {
  if (client) return;
  client = new WiFiClientSecure;
  client->setInsecure();  // public imagery; skip certificate pinning
  http = new HTTPClient;
  http->setReuse(true);  // reconnects by itself when the host changes
  http->setConnectTimeout(8000);
  http->setTimeout(10000);
}

static Got download(int z, int tx, int ty) {
  httpInit();
  char url[160], path[48];
#ifdef GROUND_USGS
  snprintf(url, sizeof url,
           "https://basemap.nationalmap.gov/arcgis/rest/services/USGSImageryOnly/MapServer/tile/%d/%d/%d", z, ty, tx);
#else
  snprintf(url, sizeof url, "https://tiles.maps.eox.at/wmts/1.0.0/s2cloudless-2023_3857/default/g/%d/%d/%d.jpg", z,
           ty, tx);
#endif
  tilePath(path, sizeof path, z, tx, ty);
  const char* tmp = "/ground/part";
  if (!http->begin(*client, url)) {
    Serial.printf("ground: z%d %d,%d: http.begin failed\n", z, tx, ty);
    return Got::Failed;
  }
  static const char* keep[] = {"Content-Type"};
  http->collectHeaders(keep, 1);
  int code = http->GET();
  Got got = Got::Failed;
  if (code == 200) {
#ifdef GROUND_ON_SD
    char dir[32];
    snprintf(dir, sizeof dir, "/ground/%d/%d", z, tx);
    if (!store.exists(dir)) {
      store.mkdir("/ground");
      snprintf(dir, sizeof dir, "/ground/%d", z);
      store.mkdir(dir);
      snprintf(dir, sizeof dir, "/ground/%d/%d", z, tx);
      store.mkdir(dir);
    }
#endif
    File f = store.open(tmp, "w");
    if (f) {
      int n = http->writeToStream(&f);
      f.close();
      // A real JPEG, however small: open ocean compresses to under 1 KB, so size
      // alone can't tell a tile from an error page. Check the JPEG start marker.
      bool jpeg = false;
      uint8_t head[4] = {};
      if (n > 100) {
        File r = store.open(tmp, "r");
        if (r) {
          r.read(head, 4);
          r.close();
        }
        jpeg = isJpeg(head, n) || isPng(head, n);
      }
      bool renamed = jpeg && store.rename(tmp, path);
      if (renamed) {
        got = Got::Tile;
      } else {
        store.remove(tmp);
        Serial.printf("ground: z%d %d,%d: wrote %d bytes (%s, starts %02x%02x%02x%02x), %s\n", z, tx, ty, n,
                      http->header("Content-Type").c_str(), head[0], head[1], head[2], head[3],
                      jpeg ? "rename failed" : "not an image");
      }
    } else {
      Serial.printf("ground: z%d %d,%d: can't open %s for writing\n", z, tx, ty, tmp);
    }
  } else if (code == 404) {
    got = Got::None;  // no imagery there (outside the US, open sea): nothing to fetch
  } else {
    Serial.printf("ground: z%d %d,%d failed (%d %s), heap %u, largest block %u\n", z, tx, ty, code,
                  http->errorToString(code).c_str(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
  }
  http->end();  // keeps the connection open when the server allows it
  return got;
}

#ifdef GROUND_ROADS
// The road map for z13 area (ax, ay): three images of the area at z14 detail from
// the National Map's transportation service, one per class (it ignores requests
// to restyle, so the class comes from which request a line is in), combined into
// a 2-bit class map. At dpi 32 every class draws 2 px wide, a city street's
// width: a freeway gets more and brighter lights, not a wider band.
static PNG* roadPng;  // the fetch task's own decoder: the UI task's may be mid-decode
static uint8_t* roadMap;
static uint16_t roadLine[ROAD_PX];
static int roadClass;
static int drawRoadLine(PNGDRAW* d) {
  if (d->y >= ROAD_PX || d->iWidth != ROAD_PX) return 0;
  roadPng->getLineAsRGB565(d, roadLine, PNG_RGB565_LITTLE_ENDIAN, 0x000000);  // transparent: black
  uint8_t* row = roadMap + d->y * (ROAD_PX / 4);
  for (int x = 0; x < ROAD_PX; x++) {
    const uint16_t c = roadLine[x];
    if (((c >> 11) + ((c >> 5) & 63) / 2 + (c & 31)) < 12) continue;  // background or a faint edge
    uint8_t& b = row[x >> 2];
    const int sh = (x & 3) * 2;
    if (((b >> sh) & 3) < roadClass) b = (b & ~(3 << sh)) | (roadClass << sh);
  }
  return 1;
}

static Got downloadRoads(int ax, int ay) {
  httpInit();
  if (!roadPng) {
    void* mem = heap_caps_malloc(sizeof(PNG), MALLOC_CAP_SPIRAM);
    if (mem) roadPng = new (mem) PNG();
  }
  if (!roadMap) roadMap = (uint8_t*)heap_caps_malloc(ROAD_BYTES, MALLOC_CAP_SPIRAM);
  if (!roadPng || !roadMap) return Got::Failed;
  memset(roadMap, 0, ROAD_BYTES);
  const double R = 20037508.342789244, s = 2 * R / (1 << ROAD_AREA_ZOOM);
  const double x0 = -R + ax * s, x1 = x0 + s, y1 = R - ay * s, y0 = y1 - s;
  static const struct {
    int cls;
    const char* layers;
  } groups[] = {{1, "32"}, {2, "30,31,33"}, {3, "29"}};  // local streets; arterials and ramps; freeways
  for (const auto& g : groups) {
    char url[400];
    snprintf(url, sizeof url,
             "https://carto.nationalmap.gov/arcgis/rest/services/transportation/MapServer/export"
             "?bbox=%.2f,%.2f,%.2f,%.2f&bboxSR=3857&imageSR=3857&size=%d,%d&dpi=32&format=png8&transparent=true"
             "&layers=show:%s&f=image",
             x0, y0, x1, y1, ROAD_PX, ROAD_PX, g.layers);
    if (!http->begin(*client, url)) return Got::Failed;
    int code = http->GET();
    if (code != 200) {
      Serial.printf("ground: roads %d,%d failed (%d %s)\n", ax, ay, code, http->errorToString(code).c_str());
      http->end();
      return Got::Failed;
    }
    // Small (a few KB to ~30): straight into PSRAM, then decode.
    int len = http->getSize();
    size_t cap = len > 0 ? len : 64 * 1024;
    uint8_t* buf = (uint8_t*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    size_t n = 0;
    if (buf) {
      NetworkClient* st = http->getStreamPtr();
      uint32_t t0 = millis();
      while (n < cap && (len < 0 ? http->connected() : (int)n < len) && millis() - t0 < 10000) {
        int a = st->available();
        if (a <= 0) {
          delay(2);
          continue;
        }
        n += st->read(buf + n, a < (int)(cap - n) ? a : cap - n);
      }
    }
    http->end();
    bool ok = buf && isPng(buf, n) && roadPng->openRAM(buf, (int)n, drawRoadLine) == PNG_SUCCESS;
    if (ok) {
      roadClass = g.cls;
      ok = roadPng->getWidth() == ROAD_PX && roadPng->decode(nullptr, 0) == PNG_SUCCESS;
      roadPng->close();
    }
    free(buf);
    if (!ok) {
      Serial.printf("ground: roads %d,%d: %u bytes, not a usable image\n", ax, ay, (unsigned)n);
      return Got::Failed;
    }
  }
  char dir[32], path[48];
  snprintf(dir, sizeof dir, "/ground/roads/%d", ax);
  if (!store.exists(dir)) {
    store.mkdir("/ground");
    store.mkdir("/ground/roads");
    store.mkdir(dir);
  }
  roadPath(path, sizeof path, ax, ay);
  const char* tmp = "/ground/part";
  File f = store.open(tmp, "w");
  if (!f) return Got::Failed;
  size_t w = f.write(roadMap, ROAD_BYTES);
  f.close();
  if (w != ROAD_BYTES || !store.rename(tmp, path)) {
    store.remove(tmp);
    return Got::Failed;
  }
  return Got::Tile;
}

// The water map for z13 area (ax, ay): the USGS hydrography layer (sea, bays,
// lakes, rivers) as one image at z14 detail, stored as how much of each
// WATER_PX-squared cell is water (tools/ground/fetch.py water_map does the same).
static uint8_t* waterCount;  // water pixels per cell, 0..16
static int drawWaterLine(PNGDRAW* d) {
  if (d->y >= ROAD_PX || d->iWidth != ROAD_PX) return 0;
  roadPng->getLineAsRGB565(d, roadLine, PNG_RGB565_LITTLE_ENDIAN, 0x000000);  // transparent: black
  uint8_t* row = waterCount + (d->y / (ROAD_PX / WATER_PX)) * WATER_PX;
  for (int x = 0; x < ROAD_PX; x++) {
    const uint16_t c = roadLine[x];
    if (((c >> 11) + ((c >> 5) & 63) / 2 + (c & 31)) >= 12) row[x / (ROAD_PX / WATER_PX)]++;
  }
  return 1;
}

static Got downloadWater(int ax, int ay) {
  httpInit();
  if (!roadPng) {
    void* mem = heap_caps_malloc(sizeof(PNG), MALLOC_CAP_SPIRAM);
    if (mem) roadPng = new (mem) PNG();
  }
  if (!waterCount) waterCount = (uint8_t*)heap_caps_malloc(WATER_PX * WATER_PX, MALLOC_CAP_SPIRAM);
  if (!roadPng || !waterCount) return Got::Failed;
  memset(waterCount, 0, WATER_PX * WATER_PX);
  const double R = 20037508.342789244, s = 2 * R / (1 << ROAD_AREA_ZOOM);
  const double x0 = -R + ax * s, x1 = x0 + s, y1 = R - ay * s, y0 = y1 - s;
  char url[400];
  snprintf(url, sizeof url,
           "https://hydro.nationalmap.gov/arcgis/rest/services/nhd/MapServer/export"
           "?bbox=%.2f,%.2f,%.2f,%.2f&bboxSR=3857&imageSR=3857&size=%d,%d&dpi=32&format=png8&transparent=true"
           "&layers=show:9,12&f=image",
           x0, y0, x1, y1, ROAD_PX, ROAD_PX);
  if (!http->begin(*client, url)) return Got::Failed;
  http->setTimeout(30000);  // the hydrography server is slow to draw detailed coastline
  int code = http->GET();
  http->setTimeout(10000);
  if (code != 200) {
    Serial.printf("ground: water failed (%d %s)\n", code, http->errorToString(code).c_str());
    http->end();
    return Got::Failed;
  }
  int len = http->getSize();
  size_t cap = len > 0 ? len : 64 * 1024;
  uint8_t* buf = (uint8_t*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
  size_t n = 0;
  if (buf) {
    NetworkClient* st = http->getStreamPtr();
    uint32_t t0 = millis();
    while (n < cap && (len < 0 ? http->connected() : (int)n < len) && millis() - t0 < 10000) {
      int a = st->available();
      if (a <= 0) {
        delay(2);
        continue;
      }
      n += st->read(buf + n, a < (int)(cap - n) ? a : cap - n);
    }
  }
  http->end();
  bool ok = buf && isPng(buf, n) && roadPng->openRAM(buf, (int)n, drawWaterLine) == PNG_SUCCESS;
  if (ok) {
    ok = roadPng->getWidth() == ROAD_PX && roadPng->decode(nullptr, 0) == PNG_SUCCESS;
    roadPng->close();
  }
  free(buf);
  if (!ok) {
    Serial.printf("ground: water: %u bytes, not a usable image\n", (unsigned)n);
    return Got::Failed;
  }
  constexpr int per = (ROAD_PX / WATER_PX) * (ROAD_PX / WATER_PX);
  for (int i = 0; i < WATER_PX * WATER_PX; i++) waterCount[i] = (uint8_t)(waterCount[i] * 255 / per);
  char dir[32], path[48];
  snprintf(dir, sizeof dir, "/ground/water/%d", ax);
  if (!store.exists(dir)) {
    store.mkdir("/ground");
    store.mkdir("/ground/water");
    store.mkdir(dir);
  }
  waterPath(path, sizeof path, ax, ay);
  const char* tmp = "/ground/part";
  File f = store.open(tmp, "w");
  if (!f) return Got::Failed;
  size_t w = f.write(waterCount, WATER_PX * WATER_PX);
  f.close();
  if (w != (size_t)(WATER_PX * WATER_PX) || !store.rename(tmp, path)) {
    store.remove(tmp);
    return Got::Failed;
  }
  return Got::Tile;
}
#endif

static volatile bool centreOn;
static volatile float centreLat, centreLon;
void groundSetCentre(bool on, float lat, float lon) {
  centreLat = lat;
  centreLon = lon;
  centreOn = on;
}

#if defined(JPEG_CACHE) && !defined(GROUND_ON_SD)
// Once every planned tile is on flash, read them all into the PSRAM cache in one
// go, so drawing never has to touch flash. (Flash reads used to tear the RGB
// panel; the PlatformIO build fixed that, but it keeps flash traffic down anyway.)
static void preloadTiles() {
  static uint32_t doneVer;
  if (plan.next < plan.count || doneVer == version) return;
  doneVer = version;
  uint32_t t0 = millis();
  int loaded = 0, cached = 0;
  bool all = true;
  char path[48];
  for (int i = 0; i < plan.count; i++) {
    const PlanTile& t = plan.t[i];
    size_t n;
    xSemaphoreTake(jpegLock, portMAX_DELAY);
    bool have = jpegGet(t.z, t.x, t.y, n) != nullptr;
    xSemaphoreGive(jpegLock);
    if (have) {
      cached++;
      continue;
    }
    planPath(path, sizeof path, t);
    uint8_t* data = nullptr;
    n = readFile(path, &data);
    if (!n) continue;  // not on flash (download failed or flash full): a miss is right
    xSemaphoreTake(jpegLock, portMAX_DELAY);
    bool kept = jpegPut(t.z, t.x, t.y, data, n);
    xSemaphoreGive(jpegLock);
    if (!kept) {
      free(data);
      all = false;
      break;
    }
    loaded++;
  }
  jpegAllGen = clearGen;
  jpegAll = all;
  Serial.printf("ground: %d tiles in PSRAM (%d read now, %u KB, %lu ms)%s\n", loaded + cached, loaded,
                (unsigned)(jpegBytes / 1024), (unsigned long)(millis() - t0), all ? "" : ", cache full");
}
#endif

void groundDownloadStep() {
  if (!storeMount()) return;
  Settings cfg = settingsGet();
  if (centreOn) {
    cfg.lat = centreLat;
    cfg.lon = centreLon;
  }
  float lat = roundf(cfg.lat * 100) / 100, lon = roundf(cfg.lon * 100) / 100;
  if (lat != plan.lat || lon != plan.lon || cfg.radiusNm != plan.radiusNm) replan(cfg);
  // While the loader is up, fetch steadily; afterwards a few at a time between polls.
  const int maxTiles = status.loading ? 100 : 4;
  const uint32_t maxMs = status.loading ? 15000 : 8000;
  uint32_t start = millis();
  int fetched = 0;
  char path[48];
  while (plan.next < plan.count && fetched < maxTiles && millis() - start < maxMs) {
    PlanTile& t = plan.t[plan.next];
    if (t.have) {
      plan.next++;
      continue;
    }
    planPath(path, sizeof path, t);
#ifndef GROUND_ON_SD
    if (LittleFS.totalBytes() - LittleFS.usedBytes() < KEEP_FREE + 40 * 1024) {
      if (!status.full) Serial.printf("ground: flash full at %d of %d tiles\n", status.have, status.want);
      status.full = true;
      plan.next = plan.count;
      break;
    }
#endif
    plan.next++;
#ifdef GROUND_ROADS
    Got got = t.kind == ROADS ? downloadRoads(t.x, t.y) : t.kind == WATER ? downloadWater(t.x, t.y) : download(t.z, t.x, t.y);
#else
    Got got = download(t.z, t.x, t.y);  // no road maps planned
#endif
    if (got == Got::Failed) {
      // Move on: one bad tile mustn't hold up the rest. The whole plan is
      // walked again in RETRY_MS for whatever is still missing.
      plan.failed++;
      break;
    }
    if (got == Got::None) {
      t.have = true;  // nothing to have there: don't ask again on a retry pass
      status.want--;
      continue;
    }
    fetched++;
    t.have = true;
    plan.passGot++;
    status.have++;
    version++;
    if (status.loading && status.have % 100 == 0)
      Serial.printf("ground: %d of %d tiles, %.1f a second\n", status.have, status.want,
                    plan.passGot * 1000.0f / (millis() - plan.passMs));
  }
  if (plan.next >= plan.count) {
    if (status.loading)
      Serial.printf("ground: %d of %d tiles stored, %d new at %.1f a second\n", status.have, status.want,
                    plan.passGot, plan.passGot * 1000.0f / (millis() - plan.passMs + 1));
    status.loading = false;  // the first pass is done, even if some failed (retried later)
    if (plan.failed) {
      if (!plan.endedMs) {
        plan.endedMs = millis() | 1;  // a pass ended with failures: wait, then retry
      } else if (millis() - plan.endedMs > RETRY_MS) {
        Serial.printf("ground: retrying %d missing tiles\n", plan.failed);
        plan.next = 0;
        plan.failed = 0;
        plan.endedMs = 0;
        plan.passMs = millis();
        plan.passGot = 0;
      }
    }
  }
#if defined(JPEG_CACHE) && !defined(GROUND_ON_SD)
  preloadTiles();
#endif
}

// ---------------------------------------------------------------- pooled roads

// Fetch task, once the downloads are done: make the pooled road maps (see
// roadPathPooled) for every area around home, one area a call, so the screen
// only ever reads the small files.
void groundRoadPoolStep() {
#ifdef GROUND_ROADS
  static uint32_t doneVer;
  static int next;
  if (!storeReady || status.loading || doneVer == version || !plan.t) return;
  for (; next < plan.count; next++) {
    const PlanTile& t = plan.t[next];
    if (t.kind != ROADS || !t.have) continue;
    char path[48];
    bool need[3] = {false, false, false};
    bool any = false;
    for (int sh = 1; sh <= 2; sh++) {
      roadPathPooled(path, sizeof path, sh, t.x, t.y);
      xSemaphoreTake(readLock, portMAX_DELAY);
      need[sh] = !store.exists(path);
      xSemaphoreGive(readLock);
      any |= need[sh];
    }
    if (!any) continue;
    roadPath(path, sizeof path, t.x, t.y);
    uint8_t* full = nullptr;
    if (readFile(path, &full) == ROAD_BYTES)
      for (int sh = 1; sh <= 2; sh++)
        if (need[sh]) {
          uint8_t* m = roadPool(full, sh);
          if (m) writePooled(sh, t.x, t.y, m, (size_t)(ROAD_PX >> sh) * (ROAD_PX >> sh) / 4);
          free(m);
        }
    free(full);
    next++;
    return;  // one area a call
  }
  doneVer = version;
  next = 0;
#endif
}

// ---------------------------------------------------------------- prefetch

#ifdef JPEG_CACHE
static portMUX_TYPE prefetchMux = portMUX_INITIALIZER_UNLOCKED;
static struct Prefetch {
  double cx, cy;
  float halfW, halfH, scale, vx, vy;
  uint32_t seq;
} prefetchReq;
static uint32_t prefetchDone;

void groundPrefetch(double cx, double cy, float halfW, float halfH, float scale, float vx, float vy) {
  portENTER_CRITICAL(&prefetchMux);
  const uint32_t seq = prefetchReq.seq + 1;
  prefetchReq = {cx, cy, halfW, halfH, scale, vx, vy, seq};
  portEXIT_CRITICAL(&prefetchMux);
}

void groundPrefetchStep() {
  portENTER_CRITICAL(&prefetchMux);
  const Prefetch r = prefetchReq;
  portEXIT_CRITICAL(&prefetchMux);
  if (r.seq == prefetchDone || !storeReady) return;
  prefetchDone = r.seq;
  const int z = groundLevelFor(r.scale);
  const double k = (double)(1 << (z - GROUND_ZOOM)) / 2;  // tile px per layer px at that level
  const uint32_t t0 = millis();
  int read = 0, cached = 0;
  size_t used = 0;
  char path[48];
  // The view now, then where it'll be along the way: as far ahead as 70% of the
  // cache holds, so the tiles in view now aren't pushed out.
  for (int ahead = 0; ahead <= 120 && used < JPEG_BUDGET * 7 / 10; ahead += 30) {
    const double cx = r.cx + r.vx * ahead, cy = r.cy + r.vy * ahead;
    const int tx0 = (int)floor((cx - r.halfW) * k / GROUND_TILE), tx1 = (int)floor((cx + r.halfW) * k / GROUND_TILE);
    const int ty0 = (int)floor((cy - r.halfH) * k / GROUND_TILE), ty1 = (int)floor((cy + r.halfH) * k / GROUND_TILE);
    for (int ty = ty0; ty <= ty1 && used < JPEG_BUDGET * 7 / 10; ty++)
      for (int tx = tx0; tx <= tx1 && used < JPEG_BUDGET * 7 / 10; tx++) {
        if (prefetchReq.seq != r.seq) return;  // a newer view: start over on that
        size_t n;
        xSemaphoreTake(jpegLock, portMAX_DELAY);
        const bool have = jpegGet(z, tx, ty, n) != nullptr;  // also marks it recently used
        xSemaphoreGive(jpegLock);
        if (have) {
          used += n;
          cached++;
          continue;
        }
        tilePath(path, sizeof path, z, tx, ty);
        uint8_t* data = nullptr;
        n = readFile(path, &data);
        if (n) {
          xSemaphoreTake(jpegLock, portMAX_DELAY);
          const bool kept = jpegPut(z, tx, ty, data, n);
          xSemaphoreGive(jpegLock);
          if (!kept) free(data);
          used += n;
          read++;
        }
        vTaskDelay(1);  // the SD driver busy-waits: let the idle task run
      }
  }
  if (read)
    Serial.printf("ground: prefetched %d tiles at z%d (%d already cached), %u KB, %lu ms\n", read, z, cached,
                  (unsigned)(used / 1024), (unsigned long)(millis() - t0));
}
#else
void groundPrefetch(double, double, float, float, float, float, float) {}
void groundPrefetchStep() {}
#endif

#else
void groundPrefetch(double, double, float, float, float, float, float) {}
void groundPrefetchStep() {}
void groundRoadPoolStep() {}
void groundDownloadStep() {}
void groundSetCentre(bool, float, float) {}
#endif
