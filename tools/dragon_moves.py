"""Repair verified Dragon DOS 1.2 action layouts and crocodile heads in starting R."""
from __future__ import annotations

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
from struct import Struct
from tempfile import NamedTemporaryFile

INDEX = Struct("<6i")
ROLE = Struct("<91h")
HEAD = Struct("<h")
MOTION = Struct("<15h")
LAYOUT = (836, 108034, 153064, 158576, 174080, 174230)
CROCODILES = range(311, 320)
# Offsets refer to the packed role's array position, not its often reused ListNum.
# These are physical poses per facing, established from the Dragon pictures.
# The published HD packs are never used to infer a length.
SINGLE = {
    39: 8, 93: 10, 94: 10, 95: 8, 96: 13, 97: 10, 98: 13, 100: 12,
    103: 10, 107: 10, 108: 10, 109: 14, 110: 10, 114: 13, 119: 9, 120: 7,
    121: 11, 122: 11, 124: 11, 126: 11, 128: 9, 137: 11, 139: 10, 140: 10,
    141: 12, 142: 12, 149: 14, 150: 10, 151: 14, 164: 15, 172: 8, 188: 13,
    195: 12, 214: 9, 216: 11,
}
# Heads with byte-identical complete archives, including the legacy pivots.
REFERENCE = {
    94: 179, 96: 3, 97: 62, 98: 71, 99: 17, 100: 14, 103: 62, 106: 26,
    107: 179, 108: 179, 109: 19, 110: 133, 118: 17, 120: 173, 121: 41,
    122: 165, 124: 68, 126: 68, 129: 185, 137: 24, 139: 11, 140: 133,
    149: 70, 150: 20, 154: 17, 164: 67, 166: 17, 172: 171, 188: 57,
    189: 26, 195: 183,
}
# The repeated sect banks duplicate the opening record and then repeat the
# remaining 4*n-1 pictures. A second copy is not a longer swing. 092 repeats
# the whole strip exactly. 192 is different in two supplied distributions.
REPEAT = {92: 9, 190: 8, 191: 8, 192: 8, 193: 11, 197: 9, 203: 7, 210: 11}
EXTRA = {53: (14, 14, 17), 99: (10, 7), 106: (9, 8), 118: (10, 7),
         129: (15, 9), 154: (10, 7), 166: (10, 7), 189: (9, 8)}
HEADS = set(SINGLE) | set(REPEAT) | set(EXTRA)

# Restrict this recipe to the reviewed sources. Include all affected owners,
# slot identities, skills, magic types and motion words. Ignore unrelated
# growth, quest and inventory edits. Pictures are checked independently.
BANKS_SHA = "9e9f35d187cb28f50e79f8b2e0ac1c1e9dd0223eb54ed9086376e4acadda4fe0"
SOURCE_SHA = "7acd43ac1b4204bfe49bfdbea3bef4253734e9b354bc313ac48675bc532f9966"
# fight192 digest -> edition, poses, earlier moves-only R, current corrected R.
VERSIONS = {
    "5591144ccc03c1f3b6e1544ea7edf63766a3e115b96874b0b2354f8ae3e3f63b": (
        "clzr", 8, "ff033de05a8d1b95e17ad0d6f298dee2ad9725cba4c0d7307bf1a13103b9ee65",
        "60bb0ebf06ed8ac181766f803f2342481fd16e9f0c6cfbc0f291983999ebf495"),
    "75aab0b9d3b71c0093f4e9166def0ff4e2a306d44cfa12dfdf8825d04165b98e": (
        "dos12", 11, "07cad3635830fd6c00caacec69c65a7b9202003a6575f6ab7076dbfac6295176",
        "f1043d20e31d2f82b20a59bb037150b8fe3d56020290719e232896b13bc04b56"),
}


def digest(payload):
    return sha256(payload).hexdigest()


