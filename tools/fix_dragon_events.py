"""One-time Dragon DOS 1.2 corrections for events, battles and the world map."""

from hashlib import sha256
from pathlib import Path
from struct import pack, unpack_from
from tempfile import TemporaryDirectory

if __package__:
    from .dragon_scripts import OFFSET, WRITE, UnknownScripts, repair_parser
else:
    from dragon_scripts import OFFSET, WRITE, UnknownScripts, repair_parser


# Match entire affected scripts and their source/target handlers. Other scripts
# (including the independent Shaolin correction) may have changed size.
CHECKED = (101, 171, 219, 222, 282, 284, 285, 303, 309, 378, 392, 393, 465, 517,
           518, 583, 584, 589, 590, 691, 889, 890, 911, 957, 983, 985, 991)
ORIGINAL = "44a7a09ecda251df9e4f98a1c4652082a33e8d14cd0bdc3bfd5d4606f9c32017"
CORRECTED = "b6740c2fe0e8e92441bebd7e167e103e03b24cbba7c8c326d889f03623aa505b"


def signature(records: list[bytes]) -> str:
    return sha256(b"".join(OFFSET.pack(len(records[k])) + records[k] for k in CHECKED)).hexdigest()


def check_map(game: Path) -> None:
    # Only the original scene templates. Never inspect player save slots.
    events = (game / "save/alldef.grp").read_bytes()
    tiles = (game / "save/allsin.grp").read_bytes()
    for scene, slot, x, y in ((104, 43, 37, 25), (104, 67, 43, 23), (104, 70, 43, 17),
                              (104, 86, 47, 17), (26, 11, 23, 25), (10, 28, 22, 19),
                              (11, 109, 15, 29), (100, 3, 25, 27), (70, 59, 53, 17)):
        event = 22 * (scene * 200 + slot)
        tile = 2 * (((scene * 6 + 3) * 64 + x) * 64 + y)
        if event + 22 > len(events) or tile + 2 > len(tiles):
            raise UnknownScripts("Incomplete Dragon scene templates")
        fields = unpack_from("<11h", events, event)
        if (fields[9:] != (y, x) or unpack_from("<h", tiles, tile)[0] != slot or
                (scene == 104 and any(fields[:9])) or
                (scene == 11 and fields[:9] != (0, 109, 0, 0, 0, 0, 0, 0, 0)) or
                (scene == 10 and fields[4] not in (222, 378)) or
                (scene == 100 and fields[2:4] != (583, 0)) or
                (scene == 70 and fields[:9] not in ((1, 0, 101, 0, 0, 0, 0, 0, 0), (0,) * 9)) or
                (scene == 26 and (fields[2] not in (318, 889) or fields[5] != 5890))):
            raise UnknownScripts(f"Unrecognized scene {scene} event {slot}")


