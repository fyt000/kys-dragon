# Combat art and private review

Use the desktop build and run commands from the Dragon repository root.
The normal launch loads terrain from `work/game/hd` and discovers
`work/game/fighters` and `work/game/portraits` for banks the base pack
does not already supply. Each installed pack has its own `pack.json`.
Keep the original GRP and IDX files in place. With native ZIPs, extract each
archive's `hd/` directory to its corresponding pack directory.

An explicit `--hd` selects the base alone. Add `--fighters` and `--portraits`
to select overlays, or use either switch by itself to override the installed
pack for that category. EFT remains a separate `--vfx` choice.

```powershell
./build/Release/kys-dragon.exe --mod work/game --fighters output/fighters
./build/Release/kys-dragon.exe --mod work/game --vfx output/vfx --vfx-extras
./build/Release/kys-dragon.exe --mod work/game --fighters output/fighters --vfx output/vfx --vfx-extras --biomes output/biomes --light golden
```

| Switch | Scope |
| --- | --- |
| `--fighters PATH` | Per-head action slots, WMP stances in the configured range, or both. Original game terrain works too. |
| `--portraits PATH` | Numbered heads and optional [role and dialogue portraits](../../docs/dragon-r-portraits.md). |
| `--vfx PATH` | Absolute Dragon EFT picture IDs. Can be mounted alone. |
| `--vfx-extras` | Light and particles on frames that include accent metadata. Requires an EFT bank. |
| `--biomes PATH` | Override the [biome kit](BIOMES.md) discovered at `<mod>/biomes`. With an HD base the kit lights WMP terrain, including contacts and reflections for registered fighters. |
| `--no-battle-biomes` | Leave combat unlit while keeping exploration lighting. The older `--battle-biomes` switch still explicitly enables the default. |
| `--no-biomes` | Use HD art with the whole environment layer off. Fighter and EFT switches still work. |
| `--classic` | Bypass installed HD art. Omit all combat and biome options. |

Every binding checks the raw picture CRC32. A valid combat entry takes
precedence over a base binding. Unmatched IDs keep their existing art.
A missing original record has no picture to fall back to. The review queue
flags that condition separately. The special effects, combat overlays,
cameras and presentation clock do not change the turn simulation or save data.

## Repair starting R moves

In some Dragon distributions a fighter's R counts cut a drawing sequence
short, run past the end of the archive or assign poses to the wrong skill
type. For example, 段譽 has two 14-pose casts followed by a 17-pose 奇門
strip. The missing fifth count made 北冥神功 skip that strip. The repair
enables the 17 poses without changing the skills he knows.

Close the game and use a separate local installation. The first command
below checks the data and writes a report. Review it before running the
second command. Create the output and backup directories first and use
new filenames.

```powershell
python -B -m tools.dragon_moves work/game --report output/combat/r-moves.json
python -B -m tools.dragon_moves work/game --apply work/reviews/ranger-before-moves.grp
```

The tool recognizes the reviewed DOS 1.2 and clzr distributions and the
earlier moves-only repair. It checks the R index, owners, skill types,
animation fields and relevant fight IDX and GRP files. Unknown combinations
stop the repair. The report uses the role's array index because several
different enemies have the same ListNum. Keep each backup with its
installation. Use a fresh backup filename for an upgrade. Applying the
repair twice leaves the second run with zero changes.

The repair changes counts, delays and sound cues at bytes 50–79 of selected
182-byte records. It also changes the head at bytes 2–3 for R311–319
大鱷魚. Both original distributions point those roles at 216 with a
nine-pose attack. Their crocodile drawings are in 214, with nine poses
per facing. R440 火蟾 keeps the eleven-pose 216 bank. Upgrading a
moves-only installation changes just those nine crocodile heads and
resets their fourth attack style from eleven to nine. Skills, names and
fight archives stay intact. Start a new game to pick up the corrected R.

Some archives contain two copies of a four-facing sequence. R should
use one copy for each such attack. The two distributions also disagree
on head 192. The DOS sword strip has 11 poses per facing. The clzr bank
repeats eight poses from 番僧. Its original pictures remain in place and
the name-matched HD sword is sampled into eight slots. Flag the source
difference for visual review.

