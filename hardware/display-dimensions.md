# 4.3" ESP32-S3 display: mechanical reference

Source: [ES3C43P_outline.pdf](ES3C43P_outline.pdf), the LCM outline drawing for the lcdwiki
ES3C43P (QDtech, rev V1.0, 2026-01-24), from
https://www.lcdwiki.com/4.3inch_ESP32-S3_800x480. **I assume this is the Hosyond board but
haven't confirmed it.** Check the outline and hole spacing with calipers before printing.
Unmarked tolerance is ±0.2 mm.

Coordinates are in mm, **viewed from the front (screen side)**. The origin is the PCB's
top-left corner, x runs right and y runs down. The drawing's back view is mirrored, and
the numbers below are already converted to front-view coordinates.

## Outline
- PCB: 123.00 x 74.00, corner radius R3, 1.60 thick
- Mounting holes: Ø3.2 (Ø5 pad), centres 3.50 in from each edge, so 116.00 x 67.00 centre to centre.
  They sit outside the glass, so a bezel can screw or rest on the PCB front face.

## Glass and display (front)
| Feature | x from left | x from right | y from top | Size (w x h) |
|---|---|---|---|---|
| Touch glass (TP) | 8.53 | 8.43 | 3.13 | 106.04 x 67.74 |
| Viewing area (VA) | 13.53 | 13.43 | ~7.2-7.7 | 96.04 x 54.36 |
| Active pixels (AA) | 14.07 | 13.89 | ~7.2-7.7 | 95.04 x 54.36 (spec table says 53.86 tall) |

The drawing gives the VA and AA tops as 7.72 and 7.22 without saying which is which, and
both are drawn 54.36 tall. Size the bezel window from the VA, about 96 x 54.4, and leave
margin or measure. The display is roughly centred: x centre ~61.5, y centre ~34.6.

## Stack-up (side view, front to back)
- 1.78 touch glass, 3.00 LCD, 1.50 gap/adhesive, 1.60 PCB: 7.87 from the glass front to the PCB back
- Parts on the back stick out 3.40 behind the PCB. **Total depth is 11.27.**
- The PCB front face is about 6.27 behind the glass front. That's how deep a standoff from
  the bezel to the PCB needs to be.

## Edge features (front-view coordinates)
- **Wi-Fi antenna** (module PCB antenna) on the **right edge**, y 15.05-33.97, extending 6.86 in
  from the edge. Keep metal and thick material away from it, and don't put a screw or a metal
  bracket over it.
- **USB-C** on the **left edge**, centre y ≈ 33.7 from the top (40.28 from the bottom).
- **1.25 mm 4-pin JST** on the left edge, centre 23.38 from the bottom.
- **Bottom edge**, measured from the left edge: JST connectors at x 15.95, 30.43 and 49.48;
  microSD slot centred at x ≈ 71.8 (the card inserts from the bottom edge).
- **BOOT / RESET buttons** on the back, 5.72 in from the right edge, centres 21.12 and 31.14
  from the bottom. Leave a pinhole or an open back if you want reset access once it's closed up.
- A camera FPC connector sits on the back near the module.

## 3D reference model
`uv run hardware/make_board_model.py --render` builds `hardware/model/`:
- `board_reference.3mf`: every part as a separate coloured body, keep-outs included. Import this into your CAD tool.
- `<part>.stl`: one file per body. `board_all_parts.stl` is everything physical merged into one.
- `keepout_back.stl` (3.4 mm behind the PCB, open at the four hole pads for standoffs) and
  `keepout_antenna.stl`: subtract these from the enclosure or check it against them.
- `viewing_area.stl`: a 0.05 mm plate on the glass that marks the visible area. Size the bezel window from it.
- `preview.png`: front, back and iso renders.

Model frame: origin at the PCB centre on its back face, +Z toward the viewer, +X right
when looking at the screen. The glass front is at z = 7.88 and the tallest back part reaches z = -3.40.
The outline, holes, glass, window and stack-up come straight from the drawing. Connector,
module and button sizes are estimated envelopes (about ±0.5 mm); edit the constants at the
top of the script once you've measured the real board.