def patched_events(index: bytes, group: bytes) -> tuple[bytes, bytes]:
    if len(index) % OFFSET.size or len(index) < (max(CHECKED) + 1) * OFFSET.size:
        raise UnknownScripts("Unrecognized kdef.idx")
    offsets = [0, *(n for (n,) in OFFSET.iter_unpack(index))]
    if offsets[-1] != len(group) or any(end < start or end % 2 for start, end in zip(offsets, offsets[1:])):
        raise UnknownScripts("Invalid Dragon script offsets")
    records = [group[start:end] for start, end in zip(offsets, offsets[1:])]
    current = signature(records)
    if current == CORRECTED:
        return index, group
    if current != ORIGINAL:
        raise UnknownScripts("Unrecognized Dragon event scripts")

    def insert(k: int, pc: int, instruction: bytes, jumps: tuple[int, ...] = ()) -> None:
        # PCs and relative jumps count words. The index counts bytes.
        code = bytearray(records[k])
        for operand in jumps:
            delta = unpack_from("<h", code, 2 * operand)[0]
            code[2 * operand:2 * operand + 2] = pack("<h", delta + len(instruction) // 2)
        code[2 * pc:2 * pc] = instruction
        records[k] = bytes(code)

    # After the second spider fight, all five approaches to the third group
    # must run K222. Slot 28 originally invoked the unrelated K378 chest.
    insert(219, 112, WRITE.pack(3, -2, 28, -2, -2, -2, -2, 222, -2, -2, -2, -2, -2, -2))
    # Xie Xun should require and consume the same token as the abbot.
    # K303 starts with check item 219, return on mismatch, remove one.
    insert(285, 0, records[303][:2 * 9])
    # Zhiguang's repeat conversation must not install the Shaolin hand-in.
    records[584] = records[584][:2 * 11] + pack("<h", -2) + records[584][2 * 12:]
    # Copy the primary Shi Potian and Zhong Ling registrations before the corresponding
    # party-size branches. Refusal must still jump past the entire success path.
    insert(393, 15, records[392][2 * 25:2 * 39], (7,))
    insert(518, 13, records[517][2 * 201:2 * 215], (12,))
    # Both Huo Du recruitment paths get the same vacant island tile. Leave
    # Song Qingshu's K983 at slot 70 untouched. K589 also has picture/ethics tests.
    huo = WRITE.pack(3, 104, 86, 1, 0, 985, 0, 0, 7016, 7016, 7016, -2, -2, -2)
    insert(589, 138, huo, (5, 124, 129))
    records[590] = records[590][:2 * 95] + huo + records[590][2 * 109:]
    # The village starts with an invisible copy of Hu Fei's K101 on Mei
    # Chaofeng's tile. Leave its coordinates available for K170/K465/K516.
    insert(691, 551, WRITE.pack(3, -2, 59, 0, 0, 0, 0, 0, 0, 0, 0, -2, -2, -2))
    # Both victories replace the guards' dialogue. Include slot 11, whose
    # initial K318 is an unrelated Golden Snake Cave event.
    guard = WRITE.pack(3, -2, 11, 1, 0, 889, 0, 0, -2, -2, -2, -2, -2, -2)
    insert(890, 576, guard)
    insert(911, 591, guard)
    if signature(records) != CORRECTED:
        raise RuntimeError("Unexpected Dragon patch result")
    out = bytearray()
    ends = bytearray()
    for record in records:
        out.extend(record)
        ends.extend(OFFSET.pack(len(out)))
    return bytes(ends), bytes(out)


def patched_rescue(game: Path, battles: bytes) -> bytes:
    # K783's W210 has R236 twice. Use the otherwise absent R237 for the
    # front row, leaving the pair R236/R235 on the flank. Each has its own HP.
    start = 210 * 186
    record = battles[start:start + 186]
    digest = sha256(record).hexdigest()
    if digest == "6f60a7fc20827c29e910e00e3a1e726e0b1dbe6ff34a052b2fb45f8c767c2937":
        return battles
    if digest != "0581840bad21840440f4e542009086753a53989a34236131c554a2ea65e2780a":
        raise UnknownScripts("Unrecognized W210 formation")
    index = (game / "save/ranger.idx").read_bytes()
    roles = (game / "save/ranger.grp").read_bytes()
    if len(index) != 24:
        raise UnknownScripts("Unrecognized ranger.idx")
    first, end = unpack_from("<II", index)
    if first + 238 * 182 > end or end > len(roles):
        raise UnknownScripts("Incomplete Dragon roles")
    for role in (236, 237):
        number, name = unpack_from("<h6x10s", roles, first + role * 182)
        if number != role or name.split(b"\0")[0] != "日月教徒".encode("cp950"):
            raise UnknownScripts(f"Unexpected rescue participant R{role}")
    position = start + 2 * (33 + 3)  # TWarData.Enemy[3]
    return battles[:position] + pack("<h", 237) + battles[position + 2:]


def patched_mingxia(index: bytes, fields: bytes) -> bytes:
    """W171 uses layout 26. Keep its grass and shoreline, clearing only objects."""
    if len(index) < 27 * OFFSET.size:
        return fields
    start, end = unpack_from("<II", index, 25 * OFFSET.size)
    field = fields[start:end]
    # Limit this one-time repair to the two known layouts, leaving mods alone.
    version = sha256(field).hexdigest()
    if version == "5e485fa03d1ad21fa40beb0d3b111f69efdb043db2a3eccdf5fb32574ab4224a":
        # KYS-CPP game-dragon clears the arena (including cave parts 2370–2372)
        # and cuts paths through the reeds. Inclusive row and column ranges.
        clear = (
            (11, 36, 18, 37), (19, 19, 38, 38),
            (5, 5, 36, 37), (6, 7, 11, 41), (7, 7, 10, 10),
            (8, 29, 11, 12), (13, 13, 10, 10), (18, 19, 10, 10),
            (28, 29, 13, 13), (30, 30, 12, 17), (31, 31, 14, 17),
            (8, 12, 41, 42), (9, 10, 40, 40), (11, 25, 42, 43),
            (18, 18, 41, 41), (26, 26, 42, 42), (27, 31, 42, 43),
            (29, 29, 40, 40), (30, 31, 39, 41),
        )
    elif version == "26ca3690d167b5bed77f1470a8464f5655449f6bcf17bc836b2caa2a47e931d5":
        clear = ()
    else:
        return fields
    # Both editions leave a non-drawable 2373 beside rock 1487.
    result = bytearray(fields)
    for first, last, left, right in (*clear, (38, 38, 24, 24)):
        for row in range(first, last + 1):
            pos = start + 2 * (64 * 64 + row * 64 + left)
            size = 2 * (right + 1 - left)
            result[pos:pos + size] = bytes(size)
    return bytes(result)


def corrections(game: Path, *, skip_unknown: bool = False) -> dict[Path, tuple[bytes, bytes]]:
    """Plan changes before writing. Staging can skip unrecognized data independently."""
    resource = game / "resource"
    idx, grp = resource / "kdef.idx", resource / "kdef.grp"
    changes = {}
    try:
        check_map(game)
        index, scripts = idx.read_bytes(), grp.read_bytes()
        offsets, events = patched_events(index, scripts)
        if events != scripts:
            changes[grp] = scripts, events
            changes[idx] = index, offsets
    except UnknownScripts as exc:
        if not skip_unknown:
            raise
        print(f"{exc}. Skipped Dragon event corrections.")
    war = resource / "war.sta"
    if war.is_file():
        try:
            original = war.read_bytes()
            corrected = patched_rescue(game, original)
            if original != corrected:
                changes[war] = original, corrected
        except UnknownScripts as exc:
            if not skip_unknown:
                raise
            print(f"{exc}. Skipped rescue battle correction.")
    layouts = resource / "warfld.grp"
    offsets = resource / "warfld.idx"
    if layouts.is_file() and offsets.is_file():
        original = layouts.read_bytes()
        corrected = patched_mingxia(offsets.read_bytes(), original)
        if original != corrected:
            changes[layouts] = original, corrected
    buildings = resource / "building.002"
    if buildings.is_file():
        original = buildings.read_bytes()
        # Only the stock DOS map. Remove MMAP 1209 at (52, 223) obscuring
        # Lingjiu Palace. No buildx/buildy cells reference this rock.
        if sha256(original).hexdigest() == "de6944c7f914e03217595056a5d3c402575faca08dee5cce682bdf067cb5b7c3":
            pos = 2 * (223 * 480 + 52)
            changes[buildings] = original, original[:pos] + b"\0\0" + original[pos + 2:]
    return changes


def repair(game: Path, backup: Path | None = None) -> bool:
    """Check by default. With a new backup directory, install the checked files together."""
    game = game.resolve()
    changes = corrections(game)
    if not changes:
        return False
    if backup is None:
        return True
    if backup.resolve().is_relative_to(game):
        raise ValueError("Choose a new backup directory outside the game")
    backup.mkdir()
    with TemporaryDirectory(dir=game / "resource") as directory:
        temp = Path(directory)
        for path, (before, after) in changes.items():
            (backup / path.name).write_bytes(before)
            (temp / path.name).write_bytes(after)
            (temp / ("old-" + path.name)).write_bytes(before)
        installed = []
        try:
            for path, (before, _) in changes.items():
                if path.read_bytes() != before:
                    raise RuntimeError(f"{path.name} changed during repair")
                (temp / path.name).replace(path)
                installed.append(path)
        except (OSError, RuntimeError):
            for path in reversed(installed):
                (temp / ("old-" + path.name)).replace(path)
            raise
    return True


if __name__ == "__main__":
    parser = repair_parser(__doc__, "directory")
    args = parser.parse_args()
    try:
        if not repair(args.game, args.backup):
            print("No matching Dragon data corrections needed.")
        elif args.backup:
            print(f"Corrected Dragon data. Originals saved in {args.backup}")
        else:
            print("Dragon data needs correction. Supply --backup DIRECTORY to apply it.")
    except (OSError, ValueError, RuntimeError) as exc:
        parser.error(str(exc))
