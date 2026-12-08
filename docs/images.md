# Aircraft and airline imagery: options

Status: proposal. Today the firmware draws vector silhouettes (`planes.cpp`) and a
brand-colour tile with the IATA code where the logo goes (`ui.cpp: drawLogo`).

## Aircraft (top-down view)

| Option | How | Pros | Cons |
|---|---|---|---|
| **A. Parametric vectors (current)** | 8 families of airframe, real proportions, drawn antialiased and rotated to the track | No storage, scales to 800x480 for free, tintable (fin takes the airline colour), rotation is the whole point | It's a family, not the exact type: an A320 and a 737 look the same |
| B. Per-type vector outlines | Polygon point lists per ICAO type (~60 types cover most of SEA/SFO traffic), traced from public top-down drawings, generated into a header | Recognisably the right model, still rotatable and tintable, a few KB each | Tracing effort; source drawings need a licence we can use (tar1090's markers are GPL) |
| C. Raster sprites on SD | Pre-rendered PNGs per type, rotated at draw time | Most detail (livery possible) | Rotating a raster looks soft at this size; liveries per airline x type is a big library |

Recommendation: keep A, add B for the 20-30 most common types at SEA over time.
The renderer already takes polygons, so B is a data change.

## Airline logos

| Option | Where | Pros | Cons |
|---|---|---|---|
| 1. **SD card, preloaded** | `/logos/ASA.png` etc. on the board's SD slot; PNGdec decodes into the canvas | Lots of space; you can swap or add logos by pulling the card; works offline | Needs the final board (the SD slot isn't wired on the Feather) |
| 2. Flash filesystem | LittleFS/FAT partition (the S3's 16 MB table already leaves 9 MB of FAT) | Works on both boards today; can be updated over the web page | Fewer logos fit than on SD; flashing them is a separate step |
| 3. Compiled in | Small RGB565 arrays in the firmware | Simplest code | Every logo change needs a reflash; uses OTA app space |
| 4. Fetch and cache | Download on first sighting from a logo source, save to SD/flash | Covers rare airlines automatically | Depends on a third-party URL staying up; licensing is murky; failures need a fallback anyway |

Recommendation: **1, with 2 as the dev stand-in.** Code against a tiny
`openAsset("logos/ASA.png")` layer that reads SD when present, the flash partition
otherwise, so the Feather and final board run the same UI. Keep the brand tile as
the fallback for anything missing. Prepare the logo set offline: square, 96x96 for
800x480 (44x44 here), on transparent or a brand-colour tile, converted by a script
in `tools/`. Treat 4 as a later "fill the gaps" extra, not the main source.

Licensing: airline logos are trademarks. Using them on a single private gift display
is low risk, but don't publish the logo pack in a public repo.
