# 蒼龍逐日 · KYS Dragon

A C++23 implementation of the Dragon RPG, derived from the C++ port in
[kys-pascal](https://github.com/fyt000/kys-pascal). The `dragon-reference` tag
retains the original checkout at `fcbca3e`. The engine targets Dragon DOS 1.2
with [documented fixes and growth settings](docs/苍龙逐日.md). See the
[player changelog](docs/更新日志.md#玩家更新日志) for game data corrections. Event bytecode,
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
private directory. For matching DOS 1.2 data it also applies the
[Shaolin hand-in fix](docs/苍龙逐日.md#已修复的剧情冲突--少林方丈) and the
[island, quest and rescue battle fixes](docs/苍龙逐日.md#钓鱼岛与其他剧情修复) in that copy.
The source directory stays untouched. Omit `-GameData` to prepare the dependency alone.

```powershell
./bootstrap.ps1 -GameData 'D:/my-local-dragon-game'
./build.ps1
ctest --test-dir build/Release --output-on-failure
./build/Release/kys-dragon.exe --mod work/game
```

Existing installations keep game data outside Git. With the game closed, run
`python -B tools/fix_dragon_events.py work/game` to check the quest scripts and
battle records. Append `--backup work/before-dragon-events` to back up the
originals in a new directory and install the corrections. The [separate
Shaolin check](tools/fix_shaolin.py) remains independent. Neither tool edits player saves.

Use `--touch` for the touch controls. Native player saves go in the chosen game's
`save/` directory. Keep each player's slots together as `rN.grp`, `sN.grp` and
`dN.grp` (slots 1 through 11). Only idle world and scene positions are saveable.
The runtime RNG is fresh on normal load. The browser backup transports the same
packed bytes.

The optional desktop [in-game guide](docs/dragon-guide.md) covers all fourteen
books, 正邪 routes, optional rewards and the endgame. Launch it with
`./build/Release/kys-dragon.exe --mod work/game --guide examples/dragon-guide.json`.
During exploration open **Esc → 攻略**. Select a book with **↑ ↓**, reveal the
current hint with **Enter** and browse routes with **← →**. **江湖行記** lists
possible item uses and shared side quests. Edit the [JSON](examples/dragon-guide.json)
to change the advice. Use `--guide` alone for clues inferred from installed scripts.

Four DOS role names contain literal `??` where a character was lost. Dragon
shows [guarded UTF-8 spellings](docs/dragon-r-names.md) for those exact R
records. Edit `[dragon_role_names]` in `kysmod.ini` to change a spelling or
show its original bytes. No R or save conversion is needed.

## HD artwork

The game and native capture discover installed packs in `hd/`, `portraits/`
and `fighters/` beside `resource/`. Each directory has its own `pack.json`.
Use `--hd path/to/pack` to try a specific base pack without automatically
loading the installed portraits or fighters. Use `--classic` to
force the original art. A missing or mismatched picture falls back to its
original. The interface, subscenes and battles keep their 800 × 450 logical view.
The web build packages installed HD art by its runtime index and excludes personal saves.

In battle, pale points show selectable tiles. The gold ring marks the
current aim, and the movement counter shows its path cost and your step
budget. A line or cross follows the technique's direction. For area attacks,
the bronze outline shows the affected ground. A red diamond marks each
opponent inside the preview, even when health bars are hidden. The count
describes coverage and does not predict whether the attack will land.

Current health, internal energy and stamina are tinted on both character
views. The energy color follows the character's yin, yang or balanced
affinity. Equipment bonuses share the color of equipped gear. In the bag,
green values mark benefits, including reductions in poison or injury.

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
receive whole steps. HD travel with biomes uses the same
[scrolling renderer](tools/hd/BIOMES.md#scrolling-the-world-and-scenes)
for the world and scenes. It prepares the next lit view in a second buffer.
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
find `work/game/biomes/biome.json`. With an HD base installed, desktop,
web and native capture automatically light the world, rooms, caves and battles.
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
| F7 | Cycle local weather, clear, rain, thunderstorms, snow, mist and dust |
| F8 | Cycle golden hour, day, night and a 12-minute daylight loop |
| F9 | Toggle reflections |
| F10 | Toggle plants, lanterns, pond edging, cave textures, hot rock and dust motes |

Light follows the materials and neighboring tiles. Windows project across
room floors until a partition, and cave openings follow clear ground between
rock faces. The presentation
clock, weather and shortcuts stay out of game state, saves and replay input.

### Optional combat art

Install the fighter pack in `work/game/fighters` for normal play or select
one with `--fighters`. The [combat packs](tools/hd/COMBAT.md) each need
their own `pack.json`. Fighters use Dragon's original standing IDs
and per-head animation slots. The independent Dragon EFT pack provides
numbered frames. Add `--vfx-extras` for dynamic light and sparks.

```powershell
./build/Release/kys-dragon.exe --mod work/game --fighters output/fighters
./build/Release/kys-dragon.exe --mod work/game --fighters output/fighters --portraits output/portraits
./build/Release/kys-dragon.exe --mod work/game --fighters output/fighters --vfx output/vfx --vfx-extras --biomes output/biomes --light golden
```

The first two commands also work without a terrain pack. Use the second
with the [paired fighter and portrait packs](tools/hd/COMBAT.md#separate-appearances-for-fighter-140)
to see 風清揚 with his sword and 游駒 with his polearm. The third needs the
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
node --test web/asset-store.test.cjs web/save-backup.test.cjs
python -B -m unittest discover -s tests -p test_web_package.py
python -B web/serve.py
```

The last command serves only `web/dist/` on the loopback interface. Open
[the local game](http://127.0.0.1:8765/) and keep the origin, port and browser
profile consistent to retain saves and downloaded resources. For other hosts
serve the build over HTTPS with the headers in `web/_headers`. Serve the
`.gz` files as ordinary binary data without a `Content-Encoding` header.
The loader checks the compressed bytes and decompresses them itself.

The build creates two memory configurations of the same C++ game.
Cross-origin isolated browsers with shared memory and multiple logical cores
run raster jobs on Web Workers. Other hosts load just the single-threaded
module. Both use the same C++ renderer as desktop, including actor depth,
lighting and weather. They share the pack manifest, camera and saves.
The single-threaded module advances the same work over several frames.
The local server sets `Cross-Origin-Opener-Policy: same-origin` and
`Cross-Origin-Embedder-Policy: require-corp`. A plain static server without
those headers selects the slower fallback. Inspect `crossOriginIsolated`
and the loaded `kys-dragon-mt.js` script to check the worker configuration.
The two dependency builds are cached separately. Use `-PackageOnly`
after changing game data without changing the engine or its JavaScript runtime.

By default the MIDI instrument bank stays in its original SF2 format in
a separate compressed bundle. FluidSynth can switch tracks without decoding
all the Vorbis samples again. Use `-CompressSoundFont` for a smaller SF3
bundle if download size matters more than first playback and track changes.

Install the same `hd/`, `portraits/`, `fighters/` and `biomes/` folders under `-GameData`
as for desktop play. The web packager preserves indexed images, variant
atlases, occlusion masks, portrait alternatives and kit textures byte for
byte. It groups artwork by category and nearby IDs. The first title input
starts loading common play data unless the browser requests Data Saver.
The visible terrain and its margins determine which HD bundles to request
in parallel for the world, scenes and battles.
Keep authoring files outside the game directory.

### Measure WebGL walking

Run `python -B web/serve.py` after a full build. With Node.js 20 or newer,
Playwright and its Chromium browser installed, use a local browser backup
saved on a clear stretch of road or in a room with space to walk. Keep
the backup outside the repository. These examples use the first save slot.

```powershell
node web/bench-walk.cjs D:\private\dragon.json --cores 4 --throttle 2 --width 1920 --key Right --leg-ms 500
node web/bench-walk.cjs D:\private\dragon.json --cores 4 --throttle 2 --width 3840 --seconds 15 --hud --menus
node web/bench-walk.cjs D:\private\dragon.json --cores 1 --slot 1 --seconds 15
```

The script opens a temporary browser profile on loopback, imports the
specified slot, loads it, then holds the chosen arrow key and reverses
direction every `--leg-ms` milliseconds. Use `--key Up`, `Right`, `Left` or
`Down`. Pick a leg short enough to avoid doors and walls. The profile and
its saves disappear on exit. To use a preinstalled Chromium binary, set
`PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH` to its path.

On the world map, `--hud` toggles location labels through the standard
Dragon settings menu. It assumes the shipped default of hidden labels.
`--menus` opens the command list, character sheet and inventory after the
walk, using the standard Dragon menu order. For each screen the report
separates opening work (including first use of fonts and pictures) from
three seconds with the screen open. An idle screen with no presentations
has a null `frameWorkMs`. The probe counts texture creation during both
phases and full-size CPU uploads throughout menu entry and display.

The first round trip warms the cache. Its separate `firstRoundTrip` entry
reports the delay from pressing the key to the next SDL presentation and
the frame intervals during departure. The main measurements start after
that trip. Results include the selected module, GPU, SDL presentations
per second, frame-interval percentiles, browser animation-frame cadence,
texture traffic and resource requests. Compare the p99 of `frameWorkMs`
(work inside the engine's presentation step) against the 16 ms budget.
`presentIntervalMs` also includes time waiting for the next frame.
The benchmark fails on CPU uploads covering the entire drawing buffer
during the measured walk or menu tests. GPU render targets and copies
stay on the GPU and do not count. A horizontal texture strip indicates a
pan. A low strip count can indicate blocked movement. The benchmark
rejects runs with no strips or multiple pan widths, such as a
walk through a door between a Standard world view and a full-width scene.
Transitions between equal-width maps cannot be detected this way.

`--cores` changes the concurrency reported to the launcher. Use `--cores 1`
for the single-threaded module. `--throttle` asks Chromium to slow script
execution after loading. These approximate lower-end hardware and do
not constrain the physical CPU, worker pool scheduling or GPU. Use
`--software` for a separate SwiftShader stress run. The
[renderer handoff](docs/webgl-renderer-handoff.md) records the measured
routes, reference checks and the remaining town reversal hitch.

### Local resources and offline play

- A normal launch downloads resources on demand and keeps verified compressed
  bundles in Cache Storage when available. A later visit reuses identical
  bundles. The game still needs the site to launch until an offline install.
- Open **资源管理** (the box next to the save button) and choose **下载并缓存全部资源**
  to install every bundle and the launcher. **暂停下载** lets the current requests
  finish. Choosing download again checks the saved bundles and fills any gaps.
- The web build also creates `output/KYS-Dragon-assets.zip` outside the served
  folder. Choose **从本地 ZIP 安装**, or open [the ZIP launcher](http://127.0.0.1:8765/?local)
  to select it before any game bundle downloads. The browser reads the ZIP
  locally. It never uploads it. Keep the ZIP intact and use the matching
  asset version. The site supplies the page, manifest and both engine builds.
  An engine-only update with identical packed resources can reuse the ZIP.
- After the offline confirmation, reopen the same game URL. The offline
  launcher is a service worker scoped to the game folder. An online launch
  can use a newer build. Run the install again to update the offline copy,
  then close all tabs for this game to activate a pending replacement.
  The old offline version remains usable during an incomplete update.
- **清除资源缓存（保留存档）** removes game bundles and leaves saves and the
  original ZIP alone. Playing offline again requires a fresh install.
  If persistent storage is unavailable or full, a valid local ZIP can supply
  resources for the current tab. Browser storage can be evicted. Clearing
  all site data also deletes IDBFS saves, so export backups from **存档管理**.

The archive stores only the current manifest's compressed bundles. Its
`KYS1` comment follows the Chess offset convention, with a separate Dragon
manifest. The browser checks the package fingerprint, byte ranges, sizes
and SHA-256 hashes. It never executes files or takes extraction paths from a ZIP.

The ignored `web/dist/` and player ZIP contain the locally supplied game assets. Keep them
private. The original project's noncommercial resource notice applies to the
original materials. Keep provenance and redistribution permissions separate
for the engine, supplied data and new artwork.
