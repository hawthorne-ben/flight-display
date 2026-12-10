# Aircraft Sprite Pipeline Proposal

Design for generating and rendering consistent, livery-accurate high-3/4 aircraft sprites on the ES3C43P (`flight-display`), replacing or supplementing the procedural top-down silhouettes in `planes.cpp` as a post-MVP upgrade.

## Goals

- Show recognizable airline liveries (tail fin, fuselage wordmark, engines, upper-deck hump) instead of top-down white roofs.
- Match the visual language of `clouds.cpp` (2×2-pixel block ordered-dithered RGB565) with zero black ink outlines or mixed pixel sizes.
- Keep the USGS ground north-up and centered on the aircraft's real lat/lon so local Seattle geography stays recognizable and `clouds.cpp` / `ground.cpp` need no rotation changes.
- Make asset generation repeatable via a scripted Gemini API pipeline (`GEMINI_API_KEY`) rather than ad-hoc prompting.

## Visual & Layout Decisions

- **Single locked high front-3/4 pose:** ~45° elevation, camera ahead and starboard (nose toward lower-right, tail toward upper-left). Never shows the backside of the plane; keeps livery and wingspan legible on a 4.3" (`800×480`) panel.
- **Floating portrait over north-up map:** Separate the 3/4 aircraft visually from the scrolling north-up ground using the existing soft drop shadow and `glowSprite()` halo, plus a subtle ground ring/heading pip at `(PLANE_CX, PLANE_CY)` indicating true `trackDeg` so the viewer reads it as a hero aircraft floating above a live local map rather than crabbing sideways.
- **Optional 2-pose upgrade later:** If horizontal mismatch ever feels distracting on westbound flights, add a second nose-left master per airframe (flipped text breaks simple horizontal mirroring). Start with 1 pose.
- **No AI pixelation:** Generate clean, un-outlined, matte flat-shaded high-res masters from the Gemini API, then apply the 2×2-block Bayer-dithered raster aesthetic deterministically in Python. Asking an image model to pixelate introduces inconsistent pixel grids ("mixels") and stray outlines across runs.

## Repository Layout (`tools/sprites/`)

```text
tools/sprites/
├── fleet.json          # Airframe CAD ratios, variant aliases, and priority (type, airline) list
├── generate.py         # Two-stage Gemini API generator (blank masters -> painted liveries)
├── build.py            # Deterministic rasterizer: alpha clean, scale, Bayer dither, pack .spr + contact sheet
├── anchors/            # Git-tracked: 1 style anchor + ~10 QA'd blank white airframe masters
│   ├── style_anchor.png
│   ├── B738_WHITE.png
│   ├── B748_WHITE.png
│   └── ...
├── refs/               # Flat airline tail/logo references (reuses/supplements firmware logos)
└── raw/                # Gitignored raw API outputs (<TYPE>_<ICAO>.png); cached across runs
```

## Stage 1 & 2: Two-Stage Gemini API Pipeline (`generate.py`)

Uses the `google-genai` Python SDK with `GEMINI_API_KEY` from the environment (never committed).

### Stage 1: Blank Airframe Masters (~10 images, QA once)

Generate one all-white, unmarked master per core airframe (`B738`, `B748`, `B77W`, `B789`, `A320`, `A359`, `E175`, `DH8D`, `C172`, `HELI`).

- **Reference input:** `anchors/style_anchor.png` (locks the 45° front-3/4 camera angle, upper-left soft daylight, and un-outlined matte flat-shaded style).
- **Prompt parameters from `fleet.json`:** Exact length-to-wingspan ratio, wing sweep angle, engine count/placement, wingtip type (raked vs. blended winglet vs. sharklet), and distinctive geometry (e.g., 747-8i stretched upper deck, Q400 high wing + T-tail).
- **Output:** Saved to `anchors/<TYPE>_WHITE.png` and visually verified once before running Stage 2.

### Stage 2: Batch Livery Painting

Loop over `fleet.json` priority `(type, icao)` pairings (e.g., Seattle regulars: `B738_ASA`, `B739_ASA`, `E75L_QXE`, `B738_SWA`, `A321_DAL`, `A339_DAL`, `B748_DLH`, `B77W_ANA`, `B789_JAL`, `A359_BAW`, `B763_FDX`, `B748_CLX`, etc.).

- **Reference inputs (2 images per call):**
  1. `anchors/<TYPE>_WHITE.png` — pins exact pixel silhouette, camera angle, bounding box, and lighting.
  2. `refs/<ICAO>.png` — pins exact tail emblem and brand colors.
- **Prompt template:**

```text
Paint this exact aircraft in {airline_name} current livery using the brand colors and tail emblem from the second reference image. Preserve the exact camera angle, silhouette, proportions, lighting direction, and clean un-outlined matte flat-shaded illustration style of the first image verbatim. No black ink outlines, no fine panel seams, no sky, no ground, no drop shadow. Pure transparent background.
```

