# KYS art by original picture ID

The baseline gives you **one PNG per original picture ID**. Look up the
bank and picture number, position that PNG with the supplied pivot and draw
it at the supplied scale. Keep your own maps, walkability and events. Your
renderer does not need to know which scene is on screen. No additional
tile IDs, shaders, scene layers or neighbor rules are required.

Start with `smp/1235.png`, `smp/1236.png` and `smp/1237.png`. They are
the three adjacent pieces of one canopy bed. Install Pillow and run
`python read_tiles.py bed.png` in a pack that includes these IDs. The
example uses only the PNGs and their pivots. It needs no Dragon executable,
original archives, saved games or authoring files.

| Archive | Folder | Meaning |
|---|---|---|
| smp / sdx | smp | Scene, event and actor pictures |
| wmp / wdx | wmp | Battle map and stance pictures |
| mmap.grp / mmap.idx | mmap | Overworld and inventory |
| eft.grp / eft.idx | eft | Absolute effect frame number |
| hdgrp.grp / hdgrp.idx | hdgrp | Portrait |
| fightNNN.grp / fightNNN.idx | fight/fightNNN | Local pose number for that head |

The file stem is the decimal, zero-based picture ID inside its bank.
For example, an original scene picture word of 2470 selects `smp/1235.png`.
Divide packed positive picture words by two once. Keep all negative sentinels,
empty layers and invisible collision markers as the engine defines them.
Never apply that division to already decoded picture IDs or EFT frame indices.
Check both the bank and the raw record CRC32 in `source` before substituting
art from a different mod. If an entry is absent or differs, use your own asset.

Each folder has an `index.txt` of `id:x,y` pivots in logical pixels.
`index.json` also gives the independent image path, scale, physical pixel
dimensions and optional extras. For an original 36 by 18 grid and cell (i,j),
draw the image at the following logical top left. Multiply by your display
density after subtracting the camera. Draw at width/scale by height/scale.

```
left = originX + 18 * (j - i) - x
top  = originY +  9 * (i + j) - y - elevation
```

Pivots are effective, zero-based positions. The original RLE header correction
has already been applied. Preserve the original placement and z-order even
when a painted image has a different bounding box. A 4× image uses 144 by 72
physical pixels per logical tile. Use premultiplied-alpha filtering for scaling.

## Portraits

Use the original head number directly. In the Dragon pack,
`hdgrp/93.png` is a 240 × 240 transparent picture for a 60 × 60 logical
portrait. Its pivot is at the lower left, `(0, 60)`. This baseline works
with the ordinary numbered lookup. The R head number also selects a
fighter bank, so keep it unchanged.

The optional Dragon export adds `hdgrp/portraits/<head>-<key>.png` and
`roles` and `speakers` in `hdgrp/index.json`. Alternate files inherit
their numbered entry's geometry and source CRC. Match the zero-based R
array index, numeric head and all ten unmodified name bytes. For example,
the following uses an original 182-byte record from R497.

```python
from read_tiles import Tiles

faces = Tiles(".", "hdgrp")
numbered_face = faces.portrait(93)
head = int.from_bytes(record[2:4], "little", signed=True)
role_face = faces.portrait(head, 497, record[8:18])
```

For a literal script dialogue, use
`faces.speaker(head, script, talk, raw, roles)`. Pass the full packed
talk record before decoding and a dictionary mapping each available R
index to `(head, record[8:18])`. The script, talk, original head and
CRC32 must match. When `first` and `last` are both `-1`, use the
script-only key. Otherwise all inclusive role rows must agree on one
alternate. Missing or mismatched evidence keeps the numbered face.
The baseline omits this extra artwork and metadata entirely.

## Fight and effect packs

For an idle actor look up `wmp/(BEGIN_BATTLE_ROLE_PIC + head * 4 + face).png`.
Dragon's offset is 2553. The fight archive uses the actor's original
`HeadNum` and five R motion counts. For action `s`, facing `f` and tick `i`,
use `4 * sum(counts[:s]) + f * counts[s] + i`. Facings 0 through 3 point
up-right, down-right, up-left and down-left. The PNGs already include
their correct facing and calibration. Preserve the original sound, hit
and damage timing. A missing action uses the local game's original strip.

For EFT use `clips` in `eft/index.json` to look up the absolute `start`
and `count`. Tick each targeted cell after its original delay. Draw
`eft/(start + localTick).png`. Keep transparent holds in the timeline.
An unassigned raw frame is available only by ID. The last frame must
never be inferred from the length of the directory.