Build the pack and record fresh journals after changing R. Existing saves
retain their own role records. Old journals require their original game
data. To undo the repair, the current starting R must exactly match the
corrected version of the supplied backup.

```powershell
python -B -m tools.dragon_moves work/game --restore work/reviews/ranger-before-moves.grp
```

## Japanese encounters and ground points

In scene 104, scripts 997–1000 call battles 128–131 in order. Check these
against the installed `war.sta` enemy slots and the R array positions.

| Battle | Fight bank | Deployed owners |
| --- | --- | --- |
| 128 日本忍者 | 093 and 219 | Fifteen of R497–515, plus R553 真田幸村 |
| 129 日本劍客 | 217 | Twenty of R516–536 |
| 130 日本大名 | 219 | Twenty of R537–557 |
| 131 日本戰犯 | 218 | All of R558–577 |

The R name fields use Big5 (CP950). R502, R506, R515 and R519 contain
literal `3F 3F` in both supplied releases. None of those four slots are
deployed in these encounters. The swordsmen also have 日本忍者 in R's
title field despite the separate 日本劍客 battle name. Preserve the stored
names when matching. Use the head and the physical archive to select art.
Dragon's [UTF-8 display overrides](../../docs/dragon-r-names.md) are
reconstructions. Keep them out of name-based fighter registration.

The [portrait guards](dragon_portraits.csv) distinguish R497–515 from
R93 even though they share head 093. H217, H219 and H218 directly select
the swordsman, twin-sabre and marksman faces. All 81 named island enemies
use these four class portraits. R507 and the four rows with damaged names
are absent from the original enemy rosters.

The ninjas use 黑血神針 (item 35). With their original skill and frame
layout, the utility slot is empty. Dragon plays the existing ten pictures
of slot 1 for the throw before EFT 30. This presentation choice leaves
the item, skill selection, damage and random sequence alone. R093 李沅芷
shares the drawing but keeps her own action selection.

Classic mode corrects the foot pivots of 093 and 217–219 at load time.
The [pivot table](dragon_pivots.csv) records zero-based logical points
for each of the 140 attack pictures. The four stances per bank use the
matching opening poses. Each correction requires the original picture's
CRC including its old pivot. The renderer adds one for indexed RLE.
HD entries keep the pivots registered on their own sheets. The source
archives and the CRCs used for matching HD packs remain unchanged.

## Import by name

Build the native tools with `./build.ps1` and install the dependencies in
`tools/hd/requirements.txt`. The importer reads the catalog, published
fighter ZIPs and calibration JSON in the local Reimagined checkout. Add
`--pixel-kits` when the original pre-HD `fightNNN.zip` files are available.
Omit it to restrict reuse to evidence within Dragon's own banks. The
[private Dragon sheets](DRAGON-ART.md) are a separate input. Omit
`--redraws` to inspect the name-matched and historically verified imports
alone.

```powershell
python -B -m tools.hd review-fighters output/fighters-review --kits path/to/kys-reimagined
python -B -m tools.hd fighters output/fighters --kits path/to/kys-reimagined --pixel-kits path/to/pixel-art --redraws assets/masters/dragon-fighters --zip
python -B -m tools.hd check output/fighters
python -B -m tools.hd numbered output/fighters output/fighters-ids --dragon --zip
```

The first command audits candidate poses and counts. The second writes
a native pack and a local `matches.json` with the final decisions. The
native ZIP contains only manifest-referenced data. The numbered export
includes [registered PNGs and pivots](NUMBERED.md). Use a fresh destination
for each numbered export. Omit `--dragon` to omit the optional sole contacts
or effect accents.

* Match every owner of a Dragon head from the R roles to a single published
  costume by name in `config/chess_roles.yaml`. Check the opening template,
  explicit spelling variants and the known shared costumes in
  `fighters.py`. For example, Dragon's 胡斐 uses published head 144. That
  art cannot substitute for 桃干仙 just because his Dragon head is 144.
  Never select a head from approximate names or ID equality alone.
