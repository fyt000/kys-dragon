# Dragon DOS 1.2 · Portrait selection

Dragon keeps all 267 head numbers and draws a separate face when a known
role shares another character's head. All 589 R records and 52 reviewed
dialogue cues can be checked on the native renderer. The four island
classes use one drawing each. Each enemy keeps its own name.

## Use or change a portrait

Install the native portrait pack as `portraits/pack.json` beside
`resource/` in the game directory. The native ZIP has an inner `hd/`
folder. Extract that folder separately and name it `portraits` to retain
an existing map pack. You can also point the game at the extracted folder.

```powershell
./build/Release/kys-dragon.exe --mod work/game --portraits output/portraits --fighters output/fighters
```

Automatic discovery runs when no explicit `--hd` is given and the installed
base pack has no head bank. An explicit `--portraits DIRECTORY` takes
precedence over a base head index for matching entries. You can combine
it with an explicit `--hd DIRECTORY`. `--classic` disables all HD sources
and rejects explicit artwork options. The web package keeps classic images.

Use the following optional section of the active game's UTF-8
`kysmod.ini`. These examples show built-in defaults. Restart after editing.

```ini
[dragon_role_portraits]
dialogue=auto
R111=you-ju
R497=ninja
R502=ninja
R461=wood
R479=bronze
```

- Set `R497=original` to use the numbered picture for that role. Remove
  the key to restore its compiled choice. Use `dialogue=original` to keep
  literal dialogue on the numbered path, including the loose H111 fallback.
- A custom key can contain 1–48 lower-case ASCII letters, digits,
  underscores or hyphens. Register its image under `portraits` in that
  head's `head/index.json` record. A key can only choose within the
  matching head. `original` is reserved. Unknown R IDs are ignored.
- The [role guards](../tools/hd/dragon_portraits.csv) specify the eligible
  R ranges, head numbers, ten name bytes and default keys. Changing the
  [display spelling](dragon-r-names.md) does not change the portrait match.
  Edits to the original packed name or head deliberately disable the match.
  The same rule applies to loaded saves and captured battle records.

## Why these heads are shared

The supplied DOS 1.2 installer and `clzr.zip` have byte-identical
`hdgrp.idx`, `hdgrp.grp` and `war.sta`. In both R tables, the name and
head fields agree across the entire roster. The local [crocodile repair](../tools/hd/COMBAT.md)
changes the heads of R311–319 to 214. The portrait work writes no R records.

| R rows | Physical head | Face shown | Enemy roster usage |
| --- | --- | --- | --- |
| 497–515 | 93 | Masked ninja with blue ties | 15 in battle 128 |
| 516–536 | 217 | Olive-robed swordsman | 20 in battle 129 |
| 537–557 | 219 | Brown and ivory twin-sabre fighter | 20 in battle 130 and R553 in battle 128 |
| 558–577 | 218 | Plum and white marksman | 20 in battle 131 |

R502, R506, R507, R515 and R519 have no enemy slot in the 227 rosters.
All 81 rows resolve to the four class portraits, including those five.
H217, H218 and H219 already identify their classes. H93 needs a guarded
alternate because the loose H93 is a duplicate of 李沅芷 at H92.
The packed DOS H93 is a ninja. A global H93 replacement would change R93 too.

Other reviewed cases include the following.

