"""Build a Windows x64 distribution from the native build and a staged HD game."""
from __future__ import annotations

import argparse
import os
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

from art_package import ArtSources
from package_assets import write_game


ROOT = Path(__file__).resolve().parents[1]
PREFIX = "KYS-Dragon/"


def windows_files(build: Path, vcpkg: Path):
    yield "kys-dragon.exe", build / "kys-dragon.exe"
    for dll in sorted(build.glob("*.dll")):
        yield dll.name, dll
    yield "LICENSE", ROOT / "LICENSE"
    for project in ("mlcc", "kys-map-effects"):
        yield f"licenses/{project}.txt", ROOT / project / "LICENSE"
    yield "licenses/vcpkg.txt", vcpkg / "LICENSE.txt"
    share = build / "vcpkg_installed/x64-windows/share"
    for notice in sorted(share.glob("*/copyright")):
        name = notice.parent.name
        if name not in ("catch2", "vcpkg-cmake", "vcpkg-cmake-config", "yasm"):
            yield f"licenses/{name}.txt", notice
    docs = ROOT / "docs/artwork"
    yield "KYS-Dragon-HD.md", docs / "KYS-Dragon-HD.md"
    for name in ("BIOME-AGENTS.md", "BIOMES.md", "PORTING.md"):
        yield "biomes/" + name.removeprefix("BIOME-"), docs / name


def package_windows(source: Path, output: Path, build: Path, vcpkg: Path):
    sources = ArtSources(Path.home() / ".kys-dragon/windows-sources", [source, output.parent])
    output.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(output, "x", compression=ZIP_DEFLATED) as game:
        for name, path in windows_files(build, vcpkg):
            game.write(path, PREFIX + name)
        write_game(game, source, sources, {}, prefix=PREFIX, compact_images=False)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--build", type=Path, default=ROOT / "build/Release")
    parser.add_argument("--vcpkg", type=Path, default=os.getenv("VCPKG_ROOT"), required=not os.getenv("VCPKG_ROOT"))
    args = parser.parse_args()
    package_windows(args.source.resolve(), args.output.resolve(), args.build, args.vcpkg)
