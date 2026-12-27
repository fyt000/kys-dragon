# Dragon biome kit · version 1

Use this optional layer with the matching original-ID HD pack. The first
pack supplies independently drawable images. This kit describes how to
shade and decorate those images at runtime. There are no scene-specific
coordinates, original game archives, event scripts or saves in the kit.

## Play

Extract the kit so that the selected directory contains `biome.json`.
With the native pack in `work/game/hd`, run from the Dragon repository root.

```powershell
./build/Release/kys-dragon.exe --mod work/game --biomes output/biomes
./build/Release/kys-dragon.exe --mod work/game --biomes output/biomes --light night --weather rain
./build/Release/kys-dragon.exe --mod work/game --biomes output/biomes --battle-biomes --fighters output/fighters
```

Use `--hd PATH` if the native pack is elsewhere. Omitting `--biomes` leaves
the normal HD path active. `--classic` selects original game art and cannot
be combined with the kit. Launch settings apply to desktop and native
capture. Shortcuts are available only in the running desktop game with a kit.
When exploring the world or a subscene, the selected setting appears briefly
above the map. Changing individual settings with the layer off keeps them
ready for the next time you press F6.

| Key | Command option | Effect |
| --- | --- | --- |
| F6 | Omit the kit to start without effects | Toggle the entire layer |
| F7 | `--weather auto\|clear\|rain\|snow\|mist\|dust` | Cycle weather |
| F8 | `--light golden\|day\|night\|cycle` | Cycle sun and moon lighting |
| F9 | `--no-reflections` | Disable reflected scenery, actors, lamplight and polished floors |
| F10 | `--no-details` | Restore base pond, plant and fixture artwork |

Golden hour and automatic weather are the defaults. Automatic weather
samples the visible terrain near the camera. More than one fifth snow
selects snowfall, more than half sand selects dust, and more than one
fifth tree coverage selects mist, in that order. Otherwise the air is
clear. Select rain explicitly. The daylight loop takes 12 real minutes.
`--at-ms N` fixes the decorative clock for comparisons, from 0 through
86400000 ms. It does not advance scripts or use gameplay random numbers.

This is an isometric, image-based renderer. Cast shadows and reflections
are projections of real cutouts. Their appearance depends on the supplied
pivots and visible surfaces. Sky color, foam, small glints and precipitation
remain when reflected objects are switched off. Shelter follows material
and placement information. It cannot infer every roof or enclosed space in
a custom map. The layer applies to world and subscene views, before labels
and UI. With `--battle-biomes` the battle draw order is scenery, environment,
then actors, effects and interface. Calibrated fighters can add floor contacts,
cast shadows and reflections. The fighter and EFT pictures remain separate.

## Use the data in another renderer

1. Start with the original maps, camera, sorting, draw layers, collision,
   elevation, sprite transparency, pivot and depth mask. A logical tile is
   36 × 18 pixels. The Dragon texture density is 4. Pivots are zero-based
   logical pixels measured from the picture's top left.
2. Load version 1 of `biome.json`. Look up `world` (MMAP) and `scene` (SMP)
   independently by `id`, the unscaled picture number. Check `source`
   against the unsigned CRC32 of the original archive record bytes. Skip
   absent, unknown, stale or mismatched bindings. Shield visible fallback
   pixels from any underlying surface effect. In battle, use the optional
   `battle` table. If absent or empty, reuse `scene` entries only when the
   original WMP record matches the registered source. WMP has no SMP height
   layer. Never assume that another mod shares Dragon's WMP and SMP IDs.
3. Read the `kind` index in `materials`. For a mixed picture, read its
   `mask` rectangle in `masks.png` instead. Rectangles are always
   [left, top, width, height] in atlas pixels. Width and height of a
   material mask equal the registered HD picture's physical dimensions.
   Use nearest sampling. Each RGB channel stores the same integer code.
   The last row begins with codes 0 through 15 in order. Check this strip
   to detect decoder color conversion before trusting the mask.
4. Collect visible material samples in the same order as the original
   pictures. The native renderer uses two samples per logical axis and
   keeps a separate ground layer under landmarks. Clip shadows, details
   and reflected colors to the surviving receiver. A later foreground
   draw owns its covered pixels. Keep original depth even when replacing
   the visible color of an aquatic plant.
5. Shade the composed map, then draw labels, text, menus and controls.
   Cache static geometry independently of weather. Invalidate the cache
   when placements, view, actor, detail settings or shadow direction change.

Material codes in order are `none`, `grass`, `sand`, `snow`, `water`, `soil`,
`paving`, `floor`, `cave`, `wall`, `tree`, `object`, `person`, `rock`, `road` and
`lily`. Code zero shields the artwork from shading. Floor and cave protect
interiors from rain and snow. An actor takes shelter from the surface at
its feet.

## Image fields

The twelve continuous textures wrap on both axes at 512 × 512. Anchor
them to projected map coordinates, before camera translation. Vary offset
and time independently for moving fields.

| File group | Content |
| --- | --- |
| `meadow.png`, `dunes.png`, `powder.png`, `waves.png` | Painted grass, sand, snow and water color |
| `ridges.png`, `frost.png` | Sand corrugations and snow texture |
| `canopy.png`, `cloud.png`, `mist.png` | Monochrome leaf shadows, cloud cover and drifting haze |
| `glints.png`, `foam.png`, `puddles.png` | Monochrome highlights, surf and wet ground |

