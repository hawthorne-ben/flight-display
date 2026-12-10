// ES3C43P bring-up: prove the RGB panel, colour order, geometry and backlight
// before the real firmware gets a backend. Not part of the product.
//
// Build with the firmware's PlatformIO setup (from firmware/), so the panel gets
// the same ESP-IDF settings as the product:
//   PLATFORMIO_SRC_DIR=bringup_es3c43p pio run -e es3c43p -t upload --upload-port /dev/cu.usbserial-XXX
// It still builds with arduino-cli (FQBN in board.h's history), but on that build
// the 'f' and 'w' stress tests tear the screen: that's what the PlatformIO build fixes.
//
// BOOT button (or 'n' + Enter over serial at 115200) steps through the patterns.
// Serial commands:
//   n            next pattern
//   p <MHz>      rebuild the panel at this pixel clock (default 16)
//   e            toggle the pixel-clock edge (falling <-> rising)
//   b <gpio>     drive this pin as the backlight (default 2)
//   l <0-255>    backlight level
// Stress toggles, to find what upsets the panel (each prints on/off):
//   w            Wi-Fi: join the network saved by the main firmware, download in a loop
//   m            PSRAM: copy 768 KB blocks continuously on core 1 (like drawing)
//   f            flash: erase + write a sector of the coredump partition every 100 ms
//                (leaves junk there: the firmware's next boot logs a core dump size error)
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <esp_partition.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <WiFi.h>
#include <SD.h>
#include <SPI.h>
#include <driver/gpio.h>
#include <soc/gpio_reg.h>

// Pins from the LCD Wiki ES3C43P spec, table 4.2. Same map as the Sunton 8048S043.
static constexpr int PIN_DE = 40, PIN_VSYNC = 41, PIN_HSYNC = 39, PIN_PCLK = 42;
// RGB565 bit order: data line 0 is B0 ... 4 is B4, 5..10 G0..G5, 11..15 R0..R4.
static const int DATA_PINS[16] = {8, 3, 46, 9, 1,          // B0..B4
                                  5, 6, 7, 15, 16, 4,      // G0..G5
                                  45, 48, 47, 21, 14};     // R0..R4
static constexpr int PIN_BOOT = 0;
static constexpr int W = 800, H = 480;

static esp_lcd_panel_handle_t panel;
static uint16_t* fb;
static uint32_t pclkHz = 15500000;  // the panel rejects 12 MHz (drops into its own colour test)
static int bounceLines = 20;  // 0 = none (DMA straight from PSRAM, like the vendor demo)
static bool pclkNeg = true;
static int blPin = -1;
static int pattern = 0;
static constexpr int PATTERNS = 4;

static void setBacklightPin(int pin) {
  if (blPin >= 0) ledcDetach(blPin);
  blPin = pin;
  if (pin < 0) return;
  ledcAttach(pin, 5000, 8);
  ledcWrite(pin, 255);
  Serial.printf("backlight: GPIO%d, PWM 5 kHz, full\n", pin);
}

