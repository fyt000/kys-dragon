# Local Dragon artwork

The working copy at `assets/masters` belongs to the **Dragon** directory
of the local KYS-Art Subversion repository. Git ignores this directory.
The native pack, numbered export, review notes, original game data and
Reimagined checkout each have a separate location. Keep them out of Git.

## Recover a checkout

Run from the Dragon repository root in PowerShell. Use the paths in the
local KYS-Art installation if it lives on a different drive. Start with
`info` and `status` for an existing working copy.

```powershell
$svn = 'D:/KYS-Art/Subversion/bin/svn.exe'
$url = 'file:///D:/KYS-Art/Repository/Dragon'
& $svn info assets/masters
& $svn status assets/masters
```

When `assets/masters` is missing, check out the current tree. If the
directory already contains loose artwork, use a different destination and
compare the two trees before adopting it.

```powershell
& $svn checkout $url assets/masters
```

Revision 394 contains 40 registered sheets. Use the corrected R311–319
mapping and the published game kits and pre-HD ZIPs used for the import.
The checkout contains only the Dragon inputs. To reproduce the earlier
33 sheets, use revision 393 with the moves-only R data in a separate
installation. Build into a fresh output directory in either case.

```powershell
& $svn checkout -r 394 "$url@394" tmp/dragon-art-394
python -B -m tools.hd fighters tmp/fighters-394 --kits D:/projects/kys-reimagined --pixel-kits D:/projects/kys-cpp/asset-sources/fight-originals/pixel-art --redraws tmp/dragon-art-394/dragon-fighters --zip
python -B -m tools.hd check tmp/fighters-394
python -B -m tools.hd numbered tmp/fighters-394 tmp/numbered-394 --dragon --zip
```

See [combat setup](COMBAT.md) for build requirements, R repair and playback.
The game reads the native pack. A mod can load the independently
registered, [numbered PNGs](NUMBERED.md) directly.

## Meadow material

