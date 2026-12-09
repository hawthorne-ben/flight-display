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
static constexpr int SLOTS = 6;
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
    size_t n = readFile(path, &data);
    if (n && jpeg->openRAM(data, (int)n, drawMcu)) {
      jpeg->setPixelType(RGB565_LITTLE_ENDIAN);
      jpeg->setUserPointer(slot->px);
      ok = jpeg->getWidth() == GROUND_TILE && jpeg->getHeight() == GROUND_TILE && jpeg->decode(0, 0, 0);
      jpeg->close();
    }
    free(data);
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
};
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
  if (!http.begin(client, url)) return false;
  int code = http.GET();
  bool ok = false;
  if (code == 200) {
    File f = LittleFS.open(tmp, "w");
    if (f) {
      int n = http.writeToStream(&f);
      f.close();
      ok = n > 1000 && LittleFS.rename(tmp, path);
      if (!ok) LittleFS.remove(tmp);
    }
  } else {
    Serial.printf("ground: tile %d,%d failed (%d)\n", tx, ty, code);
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
    if (!download(tx, ty)) break;  // try again next round
    plan.next++;
    fetched++;
    status.have++;
    version++;
  }
  if (fetched && plan.next >= plan.count)
    Serial.printf("ground: %d of %d tiles on flash, %u KB free\n", status.have, status.want,
                  (unsigned)((LittleFS.totalBytes() - LittleFS.usedBytes()) / 1024));
}

#else
void groundDownloadStep() {}
void groundSetCentre(bool, float, float) {}
#endif
