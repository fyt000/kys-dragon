"""Build the private Android game.zip with the same HD banks as the web player."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED, ZIP_STORED

from art_package import ArtSources
from package_assets import omit_original, prepare_runtime


# Never copy the entire game tree: it can contain player saves and art sources.
REQUIRED = ("kysmod.ini", "save/ranger.idx", "save/ranger.grp", "save/allsin.grp",
            "save/alldef.grp", "resource/chinese.ttf", "resource/eng.ttf",
            "resource/kdef.grp", "list/effect.bin", "hd/pack.json")
RUNTIME = ("kysmod.ini", "cc/*.txt", "list/leave.bin", "list/levelup.bin", "list/effect.bin",
           "list/match.bin", "list/*.txt", "resource/*", "music/*.mid", "music/*.mp3",
           "music/*.sf2", "sound/*.wav", "fight/*.grp", "fight/*.idx", "head/*.png",
           "item/*.png", "save/ranger.idx", "save/ranger.grp", "save/allsin.grp", "save/alldef.grp")


def package_android(source: Path, output: Path, archive: Path, overrides: dict[str, Path]):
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
        for pattern in RUNTIME:
            for path in sorted(source.glob(pattern)):
                if not path.is_file():
                    continue
                name = path.relative_to(source).as_posix()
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