Dragon revision 427 adds the upright turf painting `guide-meadow.png` and
the generation prompt, hashes and bake settings in `guide-meadow.json`.
The [biome bake](README.md#installed-biome-kit) uses this painting for
`meadow.png` when available. Older checkouts use the first quadrant of
`guide-fields.png`. Both versions share the same bindings, masks and
numbered terrain pack. Keep the painting and recipe in local SVN.

## Wall and cave materials

Dragon revision 420 contains the private lighting study
`guide-cave-interior.png`, the four material swatches in
`guide-cavern-fields.png` and their recipe in `guide-cavern-fields.json`.
The recipe records the ordered native captures, prompts, output hashes
and five published Reimagined v5 faces by archive, entry and digest.
The captures are local review files. The study guides the lighting.
Only the swatches feed the [biome bake](README.md#installed-biome-kit).
The [baseline bake](README.md#rebuild-from-local-sources) reads its wall
faces from the published ZIPs. Keep the two working copies separate.

## Main map walking and idle poses

Revision 429 matches 小蝦米's vest to F000 on `set-worldstride.png`,
`set-worldturn.png` and `set-resting.png`. The front has red lacing and
the back has uninterrupted brown cloth. The private `world-walk.cpp`
recipe records the r428 inputs, r421 costume donor, per-pose placement
and output hashes. The [baseline bake](README.md#rebuild-from-local-sources)
reads the three finished sheets directly.

Check MMAP 2501–2528 in all four directions, including the two strides
where the forearm covers the lacing. MMAP 2529–2552 includes eight
repeated idle pictures. Keep the original pivots, shadows and sweat drops.
Ships, actor 4003 and indoor scene sprites have their own drawings.

To preview the complete set alongside the [paired combat and portrait
packs](COMBAT.md#separate-appearances-for-fighter-140), put the baked
map pack in `output/hd` and use the installed biome kit.

```powershell
./build/Release/kys-dragon.exe --mod work/game --hd output/hd --biomes work/game/biomes --fighters output/fighters --portraits output/portraits
```

## Portrait originals

The private `dragon-portraits/` directory at revision 396 stores 22 transparent 2 × 2
atlases. `recipes.json` records each generation prompt and the exact input
references in order. Resolve `hdgrp/N` against the supplied packed bank.
`registration.json` pins all used cells by rectangle and source digest,
plus the approved published WebPs, R identity signature and head archives.
The unused cell in `creatures.png` stays out of every pack.

Revision 428 registers the brown 小蝦米 portrait for H000 and H259.
The H244–248 expressions retain the original faces and use the matching
costume from the approved portrait. The private recipe records the source
digests and layer positions. H255, H256 and H261 on the intro sheet are
unchanged. See [paired packs](COMBAT.md#separate-appearances-for-fighter-140)
for the matching kit and the separate 風清揚 option.

Lock the affected PNG and both metadata files before revising an existing
drawing. Keep the independent Reimagined inputs read-only. Run the
[portrait bake and native review](../../docs/dragon-r-portraits.md#rebuild-and-verify-privately)
before committing the reviewed originals and registration back to local
SVN. The game uses only the cooked images and their index.

## Edit Dragon drawings

Check the working copy for changes and update it before starting an edit.
Existing paintings and registrations use `svn:needs-lock`. Lock every file
you will change. For example, an edit of a body sheet also changes the
corresponding JSON because it records the sheet digest.

```powershell
& $svn status -u assets/masters
& $svn update assets/masters
& $svn lock assets/masters/dragon-fighters/020.png assets/masters/dragon-fighters/020.json -m "Adjust the front-facing grip"
```

For a new sheet, add only the new PNG, registration and referenced layer
files. Set `svn:needs-lock` on each new path with `svn propset svn:needs-lock yes`.
Check the rendered animation in the combat gallery, including all
four facings and contacts during fast motions. Commit the reviewed paths
explicitly. A normal commit releases their locks. Use `svn unlock` to
release an unchanged file. Keep local changes until they have been reviewed.

Reimagined's originals have a separate owner and checkout workflow. Read
the local KYS-Art `AGENTS.md`. Run the following commands from the
**Reimagined** worktree for read-only inspection. Use its
`python -m tools art checkout` workflow before any edit to those originals.

```powershell
python -m tools art inspect fighter 135 --frame 2
python -m tools art reference fighter 135 --layers
```

Read the reference snapshot's `Game/sources.json`. A single sequence can
switch between base and refined drawings. Follow the per-frame `body`,
`fx`, `stored`, `storedPivot` and mirror data. Published game WebPs may
already contain their effects. Adding the same trail to one of those images
would draw it twice. A replacement sheet contains only the bodies. Keep
an independently registered copy of each applicable transparent effect.
Use SVN copy history when bringing over a layer. For example, with a new
destination directory already under version control, use the exact
source path and revision listed for the frame.

```powershell
& $svn copy -r 387 'file:///D:/KYS-Art/Repository/Fighters/135/base/layers/fx/2.png@387' assets/masters/dragon-fighters/NNN/2.png
```

A white silhouette or rim can encode the donor's hair, hat or weapon.
Use a body flash or outline for that tick when the costume changes.
The reusable fighter layers do not change the separate Dragon EFT bank.

## Register a sheet

In `dragon-fighters`, `NNN.png` holds transparent body cells,
`NNN.json` describes the sheet, and `NNN/ID.png` holds an optional
transparent trail. Both numbers use the Dragon registration. An effect
ID is local to its head. These files stay in SVN. The baker outputs
straight-alpha PNGs with four physical pixels per Dragon logical unit.

* Use version 1 and a numeric `head`. Supply `name` for one canonical
  name or `names` for multiple names, never both. Copy the complete
  deduplicated list in R order from `matches.json`, including any literal
  question marks in the original bytes. Each role remains in the source
  binding even when several names are identical. Copy
  the row's `sourceKey` from the current import's `matches.json` into
  `source`. It binds the owners, R frame counts, WMP range and checksums
  of every original picture including its pivot. Investigate changed
  evidence before recalibrating. Put the SHA-256 of the sheet bytes in
  `sha256`, in lowercase hexadecimal.
* Each `cells` entry has a `rect` of left, top, width, height and a
  `root` of x, y. Give `feet` as a list of zero to two x, y pairs.
  All coordinates are absolute sheet pixels measured from the top left.
  An airborne pose has no planted feet and can have a root below its
  cell. Leave transparent padding around every pose. Alpha values at or
  below the optional `cutoff` are ignored. Set the sheet's `scale` to
  output pixels per input pixel. A cell can override it.
* `moves` uses string keys 0 through 4 in R order. Each move's `cells`
  lists zero-based body indices, facing by facing. Repeat indices for
  holds. With `mirror` true, store two facing sequences of the R length.
  The baker reflects both completed pictures and contacts to make the
  other two. With `mirror` false, supply all four sequences. The optional
  `stance` array contains one body index per supplied facing. Omit it to
  keep the existing named WMP poses. Keep existing imported moves by
  omitting their keys. Cover every remaining action for this head.
* If the R layouts differ, use `moves.shared` only when every owner
  selects the whole bank as a single non-utility action. The bank must
  have four complete facings, no repeated strip and no assigned donor.
  Heads 093 and 140 meet this condition. Register their ten pictures per
  facing once. Preserve the individual R style numbers and do not create
  additional slots. A partial overlap requires separate review.
* Anchor a grounded body between its supporting feet. Keep a genuine
  lunge and ignore the tip of a weapon or a baked shadow below the soles.
  The Classic renderer and gallery use [the same pivot table](dragon_pivots.csv)
  for 093 and 217–219. Never rewrite the original headers to match a
  painting. Register HD roots and contact points on the new sheet.
* Use zero-based tick numbers within the move, across the stored facings.
  Each `fx` value gives the layer ID, root x, root y and scale for that
  overlay. Its root is measured in the layer image's own pixels. The body
  and overlay share the same world origin. List ticks in `behind` to draw
  the layer beneath the figure. Other layers draw in front. `flash` maps
  ticks to white intensity from 0 to 255. `outline` maps ticks to four
  RGBA bytes for a luminous rim around the body. All are optional.
* Record a human-readable `provenance.basis` for review. Include the
  motion evidence and any intentional difference between a weapon and
  its R style. Keep production prompts, source revisions and artwork
  references private with the recipe.

## Future cross-project review

The local `handoff-r394.json` describes the 40 sheets in r394. Version 2
records `names` and individual `owners` for each sheet. A `shared` range
uses inclusive picture IDs, just like a numeric style range. It also
identifies the Classic pivot table and the nine missing source banks.
Proposed display names are separate from the original owner records.

The private `handoff-r392.json` in SVN r393 indexes the r392 artwork.
It records the pinned Reimagined Git commit, hashes of published inputs
and pre-HD archives, owner and move mappings, sheet and registration
hashes, every FX copy origin, the original-action audit and outstanding
review notes. It is a historical snapshot. New edits belong in the
working files and subsequent revisions.

Match names, roles and specific pose ranges before comparing a Dragon
head with another project. For example, Dragon 020 uses 135 as a motion
reference. Dragon 141 and Reimagined 141 depict different people. A
shared gesture does not make the costumes interchangeable. Keep the
Dragon timeline and coordinate conversion available when reviewing
layers for reuse. The two projects retain their own export workflows.
