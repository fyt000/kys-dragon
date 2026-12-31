"""Create a private, isolated development game directory from supplied Dragon data."""
from argparse import ArgumentParser
from pathlib import Path
import shutil

if __package__:
    from .dragon_scripts import UnknownScripts
    from .fix_dragon_events import corrections
    from .fix_shaolin import patched_scripts
else:
    from dragon_scripts import UnknownScripts
    from fix_dragon_events import corrections
    from fix_shaolin import patched_scripts

BASELINE = ("ranger.idx", "ranger.grp", "allsin.grp", "alldef.grp")
FOLDERS = ("cc", "fight", "head", "list", "music", "resource", "sound")


def stage(source: Path, destination: Path) -> None:
    source, destination = source.resolve(), destination.resolve()
    if destination.exists() or source in destination.parents:
        raise ValueError("Choose a new directory outside the source. Existing games and saves are never overwritten.")
    files = [Path("kysmod.ini"), *(Path("save") / name for name in BASELINE)]
    for path in (*files, Path("resource/kdef.grp"), Path("list/effect.bin")):
        if not (source / path).is_file():
            raise ValueError(f"Missing input {source / path}")
    for folder in FOLDERS:
        files.extend(p.relative_to(source) for p in (source / folder).rglob("*")
                     if p.is_file() and p.suffix.lower() not in {".exe", ".dll", ".bat", ".cmd"})
    destination.mkdir(parents=True)
    for path in files:
        (destination / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source / path, destination / path)
    scripts = destination / "resource/kdef.grp"
    index = scripts.with_suffix(".idx")
    if index.is_file():
        original = scripts.read_bytes()
        try:
            patched = patched_scripts(index.read_bytes(), original)
        except UnknownScripts:
            print("Unrecognized Shaolin scripts. Copied event data unchanged.")
        else:
            if patched != original:
                scripts.write_bytes(patched)
                print("Preserved the Shaolin item hand-in in the staged copy.")
        for file, (_, updated) in corrections(destination, skip_unknown=True).items():
            file.write_bytes(updated)
            print(f"Corrected Dragon {file.name} in the staged copy.")
    print(f"Staged {len(files)} files in {destination}")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    stage(args.source, args.destination)