static bool makePanel() {
  if (panel) {
    esp_lcd_panel_del(panel);
    panel = nullptr;
    fb = nullptr;
  }
  esp_lcd_rgb_panel_config_t cfg = {};
  cfg.clk_src = LCD_CLK_SRC_DEFAULT;
  cfg.timings.pclk_hz = pclkHz;
  cfg.timings.h_res = W;
  cfg.timings.v_res = H;
  // Sunton 8048S043 values; the vendor docs don't state any.
  cfg.timings.hsync_pulse_width = 4;
  cfg.timings.hsync_back_porch = 8;
  cfg.timings.hsync_front_porch = 8;
  cfg.timings.vsync_pulse_width = 4;
  cfg.timings.vsync_back_porch = 8;
  cfg.timings.vsync_front_porch = 8;
  cfg.timings.flags.pclk_active_neg = pclkNeg;
  cfg.data_width = 16;
#if ESP_IDF_VERSION_MAJOR >= 6
  cfg.in_color_format = LCD_COLOR_FMT_RGB565;
  cfg.out_color_format = LCD_COLOR_FMT_RGB565;
#else
  cfg.bits_per_pixel = 16;
#endif
  cfg.num_fbs = 1;
  // DRAM bounce buffers between PSRAM and the LCD DMA: keeps the panel fed when
  // Wi-Fi or the CPU are also using PSRAM (otherwise the image drifts).
  cfg.bounce_buffer_size_px = W * bounceLines;
  cfg.dma_burst_size = 64;
  cfg.hsync_gpio_num = (gpio_num_t)PIN_HSYNC;
  cfg.vsync_gpio_num = (gpio_num_t)PIN_VSYNC;
  cfg.de_gpio_num = (gpio_num_t)PIN_DE;
  cfg.pclk_gpio_num = (gpio_num_t)PIN_PCLK;
  cfg.disp_gpio_num = GPIO_NUM_NC;
  for (int i = 0; i < 16; i++) cfg.data_gpio_nums[i] = (gpio_num_t)DATA_PINS[i];
  cfg.flags.fb_in_psram = 1;
  esp_err_t err = esp_lcd_new_rgb_panel(&cfg, &panel);
  if (err == ESP_OK) err = esp_lcd_panel_reset(panel);
  if (err == ESP_OK) err = esp_lcd_panel_init(panel);
  if (err == ESP_OK) err = esp_lcd_rgb_panel_get_frame_buffer(panel, 1, (void**)&fb);
  Serial.printf("panel: %s, pclk %.1f MHz, %s edge, bounce %d lines, fb %p\n", esp_err_to_name(err), pclkHz / 1e6,
                pclkNeg ? "falling" : "rising", bounceLines, fb);
  return err == ESP_OK && fb;
}

static inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
}

static void fillRect(int x, int y, int w, int h, uint16_t c) {
  for (int j = y; j < y + h && j < H; j++)
    for (int i = x; i < x + w && i < W; i++) fb[j * W + i] = c;
}

// 0: colour bars, then red/green/blue/grey ramps: checks the bit order.
static void drawBars() {
  static const uint16_t bars[8] = {rgb(255, 255, 255), rgb(255, 255, 0), rgb(0, 255, 255), rgb(0, 255, 0),
                                   rgb(255, 0, 255),   rgb(255, 0, 0),   rgb(0, 0, 255),   rgb(0, 0, 0)};
  for (int i = 0; i < 8; i++) fillRect(i * 100, 0, 100, 240, bars[i]);
  for (int x = 0; x < W; x++) {
    uint8_t v = x * 255 / (W - 1);
    for (int y = 240; y < 300; y++) fb[y * W + x] = rgb(v, 0, 0);
    for (int y = 300; y < 360; y++) fb[y * W + x] = rgb(0, v, 0);
    for (int y = 360; y < 420; y++) fb[y * W + x] = rgb(0, 0, v);
    for (int y = 420; y < 480; y++) fb[y * W + x] = rgb(v, v, v);
  }
}

// 1: 1 px white border, 50 px grid, a coloured square in each corner
// (top-left red, top-right green, bottom-left blue, bottom-right yellow): checks
// that nothing is cropped, shifted, mirrored or rotated.
static void drawGrid() {
  fillRect(0, 0, W, H, rgb(0, 0, 0));
  for (int x = 0; x < W; x += 50) fillRect(x, 0, 1, H, rgb(70, 70, 70));
  for (int y = 0; y < H; y += 50) fillRect(0, y, W, 1, rgb(70, 70, 70));
  fillRect(0, 0, W, 1, 0xFFFF);
  fillRect(0, H - 1, W, 1, 0xFFFF);
  fillRect(0, 0, 1, H, 0xFFFF);
  fillRect(W - 1, 0, 1, H, 0xFFFF);
  fillRect(4, 4, 40, 40, rgb(255, 0, 0));
  fillRect(W - 44, 4, 40, 40, rgb(0, 255, 0));
  fillRect(4, H - 44, 40, 40, rgb(0, 0, 255));
  fillRect(W - 44, H - 44, 40, 40, rgb(255, 255, 0));
  // Centre cross
  fillRect(W / 2 - 20, H / 2, 41, 1, 0xFFFF);
  fillRect(W / 2, H / 2 - 20, 1, 41, 0xFFFF);
}