* Read `assets/resource/fight/fightNNN.zip`, `fightframe.txt`, `index.txt`,
  the sparse numbered WebPs and `assets/fighter-calibration`. Preserve
  independently drawn facings. For `mirror-x`, materialize the other two
  directions per style and reflect the pivot and foot coordinates too.
  The baker applies the published scale and root and filters premultiplied
  color. The output is straight-alpha PNG on Dragon's 36 × 18 logical grid.
* Standing frames occupy `BEGIN_BATTLE_ROLE_PIC + 4 * HeadNum + facing`.
  With `WMP_4_PIC=0` the engine instead uses the first frame of the first
  nonempty R style for that facing. A WMP-only replacement is visible when
  the game uses WMP stances.
* The importer leaves the installed R data alone. The visual frame map
  samples the available strip across the installed slots. It retains
  endpoints and includes a marked contact when possible.
  Cross-style reuse requires matching raw drawings with pivots in order,
  the same sequence with only the opening pair exchanged, or the documented
  doubled opening followed by the identical remaining sequence. An equal
  pose count alone provides no evidence of reuse.
* A renamed attack requires a unique match. With `--pixel-kits`, compare
  every RGBA pixel and the one-based `index.ka` pivot of every pre-HD pose
  in all four facings. The normal owner and costume checks still apply.
  A utility strip is eligible as an attack only for 王語嫣's single
  mislabelled action, after matching all forty pictures and pivots.
* Four 桃 brothers use the same throw as 206. Check every original frame
  against 206, all four stances against the brother's own archive, and
  the six stages of each colored trail with a fixed one-pixel correction.
  小昭 needs a consistent palette substitution over the whole 076 strip
  and a match for her own stances and the visible slash outside the
  dagger. Both checks keep the named costume. 毒蛇 and 大蟒蛇 use one
  physical strip with a fixed five-pixel offset in the historical archive.
  See `fighter_evidence.py` for the exact eligibility and pixel checks.
* Where skill labels differ between owners, register a shared strip only
  when every owner's boundaries fit the same physical sequence and the
  pre-HD check proves a single source. Keep this case in the review queue.
  Unresolved layouts, absent styles and incomplete four-facing blocks
  keep the original actions.
* Export both ranges of IDs for proven duplicate strips. The report counts
  these slots separately as `duplicateFrames`. Repeated records stay in
  the archive inventory. They do not grant extra moves.
* The private redraw pass replaces only registered ranges. It checks the
  game records, owners and layout before baking. In `matches.json`,
  `catalogStatus` describes the published candidate and `status` describes
  the installed coverage. A shared physical strip counts toward coverage
  once, even when multiple role layouts refer to it.

## Separate appearances for fighter 140

The optional `--feng-qingyang` input to both bakers is a separate Reimagined
tree at `2a6821c4`. Only the F740 ZIP, its calibration and calibration catalog,
and H740 WebP are needed from this tree. The import checks the reviewed
artwork hashes. Keep the historical catalog in `--kits` for all other owners.
The aligned Reimagined roster has different head assignments.

