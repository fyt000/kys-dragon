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

## Headless play

```powershell
./build.ps1 -Headless
./build/Release-headless/kys_mcp.exe --mod work/game --save-dir build/mcp-saves
```

The stdio MCP supports character creation, navigation, event decisions, items,
manual or automatic combat, packed saves and inspection. Use `tools/list` for the
current schema. Debug shortcuts require an explicit `--debug`.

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