// 2: fine detail: 1 px vertical stripes (left) and checkerboard (right):
// shimmer or smearing here means the pixel clock or its edge is wrong.
static void drawFine() {
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      bool on = x < W / 2 ? (x & 1) : ((x ^ y) & 1);
      fb[y * W + x] = on ? 0xFFFF : 0;
    }
}

// 3: plain white, with the backlight sweeping full -> off -> full (see loop).
static void drawWhite() { fillRect(0, 0, W, H, 0xFFFF); }

static const char* NAMES[PATTERNS] = {"colour bars + ramps", "grid + corners", "fine detail", "white, backlight sweep"};

static void show() {
  if (!fb) return;
  switch (pattern) {
    case 0: drawBars(); break;
    case 1: drawGrid(); break;
    case 2: drawFine(); break;
    case 3: drawWhite(); break;
  }
  // Frame buffer is in PSRAM behind the cache: write it back so DMA sees it.
  esp_lcd_panel_draw_bitmap(panel, 0, 0, W, H, fb);
  Serial.printf("pattern %d: %s\n", pattern, NAMES[pattern]);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.printf("\nES3C43P bring-up\nchip %s rev %d, %d cores, %lu MHz\n", ESP.getChipModel(), ESP.getChipRevision(),
                ESP.getChipCores(), (unsigned long)ESP.getCpuFreqMHz());
  Serial.printf("flash %u MB, PSRAM %u KB (free %u KB), heap free %u KB\n", (unsigned)(ESP.getFlashChipSize() >> 20),
                (unsigned)(ESP.getPsramSize() >> 10), (unsigned)(ESP.getFreePsram() >> 10),
                (unsigned)(ESP.getFreeHeap() >> 10));
  pinMode(PIN_BOOT, INPUT_PULLUP);
  // SD slot (CS 10, MOSI 11, SCLK 12, MISO 13): with a card in and the slot
  // never initialised, the panel lost its picture (its own colour test took over);
  // the vendor demo brings the card up at boot and never had the problem.
  SPI.begin(12, 13, 11, 10);
  bool sd = SD.begin(10, SPI, 4000000);
  Serial.printf("sd: %s", sd ? "card ok" : "no card / failed");
  if (sd) Serial.printf(", %.1f GB, type %d", SD.cardSize() / 1e9, SD.cardType());
  Serial.println();
  setBacklightPin(2);
  if (makePanel()) show();
  xTaskCreatePinnedToCore(wifiTask, "wifi", 8192, nullptr, 1, nullptr, 0);
  xTaskCreatePinnedToCore(memTask, "mem", 4096, nullptr, 1, nullptr, 1);
  xTaskCreatePinnedToCore(flashTask, "flash", 4096, nullptr, 1, nullptr, 1);
  Serial.println("BOOT or 'n' = next pattern; p <MHz>, e, b <gpio>, l <0-255>; stress: w, m, f");
}

static volatile bool stressWifi, stressMem, stressFlash;
static bool autoCycle = false;  // stress cycle: grey none, blue wifi, green psram, red flash, white all
static bool matrix = false;  // set true to re-run the clock/buffer matrix  // any serial command or BOOT press stops it
static volatile uint32_t wifiBytes, memLoops, flashLoops;

