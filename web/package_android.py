"""Build the private Android game.zip with the same HD banks as the web player."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED, ZIP_STORED

from art_package import ArtSources
from package_assets import omit_original, prepare_runtime, runtime_files


# Never copy the entire game tree: it can contain player saves and art sources.
REQUIRED = ("kysmod.ini", "save/ranger.idx", "save/ranger.grp", "save/allsin.grp",
            "save/alldef.grp", "resource/chinese.ttf", "resource/eng.ttf",
            "resource/kdef.grp", "list/effect.bin")


def package_android(source: Path, output: Path, archive: Path, overrides: dict[str, Path]):
    if not any((source / root / "pack.json").is_file() for root in ("resource", "hd")):
        raise ValueError("Android requires an HD pack")
    for name in REQUIRED:
        if not (source / name).is_file():
            raise ValueError(f"Missing {source / name}. Android requires the HD game data.")
    sources = ArtSources(archive, [source, output.parent, *overrides.values()])
    encoded, compact, omitted = prepare_runtime(source, overrides, sources)
    if not compact:
        raise ValueError("No matching HD sprite banks. Check the HD pack against the game data.")
    output.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(output, "w", compression=ZIP_DEFLATED) as game:
        for art in encoded.values():
            method = ZIP_STORED if art.name.endswith((".webp", ".png")) else ZIP_DEFLATED
            game.writestr(art.name, art.data, compress_type=method)
        for name, path in runtime_files(source):
            skip = omit_original(name, omitted)
            if skip or name in compact or path.suffix.lower() in (".png", ".webp"):
                sources.save(name, path, path.read_bytes(), None if skip else name)
            if skip:
                continue
            if name in compact:
                game.writestr(name, compact[name])
            else:
                game.write(path, name)
        manifest = [(entry.filename, entry.file_size, entry.CRC) for entry in game.infolist()]
    sources.snapshot(json.dumps(sorted(manifest)).encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--vfx", type=Path)
    parser.add_argument("--fighters", type=Path)
    args = parser.parse_args()
    overrides = {name: path.resolve() for name, path in (("vfx", args.vfx), ("fighters", args.fighters)) if path}
    package_android(args.source.resolve(), args.output.resolve(), Path.home() / ".kys-dragon/android-sources", overrides)
