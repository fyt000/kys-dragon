# Dragon biome kit · version 1

Use this optional layer with the matching original-ID HD pack. The first
pack supplies independently drawable images. This kit describes how to
shade and decorate those images at runtime. There are no scene-specific
coordinates, original game archives, event scripts or saves in the kit.

## Play

Install the native pack in `work/game/hd` and extract the kit beside it
at `work/game/biomes/biome.json`. Desktop, web and native capture load
that kit automatically for this mod, including battle maps. If the kit
is absent, HD art still works. Run from the Dragon repository root.

```powershell
./build/Release/kys-dragon.exe --mod work/game
./build/Release/kys-dragon.exe --mod work/game --light night --weather rain
./build/Release/kys-dragon.exe --mod work/game --no-biomes
./build/Release/kys-dragon.exe --mod work/game --biomes output/biomes --fighters output/fighters
```

Use `--hd PATH` if the native pack is elsewhere. `--biomes PATH` selects
an explicit kit in place of the installed one. `--no-battle-biomes` keeps
the layer in exploration only. `--battle-biomes` is still accepted.
`--classic` bypasses installed art. Environment controls require an active
kit. Shortcuts apply in the running game with a kit and keyboard focus.
When exploring the world or a subscene, the selected setting appears briefly
above the map. Changing individual settings with the layer off keeps them
ready for the next time you press F6.

| Key | Command option | Effect |
| --- | --- | --- |
| F6 | `--no-biomes` | Toggle the entire installed layer, or start without loading it from the CLI |
| F7 | `--weather auto\|clear\|rain\|storm\|snow\|mist\|dust` | Cycle weather |
| F8 | `--light golden\|day\|night\|cycle` | Cycle sun and moon lighting |
| F9 | `--no-reflections` | Toggle reflected scenery, actors, lamplight, polished floors and wet cave glints |
| F10 | `--no-details` | Toggle pond edging, plants, fixtures, rock textures, hot crust and motes. Keep lighting and shelter |

Golden hour and automatic weather are the defaults. Automatic weather
samples the visible terrain near the camera. More than one fifth snow
selects snowfall, more than half sand selects dust, and more than one
fifth tree coverage selects mist, in that order. Otherwise the air is
clear. After the first four minutes, the forecast changes every four
minutes. Snowfields and deserts can clear, while forests and open land
can see mist, rain or thunderstorms. Underground passages stay clear.
A change in forecast fades in over 12 seconds. Capture metadata reports
the target weather from the start of the transition. Lightning waits
until the storm has more than 75% of its full strength. After the first
strike (`--at-ms 4500`), storms include quiet intervals and occasional
distant follow-up bolts. The daylight loop takes 12 real minutes.
`--at-ms N` fixes the decorative clock for comparisons, from 0 through
86400000 ms. It does not advance scripts or use gameplay random numbers.

This is an isometric, image-based renderer. Cast shadows and reflections
are projections of real cutouts. Their appearance depends on the supplied
pivots and visible surfaces. Sky color, foam, small glints and precipitation
remain when reflected objects are switched off. Shelter follows material
and placement information. It cannot infer every roof or enclosed space in
a custom map. The layer applies to world and subscene views, before labels
and UI. The battle draw order is scenery, environment,
then actors, effects and interface. Calibrated fighters can add floor contacts,
cast shadows and reflections. The fighter and EFT pictures remain separate.

## Scrolling the world and scenes

Desktop and WebAssembly use the same C++ travel renderer. The world uses
the original tile IDs, variant coordinates and depth sort. A scene uses
the map's connected tiles, elevations, diagonal draw order and pixel depth
mask. Both produce an ordered list of pinned images before raster work
starts. The scene keeps event slots in that order, including hidden frames.
Changing an event picture leaves the connected terrain selection intact.

World travel uses the following camera distances. Scroll or press
`+` / `-` to change distance. Press `0` to restore Standard with HD art or
Wide with classic art. Clicks, the cursor and entrance labels follow the
displayed camera. Scenes keep their 800 × 450 logical view.

