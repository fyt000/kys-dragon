# Building and verifying Dragon artwork

The engine accepts a cooked native pack. Other renderers can read
[numbered PNGs](NUMBERED.md) with their pivots. These are separate exports
of the same art. Neither requires a change to the original maps, scripts,
events, collision data or saves. Run the commands below at the repository root.

## Use an existing pack

Install Python 3.11+ and the art dependencies for inspection and conversion.
Substitute the directory containing `pack.json` for `build/original-ids`.
Use new output directories. Supply `--game path/to/game` immediately before
the subcommand if the game is outside `work/game`.

```powershell
python -m pip install -r tools/hd/requirements.txt
python -B -m tools.hd check build/original-ids
./build/Release/kys-dragon.exe --mod work/game --hd build/original-ids
python -B -m tools.hd stage build/original-ids
```

Staging installs a head-only [portrait pack](../../docs/dragon-r-portraits.md)
in `work/game/portraits` and other packs in `work/game/hd`. It refuses to
overwrite an existing installation. Pass `--classic` to bypass HD art. Binding checks the bank,
picture ID and original record CRC32. Keep the pack's scale, pivot and
depth information even if your engine uses different texture pages.

## Installed biome kit

The original-ID baseline is the reusable static layer. Dragon can load a
second [biome and lighting kit](BIOMES.md) at runtime. The kit supplies
per-picture materials, light points and masks, repeating surface textures
and optional detail sprites. It contains no campaign layout or scene rules.
Install it beside the native HD pack at `work/game/biomes/biome.json`.
Desktop play, the web build and capture then enable it automatically on all map types.
Use `--biomes PATH` to try a separate directory or `--no-biomes` to inspect
the static images alone. A missing kit leaves the baseline intact.

```powershell
./build/Release/kys-dragon.exe --mod work/game --hd build/original-ids --biomes output/biomes --light cycle
./build/Release/kys_cli.exe --mod work/game --run examples/village.jsonl --capture tmp/pond --steps 14 --biomes output/biomes --weather rain --light night --at-ms 2300
python -B -m tools.hd review-biomes output/biomes output/environment --movies
```

The CLI and gallery commands above use the installed `work/game/hd`. Use
`--cli path/to/kys_cli` on `review-biomes` for another desktop build. Its
gallery compares 15 fixed views under nine settings, then checks every
subscene against its baseline depth digest and RNG. The optional movie
encoder needs FFmpeg with libx264. Allow several GB of temporary space.
The gallery, captures and clips are private inspection material.

The authoring export below uses the local ImageGen studies, transparent
accent atlas and material originals in `assets/masters`. It reads the cooked
baseline and original DOS records to register each binding. Supply
`--kits` to include the painted basalt strip beside hot rock. Omitting
that option keeps a procedural warm glow. The ZIP uses a fixed file list
and excludes authoring inputs and unrelated working files.

```powershell
python -B -m tools.hd biomes build/original-ids output/biomes --kits path/to/kys-reimagined --zip
```

For integration tests with a different kit directory, set `KYS_BIOMES`.
For other engines the format guide in the ZIP covers all texture channels,
light coordinates, picture registration and bank-specific lookups.

## Battle maps, fighters and effects

[Combat art and review](COMBAT.md) covers the name-matched fighter import,
the separate Dragon EFT bake, the private issue queue and the native replay
comparison. A loaded kit lights WMP terrain by default. Use
`--no-battle-biomes` for a comparison with the same exploration lighting.
The full fighter bake below uses pre-HD evidence and the [local SVN
drawings](DRAGON-ART.md). For a published-kits-only comparison, omit
`--pixel-kits` and `--redraws` and use a separate output directory.

```powershell
python -B -m tools.hd review-battles work/game/hd output/biomes output/battles
python -B -m tools.hd fighters output/fighters --kits path/to/kys-reimagined --pixel-kits path/to/pixel-art --redraws assets/masters/dragon-fighters --zip
python -B -m tools.hd effects output/vfx --zip
python -B -m tools.hd review-combat output/fighters output/combat --vfx output/vfx --kits path/to/kys-reimagined
```

