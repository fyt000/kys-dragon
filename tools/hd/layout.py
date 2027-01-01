"""File conventions shared by the HD writer, release tools and bundle packer."""
from __future__ import annotations

from collections import defaultdict
from pathlib import PurePosixPath
import re
import struct


SAFE_BANK = re.compile(r"(world|scene|battle|stances|head|eft|cloud|fight/[0-9]{1,4})")
SAFE_IMAGE = re.compile(
    r"(?:art/[a-z0-9_-]+/[a-zA-Z0-9_.-]+|"
    r"(?:mmap|smap)/[0-9]+_[0-9]|"
    r"(?:(?:mmap|smap|battle|head|item|cloud)|fight/(?:fight[0-9]{3,4}|stances)|eft/(?:eft[0-9]{3,4}|unassigned))"
    r"/(?:(?:masks|variants|connected|stances)/)?[0-9]+(?:-[a-z0-9_-]+)?)\.(?:webp|png)")
TILE_IMAGE = re.compile(r"((?:mmap|smap)/[0-9]+)(?:_0)?(\.(?:webp|png))")


def folder(bank):
    if bank.startswith("fight/"):
        return f"fight/fight{int(bank[6:]):03}"
    return {"scene": "smap", "world": "mmap", "stances": "fight/stances"}.get(bank, bank)


def numbered_tile(bank, row):
    """Direct map files use IDs. MMAP items and WMP stances are separate groups."""
    if bank not in ("world", "scene", "battle"):
        return False
    stem = f"{folder(bank)}/{row['id']}"
    return row["image"] in (stem + ".webp", stem + ".png") or (
        bank != "battle" and row["image"] in (stem + "_0.webp", stem + "_0.png"))


def tile_images(name, exists):
    """KYS-CPP prefers one base picture, then up to ten contiguous frames."""
    match = TILE_IMAGE.fullmatch(name)
    if not match:
        return (name,)
    stem, ext = match.groups()
    if exists(stem + ext):
        return (stem + ext,)
    frames = []
    for n in range(10):
        frame = f"{stem}_{n}{ext}"
        if not exists(frame):
            break
        frames.append(frame)
    return tuple(frames) or (name,)


def direct_fighter(bank, row):
    """Complete numbered strips are independent of the old archive positions."""
    return bank.startswith("fight/") and "source" not in row


def numbered_sprite(bank, row):
    return bank == "stances" or numbered_tile(bank, row) or direct_fighter(bank, row)


def install_folder(banks):
    """Standalone packs can be extracted without overwriting the base manifest."""
    names = set(banks)
    if names == {"head"}:
        return "portraits"
    if names == {"eft"}:
        return "vfx"
    attacks = names - {"battle", "stances"}
    if names == {"stances"}:
        return "fighters"
    if attacks and all(b.startswith("fight/") for b in attacks):
        return "fighters"
    return "resource"


def index_path(bank, version):
    if version == 1:
        return f"{bank}/index.json"
    # One Dragon sidecar per bank. A fighter's foot contacts are independent
    # of the pixel offsets read by unmodified KYS-CPP.
    name = "anchors.json" if bank.startswith("fight/") else "index.json"
    return f"{folder(bank)}/{name}"


def art_paths(entry, exists=None):
    if exists:
        yield from tile_images(entry["image"], exists)
    else:
        yield entry["image"]
    for key in ("grid", "occlusion"):
        if key in entry:
            yield entry[key]
    yield from entry.get("portraits", {}).values()
    for pose in entry.get("fighters", {}).values():
        yield pose["image"]