For the brown 小蝦米, 丁春秋 and 袁承志 handoff, use the frozen
`dragon-brown-cb214c9c/kits` for both imports. The updated Dragon portrait
registration uses the brown H000 donor for H000 and H259. The player and
intro sheets supply the five matching expressions at H244–248.
The [main map pack](DRAGON-ART.md#main-map-walking-and-idle-poses)
supplies the matching walk and idle poses independently.

```powershell
python -B -m tools.hd fighters output/fighters --kits $fighterKit --pixel-kits $pixels --redraws $sheets --feng-qingyang $feng
python -B -m tools.hd portraits output/portraits --kits $fighterKit --masters $portraitSheets --feng-qingyang $feng
python -B -m tools.hd check output/fighters
python -B -m tools.hd check output/portraits
./build/Release/kys-dragon.exe --mod work/game --fighters output/fighters --portraits output/portraits
```

The original polearm stays on the numbered pictures for 游駒. Each of
the 40 action records and four WMP stances has a `fighters.feng-qingyang`
alternative with its own image, pivot, size and foot contacts. Both
drawings use the same archive CRC. Only a snapshot of R140 with head 140,
the original ten name bytes and counts 0/0/10/0/0 selects the sword.
The four ten-frame facings play in order with no resampling. The first
frame also supplies each stance. A missing alternative falls back to the
numbered pose. Classic mode, R records, saves and EFT remain unchanged.
The portrait baker uses H740 for H140 and H249, preserving the guarded
`you-ju` alternate. The combat gallery lists both sets under 140.

## Review and keep notes

```powershell
python -B -m tools.hd review-combat output/fighters output/combat --kits path/to/kys-reimagined --vfx output/vfx
```

Open `output/combat/index.html` locally. Leave the fighter and effect folders
beside it. The atlas references their cooked images by relative path. Choose
**Dragon redraws** in the fighter filter to compare new art with the
original. On corrected pictures, **Archive anchor** switches the left
view from the in-game placement to the unmodified archive placement.
The timeline identifies body cells, trail IDs, layer order,
flashes and charge outlines. Each redrawn action has a finding under
**Check art** with its sources and any costume or weapon caveats. Choose
**Review queue**, then **Gaps in play** for the most important items. Search
by name, ID or issue key. Each issue link selects the relevant standing
pose, move or raw frame range. **Inspect published source poses** is available
with `--kits`. It shows separately fitted thumbnails for each source style,
including explicitly rejected candidates. Selecting a pose opens the stored
WebP. Rejected costumes and unmatched moves remain outside the game pack.

**Original frames only** means Dragon contains the complete four-facing
sequence. The game still plays it. The published HD fighter has no verified
equivalent. The finding lists starting R skills that select this style.
Utility actions and skills learned later can use other slots. A missing
archive, a short sequence or an empty record has its own finding.

| Category | Review task |
| --- | --- |
| Gaps in play | Check unassigned costumes, missing archives, short records, conflicting R layouts and absent styles. |
| Check art | Inspect shared costumes, verified shared poses, exact drawing reuse and user-supplied art flags. |
| Check timing | Compare visuals sampled into Dragon's original action length. |
| Archive inventory | Identify repeated or unused records and archives without a role. |

The generated `fighter-issues.csv` and `fighter-issues.json` list the issue
key, head, R role numbers and names, source, affected range, reason and
offline link. Treat them as reports. Record decisions under **Decision and
notes**. Decisions are private and never install art. The page keeps them
in browser storage when available. **Export notes** saves a portable JSON
backup. Use **Load notes** after moving the gallery or changing browsers.
When the browser blocks storage, export before closing. A changed picture
or finding reopens the decision and retains the previous note.

Use `--flags work/reviews/fighter-flags.json` for local art concerns that a
catalog cannot detect. Supply a JSON array. Each entry identifies the expected
name and head. An optional style selects an existing R move, numbered 0–4.
Omit it to review the stance.
To append context to an existing finding instead, supply its stable key in
`issue` along with `head`, `name` and `note`. When that finding disappears
on a later import the comment stays in the private flags file.

```json
[{"head":36,"name":"林平之","style":2,"title":"Green clothing contrast","note":"Compare the original highlights and shadows."}]
```

## Dragon-specific effects

The authoring inputs are local transparent 4 × 4 motif sheets
`assets/masters/eft-elements.png`, `eft-ink.png` and `eft-qi.png`. The
Dragon effect baker follows the original RLE silhouettes, palette and motion
with painted motifs and procedural strokes. It uses no Reimagined EFT data.

```powershell
python -B -m tools.hd effects output/vfx --zip
python -B -m tools.hd check output/vfx
python -B -m tools.hd numbered output/vfx output/vfx-ids --dragon --zip
```

The schedule comes from Dragon's effect lengths. Skill and throwable labels
come from R. Medical treatment, poison and detoxification also have direct
engine calls. Keep all transparent holds and the original delayed starts
on targeted cells. Unscheduled raw frames remain available by ID.
`review.json` lists these cases. The optional per-frame accents are
deterministic functions of local frame age, duration and seed. They use the
existing clip and depth map and never write depth or use gameplay RNG.

## Verify battle terrain and animation

```powershell
python -B -m tools.hd review-battles work/game/hd output/biomes output/battles
./build/Release/kys_cli.exe --mod work/game --run examples/qingcheng.jsonl --record tmp/training.replay.jsonl
```

The battle gallery compares classic, HD, local weather and night rain
using the original actors. It checks the two WMP layers, source bindings,
depth and RNG. It reads encounter names and map numbers from `war.sta`.
Cameras use deployment positions or open ground for unused layouts.
This tests the chosen viewpoints. It cannot verify all possible actor paths.

Run the following captures into fresh directories. Each one verifies the
same journal with a fixed clock. `--motion` includes every action pose and
effect tick. The atlas links the four views at the same frame number.

```powershell
$common = @('--mod','work/game','--verify','tmp/training.replay.jsonl','--steps','11,12','--motion','--size','1600x900','--biomes','output/biomes','--weather','clear','--light','golden','--at-ms','1250')
./build/Release/kys_cli.exe @common --capture tmp/combat-source
./build/Release/kys_cli.exe @common --capture tmp/combat-fg --fighters output/fighters
./build/Release/kys_cli.exe @common --capture tmp/combat-vfx --fighters output/fighters --vfx output/vfx
./build/Release/kys_cli.exe @common --capture tmp/combat-extras --fighters output/fighters --vfx output/vfx --vfx-extras
python -B -m tools.hd review-combat output/fighters output/combat --kits path/to/kys-reimagined --vfx output/vfx --captures tmp/combat-source tmp/combat-fg tmp/combat-vfx tmp/combat-extras
```

For integration tests set `KYS_GAME`, `KYS_BIN`, `KYS_BIOMES`, `KYS_FIGHTERS`
and `KYS_VFX` if the default local paths differ. Keep both galleries, review
notes, game data, source assets and replays private. Check redistribution
permissions before sharing cooked images.

## Record a fight

For a timed movie, record the training journal above, then run the
desktop CLI and FFmpeg encoder below. Use fresh directories and MP4
filenames. FFmpeg needs libx264. The encoder expects even dimensions.

```powershell
$art = @('--fighters','output/fighters','--vfx','output/vfx','--vfx-extras','--biomes','output/biomes','--weather','clear','--at-ms','1250')
./build/Release/kys_cli.exe --mod work/game --verify tmp/training.replay.jsonl --capture tmp/native-film --steps 11,12,13,14,15,16 --battle-playback --size 1920x1080 --light golden @art
python -B -m tools.battle_video tmp/native-film output/training.mp4
python -B -m tools.battle_video tmp/native-film output/training-slow.mp4 --slow 4
```

The CLI runs the same timed presentation events as the desktop game,
including movement, ready panels, captions, poses, effects, damage
numbers, progress and fades. Interactive waits are skipped. Use
`--battle-playback` alone as the capture mode. The `--motion` mode above
remains useful for comparing individual attack and effect pictures.

PNG is the default. For faster temporary captures, add `--bmp` to
`--battle-playback`. This skips PNG compression and uses about 8.3 MB per
1920×1080 frame. The encoder reads either format. A hold only needs one
image on disk.

`frames.jsonl` gives each image its start and hold in milliseconds, plus the
step, event, battle map and available actor, picture, attack sound cue and
effect IDs. The location and RNG belong to the completed command. The
event keeps its own battle scene even when the command ends combat.
The presentation clock starts at `--at-ms` and advances by each hold.
The MP4 is silent. The encoder rounds cumulative times to the nearest
frame at 50 fps by default. Use `--fps` to change it. Very short holds
can share a frame at game speed.

To exercise the corrected fifth count, run the following example after
the R repair. It uses the recruitment script for 段譽, raises his initiative
and starts an encounter through script 916. He knows 北冥神功 already.
This example requires `--debug` for both recording and verification.
Steps 8 and 9 include his movement, pictures 112–128, EFT 06 and the
opponents' replies. Keep the same `$art` array as above.

```powershell
./build/Release/kys_cli.exe --mod work/game --debug --run examples/beiming.jsonl --record tmp/night-example.replay.jsonl
./build/Release/kys_cli.exe --mod work/game --debug --verify tmp/night-example.replay.jsonl --capture tmp/night-film --steps 8,9 --battle-playback --bmp --size 1920x1080 --light night @art
python -B -m tools.battle_video tmp/night-film output/night.mp4
```
