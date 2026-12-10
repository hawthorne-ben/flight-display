# OTA Updates & Remote Recovery Proposal

Design for over-the-air firmware updates on the ES3C43P (`flight-display`), targeting unattended remote maintenance after the Dec 25 handoff. Resolves PRD §4.6 and Open Questions #2 and #3.

## Goals

- Push new features (January roadmap: approach map, Seattle specials, touch, sharper aircraft silhouettes) without touching the device.
- Survive bad updates, interrupted downloads, and power cuts without bricking the board.
- Keep firmware images public and secret-free (Wi-Fi, location, and preferences stay in NVS).
- Avoid adding a paid server or backend to maintain.

## Hosting & Manifest Format

Host releases on **GitHub Releases** in `hawthorne-ben/flight-display` (public, free, HTTPS, no auth). Each release attaches:

1. `flight-display-<version>.bin` — compiled `es3c43p` app binary (~1.65 MB, fits inside the 3.0 MB `app0`/`app1` slots in `app3M_fat9M_16MB.csv`).
2. `manifest.json` — served at a stable URL (`https://github.com/hawthorne-ben/flight-display/releases/latest/download/manifest.json`):

```json
{
  "version": "0.4.0",
  "url": "https://github.com/hawthorne-ben/flight-display/releases/download/v0.4.0/flight-display-0.4.0.bin",
  "sha256": "<64-char lowercase hex>",
  "min_version": "0.3.0"
}
```

`min_version` lets a future release block a direct jump if an intermediate NVS migration is ever needed.

## Update Paths

### 1. Scheduled Pull (Primary)

- **When:** Once every 24 hours during quiet hours (default 03:00 local time, jittered by 0–30 min using `esp_random()`), or manually triggered from the settings page (`POST /api/ota/check`).
- **How (`ota.cpp`):**
  1. Fetch `manifest.json` over HTTPS using `esp_http_client` with ESP-IDF's built-in root CA bundle (`esp_crt_bundle_attach`). Do **not** reuse `client.setInsecure()` from `flights.cpp`.
  2. Compare `version` against `FW_VERSION` (semver comparison); skip if equal or older, or if `FW_VERSION < min_version`.
  3. Open the inactive OTA partition (`esp_ota_get_next_update_partition(NULL)`) and call `esp_ota_begin(target, OTA_SIZE_UNKNOWN, &ota)`.
  4. Stream the `.bin` in 4 KB chunks, feeding each chunk to both `esp_ota_write()` and `mbedtls_sha256_update()`. Pause sky animation while writing flash to avoid unnecessary PSRAM/bus pressure.
  5. Verify `http_status == 200`, `bytes_written > 0`, and computed SHA-256 matches `manifest.sha256`. On any mismatch or network error, call `esp_ota_abort(ota)` and keep running the current firmware.
  6. Call `esp_ota_end(ota)` and `esp_ota_set_boot_partition(target)`, then `ESP.restart()`.

### 2. Local Web Upload (Fallback)

- Add a firmware upload form on the settings page (`POST /api/ota/upload`, multipart `.bin`) for local recovery or bench testing on the same LAN.
- Stream directly into `esp_ota_write()` using `WebServer::upload()`, validate image header via `esp_ota_end()`, set boot partition, and reboot.

## Bootloader Rollback & Watchdog Safety

Add two flags to `custom_sdkconfig` in `firmware/platformio.ini`:

```ini
custom_sdkconfig =
  CONFIG_SPIRAM_XIP_FROM_PSRAM=y
  CONFIG_LCD_RGB_ISR_IRAM_SAFE=y
  CONFIG_ESP32S3_DATA_CACHE_64KB=y
  CONFIG_ESP32S3_DATA_CACHE_LINE_64B=y
  CONFIG_MBEDTLS_DEFAULT_MEM_ALLOC=y
  CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y
  CONFIG_ESP_TASK_WDT_INIT=y
  CONFIG_ESP_TASK_WDT_TIMEOUT_S=60
```

### Confirmation Milestone

Do **not** confirm the new image in `setup()`. Call `otaConfirmIfPending()` only after all three hold:

1. Display initialized and `loop()` is running.
2. Wi-Fi reached `NetMode::Online`.
3. First ADS-B position poll returned `200 OK`.

```cpp
void otaConfirmIfPending() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(running, &state) == ESP_OK &&
      state == ESP_OTA_IMG_PENDING_VERIFY) {
    esp_ota_mark_app_valid_cancel_rollback();
    Serial.println("ota: image confirmed");
  }
}
```

If a bad release crashes, hangs `loop()` (caught by the 60 s Task WDT), stalls `fetchTask` (caught by `TASK_STALL_MS`), or fails to get flight data for `RESTART_AFTER_FAIL_MS`, the board reboots while still `PENDING_VERIFY` and the bootloader automatically reverts to the previous working slot.

> **Note:** Check `esp_ota_get_state_partition()` against `ESP_OTA_IMG_PENDING_VERIFY` with a 2-minute boot deadline as well—if Wi-Fi credentials are valid (`settingsHaveWifi()`) and the new image hasn't confirmed within 2 minutes of boot, call `esp_ota_mark_app_invalid_rollback_and_reboot()` explicitly rather than waiting 20 minutes.

## Lightweight Remote Diagnostics (Optional, ~70 LOC)

When a remote unit self-reboots, the serial log is lost. Store a small 8-entry ring buffer in NVS (`err_ring`) recording:

- `esp_reset_reason()` on boot
- `FW_VERSION`
- Uptime and last error string before restart (e.g., `flight task stalled`, `ota sha mismatch`)

Expose the array in `/api/state` and render a collapsible "Diagnostics" section in the `portal_page.h` footer so a single phone screenshot from the recipient shows what happened.

## Release Workflow

Add a small helper script `tools/release.sh <version>`:

1. Verifies `FW_VERSION` in `config.h` matches `<version>` and `secrets.h` is absent.
2. Builds `pio run -e es3c43p`.
3. Computes SHA-256 of `.pio/build/es3c43p/firmware.bin` and generates `manifest.json`.
4. Uploads both artifacts via `gh release create v<version>`.

## Test Checklist (Before Dec 25)

- [ ] Build with `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` and verify `esp_ota_get_state_partition()` reports `PENDING_VERIFY` on first boot of an OTA slot.
- [ ] Pull a valid test release (`0.3.1`) from GitHub Releases; verify SHA-256 check, reboot, and automatic confirmation after first ADS-B `200 OK`.
- [ ] Pull a release with a deliberately wrong `sha256` in `manifest.json`; verify `esp_ota_abort()` and zero disruption.
- [ ] Flash a deliberately broken test image (e.g., infinite loop in `loop()` or broken Wi-Fi); verify Task WDT / 2-min deadline triggers automatic rollback to the previous working slot.
- [ ] Confirm NVS Wi-Fi credentials, location, preferences, and "seen" aircraft tables survive both upgrade and rollback intact.