For a Dragon export with the R140 split, the numbered images still show
游駒's polearm. The `fighters.feng-qingyang` object on each WMP stance
and fight140 pose supplies a separate PNG relative to the bank directory,
with its own dimensions, scale, pivot and feet. Check the
[R140 guard](COMBAT.md#separate-appearances-for-fighter-140) before selecting it.

With the optional Dragon metadata, `feet` contains up to two planted sole
positions relative to the anchor in logical pixels. An empty list means
the fighter is airborne. An optional `accent` describes effect light and
sparks. Its x, y and radius use logical pixels, color is 0xRRGGBB, strength
uses 0–255 and age is zero-based. These fields can be ignored. The PNGs
contain no projected ground shadows or additional scene lights.

## Render a map in Python

Install Pillow with `python -m pip install Pillow`. If your pack includes
scene IDs 36 and 179, try `python pure_map.py water.png --example`.
This builds a new L-shaped pond on a lawn, using no game data.

If you have all 60 static pictures for the opening village you can render
your own original map file. Substitute the path to your local data.

```sh
python pure_map.py room.png --map path/to/allsin.grp --scene 70 --at 31 9
python pure_map.py pond.png --map path/to/allsin.grp --scene 70 --at 31 25
python pure_map.py map.png --map path/to/allsin.grp --scene 70 --whole
```

For a local example with a separate `village.json`, omit `--map`. That
file contains the original placements in draw order, stored as
[ID, i, j, elevation, layer]. Keep local layouts private. This static
renderer does not add characters, animated events or lighting. In camera
views `--extend` repeats the outermost ground past the map edge.

## Assemble the main map

An export containing the world bank includes `world_map.py`. It needs only
Pillow, the numbered `mmap/` folder and your own `earth.002`, `surface.002`
and `building.002`. These are 480 × 480 little-endian signed 16-bit layers.
The examples use engine X,Y (row, column). Omit `--player` to see just the map.

```sh
python world_map.py pass.png --resource path/to/resource --at 337 224 --player 2515
python world_map.py coast.png --resource path/to/resource --at 244 387 --player 3719
python world_map.py ice.png --resource path/to/resource --at 60 62 --density 4
python world_map.py village.png --resource path/to/resource --at 235 358 --player 2508 --world-view standard
```

* Draw ground and surface in diagonal traversal order. The next ground
  diamond covers the far ends of some surface pieces. Drawing all the
  surfaces in a late pass changes the shape of paths and bridges.
* The MMAP baseline preserves the dimensions and pivot of the original
  picture in logical pixels. Every record has a `depthOffset`. Sort
  buildings by `(i + j + depthOffset) * 1024 + j`. In Dragon the offset is
  `-ceil(logicalWidth / 36) - trunc((y + 2 - logicalHeight) / 9)` where
  `y` is the exported zero-based pivot. Truncate toward zero. Keep this
  offset even if you trim empty padding from the PNG.
* Insert the player at its cell in place of that cell's building. Use
  depth offset zero for the player, including boats. Do not always draw
  the player last. Replicate the tie handling in `sort_buildings` for exact
  Dragon overlap. Preserve transparency when drawing trees and shadows.
* Keep the entries in `sortOnly` in the list of buildings during sorting,
  using the supplied offsets. Skip them at draw time. Dragon's MMAP 478
  and 2500 are 1 × 1 records. Removing an invisible record too early can
  reverse two overlapping trees with equal depth. When zooming in, keep
  the wide camera's building candidates until after the sort for the
  same reason. Only rasterize the visible part of the map.
* Leave old collision data alone. The original `buildx.002` and `buildy.002`
  are footprint references, independent of the painted silhouettes.
  Dragon uses `buildx` for the anchor column and `buildy` for the row.
* Assemble at the original image density before filtering a smaller
  viewport. Independently filtering transparent diamond edges can leave
  seams. The standalone reader and classic game default to `--world-view wide`
  (800 × 450). Use `--world-view standard` (640 × 360) to match the HD game
  default, or `close` (512 × 288) to zoom in further. Choose `--density`
  1, 2 or 4 independently of the camera.

## Optional Dragon extensions

`catalog.json` records the profile. A baseline pack has none of these
optional images. A Dragon pack includes the same base PNGs and adds
variants, occlusion and connected tiles. Add `--connected` to the Python
command to see the alternate pictures. The script works without SDL.

* A mask in `masks/` is grayscale. Values at least 128 hide actors behind the
  object. A transparent shadow must not write depth. For a maskless object
  use its alpha.
* A grid in `variants/` contains period by period complete frames. Select
  column i modulo period and row j modulo period. The numbered base PNG
  remains usable on its own.
* The baseline can also include placement metadata. Each `assemblies`
  group lists [ID, relative i, relative j] for an object
  split over several placements. Keep every part at that offset. A bamboo
  wall's `ports` bits 1, 2, 4 and 8 connect to -i, +j, +i and -j respectively.
* A `tilesets` entry selects a complete alternative for one original ID
  and layer. Find an origin cell where every `match` rectangle agrees
  with the original IDs and elevations are zero. Rectangles default to
  dx=0, dy=0, w=1, h=1 and layer=0. Layer 1 checks objects. For each
  matching ID within the rule's target rectangle, take one equal cell
  from the sheet starting at (col,row). When `phaseX` or `phaseY` is
  set, use the corresponding map coordinate modulo the column or row
  count in place of the local offset. Later rules win. The selected
  image uses its own pivot and replaces that single draw. The default
  fallback is a grid variation, then the base PNG. See `choices()` in
  `pure_map.py`. Sunlight and pond reflections in this example are
  painted into optional Dragon images. They are static.
* EFT `clips` use the original start and count. Render the numbered frames
  as supplied. Additional particle directions are optional.

A catalog with `localOriginals` set to true also includes locally decoded
originals marked `kind=classic`. Keep those files private. The other entries
are cooked replacement images. Check the provenance and usage permissions of
the underlying assets before sharing a pack. These files are inputs for a
PNG loader. They do not replace the game's binary GRP and IDX archives.