`relief` selects a rectangle in the optional `relief.png` atlas. It has two
samples per logical pixel along each axis. Red is directional moonlight
response on the crown, ridge or eave. Green blends an embedded grass,
sand or snow footing into the actual underlying terrain. Blue marks water
inside a painted landmark, such as an oasis. All three channels are
intensities from 0 to 255. None can change alpha, collision or draw order.
Treat the green margin as part of the ground when locating the base of
a cast shadow. A little horizontal smoothing avoids projecting individual
blades of grass as long gaps in the shadow of a mountain.

World picture flags distinguish a few more surface treatments.

* `dune` requests a low shadow on the side away from the sun. On grass or
  snow, keep the relief but use the local ground color.
* `iceBank` marks mixed pictures where the `rock` pixels form the exposed
  face of an icy bank. Keep the other material codes unchanged.
* `flat` prevents low flower sprites from casting upright shadows.
* `bridge` projects the road silhouette a short distance onto open water.
  Limit the shadow to the water and keep the bridge deck and banks intact.

## Optional artwork

* `accents.png` is a 4 × 4 grid of transparent 128 × 128 cells. The four
  rows contain lanterns, lotus sources, meadow plants, then two further
  meadow plants and sand and snow details. Scatter from stable projected
  coordinates and clip to matching materials. Reserve the first row for
  fixtures. When a peg is marked `lantern`, attach its lamp only on grass
  or outdoor paving.
* `rims.png` is an 8 × 6 grid of 144 × 72 transparent pieces. Use pivot
  (17, 16) at density 4. For a level `pond` picture, set bits 1, 2, 4 and
  8 for uniform, level grass at −X, +X, −Y and +Y. A diagonal counts only
  if both adjacent sides are clear. The diagonals (−X,−Y), (−X,+Y),
  (+X,−Y), (+X,+Y) use 16, 32, 64 and 128. Find this code in `rims` to get
  the row-major cell number. Code zero is a transparent interior. The 256
  possible neighborhoods normalize to 47 cases. Draw the stone edging on
  the water side before placing objects.
* `lotus.png` is a 7 × 7 grid of 160 × 112 variants at density 4. Use
  `lotusPivot` and select column X mod 7, row Y mod 7. Only an `aquatic`
  picture in layer 1 on a level pond qualifies. In Dragon these records
  are SMP 1177 on SMP 179. Events and raised objects stay unchanged.

## Local lights

* An ordinary emitter is at (pivot X + `lightX`, pivot Y + `lightY`).
  `radius` is in logical pixels. `power` is an optional 0–255 intensity,
  default 255. Repeated candle racks use reduced power. A solid foreground
  wall blocks diffuse light from freestanding flames. A `sconce` casts
  across adjacent wall pieces. Attach emitters to the current event frame.
* `lantern` is a one-based selection from the first row of `accents.png`.
  Its light and artwork both follow the details switch. A `window` can
  emit warm light and specular reflections without an added sprite.
  `latticeSlope` of −1 or +1 selects a direction for the projected window
  pattern. Zero disables that pattern.
* `settlement` pictures carry `lights`, a list of [dx, dy] positions in
  logical pixels relative to the same picture pivot. The exporter checks
  them against the registered replacement alpha. Recheck the points and
  regenerate relief when changing an HD painting, even if the original
  record's CRC is unchanged. The engine uses the points only after dark.

## Capture and verification

The desktop CLI requires a new capture directory for every invocation.
A route is a sequence of actual game commands. For repeatable capture the
presentation clock defaults to zero, independent of the machine clock.

```powershell
./build/Release/kys_cli.exe --mod work/game --run examples/village.jsonl --capture tmp/pond-rain --steps 14 --size 1600x900 --biomes output/biomes --light night --weather rain --at-ms 2300 --ambient-frames 125 --interval-ms 40
./build/Release/kys_cli.exe --mod work/game --run examples/village.jsonl --capture tmp/scene-tour --steps 3 --size 960x540 --biomes output/biomes --scene-views
./build/Release/kys_cli.exe --mod work/game --run examples/world.jsonl --capture tmp/timings --steps 33,50 --biomes output/biomes --benchmark-frames 20
```

* `--ambient-frames` counts the initial PNG and up to 599 following frames.
  The default interval is 80 ms. Each view keeps the same game state and
  RNG. `frames.jsonl` records light, resolved weather, time and toggles.
* `--scene-views` renders one read-only camera per subscene after the first
  selected active-campaign capture. It preserves event placements and adds
  no player or teleport. Compare the same dimensions, camera coordinates
  and `sceneView.depthCrc` between runs. This checks the rendered block
  map at that viewpoint, not every possible player path or script state.
* `--battle-views` captures a read-only camera per WMP layout and records
  `battleView.depthCrc`. Compare HD with and without battle lighting at
  the same resolution. The source guide `tools/hd/COMBAT.md` covers the gallery.
* `--benchmark-route` keeps a renderer alive while walking a route and writes
  `drawMs` in each `frames.jsonl` row. Use this mode alone, without camera
  sweeps, motion or the repeated-frame benchmark. For example, use
  `--run examples/world.jsonl --capture tmp/walk --benchmark-route` with
  the native CLI and the same lighting settings for both runs.
* `--benchmark-frames N` records median and p95 CPU draw times for 1–600
  cached and invalidated frames in `timings.jsonl`. The measurement excludes
  PNG encoding and display presentation. It is not a display frame rate.
* Run `python -B -m tools.hd review-biomes output/biomes output/environment`
  with the local native HD pack to create an offline comparison. Optional
  `--movies` encodes silent 25 fps clips from the captured PNGs. The cycle
  clip is accelerated. Other clips use real-time intervals.

Keep private inspections separate from the kit. Supply your own game data
and check permissions before distributing artwork derived from other sources.
