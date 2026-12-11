# Where things stand (2026-12-10)

Board 1 (ES3C43P) runs everything below. Board 2 is still on an old build.
None of it is committed yet.

## Liveries: 57 of 60 done

Installed on board 1's SD card: 57 validated liveries, the house livery and all 11
white airframes (A380 added today), 68 sprites in all.

Still failing after 6 tries each (Hainan 4); they show the house livery for now:

| Livery | What keeps going wrong |
|---|---|
| `B77W_UAE` Emirates 777 | invents blended winglets (the 777-300ER has raked tips); flag on the tail laid out wrong; Arabic titles placed aft of the English ones |
| `B77W_EVA` EVA 777 | blended winglets again; the tail globe drawn inside a white circle |
| `B789_CHH` Hainan 787 | abstract swirl instead of the roc-and-pearl tail emblem; winglets; invented red and yellow ribbons |

Winglets are the common thread on the widebodies. Ideas for tomorrow:
- Say "raked wingtips, no winglets" in the airframe's geometry text for B77W and
  B789 in `tools/sprites/fleet.json`, and check the white masters don't already
  hint at winglets (the paint step copies the master).
- Tighten those three descriptions with what the check reported (above).
- Re-roll one at a time and look at the image before re-checking:
  `generate.py --force liveries --only <KEY>`, then `generate.py --force check --only <KEY>`,
  then `build.py --install` and `tools/fs/flash.sh s3 <port>`.

Also worth a re-roll at some point: the Q400 white master's T-tail came out too big.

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