| `--world-view` | Logical area | Output limit for 2× art | Visible 4× source at 4K |
| --- | --- | --- | --- |
| `wide` (classic default) | 800 × 450 | 1600 × 900 | 3200 × 1800 |
| `standard` (HD default) | 640 × 360 | 1280 × 720 | 2560 × 1440 |
| `close` | 512 × 288 | 1024 × 576 | 2048 × 1152 |

Both maps use 2× art when the output fits within twice the logical width
and height. Larger outputs use 4× art. The light calculation uses a 2×
material grid. At 4×, the four source pixels in each material sample keep
their own colors. SDL filters the composed crop once at the display boundary.

### Preparing a moving view

The terrain extends seven walking steps past each edge of the camera
(126 logical pixels horizontally and 63 vertically). A new map can show
its first view after lighting just the camera and two steps on each side.
Stationary updates choose a wider margin based on recent work. Before a
predicted move reuses the unlit raster, the renderer fills the path to
that prediction at the original lighting time. A moving page retains all
seven steps so the player can turn back. The visible area and the
world-space weather pattern stay fixed.

One job at a time prepares a second page. The time to finish recent pages
determines how early to start the next one. Brief pauses between interpolated
steps keep the prediction alive. On short walks back and forth, the renderer can
center a page between the two turns. A prediction may be discarded without
replacing the displayed image. A jump or a walk past the remaining margin
can still require a synchronous update.

Both maps slide one unlit terrain raster in place. Replay newly exposed
strips and changed stamps in the overlap, comparing the actual image,
position and draw order before reusing a region. Distant changes keep
separate clips. Merge overlapping clips before drawing so transparent
edges blend only once. If a turn interrupts a slide, carry the unpainted
parts of those clips into the next pass, including shadow and reflection
receivers. A changing flame can reuse the surrounding light when its
position, offsets, radius, power, mounting and draw order all match.
Windows, lanterns and pond edges retain their full affected area.
Daylight, weather and particles use one clock for the complete page. Water
and glints can advance while the player stands still. The camera and
actor can update more often than lighting.

Each completed page keeps a small immutable crop of the unlit color,
materials and any scene depth around the player. The next terrain job can
move the full raster without changing the displayed crop. The world reuses
shoreline distances for people and boats. It replays nearby tiles in depth
order when foreground scenery can overlap the player or a mod needs a
larger area. In scenes the depth mask controls visibility, including the
partial reveal behind a wall. Both paths use the page's weather, clock and
projected coordinates.

The SDL texture stays resident. On a pan, upload the newly visible strips
and the old and new actor footprints. When a new lighting pass finishes,
upload the visible crop with a one-texel margin for filtering. Stage at
most 4 MiB of map pixels per upload, including any intersecting part of
the actor. Where the padded page exceeds SDL's maximum texture size,
keep a window around the crop and upload it again only when it reaches
a window edge.
Entrance labels and scene captions use the same font sizes and frame geometry
as the software compositor. SDL draws them over the resident page.

### Scheduling and capture

On MSVC the background pass uses up to half the hardware threads. Browsers
with shared memory use a bounded Web Worker pool. A single-threaded build
advances the same tile, material, filter and lighting passes in slices,
leaving time for the actor and display. No incomplete pass is displayed.
The render job reads pinned assets and a snapshot of the scene layout.
File access, input and SDL presentation stay on the calling thread.

Movement interpolates between accepted tiles. Scripted cameras and native
CLI captures keep exact positions. The direct path supports these views,
standalone art and palette-backed mods. CLI route timings include CPU
drawing and exclude SDL presentation. Measure live walking separately.

F9 removes reflections and keeps water moving. F6 disables the entire
layer. The numbered tiles themselves are static.

### Map changes

For an ordinary entrance, exit, jump or teleport, the GUI keeps the last
presented map texture. It draws the destination once, then fades the old
texture over it using a 200 ms smoothstep curve. Loading time comes before
the blend clock starts. This avoids a glimpse of the destination followed by
black. When a cached world view returns, waves and particles resume from
their last visible phase. The daylight cycle retains its own time.
A resize or modal dialog ends the transition. Explicit script fades,
battle fades and title screens follow their own cues. This works with the
original graphics and with the biome layer turned off.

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

## Rooms and caves

An optional `interiors.json` adds finishes to the version 1 manifest.
An older kit can omit the file. A renderer supporting only `biome.json`
can ignore the extra files. All placements come from the active layout.

