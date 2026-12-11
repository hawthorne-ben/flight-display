// Backend: LCD Wiki ES3C43P, 4.3" 800x480 IPS on the ESP32-S3's RGB LCD
// peripheral (esp_lcd). The panel scans one of two frame buffers in PSRAM
// continuously. The UI draws straight into the hidden one and a push swaps them
// at the end of a scan, so a frame is never shown half-drawn (no tearing) and
// nothing is copied.
//
// The UI only repaints the rectangle it's about to push (the sky panel, mostly),
// so the hidden buffer has to match the shown one everywhere else first: it
// lags by the last push's rectangle, which displayDrawBuffer copies across
// unless this frame repaints it anyway.
#include "board.h"
#if defined(BOARD_ES3C43P)

#include <Arduino.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>

#include "display.h"

static esp_lcd_panel_handle_t panel;
// Three frame buffers: one scanned, one pushed and waiting for the next vsync,
// one to draw in. A new frame can start the moment the last one is pushed,
// rather than waiting up to a scan (~26 ms) for the swap.
static uint16_t* fbs[3];
static int cur = 0, prev = 1;      // the last buffer pushed, and the one before it
static uint32_t pushedAt[3];       // scans finished when each buffer was pushed
static volatile uint32_t scans;    // scans finished so far
static SemaphoreHandle_t scanDone;
static bool lastSet;

// The driver calls this when it has finished reading a frame buffer: after a
// swap, the old one is free to draw into.
static bool IRAM_ATTR onScanDone(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t*, void*) {
  BaseType_t woke = pdFALSE;
  scans++;
  xSemaphoreGiveFromISR(scanDone, &woke);
  return woke == pdTRUE;
}

bool displayBegin() {
  ledcAttach(PIN_TFT_LITE, 5000, 8);
  ledcWrite(PIN_TFT_LITE, 255);

  esp_lcd_rgb_panel_config_t cfg = {};
  cfg.clk_src = LCD_CLK_SRC_DEFAULT;
  cfg.timings.pclk_hz = LCD_PCLK_HZ;
  cfg.timings.h_res = SCREEN_W;
  cfg.timings.v_res = SCREEN_H;
  // The vendor docs give no timing; these match the vendor demo's (read from its
  // binary: Arduino_GFX, same pins, 4/8/8 both ways, falling edge, 15.5 MHz).
  cfg.timings.hsync_pulse_width = 4;
  cfg.timings.hsync_back_porch = 8;
  cfg.timings.hsync_front_porch = 8;
  cfg.timings.vsync_pulse_width = 4;
  cfg.timings.vsync_back_porch = 8;
  cfg.timings.vsync_front_porch = 8;
  cfg.timings.flags.pclk_active_neg = 1;
  cfg.data_width = 16;
#if ESP_IDF_VERSION_MAJOR >= 6
  cfg.in_color_format = LCD_COLOR_FMT_RGB565;
  cfg.out_color_format = LCD_COLOR_FMT_RGB565;
#else
  cfg.bits_per_pixel = 16;
#endif
  cfg.num_fbs = 3;
  // DRAM bounce buffers between PSRAM and the LCD DMA, so Wi-Fi and drawing
  // (also PSRAM-heavy) don't starve the panel into drifting.
  cfg.bounce_buffer_size_px = SCREEN_W * 10;  // x2 buffers, internal RAM: 32 KB
  cfg.dma_burst_size = 64;
  cfg.hsync_gpio_num = (gpio_num_t)PIN_LCD_HSYNC;
  cfg.vsync_gpio_num = (gpio_num_t)PIN_LCD_VSYNC;
  cfg.de_gpio_num = (gpio_num_t)PIN_LCD_DE;
  cfg.pclk_gpio_num = (gpio_num_t)PIN_LCD_PCLK;
  cfg.disp_gpio_num = GPIO_NUM_NC;
  static const int data[16] = PIN_LCD_DATA;
  for (int i = 0; i < 16; i++) cfg.data_gpio_nums[i] = (gpio_num_t)data[i];
  cfg.flags.fb_in_psram = 1;

  esp_err_t err = esp_lcd_new_rgb_panel(&cfg, &panel);
  if (err == ESP_OK) err = esp_lcd_panel_reset(panel);
  if (err == ESP_OK) err = esp_lcd_panel_init(panel);
  if (err == ESP_OK) err = esp_lcd_rgb_panel_get_frame_buffer(panel, 3, (void**)&fbs[0], (void**)&fbs[1], (void**)&fbs[2]);
  scanDone = xSemaphoreCreateBinary();
  esp_lcd_rgb_panel_event_callbacks_t cbs = {};
  cbs.on_frame_buf_complete = onScanDone;
  if (err == ESP_OK) err = esp_lcd_rgb_panel_register_event_callbacks(panel, &cbs, nullptr);
  Serial.printf("display: RGB panel %s, %dx%d, pclk %.1f MHz, 2 frame buffers\n", esp_err_to_name(err), SCREEN_W,
                SCREEN_H, LCD_PCLK_HZ / 1e6);
  if (err != ESP_OK || !fbs[0] || !fbs[1] || !fbs[2]) {
    fbs[0] = fbs[1] = fbs[2] = nullptr;
    return false;
  }
  for (int i = 0; i < 3; i++) memset(fbs[i], 0, SCREEN_W * SCREEN_H * 2);
  cur = 0, prev = 1;
  esp_lcd_panel_draw_bitmap(panel, 0, 0, SCREEN_W, SCREEN_H, fbs[0]);
  return true;
}

static int backIndex() { return 3 - cur - prev; }

uint16_t* displayDrawBuffer(int16_t x, int16_t y, int16_t w, int16_t h) {
  if (!fbs[2]) return nullptr;
  // The back buffer was pushed before `prev`; it's free once the panel has moved
  // on to `prev`, i.e. a scan has finished since `prev` was pushed.
  for (int i = 0; i < 4 && scans <= pushedAt[prev]; i++) xSemaphoreTake(scanDone, pdMS_TO_TICKS(30));
  uint16_t* back = fbs[backIndex()];
  // A partial frame: start from the last pushed screen (it's two pushes behind).
  bool full = x <= 0 && y <= 0 && x + w >= SCREEN_W && y + h >= SCREEN_H;
  if (lastSet && !full) memcpy(back, fbs[cur], (size_t)SCREEN_W * SCREEN_H * 2);
  return back;
}

const uint16_t* displayShownBuffer() { return lastSet ? fbs[cur] : nullptr; }

void displayPush(uint16_t* pixels) { displayPushRect(pixels, 0, 0, SCREEN_W, SCREEN_H); }

void displayPushRect(const uint16_t* pixels, int16_t x, int16_t y, int16_t w, int16_t h) {
  if (!fbs[1]) return;
  uint16_t* back = fbs[backIndex()];
  if (pixels != back) {  // drawn somewhere else: catch up, then copy it in
    back = displayDrawBuffer(x, y, w, h);
    for (int16_t r = 0; r < h; r++)
      memcpy(back + (size_t)(y + r) * SCREEN_W + x, pixels + (size_t)(y + r) * SCREEN_W + x, w * 2);
  }
  // Write the whole buffer back from the cache (the catch-up copy can be outside
  // this rectangle) and make it the one scanned from the next frame on.
  esp_lcd_panel_draw_bitmap(panel, 0, 0, SCREEN_W, SCREEN_H, back);
  const int b = backIndex();
  pushedAt[b] = scans;
  prev = cur, cur = b;
  lastSet = true;
}

void displaySetBrightness(uint8_t level) { ledcWrite(PIN_TFT_LITE, level); }

#endif