def profile(catalog):
    if len(catalog) != LAYOUT[-1]:
        raise ValueError("Expected a complete Dragon starting R file")
    evidence = bytearray()
    for offset in range(LAYOUT[0], LAYOUT[1], ROLE.size):
        role = ROLE.unpack_from(catalog, offset)
        if role[1] in HEADS:
            evidence += offset.to_bytes(4, "little") + catalog[offset:offset+4] + catalog[offset+8:offset+18]
            evidence += catalog[offset+50:offset+80] + catalog[offset+126:offset+146]
    for offset in range(LAYOUT[3], LAYOUT[4], 136):
        evidence += catalog[offset:offset+12] + catalog[offset+24:offset+26]
    return digest(evidence)


def read_banks(root):
    banks = {}
    for head in sorted(HEADS | set(REFERENCE.values())):
        base = root / "fight" / f"fight{head:03}"
        banks[head] = base.with_suffix(".idx").read_bytes(), base.with_suffix(".grp").read_bytes()
    return banks


def signatures(banks):
    common = sha256()
    for head, (index, group) in sorted(banks.items()):
        if head != 192:
            common.update(sha256(index).digest())
            common.update(sha256(group).digest())
    return common.hexdigest(), digest(b"".join(banks[192]))


def change(head, motion, kinds, kunlun):
    """Lay out the original strips in increasing R mode order."""
    counts, delays, sounds = [list(motion[n:n+5]) for n in (0, 5, 10)]
    if head == 53:
        # 0..55 == 56..111. Removing the duplicate yields the original
        # 段譽 bank exactly. Its 奇門 record supplies the last strip's delays.
        counts[4], delays[4], sounds[4] = EXTRA[head][2], 12, 0
    else:
        if len(kinds) != 1 or not kinds <= {1, 2, 3, 4}:
            raise ValueError(f"Ambiguous skill type for head {head}")
        mode, = kinds
        old = next(i for i, count in enumerate(counts) if count)
        if head == 192:
            length = kunlun
        elif head in EXTRA:
            length = EXTRA[head][1 if REFERENCE[head] == 17 else 0]
        else:
            length = SINGLE[head] if head in SINGLE else REPEAT[head]
        # Every affected owner except 段譽 uses just one attack type. Keep
        # their own delay and sound cue when moving the strip to that type.
        # 雲中鶴's second strip ran past the file. The sole physical strip
        # matches 韋一笑's 12-pose action and his only R skill is 寒冰綿掌.
        # A cue beyond a shortened strip stays on its last frame (孫不二).
        delay, sound = delays[old], sounds[old]
        counts, delays, sounds = [0]*5, [0]*5, [0]*5
        counts[mode], delays[mode], sounds[mode] = length, min(length, delay), min(length, sound)
        if head in EXTRA:
            # The unused slots below come from the identical Dragon banks
            # 017 (utility first), 026 (special last), and 185 (sword last).
            if REFERENCE[head] == 17:
                counts[0], delays[0] = EXTRA[head][0], 7
            elif REFERENCE[head] == 26:
                counts[4], delays[4] = EXTRA[head][1], 6
            elif REFERENCE[head] == 185:
                counts[2], delays[2], sounds[2] = EXTRA[head][1], 7, 4
    if any(not 0 <= sound <= count or not 0 <= delay <= count
           for count, delay, sound in zip(counts, delays, sounds)):
        raise ValueError(f"Timing outside strip for head {head}")
    return tuple(counts + delays + sounds)


def describe(head, kunlun):
    if head == 214:
        return "Crocodile head 214 has four nine-pose facings matching the DOS counts. Keep 216 for 火蟾."
    if head == 53:
        return "Two identical 14-pose casts plus the original 17-pose special. 北冥神功 selects type 4."
    if head == 192:
        if kunlun == 8:
            return "Installed bank repeats the eight-pose 番僧 artwork. Keep the IDs. Review the 11-pose DOS alternative."
        return "DOS 1.2 bank matches the original 11-pose 崑崙弟子 sword strip."
    if head in REPEAT:
        return "Two identical strips." if head == 92 else "Repeated strip with a doubled opening."
    if head in REFERENCE:
        return f"Byte-identical to Dragon fight{REFERENCE[head]:03}. Only the layout is shared."
    return "One complete sequence per facing, checked against the four directional poses."