* The object has `version` 1, a `scene` array, an optional `battle` array
  and an optional boolean `basalt`. Each row contains `id`, `source` and
  `finish`. Match the same bank and source CRC as the corresponding
  uniform material in `biome.json`. Window rows also need `slope`. Fail
  validation on duplicates, wrong materials, stale registrations or
  missing required fields. Dragon's shared WMP art uses the checked SMP
  fallback described above.
* A `floor` can be `stone`, `wood`, `carpet` or `hearth`. Distance to
  furniture and walls darkens the contact area. Polished stone and wood
  take reflections. Cloth stays matte. A `wall` flagged as a window can
  be `paper` or `grille`. Its `slope` of +1 or −1 selects the two 1:2
  isometric directions. Trace up to six cells inward along +X or +Y
  respectively. Stop at a partition, missing floor or map edge. Light
  falls on the floor and bounces onto sheltered objects.
* A `cave` can have ground finishes `ochre` and `slate` or cliff finishes
  `ochreFace` and `slateFace`. Use clearance from obstructions across the
  original layout to space openings. A natural rock face is required.
  Sealed masonry vaults rely on their lamps. Mask the black ceiling and
  foreground before projecting light. Keep texture coordinates and light
  origins fixed to the map when panning. Suppress copied floor beyond the
  boundary of an enclosed cavern.
* A `hearth` is ordinary carpet unless a four-connected, level patch
  touches registered slate and its remaining perimeter contains only
  slate or registered void. A mixed or unknown neighbor disqualifies the
  patch. Only real ground cells qualify. Do not promote raised tiles,
  events or copies made to fill the view. Apply connected ember texture
  to the patch, then let the glow fade over visible slate. Dragon uses
  this rule for SMP 587 and 694 without changing either source picture.
* With this file present, supply four repeating RGB textures at 512 × 512.
  `embers.png` holds the warm fissures, `slate.png` and `ochre.png` describe
  damp floors, and `crag.png` supplies wall relief. When `basalt` is true,
  include `basalt.png` at 512 × 208. Its four bays wrap horizontally.
  Place the warm bottom row nearest the hot edge.

## Image fields

The twelve base textures wrap on both axes at 512 × 512. Anchor
them to projected map coordinates, before camera translation. Vary offset
and time independently for moving fields.

| File group | Content |
| --- | --- |
| `meadow.png`, `dunes.png`, `powder.png`, `waves.png` | Painted grass, sand, snow and water color |
| `ridges.png`, `frost.png` | Sand corrugations and snow texture |
| `canopy.png`, `cloud.png`, `mist.png` | Monochrome leaf shadows, cloud cover and drifting haze |
| `glints.png`, `foam.png`, `puddles.png` | Monochrome highlights, surf and wet ground |

For grass, blend two stationary samples of `meadow.png` at slightly
different scales, with one reflected horizontally. Use a fixed cloud
sample to vary the blend. Keep the blades upright. Sample moving canopy
and cloud shadows separately, without a diagonal shear. Apply this
lighting to the grass under landmark edges as well. The meadow field
can be replaced independently of the numbered terrain and relief masks.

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
./build/Release/kys_cli.exe --mod work/game --run examples/village.jsonl --capture tmp/pond-rain --steps 14 --size 1600x900 --light night --weather rain --at-ms 2300 --ambient-frames 125 --interval-ms 40
./build/Release/kys_cli.exe --mod work/game --run examples/village.jsonl --capture tmp/scene-tour --steps 3 --size 960x540 --scene-views
./build/Release/kys_cli.exe --mod work/game --run examples/village.jsonl --capture tmp/interiors --steps 3 --scene-views=1,14,16,65,72 --battle-views=28 --at-ms 2100
./build/Release/kys_cli.exe --mod work/game --run examples/world.jsonl --capture tmp/timings --steps 33,50 --benchmark-frames 20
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
* Append `=ID,ID` to either view option to select zero-based IDs. Use
  WMP layout IDs for battle views. For instance, battle 151 uses layout 28.
  The CLI captures each selected camera once in numeric order. Repeat the
  command with `--no-biomes` in a fresh directory to check the HD baseline.
  Omit environment controls such as `--at-ms` for that baseline run.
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
