#include "ground.h"

#include <JPEGDEC.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ARDUINO_ARCH_ESP32
#include <Arduino.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <WiFiClientSecure.h>

#include "board.h"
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

static volatile uint32_t version = 1;
static volatile uint32_t clearGen = 1;  // bumps only when the tiles on flash are wiped
uint32_t groundVersion() { return version; }

static void tilePath(char* out, size_t n, int tx, int ty) {
  snprintf(out, n, "/ground/%d/%d_%d.jpg", GROUND_ZOOM, tx, ty);
}

// ---------------------------------------------------------------- reading

// Whole file into memory (PSRAM on the board). Returns length, 0 if absent. Caller frees.
static size_t readFile(const char* path, uint8_t** out) {
#ifdef ARDUINO_ARCH_ESP32
  File f = LittleFS.open(path, "r");
  if (!f) return 0;
  size_t n = f.size();
  *out = (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
  if (!*out) {
    f.close();
    return 0;
  }
  n = f.read(*out, n);
  f.close();
  return n;
#else  // host preview: GROUND_ROOT holds /ground/<z>/<x>_<y>.jpg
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

// A few decoded tiles (128 KB each); zoomed out, a row of the view crosses up to 3.
// The bigger screen sees more at once, and on the S3 re-reading a tile means a
// flash read, which stalls the RGB panel (see JPEG_CACHE below).
#ifdef GROUND_SLOTS
static constexpr int SLOTS = GROUND_SLOTS;
#else
static constexpr int SLOTS = 6;
#endif
struct Slot {
  int tx, ty;
  uint32_t used;
  uint16_t* px;
  bool full;
};
static Slot slots[SLOTS];
static uint32_t useClock;
// Recent misses, so a sky over unloaded ground doesn't hit flash every block.
static struct {
  int tx, ty;
  uint32_t ver;
} misses[24];
static int missNext;
static JPEGDEC* jpeg;

// Compressed tiles kept in PSRAM after their first read, so flash is touched once
// per tile, not every time a slot is reused. Needed on boards whose display scans
// PSRAM continuously (the ES3C43P): any flash access pauses PSRAM and the panel
// tears. GROUND_JPEG_CACHE_KB 0 turns it off.
#if defined(GROUND_JPEG_CACHE_KB) && GROUND_JPEG_CACHE_KB > 0
#define JPEG_CACHE 1
// Shared by the UI task (groundTile) and the fetch task (preloading).
static SemaphoreHandle_t jpegLock = xSemaphoreCreateMutex();  // before either task runs
// Every planned tile is in the cache (preloaded, nothing evicted): a miss means
// the tile isn't on flash either, so don't touch flash to find that out.
static volatile bool jpegAll;
static volatile uint32_t jpegAllGen;
static constexpr size_t JPEG_BUDGET = (size_t)GROUND_JPEG_CACHE_KB * 1024;
static struct JpegEntry {
  int tx, ty;
  uint32_t ver, used;
  uint8_t* data;
  size_t n;
} jpegs[(2 * 7 + 1) * (2 * 7 + 1)];  // every tile a plan can hold (MAX_R 7)
static size_t jpegBytes;
static uint32_t jpegClock;

static void jpegDrop(JpegEntry& e) {
  free(e.data);
  jpegBytes -= e.n;
  e = {};
}

// Returns the cached bytes (owned by the cache) or nullptr.
static const uint8_t* jpegGet(int tx, int ty, size_t& n) {
  for (JpegEntry& e : jpegs) {
    if (e.data && e.ver != clearGen) jpegDrop(e);  // home moved, tiles were wiped
    if (e.data && e.tx == tx && e.ty == ty) {
      e.used = ++jpegClock;
      n = e.n;
      return e.data;
    }
  }
  return nullptr;
}

// Takes ownership of data; returns false (caller frees) if it can't be kept.
static bool jpegPut(int tx, int ty, uint8_t* data, size_t n) {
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
      e = {tx, ty, clearGen, ++jpegClock, data, n};
      jpegBytes += n;
      return true;
    }
  return false;
}
#endif

const uint16_t* groundTile(int tx, int ty) {
  for (Slot& s : slots)
    if (s.full && s.tx == tx && s.ty == ty) {
      s.used = ++useClock;
      return s.px;
    }
  for (auto& m : misses)
    if (m.ver == version && m.tx == tx && m.ty == ty) return nullptr;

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
  bool ok = false;
  if (slot->px && jpeg) {
    char path[48];
    tilePath(path, sizeof path, tx, ty);
    uint8_t* data = nullptr;
    size_t n = 0;
    bool owned = true;
#ifdef JPEG_CACHE
    // Decode straight from the cached bytes while holding the lock, so the
    // fetch task can't evict them mid-decode.
    if (jpegLock) xSemaphoreTake(jpegLock, portMAX_DELAY);
    const uint8_t* hit = jpegGet(tx, ty, n);
    bool skipFlash = !hit && jpegAll && jpegAllGen == clearGen;
    if (hit) {
      data = (uint8_t*)hit;
      owned = false;
    } else if (jpegLock) {
      xSemaphoreGive(jpegLock);
    }
    if (!data && !skipFlash) n = readFile(path, &data);
#else
    if (!data) n = readFile(path, &data);
#endif
    if (n && jpeg->openRAM(data, (int)n, drawMcu)) {
      jpeg->setPixelType(RGB565_LITTLE_ENDIAN);
      jpeg->setUserPointer(slot->px);
      ok = jpeg->getWidth() == GROUND_TILE && jpeg->getHeight() == GROUND_TILE && jpeg->decode(0, 0, 0);
      jpeg->close();
    }
#ifdef JPEG_CACHE
    if (!owned) {
      if (jpegLock) xSemaphoreGive(jpegLock);
    } else if (ok) {
      if (jpegLock) xSemaphoreTake(jpegLock, portMAX_DELAY);
      if (jpegPut(tx, ty, data, n)) owned = false;
      if (jpegLock) xSemaphoreGive(jpegLock);
    }
#endif
    if (owned) free(data);
  }
  if (!ok) {
    misses[missNext] = {tx, ty, version};
    missNext = (missNext + 1) % 24;
    return nullptr;
  }
  slot->tx = tx;
  slot->ty = ty;
  slot->full = true;
  slot->used = ++useClock;
  return slot->px;
}

bool groundPixel(int gx, int gy, uint16_t& out) {
  static int lastTx = INT32_MIN, lastTy;
  static uint32_t lastVer, lastUse;
  static const uint16_t* last;
  int tx = gx >> 8, ty = gy >> 8;
  // Fast path: same tile as last time, and its slot hasn't been reused since.
  if (!(tx == lastTx && ty == lastTy && lastVer == version && lastUse == useClock)) {
    last = groundTile(tx, ty);
    lastTx = tx;
    lastTy = ty;
    lastVer = version;
    lastUse = useClock;
  }
  if (!last) return false;
  out = last[(gy & 255) * GROUND_TILE + (gx & 255)];
  return true;
}

// ---------------------------------------------------------------- downloading

static GroundStatus status;
GroundStatus groundStatus() { return status; }

#ifdef ARDUINO_ARCH_ESP32

static constexpr size_t KEEP_FREE = 96 * 1024;  // leave room on flash for everything else
static constexpr int MAX_R = 7;                 // tiles out from home (15x15)

struct Plan {
  float lat = NAN, lon = NAN;
  int radiusNm = -1;
  int cx, cy, r;
  int16_t order[(2 * MAX_R + 1) * (2 * MAX_R + 1)][2];  // offsets, nearest first
  int count, next;
  int failed;        // downloads that failed on this pass
  uint32_t endedMs;  // when a pass with failures ended (0 = not yet)
};
static constexpr uint32_t RETRY_MS = 10UL * 60 * 1000;
static Plan plan;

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

// Work out which tiles to have for the current home and watch radius.
static void replan(const Settings& cfg) {
  float lat = roundf(cfg.lat * 100) / 100, lon = roundf(cfg.lon * 100) / 100;
  double x, y;
  groundLayerPx(cfg.lat, cfg.lon, x, y);
  int cx = (int)(x / 2 / GROUND_TILE), cy = (int)(y / 2 / GROUND_TILE);
  float tileM = groundMetresPerLayerPx(cfg.lat) * 2 * GROUND_TILE;
  int r = (int)ceilf((cfg.radiusNm + 2) * 1852 / tileM);
  r = r < 1 ? 1 : r > MAX_R ? MAX_R : r;

  // Home moved (beyond ~1 km): the old tiles are of somewhere else.
  char home[48] = "";
  File h = LittleFS.open("/ground/home", "r");
  if (h) {
    h.readBytes(home, sizeof home - 1);
    h.close();
  }
  char want[48];
  snprintf(want, sizeof want, "%d,%d,%d", GROUND_ZOOM, cx, cy);
  if (strcmp(home, want)) {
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

  plan.lat = lat;
  plan.lon = lon;
  plan.radiusNm = cfg.radiusNm;
  plan.cx = cx;
  plan.cy = cy;
  plan.r = r;
  plan.count = 0;
  for (int dy = -r; dy <= r; dy++)
    for (int dx = -r; dx <= r; dx++) {
      plan.order[plan.count][0] = dx;
      plan.order[plan.count][1] = dy;
      plan.count++;
    }
  auto d2 = [](const int16_t* o) { return o[0] * o[0] + o[1] * o[1]; };
  for (int i = 1; i < plan.count; i++)  // insertion sort by distance, small list
    for (int j = i; j > 0 && d2(plan.order[j - 1]) > d2(plan.order[j]); j--) {
      int16_t a = plan.order[j][0], b = plan.order[j][1];
      plan.order[j][0] = plan.order[j - 1][0];
      plan.order[j][1] = plan.order[j - 1][1];
      plan.order[j - 1][0] = a;
      plan.order[j - 1][1] = b;
    }
  plan.next = 0;
  plan.failed = 0;
  plan.endedMs = 0;
  status = {0, plan.count, false};
  char path[48];
  for (int i = 0; i < plan.count; i++) {
    tilePath(path, sizeof path, cx + plan.order[i][0], cy + plan.order[i][1]);
    if (LittleFS.exists(path)) status.have++;
  }
  Serial.printf("ground: %d of %d tiles around home on flash\n", status.have, status.want);
}

static bool download(int tx, int ty) {
  char url[160], path[48], tmp[48];
  snprintf(url, sizeof url, "https://tiles.maps.eox.at/wmts/1.0.0/s2cloudless-2023_3857/default/g/%d/%d/%d.jpg",
           GROUND_ZOOM, ty, tx);
  tilePath(path, sizeof path, tx, ty);
  snprintf(tmp, sizeof tmp, "/ground/%d/part", GROUND_ZOOM);
  WiFiClientSecure client;
  client.setInsecure();  // public imagery; skip certificate pinning
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(10000);
  if (!http.begin(client, url)) {
    Serial.printf("ground: tile %d,%d: http.begin failed\n", tx, ty);
    return false;
  }
  int code = http.GET();
  bool ok = false;
  if (code == 200) {
    File f = LittleFS.open(tmp, "w");
    if (f) {
      int n = http.writeToStream(&f);
      f.close();
      // A real JPEG, however small: open ocean compresses to under 1 KB, so size
      // alone can't tell a tile from an error page. Check the JPEG start marker.
      bool jpeg = false;
      if (n > 100) {
        File r = LittleFS.open(tmp, "r");
        uint8_t head[3] = {};
        if (r) {
          r.read(head, 3);
          r.close();
        }
        jpeg = head[0] == 0xFF && head[1] == 0xD8 && head[2] == 0xFF;
      }
      ok = jpeg && LittleFS.rename(tmp, path);
      if (!ok) {
        LittleFS.remove(tmp);
        Serial.printf("ground: tile %d,%d: wrote %d bytes, not kept\n", tx, ty, n);
      }
    } else {
      Serial.printf("ground: tile %d,%d: can't open %s for writing\n", tx, ty, tmp);
    }
  } else {
    Serial.printf("ground: tile %d,%d failed (%d %s), heap %u, largest block %u\n", tx, ty, code,
                  http.errorToString(code).c_str(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
  }
  http.end();
  return ok;
}

static volatile bool centreOn;
static volatile float centreLat, centreLon;
void groundSetCentre(bool on, float lat, float lon) {
  centreLat = lat;
  centreLon = lon;
  centreOn = on;
}

#ifdef JPEG_CACHE
// Once every planned tile is on flash, read them all into the PSRAM cache in one
// go (nearest first), so drawing never has to touch flash: on the RGB panel any
// flash access stalls the screen. One burst of glitches at boot instead of one
// per tile as the view wanders.
static void preloadTiles() {
  static uint32_t doneVer;
  if (plan.next < plan.count || doneVer == version) return;
  doneVer = version;
  uint32_t t0 = millis();
  int loaded = 0, cached = 0;
  bool all = true;
  char path[48];
  for (int i = 0; i < plan.count; i++) {
    int tx = plan.cx + plan.order[i][0], ty = plan.cy + plan.order[i][1];
    size_t n;
    xSemaphoreTake(jpegLock, portMAX_DELAY);
    bool have = jpegGet(tx, ty, n) != nullptr;
    xSemaphoreGive(jpegLock);
    if (have) {
      cached++;
      continue;
    }
    tilePath(path, sizeof path, tx, ty);
    uint8_t* data = nullptr;
    n = readFile(path, &data);
    if (!n) continue;  // not on flash (download failed or flash full): a miss is right
    xSemaphoreTake(jpegLock, portMAX_DELAY);
    bool kept = jpegPut(tx, ty, data, n);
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
  if (!LittleFS.totalBytes()) return;  // no filesystem
  Settings cfg = settingsGet();
  if (centreOn) {
    cfg.lat = centreLat;
    cfg.lon = centreLon;
  }
  float lat = roundf(cfg.lat * 100) / 100, lon = roundf(cfg.lon * 100) / 100;
  if (lat != plan.lat || lon != plan.lon || cfg.radiusNm != plan.radiusNm) replan(cfg);
  uint32_t start = millis();
  int fetched = 0;
  char path[48];
  while (plan.next < plan.count && fetched < 4 && millis() - start < 8000) {
    int tx = plan.cx + plan.order[plan.next][0], ty = plan.cy + plan.order[plan.next][1];
    tilePath(path, sizeof path, tx, ty);
    if (LittleFS.exists(path)) {
      plan.next++;
      continue;
    }
    if (LittleFS.totalBytes() - LittleFS.usedBytes() < KEEP_FREE + 40 * 1024) {
      if (!status.full) Serial.printf("ground: flash full at %d of %d tiles\n", status.have, status.want);
      status.full = true;
      plan.next = plan.count;
      break;
    }
    plan.next++;
    if (!download(tx, ty)) {
      // Move on: one bad tile mustn't hold up the rest (or keep the flash busy
      // retrying, which on the RGB panel means a glitching screen). The whole
      // plan is walked again in RETRY_MS for whatever is still missing.
      plan.failed++;
      break;
    }
    fetched++;
    status.have++;
    version++;
  }
  if (plan.next >= plan.count && plan.failed) {
    if (!plan.endedMs) {
      plan.endedMs = millis() | 1;  // a pass ended with failures: wait, then retry
    } else if (millis() - plan.endedMs > RETRY_MS) {
      Serial.printf("ground: retrying %d missing tiles\n", plan.failed);
      plan.next = 0;
      plan.failed = 0;
      plan.endedMs = 0;
    }
  }
#ifdef JPEG_CACHE
  preloadTiles();
#endif
  if (fetched && plan.next >= plan.count)
    Serial.printf("ground: %d of %d tiles on flash, %u KB free\n", status.have, status.want,
                  (unsigned)((LittleFS.totalBytes() - LittleFS.usedBytes()) / 1024));
}

#else
void groundDownloadStep() {}
void groundSetCentre(bool, float, float) {}
#endif