static void wifiTask(void*) {
  char ssid[33] = {}, pass[65] = {};
  Preferences p;
  if (p.begin("cfg", true)) {
    p.getString("ssid", ssid, sizeof ssid);
    p.getString("pass", pass, sizeof pass);
    p.end();
  }
  if (!ssid[0]) {
    Serial.println("wifi: no saved network");
    stressWifi = false;
    vTaskDelete(nullptr);
  }
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, pass);
  for (int i = 0; i < 100 && WiFi.status() != WL_CONNECTED; i++) delay(100);
  Serial.printf("wifi: %s, rssi %d\n", WiFi.status() == WL_CONNECTED ? "connected" : "not connected", WiFi.RSSI());
  NetworkClientSecure tls;
  tls.setInsecure();
  static uint8_t buf[4096];
  while (true) {
    if (!stressWifi || WiFi.status() != WL_CONNECTED) {
      delay(200);
      continue;
    }
    HTTPClient http;
    // A public satellite tile at a generic zoom-3 position, discarded after reading.
    http.begin(tls, "https://tiles.maps.eox.at/wmts/1.0.0/s2cloudless-2023_3857/default/g/3/2/3.jpg");
    if (http.GET() == 200) {
      NetworkClient* st = http.getStreamPtr();
      uint32_t t = millis();
      while (http.connected() && millis() - t < 5000) {
        int n = st->readBytes(buf, sizeof buf);
        if (n <= 0) break;
        wifiBytes += n;
      }
    }
    http.end();
  }
}

static void memTask(void*) {
  static const size_t N = 768 * 1024;
  uint8_t* a = (uint8_t*)heap_caps_malloc(N, MALLOC_CAP_SPIRAM);
  uint8_t* b = (uint8_t*)heap_caps_malloc(N, MALLOC_CAP_SPIRAM);
  while (true) {
    if (!stressMem || !a || !b) {
      delay(100);
      continue;
    }
    memcpy(b, a, N);
    memcpy(a, b, N);
    memLoops++;
    delay(1);
  }
}

static void flashTask(void*) {
  const esp_partition_t* part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
  static uint8_t buf[4096];
  while (true) {
    if (!stressFlash || !part) {
      delay(100);
      continue;
    }
    memset(buf, flashLoops & 0xFF, sizeof buf);
    esp_partition_erase_range(part, 0, 4096);
    esp_partition_write(part, 0, buf, sizeof buf);
    flashLoops++;
    delay(100);
  }
}

static void command(String s) {
  s.trim();
  if (s.length()) matrix = false;
  if (s.length() && autoCycle) {
    autoCycle = false;
    stressWifi = stressMem = stressFlash = false;
  }
  if (s == "n") {
    pattern = (pattern + 1) % PATTERNS;
    show();
  } else if (s.startsWith("p ")) {
    pclkHz = (uint32_t)(s.substring(2).toFloat() * 1e6);
    if (makePanel()) show();
  } else if (s == "e") {
    pclkNeg = !pclkNeg;
    if (makePanel()) show();
  } else if (s.startsWith("b ")) {
    setBacklightPin(s.substring(2).toInt());
  } else if (s.startsWith("l ")) {
    if (blPin >= 0) ledcWrite(blPin, s.substring(2).toInt());
    Serial.printf("backlight level %d\n", (int)s.substring(2).toInt());
  } else if (s == "g") {
    // Read the LCD pads back while the panel runs: each should toggle (data
    // lines only where the picture changes). A line stuck high or low points at
    // a short or a damaged pin; all toggling points past the chip, at the panel.
    static const int pins[] = {PIN_PCLK, PIN_DE, PIN_HSYNC, PIN_VSYNC, 8, 3, 46, 9, 1, 5, 6, 7, 15, 16, 4, 45, 48, 47, 21, 14};
    static const char* names[] = {"PCLK", "DE", "HSYNC", "VSYNC", "B0", "B1", "B2", "B3", "B4", "G0", "G1", "G2",
                                  "G3", "G4", "G5", "R0", "R1", "R2", "R3", "R4"};
    for (int p : pins) gpio_input_enable((gpio_num_t)p);
    for (int i = 0; i < 20; i++) {
      int p = pins[i], high = 0, flips = 0, last = -1;
      for (int k = 0; k < 200000; k++) {
        uint32_t v = p < 32 ? REG_READ(GPIO_IN_REG) >> p : REG_READ(GPIO_IN1_REG) >> (p - 32);
        int b = v & 1;
        high += b;
        if (last >= 0 && b != last) flips++;
        last = b;
      }
      Serial.printf("  %-5s GPIO%-2d high %3d%%  flips %d%s\n", names[i], p, high / 2000, flips,
                    flips == 0 ? (high ? "  STUCK HIGH" : "  STUCK LOW") : "");
    }
  } else if (s == "w" || s == "m" || s == "f") {
    volatile bool& flag = s == "w" ? stressWifi : s == "m" ? stressMem : stressFlash;
    flag = !flag;
    Serial.printf("%s stress %s\n", s == "w" ? "wifi" : s == "m" ? "psram" : "flash", flag ? "ON" : "off");
  } else if (s.length()) {
    Serial.println("commands: n, p <MHz>, e, b <gpio>, l <0-255>");
  }
}

