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
static uint16_t* fbs[2];
static int front;           // the buffer being scanned
static bool swapPending;    // a push asked for a swap; the old front isn't free until the scan ends
static SemaphoreHandle_t scanDone;
static int16_t lastX, lastY, lastW, lastH;  // what the last push changed
static bool lastSet;

// The driver calls this when it has finished reading a frame buffer: after a
// swap, the old one is free to draw into.
static bool IRAM_ATTR onScanDone(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t*, void*) {
  BaseType_t woke = pdFALSE;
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
  cfg.num_fbs = 2;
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
  if (err == ESP_OK) err = esp_lcd_rgb_panel_get_frame_buffer(panel, 2, (void**)&fbs[0], (void**)&fbs[1]);
  scanDone = xSemaphoreCreateBinary();
  esp_lcd_rgb_panel_event_callbacks_t cbs = {};
  cbs.on_frame_buf_complete = onScanDone;
  if (err == ESP_OK) err = esp_lcd_rgb_panel_register_event_callbacks(panel, &cbs, nullptr);
  Serial.printf("display: RGB panel %s, %dx%d, pclk %.1f MHz, 2 frame buffers\n", esp_err_to_name(err), SCREEN_W,
                SCREEN_H, LCD_PCLK_HZ / 1e6);
  if (err != ESP_OK || !fbs[0] || !fbs[1]) {
    fbs[0] = fbs[1] = nullptr;
    return false;
  }
  for (int i = 0; i < 2; i++) memset(fbs[i], 0, SCREEN_W * SCREEN_H * 2);
  front = 0;
  esp_lcd_panel_draw_bitmap(panel, 0, 0, SCREEN_W, SCREEN_H, fbs[0]);
  return true;
}

uint16_t* displayDrawBuffer(int16_t x, int16_t y, int16_t w, int16_t h) {
  if (!fbs[1]) return nullptr;
  if (swapPending) {
    xSemaphoreTake(scanDone, pdMS_TO_TICKS(100));  // a scan is ~26 ms
    swapPending = false;
  }
  uint16_t* back = fbs[front ^ 1];
  // Bring the hidden buffer up to date with the last push, unless this frame
  // repaints all of it anyway (the sky panel, frame after frame).
  bool covered = lastX >= x && lastY >= y && lastX + lastW <= x + w && lastY + lastH <= y + h;
  if (lastSet && !covered) {
    const uint16_t* src = fbs[front];
    for (int16_t r = lastY; r < lastY + lastH; r++)
      memcpy(back + (size_t)r * SCREEN_W + lastX, src + (size_t)r * SCREEN_W + lastX, lastW * 2);
  }
  return back;
}

void displayPush(uint16_t* pixels) { displayPushRect(pixels, 0, 0, SCREEN_W, SCREEN_H); }

void displayPushRect(const uint16_t* pixels, int16_t x, int16_t y, int16_t w, int16_t h) {
  if (!fbs[1]) return;
  uint16_t* back = fbs[front ^ 1];
  if (pixels != back) {  // drawn somewhere else: catch up, then copy it in
    back = displayDrawBuffer(x, y, w, h);
    for (int16_t r = 0; r < h; r++)
      memcpy(back + (size_t)(y + r) * SCREEN_W + x, pixels + (size_t)(y + r) * SCREEN_W + x, w * 2);
  }
  // Write the whole buffer back from the cache (the catch-up copy can be outside
  // this rectangle) and make it the one scanned from the next frame on.
  esp_lcd_panel_draw_bitmap(panel, 0, 0, SCREEN_W, SCREEN_H, back);
  // Clear a completion from before the swap: the next one is the switch itself.
  xSemaphoreTake(scanDone, 0);
  front ^= 1;
  swapPending = true;
  lastX = x, lastY = y, lastW = w, lastH = h;
  lastSet = true;
}

void displaySetBrightness(uint8_t level) { ledcWrite(PIN_TFT_LITE, level); }

#endif