def offsets(rows):
    """KYS-CPP subtracts physical, one-based RLE offsets. Dragon stores zero-based logical pivots."""
    text = []
    binary = bytearray()
    for sid, row in sorted(rows.items()):
        x, y = ((row[key] + 1) * row["scale"] for key in ("x", "y"))
        if not 0 <= sid <= 65535 or not all(-32768 <= v <= 32767 for v in (x, y)):
            raise ValueError(f"Unrepresentable KYS offset for {sid}: {x}, {y}")
        text.append(f"{sid}: {x}, {y}\n")
        binary.extend(bytes(4 * sid - len(binary)))
        binary.extend(struct.pack("<hh", x, y))
    return {"index.txt": "".join(text).encode("ascii"), "index.ka": bytes(binary)}


def frame_table(counts):
    if (not isinstance(counts, (list, tuple)) or len(counts) != 5
            or any(type(n) is not int or not 0 <= n <= 512 for n in counts)):
        raise ValueError("Invalid fighter frame counts")
    lines = "".join(f"{style}, {n}\n" for style, n in enumerate(counts) if n)
    return lines.encode("ascii")


def validate_fighter_group(index):
    """Published groups use exactly one numbered 4x drawing for each frame."""
    bank = index["bank"]
    counts = index.get("frames")
    frame_table(counts)
    if not sum(counts) or len(index["sprites"]) != 4 * sum(counts):
        raise ValueError(f"Expected four complete directions in {bank}")
    for sid, row in enumerate(index["sprites"]):
        if row["id"] != sid or row.get("scale") != 4 or row.get("fighters"):
            raise ValueError(f"Expected one numbered 4x frame at {bank}/{sid}")


def standard_files(index):
    """Only reference the groups declared by this index, never scan the installation."""
    bank = index["bank"]
    counts = index.get("frames")
    if "frames" in index and not bank.startswith("fight/"):
        raise ValueError(f"Unexpected frame table in {bank}")
    groups = defaultdict(dict)
    extensions = {}
    for row in index["sprites"]:
        for name in art_paths(row):
            if not isinstance(name, str) or name.startswith("art/") or not SAFE_IMAGE.fullmatch(name):
                raise ValueError(f"Invalid numbered image path: {name}")
        path = PurePosixPath(row["image"])
        directory = str(path.parent)
        stem = path.stem.removesuffix("_0") if numbered_tile(bank, row) else path.stem
        if not stem.isdecimal():
            raise ValueError(f"Invalid numbered sprite {path}")
        sid = int(stem)
        if bank == "eft":
            valid = re.fullmatch(r"eft/eft[0-9]{3,4}", directory) or (directory == "eft/unassigned" and sid == row["id"])
        elif bank == "world" and directory == "item":
            valid = row.get("category") == "inventory"
        else:
            expected = "battle/stances" if bank == "battle" and row.get("category") == "fighters" else folder(bank)
            valid = directory == expected and sid == row["id"]
        if not valid or stem != str(sid) or sid > 65535:
            raise ValueError(f"Invalid numbered sprite {path} for {bank}/{row['id']}")
        if extensions.setdefault(directory, path.suffix) != path.suffix:
            raise ValueError(f"Mixed image formats in {directory}")
        group = groups[directory]
        if sid in group:
            raise ValueError(f"Duplicate numbered sprite {path}")
        group[sid] = row
    for directory, rows in groups.items():
        if directory in ("head", "item", "fight/stances"):
            # UI images use the top left. Dragon reads standing pivots from the sidecar.
            continue
        files = offsets(rows)
        if bank.startswith("fight/"):
            # Reference fighters carry binary offsets and a text action table.
            del files["index.txt"]
        direct = any(direct_fighter(bank, row) for row in rows.values())
        if direct and (counts is None or any("source" in row for row in rows.values())):
            raise ValueError(f"Expected one complete numbered fighter group in {directory}")
        if counts is not None:
            files["fightframe.txt"] = frame_table(counts)
            if direct and len(rows) != 4 * sum(counts):
                raise ValueError(f"Unassigned numbered fighter frames in {directory}")
            if any(i not in rows for i in range(4 * sum(counts))):
                raise ValueError(f"Incomplete fighter strip in {directory}")
        for name, data in files.items():
            yield f"{directory}/{name}", data