- **CLI ergonomics:**
  - Skip existing files in `raw/` by default so re-runs only generate newly added pairings.
  - Support `--only B748_DLH --force` to re-roll a single miss after checking the contact sheet.
  - Rate-limit requests politely and log model name + prompt hash in `raw/manifest.json` for reproducibility.

## Stage 3: Deterministic Rasterizer (`build.py`)

Converts every PNG in `anchors/*_WHITE.png` and `raw/*.png` into identical hardware-ready sprites:

1. **Alpha cleanup:** Remove any residual near-white fringe (1 px alpha threshold/erode on low-alpha halo pixels) and verify transparent background.
2. **Canonical bounding box & physical scaling:** Crop to non-zero alpha bbox, center inside a square canvas, and scale the occupied extent by `planeSizeFrac(type)` from `planes.h` (matching the 0.5–1.0 log-compressed relative scale so a Cessna or E175 reads smaller than a 747).
3. **2×2-block ordered dither (matching `clouds.cpp`):**
   - Lanczos-downscale to **`120×120`** (half of `HERO_PX = 240` on ES3C43P).
   - Apply a **4×4 Bayer ordered dither** down to **RGB565** (5-6-5 bits) on RGB channels; keep 8-bit alpha (`A8`) clean on the silhouette edge (or quantize alpha cleanly so edges don't shimmer).
   - Premultiply RGB565 by alpha to match `spriteComposite()` in `planes.h`.
4. **Contact sheet QA:** Render `tools/sprites/contact_sheet.png` showing all built sprites at 2× (`240×240`) over both a daytime Seattle USGS ground/cloud swatch and a nighttime swatch so bad liveries or halo artifacts jump out immediately.

## Binary Sprite Format (`.spr`)

Store sprites on the ES3C43P SD card under `/sprites/<TYPE>_<ICAO>.spr`. Span-packed rows skip transparent margins with zero decompression library overhead (~12–20 KB per `120×120` sprite; 50 liveries < 1 MB on SD):

```cpp
struct SprHeader {
  char magic[4];    // "SPR1"
  uint16_t w, h;    // 120, 120 (blitted 2x to 240x240 on ES3C43P)
  uint16_t flags;   // bit 0: premultiplied RGB565 + A8
  uint16_t reserved;
};
// Followed by `h` row headers: { uint16_t x0, x1; } (empty row: x0 == x1 == 0)
// Followed by packed row data for each non-empty row:
//   (x1 - x0) * uint16_t rgb565, then (x1 - x0) * uint8_t alpha
```

## Firmware Integration (`sprites.cpp` + `ui.cpp`)

- **Lookup fallback chain (on SD card):**
  1. `/sprites/<TYPE>_<ICAO>.spr` (exact match, e.g., `B748_DLH.spr`)
  2. `/sprites/<CANONICAL_TYPE>_<ICAO>.spr` (alias table in code, e.g., `B38M`/`B39M`/`B739` -> `B738`, `A20N`/`A21N` -> `A320`, `E75S`/`E75L` -> `E175`)
  3. `/sprites/<TYPE>_WHITE.spr` or `/sprites/<CANONICAL_TYPE>_WHITE.spr` (generic white airframe for unlisted airlines)
  4. Existing procedural `drawPlane()` in `planes.cpp` (if no SD card or file missing).
- **Lighting & night tint:** Load the active `120×120` sprite into PSRAM once when the aircraft changes (or `lightKey()` / `warmth` changes), apply the existing `dim565()` / `warm565()` / `tintPixels()` pass + `glowSprite()` halo, and composite 2× onto the framebuffer (`spriteComposite2x()`). Zero SD reads during animation frames.
- **Heading cue on north-up map:** Draw a quiet circular position marker + short `trackDeg` tick on the map layer at `(PLANE_CX, PLANE_CY)` beneath the sprite shadow so true heading stays unambiguous.
- **Settings toggle:** Add a `Sprite style` option in `settings.cpp` / `portal_page.h` (`3/4 Livery` vs. `Top-Down Vector`) so both modes remain testable without reflashing.

## Build & Verification Checklist

- [ ] Add `tools/sprites/fleet.json` with 1 test airframe (`B748`) and 1 test livery (`B748_DLH` + `B748_WHITE`).
- [ ] Run `generate.py` -> `build.py` and inspect `contact_sheet.png` over daytime and nighttime Seattle map swatches.
- [ ] Implement `sprites.cpp` (`SPR1` loader + `spriteComposite2x()`) and verify zero frame-time regression at `SKY_STEP_MS = 66` (~15 fps) on the ES3C43P.
- [ ] Verify night tint (`warmth`), golden-hour shift (`warm565`), and `glowSprite()` separation over both bright clouds and dark water.
- [ ] Expand `fleet.json` to the ~10 core airframes and top ~30–40 SEA airline pairings, QA via `contact_sheet.png`, and copy `/sprites/*.spr` to the SD card.
