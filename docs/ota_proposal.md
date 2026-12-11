# OTA Updates & Remote Recovery Proposal

Design for over-the-air firmware updates on the ES3C43P (`flight-display`), targeting unattended remote maintenance after the Dec 25 handoff. Resolves PRD §4.6 and Open Questions #2 and #3.

Revised after review: rollback now actually engages (the Arduino core's early confirm is overridden), the loop task is watched, a rejected release isn't retried every night, the local upload path is dropped, and the update runs in the flight task.

## Goals

- Push new features (January roadmap: approach map, Seattle specials, touch, sharper aircraft silhouettes) without touching the device.
- Survive bad updates, interrupted downloads, and power cuts without bricking the board.
- Keep firmware images public and secret-free (Wi-Fi, location, and preferences stay in NVS).
- Avoid adding a paid server or backend to maintain.

## Hosting & Manifest Format

Host releases on **GitHub Releases** in `hawthorne-ben/flight-display` (public, free, HTTPS, no auth). Each release attaches:

1. `flight-display-<version>.bin`: the compiled `es3c43p` app image (1.75 MB today; the `app0`/`app1` slots in `app3M_fat9M_16MB.csv` are 3.0 MB).
2. `manifest.json`, read from the stable URL `https://github.com/hawthorne-ben/flight-display/releases/latest/download/manifest.json`:

```json
{
  "version": "0.4.0",
  "url": "https://github.com/hawthorne-ben/flight-display/releases/download/v0.4.0/flight-display-0.4.0.bin",
  "sha256": "<64-char lowercase hex>",
  "size": 1834512
}
```

No `min_version`. A board below it could never update again, so every release must instead read NVS written by any older version and migrate it on boot. If a migration ever can't be written that way, publish an intermediate release first and let boards take it before the next one.

## Update Path: Scheduled Pull

There is no local upload endpoint. A form on the settings page would let anyone on the recipient's Wi-Fi flash firmware, and USB already covers bench work. Remote recovery is the pull below plus rollback.

- **When:** once a night in a quiet window (03:00 local, plus 0–30 min of `esp_random()` jitter), 10 minutes after boot, and on demand from a "Check for updates" button on the settings page (`POST /api/ota/check`; it only asks the board to check GitHub, so it can't install anything else).
- **Where it runs:** in the flight task (`fetchTask`, core 0), between polls. Only one TLS session is ever open, so internal RAM (88 KB free at its low point with flights up) isn't asked to hold two.
- **How (`ota.cpp`):**
  1. Fetch `manifest.json` with `esp_http_client` and the ESP-IDF root CA bundle (`esp_crt_bundle_attach`), following GitHub's redirects. Not `setInsecure()`.
  2. Skip unless `version` is newer than `FW_VERSION`, and isn't the version recorded as rejected (below).
  3. `esp_ota_begin()` on `esp_ota_get_next_update_partition(NULL)`, then stream the `.bin` in 4 KB chunks into `esp_ota_write()` and `mbedtls_sha256_update()`, feeding the task's heartbeat as it goes.
  4. Require HTTP 200, the manifest's `size`, and a matching SHA-256. On any failure, `esp_ota_abort()` and carry on with the current firmware.
  5. `esp_ota_end()`, `esp_ota_set_boot_partition()`, restart.
- **Screen:** a plain "Updating" card with progress while it downloads. Flash writes don't stall the panel's cache with `CONFIG_SPIRAM_XIP_FROM_PSRAM`, but that has to be checked by eye during a real update.

## Rollback & Watchdogs

`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` is already set in the Arduino base sdkconfig, so no new flags are needed. Two code changes make it work:

- **Stop the core confirming early.** With rollback enabled, `initArduino()` marks the running image valid before `setup()` unless the sketch defines `bool verifyRollbackLater() { return true; }` (`cores/esp32/esp32-hal-misc.c`). The sketch defines it.
- **Watch `loop()`.** Arduino leaves the loop task off the task watchdog; only IDLE on core 0 is watched. Call `enableLoopWDT()` in `setup()` and keep the timeout at 5 s (10 s at most), so a hung `loop()` resets the board. `TASK_STALL_MS` runs inside `loop()` and can't catch that.

### Confirmation

The new image is confirmed (`esp_ota_mark_app_valid_cancel_rollback()`) from `loop()` itself, once the first flight poll has returned 200 and `loop()` has kept running for 30 s (`OTA_CONFIRM_AFTER_MS`). Testing showed why it can't be the flight task's call: that task reached real data while a hung `loop()` was still waiting on the watchdog, confirmed the broken image, and left the board boot-looping on it.

Until then, anything that resets the board (a crash, the loop or IDLE watchdog, `TASK_STALL_MS`, `RESTART_AFTER_FAIL_MS`) reboots it while the image is still pending, and the bootloader goes back to the previous slot. A 3-minute deadline covers the rest: if the board has Wi-Fi credentials and the image still isn't confirmed 3 minutes after boot, it calls `esp_ota_mark_app_invalid_rollback_and_reboot()`.

### Not retrying a rejected release

After a rollback the old image boots with `esp_ota_get_last_invalid_partition()` set. It reads that partition's version (`esp_ota_get_partition_description()`) and stores it in NVS with the date. The check skips that version for 7 days, then tries once more. A bad release costs one reboot a week, not one a night, and a good release that rolled back because the Wi-Fi was down at the wrong moment still gets installed later.

## Remote Diagnostics

The serial log is gone after a remote reboot, so keep an 8-entry ring in NVS: reset reason (`esp_reset_reason()`), `FW_VERSION`, the wall-clock time when known, and OTA events (installed, confirmed, rolled back, checksum mismatch). `/api/state` returns it and the settings page shows it under "Diagnostics", so a phone screenshot from the recipient shows what happened.

## Release Workflow

`tools/release.sh <version>`:

1. Checks that `FW_VERSION` in `config.h` matches `<version>`, the tree is clean, and `secrets.h` is absent.
2. Builds `pio run -e es3c43p`.
3. Writes `manifest.json` (version, URL, size, SHA-256 of `.pio/build/es3c43p/firmware.bin`).
4. With `--publish`, uploads both with `gh release create v<version>`. Without it, stops after writing them, so a release can be tested from a local server first.

For bench tests a serial command (`ota url <manifest url>`) points the check at another manifest until the next reboot; plain HTTP is allowed only through that command.

## Test Checklist (Before Dec 25)

Run on board 1, 2026-12-11, against a local server (`tools/release.sh --base-url`, serial `ota url`):

- [x] First boot of an OTA slot reports `PENDING_VERIFY`, and the image is confirmed after the first good poll.
- [x] A valid update from a local manifest installs (1.9 MB in about 14 s), reboots and confirms.
- [x] A manifest with a wrong `sha256` aborts with no disruption.
- [x] A deliberately broken image (`-DOTA_TEST_HANG`: `loop()` hangs at 6 s) hits the loop watchdog, rolls back, and the next check skips that version.
- [x] An image that never sees flight data (`-DOTA_TEST_NODATA`) rolls back at the 3-minute deadline.
- [x] Wi-Fi, location and preferences survive upgrades and rollbacks (the board reconnects and polls straight away).
- [x] Over TLS: the GitHub manifest URL answers (404 with no releases yet), and a GitHub redirect is followed with the CA bundle.
- [ ] The panel doesn't tear during `esp_ota_write()` (needs eyes on the screen).
- [x] A real GitHub release installs from the stable manifest URL: v0.4.1, about 23 s, confirmed 30 s after restart.
  The first attempt (v0.4.0) found a bug: a fast TLS download starved core 0's idle task and the
  watchdog restarted the board. Fixed in 0.4.1 by pausing 2 ms between 4 KB chunks.
