# Where things stand (2026-12-10)

Board 1 (ES3C43P) runs everything below. Board 2 is still on an old build, on purpose.
None of it is committed yet.

## Liveries: done

All 60 planned liveries are validated and on board 1's SD card (71 sprites with the
house livery and the 11 white airframes). The Q400 white master's T-tail is still a bit big.

## OTA

Live: boards check the GitHub release nightly. v0.4.1 installed on board 1 from GitHub.
To release: bump FW_VERSION in config.h, commit and push, then `tools/release.sh X.Y.Z --publish`.
Still to check by eye: no screen tearing during an install. v0.4.0 is published but has the
download watchdog bug; no board runs it, and "latest" is 0.4.1.

## Before shipping

- `HISTORY_DEMO` in `firmware/flight_display/config.h` is 1 (a made-up Lufthansa
  747 in history at boot, for testing touch). Set it to 0.
- The serial status line is every 10 s and includes touch counters
  (`flight_display.ino`, `touchStats`); back to 30 s once touch is settled.
- Commit: firmware (scene, card UI, touch, history, slide, gear, fly-off, SD
  sprites), `tools/sprites/` (scripts and `fleet.json` only: raw output, refs,
  built sprites and contact sheets are gitignored), preview changes. Check
  `git status` for anything that shouldn't go in. The `.gitignore` "Local secrets"
  section wasn't added by Claude; leave it as it is.
- Not needed to ship: board 2 becomes the dev/personal unit. Once board 1 ships,
  assemble it, then flash firmware (`pio run -e es3c43p -t upload`) and filesystem
  (`tools/fs/flash.sh s3 <port>`).

## Touch, as built

- Swipe right (pull in from the left) for earlier flights, left for later; the
  screen slides. "Back to live" button, or a minute untouched, returns.
- "Just missed <type>" on the nothing-nearby screen opens the last flight.
- Any touch shows a settings gear on the card for 8 s; it opens the settings QR
  with a "Change Wi-Fi" button. Factory reset stays on the physical button.
- Tap the plane: it flies off past the camera and comes back 5 s later.
- Not yet tried by hand: the gear, the slide and the fly-off.
