"""Preserve the abbot's item event in Dragon DOS 1.2 scripts K702 and K885."""

from argparse import ArgumentParser
from pathlib import Path
from struct import Struct
from tempfile import NamedTemporaryFile


class UnknownScripts(ValueError):
    """The event data does not match this edition of Dragon."""


# PCs count signed 16-bit words within the script. Opcode 3 writes a D record.
# Check both the item hand-in and the two conversations before changing either.
OFFSET = Struct("<I")
WRITE = Struct("<14h")
PRESERVE = -2
ITEM_WORD = 6


def patched_scripts(index: bytes, scripts: bytes) -> bytes:
    if len(index) < 886 * OFFSET.size or len(index) % OFFSET.size:
        raise UnknownScripts("Unrecognized kdef.idx")

    def instruction(script: int, pc: int, args: tuple[int, ...], *, fix: bool = False) -> None:
        start = OFFSET.unpack_from(index, (script - 1) * OFFSET.size)[0]
        end = OFFSET.unpack_from(index, script * OFFSET.size)[0]
        pos = start + pc * 2
        if start % 2 or end % 2 or not pos + WRITE.size <= end <= len(scripts):
            raise UnknownScripts(f"Invalid K{script} bounds")
        original = (3, *args, -2, -2, -2, -2, -2, -2)
        current = WRITE.unpack_from(scripts, pos)
        if fix:
            repaired = (*original[:ITEM_WORD], PRESERVE, *original[ITEM_WORD + 1:])
            if current == repaired:
                return
            if current == original:
                WRITE.pack_into(result, pos, *repaired)
                return
        if current != original:
            raise UnknownScripts(f"Unrecognized K{script} instruction at PC {pc}")

    result = bytearray(scripts)
    instruction(301, 907, (-2, 12, -2, 0, -2, 303, 0))
    instruction(303, 44, (-2, -2, -2, -2, -2, 0, 0))
    instruction(884, 150, (28, 12, 1, 0, 885, -2, 0))
    instruction(702, 35, (-2, -2, 1, 0, 886, 0, 0), fix=True)
    instruction(885, 271, (-2, 12, 1, 0, 886, 0, 0), fix=True)
    return bytes(result)


def repair(game: Path, backup: Path | None = None) -> bool:
    """Check by default. With an explicit backup, replace only the script file."""
    game = game.resolve()
    path = game / "resource/kdef.grp"
    index = path.with_suffix(".idx").read_bytes()
    original = path.read_bytes()
    patched = patched_scripts(index, original)
    if patched == original:
        return False
    if backup is None:
        return True
    if backup.resolve().is_relative_to(game):
        raise ValueError("Choose a new backup file outside the game directory")
    with backup.open("xb") as out:
        out.write(original)
    with NamedTemporaryFile(dir=path.parent, delete=False) as out:
        temp = Path(out.name)
        out.write(patched)
    try:
        if path.read_bytes() != original or path.with_suffix(".idx").read_bytes() != index:
            raise RuntimeError("Script data changed during repair")
        temp.replace(path)
    finally:
        temp.unlink(missing_ok=True)
    return True


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("--backup", type=Path, help="Apply the fix and keep the original in this new file")
    args = parser.parse_args()
    try:
        if not repair(args.game, args.backup):
            print("The Shaolin item hand-in is already preserved.")
        elif args.backup:
            print(f"Repaired Shaolin scripts. Original saved in {args.backup}")
        else:
            print("The Shaolin scripts need repair. Supply --backup FILE to apply it.")
    except (OSError, ValueError, RuntimeError) as exc:
        parser.error(str(exc))
