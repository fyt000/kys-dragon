# Combat art and private review

Use the desktop build and run commands from the Dragon repository root.
The game looks for the installed terrain pack in `work/game/hd`. Point each
combat switch at a separate directory containing a `pack.json`. If you use
the native ZIPs, extract each one's `hd/` directory separately. Keep the
original GRP and IDX files in place.

```powershell
./build/Release/kys-dragon.exe --mod work/game --fighters output/fighters
./build/Release/kys-dragon.exe --mod work/game --vfx output/vfx --vfx-extras
./build/Release/kys-dragon.exe --mod work/game --fighters output/fighters --vfx output/vfx --vfx-extras --biomes output/biomes --battle-biomes --light golden
```

| Switch | Scope |
| --- | --- |
| `--fighters PATH` | Per-head action slots, WMP stances in the configured range, or both. Original game terrain works too. |
| `--vfx PATH` | Absolute Dragon EFT picture IDs. Can be mounted alone. |
| `--vfx-extras` | Light and particles on frames that include accent metadata. Requires an EFT bank. |
| `--biomes PATH --battle-biomes` | Extend the [biome kit](BIOMES.md) to WMP. Needs an HD base. Includes contact shadows and reflections for registered fighters. |
| `--classic` | Bypass installed HD art. Omit all combat and biome options. |

Every binding checks the raw picture CRC32. A valid combat entry takes
precedence over a base binding. Unmatched IDs keep their existing art.
A missing original record has no picture to fall back to. The review queue
flags that condition separately. The special effects, combat overlays,
cameras and presentation clock do not change the turn simulation or save data.

## Import by name

Build the native tools with `./build.ps1` and install the dependencies in
`tools/hd/requirements.txt`. The two commands below read only the supplied
catalog, published fighter ZIPs and calibration JSON under the local
Reimagined checkout.

```powershell
python -B -m tools.hd review-fighters output/fighters-review --kits path/to/kys-reimagined
python -B -m tools.hd fighters output/fighters --kits path/to/kys-reimagined --zip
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
* Preserve Dragon's five style counts, offsets, sound delay and hit logic.
  The visual frame map samples the available strip across the original
  slots. It retains endpoints and includes a marked contact when possible.
  Cross-style reuse requires matching raw drawings with pivots in order,
  the same sequence with only the opening pair exchanged, or the documented
  doubled opening followed by the identical remaining sequence. An equal
  pose count alone provides no evidence of reuse.
* If the R layouts disagree for the same head, leave the action bank alone.
  A missing style or incomplete four-facing block also stays original.
  The report counts imported slots and original archive records separately.
  A partial archive may simply have unreferenced pictures after the R moves.

## Review and keep notes

```powershell
python -B -m tools.hd review-combat output/fighters output/combat --kits path/to/kys-reimagined --vfx output/vfx
```

Open `output/combat/index.html` locally. Leave the fighter and effect folders
beside it. The atlas references their cooked images by relative path. Choose
**Review queue**, then **Gaps in play** for the most important items. Search
by name, ID or issue key. Each issue link selects the relevant standing
pose, move or raw frame range. **Inspect published source poses** is available
with `--kits`. It shows separately fitted thumbnails for each source style,
including explicitly rejected candidates. Selecting a pose opens the stored
WebP. Rejected costumes and unmatched moves remain outside the game pack.

| Category | Review task |
| --- | --- |
| Gaps in play | Check unassigned costumes, missing archives, short records, conflicting R layouts and absent styles. |
| Check art | Inspect shared costumes, exact drawing reuse and user-supplied art flags. |
| Check timing | Compare visuals sampled into Dragon's original action length. |
| Archive inventory | Identify unused trailing records or an archive without a role. |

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
$common = @('--mod','work/game','--verify','tmp/training.replay.jsonl','--steps','11,12','--motion','--size','1600x900','--biomes','output/biomes','--battle-biomes','--weather','clear','--light','golden','--at-ms','1250')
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
