"""Build the private Android game.zip with the same HD banks as the web player."""
from __future__ import annotations

import argparse
from pathlib import Path
from zipfile import ZipFile

from art_package import ArtSources
from package_assets import REQUIRED, write_game


def package_android(source: Path, output: Path, archive: Path, overrides: dict[str, Path]):
    sources = ArtSources(archive, [source, output.parent, *overrides.values()])
    output.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(output, "w") as game:
        write_game(game, source, sources, overrides)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--vfx", type=Path)
    parser.add_argument("--fighters", type=Path)
    args = parser.parse_args()
    overrides = {name: path.resolve() for name, path in (("vfx", args.vfx), ("fighters", args.fighters)) if path}
    package_android(args.source.resolve(), args.output.resolve(), Path.home() / ".kys-dragon/android-sources", overrides)