## Export for other renderers

```powershell
python -B -m tools.hd numbered build/original-ids output/numbered --zip
python -B -m tools.hd numbered build/original-ids output/world-ids --bank world --zip
python -B -m tools.hd export build/original-ids output/native.zip
```

Numbered exports default to independently drawable base images. The native
ZIP places the referenced files under `hd/`. Never include player slots,
source archives, local scene layouts, authoring inputs or private inspection
galleries in an art distribution. Check usage rights for every source.
`--fill-local` is for private comparison and disables art-only ZIP creation.

## Verify the baseline

```powershell
python -B -m tools.hd verify-scenes output/numbered output/scenes --density 2
./build/Release/kys_cli.exe --mod work/game --hd build/original-ids --no-biomes --run examples/world.jsonl --capture tmp/world --world-view standard --size 2560x1440
python -B -m tools.hd verify-world output/numbered output/world --native tmp/world
python -B -m tools.hd world-atlas output/numbered output/world/atlas
python -B -m unittest discover -s tests -v
```

* The scene gallery rebuilds all static layouts from PNGs. It lists the
  original empty references separately and inventories event and literal
  script IDs. Computed script values are resolved by the actual game.
* The world check verifies the original geometry, opaque ground interiors,
  overlays at empty cells and road/bridge contacts. It measures the change in
  hidden player area against DOS on reachable overlapping cells for four
  directions. Different painted silhouettes can change that area even when
  the depth calculation agrees.
* The optional native check compares every supplied world frame against
  `world_map.py` pixel for pixel at 4×. Use `--no-biomes` with
  `--world-view wide --size 3200x1800`, `--world-view standard --size 2560x1440`
  or `--world-view close --size 2048x1152`. HD defaults to Standard.
  Captures without a `worldView` field use the original Wide extent.
  Other output sizes can use different resampling filters.
  The route includes walking, sailing and close crossings. For a room and
  pond route use `examples/village.jsonl`.
* Open the generated `index.html` files locally. The atlas shows one actual
  use per layer and picture ID. Hover to highlight the visible portion,
  click the view to enlarge it, or open the isolated PNG. The visibility
  percentage is for that example only.

## Rebuild from local sources

See [Dragon art checkout and recovery](DRAGON-ART.md) for the local SVN
working copy and [combat pack instructions](COMBAT.md) for registering
new fighter poses on the existing IDs.

The repository contains tools and tests. The working masters, published
Reimagined kit archives, game data and cooked outputs stay local. The full
bake expects the matching set of paintings in `assets/masters`, the published
runtime assets under the Reimagined checkout and a local Chinese brush font
(`--font`). A source-only checkout can test the synthetic fixtures, consume an
existing pack or create new bindings using `Writer` in `pack.py`.

The wall baker takes opaque elevations from the published Reimagined v5
ZIPs under `assets/resource`. It fits `mountain-sect` 406 to dressed stone
and `palace-estate` 240 to wooden lattice bays. `mountain-cave` 48 and 49
supply cliff faces and caps. The separate biome export uses 50 for the
heated wall. Only the color samples transfer. Dragon supplies the original
bank, picture ID, cutout, pivot and wall direction. At a turn the two runs
meet at the same course height. The underground vault uses its original
top-connected ceiling color to separate the lid from the vertical wall.

```powershell
python -B -m tools.hd bake build/original-ids --kits path/to/kys-reimagined
python -B -m tools.hd context scene 1235
python -B -m tools.hd palette scene 2931 2943 --save output/robe.json
python -B -m tools.hd review-fighters output/fighters-review.html --kits path/to/kys-reimagined
```

The baseline excludes painted lighting, connected overrides and extra
occlusion images. The separate `bake --dragon` experiment includes painted
village details. The base terrain bake preserves the original fighter and
EFT banks. The combat imports above work independently. The event at
SMP 2734–2748 uses a non-graphic kneeling bow for the original frame sequence.
