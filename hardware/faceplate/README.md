# Faceplate

`uv run hardware/make_faceplate.py` regenerates everything here.

| File | What |
|---|---|
| `faceplate_plain.dxf` / `.png` | 150 x 100 mm plate, R4 corners; window 98.0 x 56.4 mm with R2 corners |
| `faceplate_window.dxf` / `.png` | Same plate, with an aircraft-cabin window (R14 corners) |

**Test print:** `uv run hardware/make_faceplate_test.py` writes
`hardware/model/faceplate_test.{stl,3mf,png}`: this plate scaled to a 2 in (50.8 mm) wide
window, 77.7 x 51.8 x 4 mm, to try the window chamfer and the rounded corners and edges.
Only the outline is scaled; the thickness, chamfer and rounding are full size. Print it
face up (back on the bed) so the front is the smooth top surface.

**Casting it (Jesmonite):** `uv run hardware/make_faceplate_mold.py` writes
`hardware/model/faceplate_mold.{stl,3mf,png}`, a pour mold for the same piece, cast face
down. The mold floor forms the front (chamfer and rounding), and the open top levels
into the flat back. It has a 1 mm floor, walls 5 mm above the fill line (marked by a
groove outside) and takes about 10 ml to the line. The cavity walls and the window island
have 2 degrees of draft above the rounding and chamfer so the casting lets go. Print it floor on the bed, no
supports; ironing and fine layers give a smoother front face.

The window is the display's viewing area plus 1 mm on every side. The glass around the
viewing area is black, so the extra millimetre only absorbs tolerance. The window sits
20 mm from the top, which leaves a slightly deeper chin. There are **no holes**: the
plate sticks to the printed frame with VHB tape. Because of that, only the window size
depends on the drawing; where the board sits is set by the frame, not the plate.

The PNGs show the board behind the plate. The Wi-Fi antenna (red) sits under the right
side of the plate.

**Cabin-window variant:** the R14 corners hide about 3 mm of each display corner, roughly
25 px at 800x480. The 800x480 layout has to keep text out of the corners.

## Ordering a metal (or acrylic) plate from SendCutSend

1. Upload the `.dxf` on sendcutsend.com. When it asks for units, choose **millimetres**,
   then check it reads 150 x 100 mm.
2. Material: whatever they list at about 1.5 mm (0.060-0.063"):
   - **Brass:** warm and classic. Brush it with a Scotch-Brite pad in one direction,
     then wax it.
   - **Aluminium:** raw, or anodized or powder-coated black. A finish adds a few days.
   - **Fastest:** raw brass or raw aluminium with no extra operations.
3. Add **a non-metal copy to the same order**, such as black acrylic or G10 if they list
   them. A metal plate over the PCB antenna can weaken Wi-Fi; the non-metal copy is the
   backup.
4. Services: none. Order 2 of whichever you'll finish by hand, so one can be practice.
5. Shipping: pick the option whose **delivery date at checkout** lands by about
   Dec 17-18, leaving time for finishing and assembly before the 25th.

**Wi-Fi check once it arrives:** the serial status line prints `rssi`. Compare it with
and without the plate held in place. If it drops by more than about 10 dB, or the
connection gets flaky, use the non-metal plate. Jesmonite and concrete don't affect Wi-Fi.

## Cast faceplate (Jesmonite or concrete)

About 10 mm thick, cast into a 3D-printed mould and bonded to a black printed frame.
Each cast is about 200 g of Jesmonite. Design notes for the mould:

- **Window edge:** chamfer it, wider at the front. A square 10 mm window edge hides
  about 6 mm of the screen when viewed 30° off-axis. Or thin the plate to a 3 mm lip
  around the window.
- **Which side is the face:** cast face-down, so the visible face copies the mould floor.
  Print the floor flat on the bed: a textured PEI sheet gives a matte stone finish, and
  smooth glass gives a smooth one.
- **Mould construction:** separate walls screwed to the floor so it can come apart, plus
  about 2° of draft on the window island.

### Shopping list

**Jesmonite route** (lighter, finer detail, takes colour)
- Jesmonite AC100 starter kit, 2-5 kg (powder plus liquid). It mixes 2.5 : 1 by weight,
  so 2 kg gives about 8 casts, enough for test pours.
- Pigment: Jesmonite pigments, or a water-based acrylic pigment at no more than about 2%.
  For terrazzo, break up a cured test cast in a contrasting colour and add the chips.
- Reinforcement: Jesmonite chopped fibre or quadaxial glass-fibre mat for the back layer.
  The rails around the window are only 20-26 mm wide.

**Concrete route** (heavier, greyer, more imperfection)
- CTR Rapid Set Cement All, available at hardware stores. It's fine enough for thin casts
  and sets fast.

**For either**
- Mould release: paste wax (Meguiar's Mirror Glaze #8) or a spray release such as Mann
  Ease Release 200.
- Digital scale (1 g or better), graduated plastic mixing cups, silicone spatulas and
  stir sticks.
- Something to shake out bubbles: tap the mould, or use an orbital sander or electric
  toothbrush against its side.
- Nitrile gloves, a dust mask for the powder, and safety glasses.
- Wet/dry sandpaper (120, 220, 400) and a sanding block.
- Sealer: Jesmonite sealer, or a matte water-based polyurethane.
- 3M VHB tape or 5-minute epoxy to bond the plate to the frame.
- A small bubble level, so the mould sits flat while it cures.
