// Host-preview stand-in for ESP-IDF's qrcode component: draws a QR-shaped placeholder
// (finder patterns + noise) so layouts can be checked. NOT scannable.
#pragma once
#include <stdint.h>
typedef const uint8_t* esp_qrcode_handle_t;
typedef struct { void (*display_func)(esp_qrcode_handle_t); int max_qrcode_version; int qrcode_ecc_level; } esp_qrcode_config_t;
#define ESP_QRCODE_ECC_LOW 0
#define ESP_QRCODE_CONFIG_DEFAULT() {nullptr, 10, ESP_QRCODE_ECC_LOW}
static inline int esp_qrcode_get_size(esp_qrcode_handle_t) { return 33; }
static inline bool esp_qrcode_get_module(esp_qrcode_handle_t, int x, int y) {
  auto finder = [](int fx, int fy) { int d = fx > fy ? fx : fy; return d == 0 || d == 2 || d == 3 ? (d != 1) : d < 3; };
  auto in = [&](int ox, int oy) { int fx = x - ox, fy = y - oy; return fx >= 0 && fx < 7 && fy >= 0 && fy < 7; };
  if (in(0, 0)) { int a = x < 3 ? 3 - x : x - 3, b = y < 3 ? 3 - y : y - 3; int d = a > b ? a : b; return d != 2; }
  if (in(26, 0)) { int a = x - 29 < 0 ? 29 - x : x - 29, b = y < 3 ? 3 - y : y - 3; int d = a > b ? a : b; return d != 2; }
  if (in(0, 26)) { int a = x < 3 ? 3 - x : x - 3, b = y - 29 < 0 ? 29 - y : y - 29; int d = a > b ? a : b; return d != 2; }
  (void)finder;
  return ((x * 7 + y * 13 + x * y) % 5) < 2;
}
static inline int esp_qrcode_generate(esp_qrcode_config_t* cfg, const char*) { cfg->display_func(nullptr); return 0; }