void loop() {
  static bool wasDown;
  static uint32_t downMs;
  bool down = digitalRead(PIN_BOOT) == LOW;
  if (down && !wasDown) downMs = millis();
  if (!down && wasDown && millis() - downMs > 30) command("n");
  wasDown = down;

  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      command(line);
      line = "";
    } else {
      line += c;
    }
  }

  // Backlight sweep on the white pattern: 4 s down, 4 s up.
  if (pattern == 3 && blPin >= 0) {
    uint32_t t = millis() % 8000;
    int level = t < 4000 ? 255 - (int)(t * 255 / 4000) : (int)((t - 4000) * 255 / 4000);
    ledcWrite(blPin, level);
  }
  // Timing matrix: each setting for 12 s, the grid with N white blocks along the
  // top saying which one is running. Panel in its own colour test = no blocks seen.
  static const struct { uint32_t hz; int bounce; } M[] = {
      {12000000, 20}, {15500000, 20}, {15500000, 0}, {12000000, 0}, {16000000, 10}};
  static int mi = -1;
  static uint32_t miMs;
  if (matrix && (mi < 0 || millis() - miMs > 12000)) {
    mi = (mi + 1) % 5;
    miMs = millis();
    pclkHz = M[mi].hz;
    bounceLines = M[mi].bounce;
    if (makePanel()) {
      drawGrid();
      for (int i = 0; i <= mi; i++) fillRect(120 + i * 110, 90, 80, 80, 0xFFFF);
      esp_lcd_panel_draw_bitmap(panel, 0, 0, W, H, fb);
    }
    Serial.printf("matrix %d: %.1f MHz, bounce %d\n", mi + 1, pclkHz / 1e6, bounceLines);
  }
  // Automatic stress cycle on the grid pattern, 15 s per step, with a big
  // coloured square in the middle saying which load is running:
  // grey none, blue Wi-Fi, green PSRAM copying, red flash writes, white all three.
  static int step = -1;
  static uint32_t stepMs;
  if (autoCycle && (step < 0 || millis() - stepMs > 15000)) {
    step = (step + 1) % 5;
    stepMs = millis();
    stressWifi = step == 1 || step == 4;
    stressMem = step == 2 || step == 4;
    stressFlash = step == 3 || step == 4;
    static const uint16_t cols[5] = {0x8410, 0x001F, 0x07E0, 0xF800, 0xFFFF};
    static const char* names[5] = {"none (grey)", "wifi (blue)", "psram (green)", "flash (red)", "all (white)"};
    pattern = 1;
    drawGrid();
    fillRect(W / 2 - 80, H / 2 - 80, 160, 160, cols[step]);
    esp_lcd_panel_draw_bitmap(panel, 0, 0, W, H, fb);
    Serial.printf("cycle: %s\n", names[step]);
  }
  static uint32_t lastReport;
  if (millis() - lastReport > 5000) {
    lastReport = millis();
    if (stressWifi || stressMem || stressFlash)
      Serial.printf("stress: wifi %lu KB, psram %lu copies, flash %lu writes\n", (unsigned long)(wifiBytes >> 10),
                    (unsigned long)memLoops, (unsigned long)flashLoops);
  }
  delay(10);
}
