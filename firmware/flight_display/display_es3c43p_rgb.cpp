// Backend: LCD Wiki ES3C43P, 4.3" 800x480 IPS on the ESP32-S3's RGB LCD
// peripheral (esp_lcd, built into the core). The panel scans a frame buffer in
// PSRAM continuously; pushes copy the UI's canvas into it and write the cache
// back so the DMA sees the new pixels.
#include "board.h"
#if defined(BOARD_ES3C43P)

#include <Arduino.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <string.h>

#include "display.h"

static esp_lcd_panel_handle_t panel;
static uint16_t* fb;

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
  cfg.num_fbs = 1;
  // DRAM bounce buffers between PSRAM and the LCD DMA, so Wi-Fi and drawing
  // (also PSRAM-heavy) don't starve the panel into drifting.
  cfg.bounce_buffer_size_px = SCREEN_W * 20;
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
  if (err == ESP_OK) err = esp_lcd_rgb_panel_get_frame_buffer(panel, 1, (void**)&fb);
  Serial.printf("display: RGB panel %s, %dx%d, pclk %.1f MHz\n", esp_err_to_name(err), SCREEN_W, SCREEN_H,
                LCD_PCLK_HZ / 1e6);
  if (err != ESP_OK || !fb) return false;
  memset(fb, 0, SCREEN_W * SCREEN_H * 2);
  esp_lcd_panel_draw_bitmap(panel, 0, 0, SCREEN_W, SCREEN_H, fb);
  return true;
}

// Rows y..y+h of the frame buffer changed: write them back from the cache.
// (Drawing the frame buffer onto itself is how esp_lcd spells "sync this".)
static void flushRows(int16_t y, int16_t h) {
  esp_lcd_panel_draw_bitmap(panel, 0, y, SCREEN_W, y + h, fb + (size_t)y * SCREEN_W);
}

void displayPush(uint16_t* pixels) {
  if (!fb) return;
  memcpy(fb, pixels, SCREEN_W * SCREEN_H * 2);
  flushRows(0, SCREEN_H);
}

void displayPushRect(const uint16_t* pixels, int16_t x, int16_t y, int16_t w, int16_t h) {
  if (!fb) return;
  for (int16_t r = 0; r < h; r++)
    memcpy(fb + (size_t)(y + r) * SCREEN_W + x, pixels + (size_t)(y + r) * SCREEN_W + x, w * 2);
  flushRows(y, h);
}

void displaySetBrightness(uint8_t level) { ledcWrite(PIN_TFT_LITE, level); }

#endif