| Original ID | Treatment |
| --- | --- |
| R111 and R140 | 游駒 has a separate face. 風清揚 uses H140 and H249 for dialogue. The [paired packs](../tools/hd/COMBAT.md#separate-appearances-for-fighter-140) give him the H740 face and F740 sword while 游駒 keeps the polearm. Both use archive 140. |
| H111 | The loose picture belongs to 游駒. The packed image and script 1002, talks 3843–3845 identify the innkeeper. |
| R441–460 | Soldiers, palace guards, the four 關東 leaders, 丁氏 and 王氏 retainers, 解風 and 史火龍 have alternate portraits. |
| R461–496 | The 18 wooden and 18 bronze figures have separate faces. Shaolin monks and their ordinary dialogue keep H210. |
| R578–588 | Eleven 金龍幫 introductions and battle portraits share the same individual designs. 五毒教徒 keep H201. The coach and 西部農村 speaker have two script-only variants. |
| H211 / H214 / H216 | The olive toad, crocodile and red 火蟾 follow their distinct fighter designs. |
| H220–266 | Preserve the dialogue-only slots, including the protagonist's expressions, village children, sealed message and wolf. H231 and H233 have no R owners or literal dialogue. Their distinct packed subjects take precedence over duplicate loose art. |

### Open evidence and intentional sharing

**R93 remains unresolved.** The two releases both store 李沅芷 at R92
and R93. Script 1082, talk 4000 introduces 李沅芷 using H92. R92 has
160 maximum HP and a nine-frame sword slot. R93 has 62 maximum HP,
a male flag and a ten-frame slot in fighter 93. Battle 18 救庸醫 lists
both rows, but no literal instruction 6 calls battle 18 in the checked
scripts. R93 retains the 李沅芷 face and its existing physical fighter.
A new name, sex change or animation substitution needs independent evidence.

The sex field alone is unreliable. R322 武當弟子 has a different flag
from its nine peers and no enemy roster position. Several named women,
including 溫青青 and 孫不二, have a zero flag. Keep the matching Wudang
class art. R30 and R55 are both 郭靖. Their numbered pictures are identical
in the DOS archive. The review also lists shared school ranks, physicians
and two snake sizes so they can be considered independently.

## Resolution and compatibility

A [packed role](../src/kys_records.h) occupies 182 bytes. Match the zero-based
array index, the signed 16-bit `HeadNum` at offset 2 and **all ten bytes**
at offsets 8–17, including zero padding and any literal `??`. Many roles
share `ListNum`. Status panels, party menus and the progress strip use the
supplied role or battle snapshot. The original head still selects WMP
stances and the `fightNNN` archive. Saves, script memory, search results,
combat decisions and replay state keep their original representation.

For literal opcode 1 only, [speaker guards](../tools/hd/dragon_speakers.csv)
check the script number, talk number, head and CRC32 of the packed talk
record before decoding. Role-backed lines additionally require the matching
live R signature. Every member of a group must agree on one nonempty key.
Four coach lines and nine village lines use script-only keys. Other dialogue,
dynamic script pictures and ambiguous speakers keep the numbered lookup.
The island taunts intentionally retain H266, the white wolf in the DOS bank.

Each native alternate inherits the numbered record's original CRC32,
scale, dimensions and pivot. An unavailable alternate falls through to
numbered art, with two specific classic rescues. The stock loose H93 can
yield to the original packed ninja, and 游駒 can use the stock loose H111
in place of the shipped H140. For numbered H111, the stock loose 游駒
picture yields to the original innkeeper. These substitutions check the
conflicting PNGs and corresponding packed records by CRC. A changed loose
PNG is left alone. Use `original` for the row or dialogue to bypass its
rescue. When HD art is present it takes priority over loose files.

## Rebuild and verify privately

The 4× pack uses 240 × 240 transparent pictures with the logical bottom-left
pivot `(0,60)`. Of 267 numbered slots, 206 use published Reimagined art
matched by name or a confirmed duplicate. Sixty-one use new Dragon drawings.
With `--feng-qingyang`, H140 and H249 use one additional published portrait,
bringing the numbered assignments to 208 published and 59 Dragon drawings.
There are 27 optional alternatives for 87 guarded role rows and the
script-only speakers. The new drawings are interpretations of supplied
artwork and dialogue. No generated face establishes a historical identity.

Follow [local art handling](../tools/hd/DRAGON-ART.md) and build the native
tools. Supply the local Reimagined checkout for read-only published art.
The private registration pins original head archives, the R identity table,
published artwork, PNG digests and crop rectangles. The offline importer
also checks every guarded dialogue reference. For a new mod, review its
own identities before changing these authoring inputs.

```powershell
python -B -m tools.hd portraits output/portraits --kits D:/projects/kys-reimagined --zip
python -B -m tools.hd check output/portraits
python -B -m tools.hd numbered output/portraits output/numbered-portraits --dragon --zip
python -B -m tools.hd numbered output/portraits output/numbered-heads --zip
python -B -m tools.hd stage output/portraits
```

Staging refuses to overwrite an existing directory. The art ZIP omits the
private `portrait-audit.json`. See [numbered portraits](../tools/hd/NUMBERED.md#portraits)
for the standalone Python reader.

For a local review, choose one step with an active, unmodified campaign,
using default portrait settings and a new capture directory. Set the step
number and journal path to match your recording. Use `--debug` only for
a debug recording.

```powershell
./build/Release/kys_cli.exe --mod work/game --verify path/to/journal.jsonl --steps 6 --capture tmp/heads --portrait-sheets --size 3200x1800 --portraits output/portraits
python -B -m tools.hd review-portraits output/portraits output/portrait-review --native tmp/heads --fighters output/fighters
cmake -E env KYS_GAME=D:/projects/kys-dragon/work/game ctest --test-dir build/Release --output-on-failure
cmake -E env KYS_GAME=D:/projects/kys-dragon/work/game python -B -X utf8 -m unittest discover -s tests
```

The H, R and T pages exercise numbered, role and dialogue lookup. The T
pages render reviewed cues without executing quests. The archive tests
independently walk the scripts and alter signatures in memory. The review
compares 908 positions pixel for pixel at 4×, including alpha edges over
black. Its local `index.html` links the game, portrait and fighter folders.
Keep its extracted originals, `review.json`, screenshots and journals private.
