# Where things stand (2026-12-10)

Board 1 (ES3C43P) runs everything below. Board 2 is still on an old build.
None of it is committed yet.

## Liveries: done

All 60 planned liveries are validated and on board 1's SD card (71 sprites with the
house livery and the 11 white airframes). The Q400 white master's T-tail is still a bit big.

## OTA

Built and tested on board 1 against a local server (docs/ota_proposal.md has the checklist).
Still to do: publish a real release (`tools/release.sh X.Y.Z --publish`, after bumping
FW_VERSION and pushing) to test the GitHub path, and watch the screen during an install
for tearing.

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
- Flash board 2: firmware (`pio run -e es3c43p -t upload`) and filesystem
  (`tools/fs/flash.sh s3 <port>`).

## Touch, as built

- Swipe right (pull in from the left) for earlier flights, left for later; the
  screen slides. "Back to live" button, or a minute untouched, returns.
- "Just missed <type>" on the nothing-nearby screen opens the last flight.
- Any touch shows a settings gear on the card for 8 s; it opens the settings QR
  with a "Change Wi-Fi" button. Factory reset stays on the physical button.
- Tap the plane: it flies off past the camera and comes back 5 s later.
- Not yet tried by hand: the gear, the slide and the fly-off.
