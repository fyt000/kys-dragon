# 蒼龍逐日 · KYS Dragon

A C++23 implementation of the Dragon RPG, derived from the C++ port in
[kys-pascal](https://github.com/fyt000/kys-pascal). The `dragon-reference` tag
retains the original checkout at `fcbca3e`. The engine targets Dragon DOS 1.2
with [documented fixes and growth settings](docs/苍龙逐日.md). Event bytecode,
map layers, item and role records, and packed player saves keep their legacy
semantics. See [engine ownership](docs/cpp-ownership-and-style.md) and
[UI coroutines](docs/cpp-ui-coroutines.md).

## Run locally

Use PowerShell 7, Python 3.11+, Git, CMake, Ninja, C++23 (Visual Studio with the
x64 C++ tools on Windows) and vcpkg. Set `VCPKG_ROOT` to the vcpkg checkout.
Bring your own complete Dragon game directory, including the initial save
records and the gameplay fixes you want. No original game distribution or
personal save slots are required in Git. The bootstrap fetches a pinned mlcc
revision and copies only game resources and the initial records into a **new**
private directory. Omit `-GameData` to prepare the dependency alone.

```powershell
./bootstrap.ps1 -GameData 'D:/my-local-dragon-game'
./build.ps1
ctest --test-dir build/Release --output-on-failure
./build/Release/kys-dragon.exe --mod work/game
```

Use `--touch` for the touch controls. Native player saves go in the chosen game's
`save/` directory. Keep each player's slots together as `rN.grp`, `sN.grp` and
`dN.grp` (slots 1 through 11). Only idle world and scene positions are saveable.
The runtime RNG is fresh on normal load. The browser backup transports the same
packed bytes.

Four DOS role names contain literal `??` where a character was lost. Dragon
shows [guarded UTF-8 spellings](docs/dragon-r-names.md) for those exact R
records. Edit `[dragon_role_names]` in `kysmod.ini` to change a spelling or
show its original bytes. No R or save conversion is needed.

## HD artwork

The desktop game and native capture look for `hd/pack.json` in the local
game directory. Extract an existing native pack beside `resource/`, or pass
`--hd path/to/pack` to try one without installing it. Use `--classic` to
force the original art. A missing or mismatched picture falls back to its
original. The interface, subscenes and battles keep their 800 × 450 logical view.
The web packager leaves desktop HD files and personal saves out of the bundle.

The HD world map starts at **Standard (1.25×)**, with or without biomes.
Classic art starts at **Wide (1×)**. Scroll or press `+` / `-` during world
travel to change the camera distance. Press `0` to restore the default for
the loaded art. The choice lasts for the session and leaves saves unchanged.
Both the desktop game and native capture accept `--world-view`.

| Option | Logical map size | Zoom |
| --- | --- | --- |
| `--world-view wide` (classic default) | 800 × 450 | 1× |
| `--world-view standard` (HD default) | 640 × 360 | 1.25× |
| `--world-view close` | 512 × 288 | 1.56× |

While walking or sailing, the camera pans between adjacent tiles. The
player stays centered, clicks follow the displayed map and scripts still
receive whole steps. Desktop HD travel with biomes prepares the next
lit [world view](tools/hd/BIOMES.md#scrolling-the-world) in the background.
At any given zoom, 3840 × 2160 covers the same area as 1280 × 720. SDL scales
the finished map once. Menus and text retain the display resolution.

At gates and room changes the game keeps the departing view on screen
until the next map is ready. The two views then dissolve over 200 ms.
Scripted fades to and from black keep their original behavior.

[Building and checking artwork](tools/hd/README.md) covers private authoring
inputs, original-ID exports and replay comparisons. For use in another mod,
start with the [numbered PNG format](tools/hd/NUMBERED.md).

### Portraits

The [Dragon portrait pack](docs/dragon-r-portraits.md) covers H0–266.
Stage it in `work/game/portraits` or use `--portraits output/portraits`.
The optional `[dragon_role_portraits]` section in `kysmod.ini` lets one
role use a different face while keeping the same combat bank. For example,
R497–515 can show a ninja while R93 keeps the 李沅芷 portrait.
Use `--portrait-sheets` with native capture to inspect H, R and dialogue
lookups without changing maps, scripts or player saves.

### Light, weather and biome details

Extract the [biome kit](tools/hd/BIOMES.md) beside `hd/` so the game can
find `work/game/biomes/biome.json`. With an HD base installed, desktop play
and native capture automatically light the world, rooms, caves and battles.
Without a kit the original-ID pack works on its own. Use `--biomes PATH`
to select another kit, `--no-biomes` for plain HD or `--no-battle-biomes`
to disable the layer only in combat.

```powershell
./build/Release/kys-dragon.exe --mod work/game
./build/Release/kys-dragon.exe --mod work/game --light night --weather rain
./build/Release/kys-dragon.exe --mod work/game --no-biomes
```

| Key | With a kit loaded |
| --- | --- |
| F6 | Switch between the entire layer and the HD baseline |
| F7 | Cycle local weather, clear, rain, snow, mist and dust |
| F8 | Cycle golden hour, day, night and a 12-minute daylight loop |
| F9 | Toggle reflections |
| F10 | Toggle plants, lanterns, pond edging, cave textures, hot rock and dust motes |

Light follows the materials and neighboring tiles. Windows project across
room floors until a partition, and cave openings follow clear ground between
rock faces. The web build packages original artwork only. The presentation
clock, weather and shortcuts stay out of game state, saves and replay input.

### Optional combat art

Use one or both of the [combat packs](tools/hd/COMBAT.md). Each path must
contain its own `pack.json`. Fighters use Dragon's original standing IDs
and per-head animation slots. The independent Dragon EFT pack provides
numbered frames. Add `--vfx-extras` for dynamic light and sparks.

```powershell
./build/Release/kys-dragon.exe --mod work/game --fighters output/fighters
./build/Release/kys-dragon.exe --mod work/game --fighters output/fighters --vfx output/vfx --vfx-extras --biomes output/biomes --light golden
```

The first command also works without a terrain pack. The second needs the
native terrain pack and biome kit. The local combat atlas includes an offline
review queue for gaps, source poses, timing and art decisions. It leaves the
original archives and existing installation alone.

For the two reviewed DOS distributions, the optional [R move repair](tools/hd/COMBAT.md#repair-starting-r-moves)
corrects animation lengths and cues in the starting `save/ranger.grp` and
assigns the crocodiles to bank 214. The fire toad keeps bank 216.
Apply it before building a fighter pack or recording new journals. Existing
player slots keep their own role records. Keep the original data to verify
older journals.

Classic mode also [aligns the Japanese fighters](tools/hd/COMBAT.md#japanese-encounters-and-ground-points)
on the battle grid. This applies to recognized original pictures at load
time. The combat atlas can show the original archive anchors for comparison.

## Headless play

```powershell
./build.ps1 -Headless
./build/Release-headless/kys_mcp.exe --mod work/game --save-dir build/mcp-saves
```

The stdio MCP supports character creation, navigation, event decisions, items,
manual or automatic combat, packed saves and inspection. Use `tools/list` for the
current schema. Debug shortcuts require an explicit `--debug`.

### CLI and verification

`kys_cli` accepts one JSON object per line on stdin or with `--run`. Each
object has a `tool` name and optional `arguments` object. `--tools` prints the
same catalog as MCP. The executable exits with 2 on rejected actions and 1 on
input or execution errors. For example, the following route visits 小村,
travels to 青城派, exchanges the introduction letter, practices 松風劍法
and completes a training encounter. It targets the repaired Dragon data.

```powershell
./build/Release/kys_cli.exe --mod work/game --run examples/qingcheng.jsonl --record build/first.replay.jsonl
./build/Release/kys_cli.exe --mod work/game --verify build/first.replay.jsonl
python -B -m unittest discover -s tests -v
```

Either native frontend accepts `--record NEW_FILE`. End the process via normal
EOF to seal its journal. The verifier re-executes commands, including pending
script choices and combat turns. It replays the recorded RNG seeds and script
clock samples, checks the game inputs, then compares the result, RNG and game
state after every command. The footer covers the full ordered journal. These
checksums detect regressions and accidental corruption. They provide no authentication. Debug
recordings require `--debug` again. A journal starting from an external player
slot requires the same packed slot via `--save-dir`. Verification routes all
writes to disposable storage. Player saves continue to initialize fresh RNG.

Journals include names and player decisions. Keep them private. The bundled
example contains only commands. Set `KYS_BIN` and `KYS_GAME` for integration
tests outside the default Release and work/game paths.

### Capture native frames

The desktop build of `kys_cli` can render a command file or a verified journal to a
**new** directory. Use one-based command numbers. Blank lines do not count.

```powershell
./build/Release/kys_cli.exe --mod work/game --verify build/first.replay.jsonl --capture tmp/play --steps 3,6,7,11,12 --size 1280x720 --motion
```

The files include `0003.png` (小村), `0006.png` (world), `0011.png` (青城
training) and an index in `frames.jsonl`. Omit `--steps` for every playable
command. `--motion` also saves each attack pose and effect frame, including
target delays. The renderer uses the same SDL draw paths as the desktop game
and runs without a window or audio device. The default is 1600×900. Choose a
16:9 size up to 7680×4320. These are gameplay snapshots with a fixed ambient
clock and clouds disabled. The CLI uses a synchronous redraw at the requested
resolution and exact tile center. Transient UI menus, fades, camera smoothing
and intermediate walking steps are outside this capture. The `worldView`
field records the logical width and height on world frames. Use
`--world-view wide` to match the extent of older captures. Ordinary CLI
and MCP runs need no artwork.

For a silent movie, use `--battle-playback` on the desktop CLI. It records
timed battle events, including movement, skill captions, effects, damage
numbers and fades. Interactive waits are skipped. Add `--bmp` for faster
capture with larger temporary files. The encoder needs FFmpeg with libx264
on PATH. Choose even dimensions and a new MP4 filename.

```powershell
./build/Release/kys_cli.exe --mod work/game --verify build/first.replay.jsonl --capture tmp/training-film --steps 11,12,13,14,15,16 --battle-playback --size 1920x1080
python -B -m tools.battle_video tmp/training-film output/training.mp4
```

See [record a fight](tools/hd/COMBAT.md#record-a-fight) for the HD switches,
slow playback and a reproducible 北冥神功 example.

Native capture discovers the same installed kit as desktop play. The
first frame uses `--at-ms` or zero. Each subsequent ambient frame advances
only the presentation clock. Select specific scene and WMP layout IDs
with comma-separated lists, or omit the lists to sweep every camera.

```powershell
./build/Release/kys_cli.exe --mod work/game --run examples/village.jsonl --capture tmp/night --steps 14 --weather rain --light night --at-ms 2300 --ambient-frames 50 --interval-ms 40
./build/Release/kys_cli.exe --mod work/game --run examples/village.jsonl --capture tmp/rooms --steps 3 --scene-views=1,14,16,65,72 --battle-views=28
python -B -m tools.hd review-biomes output/biomes output/environment --movies
```

The review command requires new output and the local native HD pack.
Open the resulting `index.html` directly. Omit `--movies` to skip FFmpeg.
See [capture and verification](tools/hd/BIOMES.md) for the scene and battle
sweeps, depth checks, fixed-time reproduction and CPU drawing benchmarks.
Use [the combat review commands](tools/hd/COMBAT.md) to compare the same
recorded action under each combination of fighters and effects.

## Web

Install the Emscripten SDK, supply `EMSDK` and `VCPKG_ROOT`, and run

```powershell
python -m pip install -r web/requirements.txt
./web/build.ps1 -GameData work/game
node --test web/save-backup.test.cjs
```

The ignored `web/dist/` contains the locally supplied game assets. Keep it
private. The original project's noncommercial resource notice applies to the
original materials. Keep provenance and redistribution permissions separate
for the engine, supplied data and new artwork.