def rewrite(catalog, banks, kunlun, *, upgrade=False):
    updated, changes = bytearray(catalog), []
    for head, reference in REFERENCE.items():
        if banks[head] != banks[reference]:
            raise ValueError(f"Archive differs from reference for {head}")
    for i, offset in enumerate(range(LAYOUT[0], LAYOUT[1], ROLE.size)):
        role = ROLE.unpack_from(catalog, offset)
        old_head = role[1]
        # The moves-only release sized the crocodiles to the toad bank.
        # Never rerun the original timing migration on already repaired roles.
        if old_head not in HEADS or (upgrade and i not in CROCODILES):
            continue
        head = 214 if i in CROCODILES else old_head
        magic = sorted(set(role[63:73]) - {0})
        kinds = {catalog[LAYOUT[3] + 136*m + 24] for m in magic}
        before = role[25:40]
        after = change(head, before, kinds, kunlun)
        if head == old_head and after[:5] == before[:5]:
            continue
        n = len(banks[head][0]) // 4
        copies = 2 if head in REPEAT and not (head == 192 and kunlun == 11) else 1
        if 4 * sum(after[:5]) * copies != n or any(not after[k] for k in kinds):
            raise ValueError(f"Invalid target layout for role {i}")
        if head != old_head:
            HEAD.pack_into(updated, offset + 2, head)
        MOTION.pack_into(updated, offset + 50, *after)
        def detail(values):
            return dict(counts=values[:5], delays=values[5:10], sound=values[10:])
        changes.append(dict(role=i, name=catalog[offset+8:offset+18].split(b"\0")[0].decode("cp950", "replace"),
                            previousHead=old_head, head=head, pictures=n, skills=magic, modes=sorted(kinds), before=detail(before),
                            after=detail(after), evidence=describe(head, kunlun)))
    return bytes(updated), changes


def plan(root, catalog):
    if (root / "save/ranger.idx").read_bytes() != INDEX.pack(*LAYOUT):
        raise ValueError("Unexpected Dragon R index")
    banks = read_banks(root)
    common, specific = signatures(banks)
    if common != BANKS_SHA or specific not in VERSIONS:
        raise ValueError("Unknown fight archive. Leave this mod unchanged and check its poses.")
    version, kunlun, previous, expected = VERSIONS[specific]
    fingerprint = profile(catalog)
    if fingerprint == expected:
        return catalog, version, []
    if fingerprint not in (SOURCE_SHA, previous):
        raise ValueError("Unknown R owners, moves or skills. No changes made.")
    result, changes = rewrite(catalog, banks, kunlun, upgrade=fingerprint == previous)
    if profile(result) != expected:
        raise ValueError("Unexpected result for this Dragon edition")
    return result, version, changes


def replace(path, expected, data):
    with NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        temp = Path(stream.name)
        stream.write(data)
    try:
        if path.read_bytes() != expected or temp.read_bytes() != data:
            raise ValueError("The R file changed during staging")
        os.replace(temp, path)
    finally:
        temp.unlink(missing_ok=True)


def process(root, *, apply=None, restore=None, report=None):
    path = root / "save/ranger.grp"
    current = path.read_bytes()
    source = restore.read_bytes() if restore else current
    updated, version, changes = plan(root, source)
    summary = dict(edition=version, roles=len(changes), heads=len({x["head"] for x in changes}),
                   original=digest(source), corrected=digest(updated))
    if report:
        with report.open("x", encoding="utf8") as out:
            json.dump(dict(summary=summary, changes=changes), out, indent=2, ensure_ascii=False)
            out.write("\n")
    if restore:
        if updated != current or not changes:
            raise ValueError("Current file does not equal the correction of this backup")
        replace(path, current, source)
    elif apply and changes:
        with apply.open("xb") as backup:
            backup.write(source)
        if apply.read_bytes() != source:
            raise ValueError("Unable to verify the backup")
        replace(path, current, updated)
    return summary


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("--report", type=Path, help="Write a new private JSON record of all changes")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--apply", type=Path, metavar="NEW_BACKUP", help="Back up the starting R file and apply the repair")
    group.add_argument("--restore", type=Path, metavar="BACKUP", help="Undo only if the corrected R file still matches")
    args = parser.parse_args()
    print(json.dumps(process(args.game, apply=args.apply, restore=args.restore, report=args.report)))
