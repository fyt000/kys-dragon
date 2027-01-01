"""Private art source snapshots and HD-only sprite archives for all platforms."""
from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
from tempfile import NamedTemporaryFile
from threading import Lock
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
try:
    from tools.hd import layout, legacy
    from tools.hd.delivery import PLAYER_WEBP_QUALITY, rewrite_images, webp, webp_name
finally:
    sys.path.pop(0)


class ArtSources:
    """Keep immutable originals outside both the game tree and the public output."""

    def __init__(self, directory: Path, excluded: list[Path]):
        self.directory = directory.resolve()
        for path in excluded:
            if self.directory.is_relative_to(path.resolve()):
                raise ValueError(f"Private source archive cannot be inside {path}")
        self.entries = {}
        self._write_lock = Lock()

    def save(self, name: str, path: Path, data: bytes, packaged: str | None):
        sha = hashlib.sha256(data).hexdigest()
        obj = Path("objects", sha[:2], sha + path.suffix.lower())
        target = self.directory / obj
        # Multiple logical paths can share one original. On Windows a second
        # writer cannot replace the file while another thread is reading it.
        with self._write_lock:
            if not target.exists() or hashlib.sha256(target.read_bytes()).hexdigest() != sha:
                target.parent.mkdir(parents=True, exist_ok=True)
                with NamedTemporaryFile(dir=target.parent, delete=False) as tmp:
                    tmp.write(data)
                Path(tmp.name).replace(target)
        self.entries[name] = dict(source=str(path.resolve()), sha256=sha,
                                  original=obj.as_posix(), packaged=packaged)

    def snapshot(self, manifest: bytes):
        if not self.entries:
            return
        record = dict(manifestSha256=hashlib.sha256(manifest).hexdigest(),
                      webpQuality=PLAYER_WEBP_QUALITY, files=self.entries)
        data = json.dumps(record, sort_keys=True, ensure_ascii=False, indent=2).encode()
        index = self.directory / (hashlib.sha256(data).hexdigest() + ".json")
        index.write_bytes(data)
        print(f"Private art sources: {index} ({len(self.entries):,} originals)")


@dataclass
class PackagedArt:
    name: str
    group: str
    data: bytes
    size: tuple[int, int] | None
    original_bytes: int


def prepare_art(files: dict, sources: ArtSources):
    """Rewrite paths only in the shipped indexes. Mask channels must remain exact."""
    indexes = {}
    masks = set()
    for name, (path, _) in files.items():
        if name.endswith(("/index.json", "/anchors.json")):
            index = json.loads(path.read_bytes())
            indexes[name] = index
            root = name.split("/")[0]
            for row in [*index["sprites"], *(s["art"] for s in index.get("tilesets", []))]:
                if row.get("occlusion"):
                    masks.add(root + "/" + row["occlusion"])

    def encode(name):
        path, group = files[name]
        original = path.read_bytes()
        dest, data, size = name, original, None
        if name.endswith((".png", ".webp")):
            data, size = webp(original, compact=True, exact=name.startswith("biomes/") or name in masks)
            if re.fullmatch(r"[^/]+/fight/fight[0-9]+/[0-9]+\.(png|webp)", name) and any(
                    n % 4 or n > 8192 for n in size):
                raise ValueError(f"Invalid 4x fighter dimensions: {name}")
            dest = webp_name(name)
            if dest != name and dest in files:
                raise ValueError(f"Conflicting WebP art paths: {name} and {dest}")
        sources.save(name, path, original, dest)
        return PackagedArt(dest, group, data, size, len(original))

    with ThreadPoolExecutor(max_workers=6) as pool:
        encoded = dict(zip(files, pool.map(encode, files)))
    for name, index in indexes.items():
        root = name.split("/")[0]
        if name.endswith("/anchors.json"):
            # Recreate the stock files from the same records Dragon reads.
            for path, payload in layout.standard_files(index):
                dest = root + "/" + path
                encoded[dest] = PackagedArt(dest, "fighters-index", payload, None, 0)
            for frame in index["sprites"]:
                if "width" in frame or "height" in frame:
                    image = frame.get("image", f"{layout.folder(index['bank'])}/{frame['id']}.webp")
                    if encoded[root + "/" + image].size != (frame.get("width"), frame.get("height")):
                        raise ValueError(f"Invalid 4x fighter dimensions: {image}")

        def rename(path):
            frames = layout.tile_images(path, lambda name: root + "/" + name in encoded)
            path = frames[0]
            key = root + "/" + path
            if len(frames) > 1 and any(encoded[root + "/" + f].size != encoded[key].size for f in frames[1:]):
                raise ValueError(f"Wrong animation size for {path}")
            return encoded[key].name.split("/", 1)[1] if key in encoded else path

        rewrite_images(index, rename)
        encoded[name].data = json.dumps(index, separators=(",", ":")).encode()
    return encoded, indexes


# Dragon DOS 1.2. These WMP slots are not used by the reviewed battle layouts
# or event scripts. Both the original and cleared Mingxia layouts are covered.
DRAGON_STANCE_INPUTS = {
    "wdx": (0xb6ef1d89,), "wmp": (0x57dbc1a2,),
    "warfld.idx": (0xe9a0478a,), "warfld.grp": (0xc36721cf, 0x3e50fc49),
    "kdef.idx": (0x3d99b92b,), "kdef.grp": (0x97b3743f,),
}


def roster_heads(source: Path) -> set[int]:
    try:
        index = (source / "save/ranger.idx").read_bytes()
        data = (source / "save/ranger.grp").read_bytes()
    except FileNotFoundError:
        return set()
    if len(index) != 24:
        return set()
    start, end = struct.unpack_from("<II", index)
    if not 0 < start < end <= len(data) or (end - start) % 182:
        return set()
    # HeadNum is the second word of TRole. Recheck it even for custom rosters.
    return {struct.unpack_from("<h", data, pos + 2)[0] for pos in range(start, end, 182)}


def unused_stances(source: Path, stances: tuple[int, int]) -> set[int]:
    if stances != (2553, 4131):
        return set()
    for name, known in DRAGON_STANCE_INPUTS.items():
        path = source / "resource" / name
        if not path.is_file() or zlib.crc32(path.read_bytes()) not in known:
            return set()
    used = roster_heads(source)
    if not used:
        return set()
    unused = {30, 111, 261, 301, 302, 303, 304, 305, 307, 308, 309} - used
    return {stances[0] + head * 4 + face for head in unused for face in range(4)}


def compact_banks(source: Path, encoded: dict, indexes: dict, stances: tuple[int, int]):
    """Keep verified HD source signatures and preserve the numbering of empty slots."""
    sizes = {art.name: art.size for art in encoded.values() if art.size}
    paths = {(name.partition("/")[0], index["bank"]): name for name, index in indexes.items()}
    base = "resource" if "resource/pack.json" in encoded else "hd"
    packs = {root: json.loads(pack.data) for root in (base, "fighters")
             if (pack := encoded.get(root + "/pack.json"))}
    numbered = {root for root, pack in packs.items() if pack["version"] == 2}
    base_banks = packs[base]["banks"] if base in numbered else {}
    shared = "scene" in base_banks and "battle" not in base_banks
    # A stance-only overlay does not replace the attack collection.
    overlay = packs.get("fighters", {}).get("banks", {})
    fighter_root = "fighters" if any(k.startswith("fight/") and n > 0 for k, n in overlay.items()) else base
    attacks = packs[fighter_root]["banks"] if fighter_root in numbered else {}
    banks = {
        "world": ("resource/mmap.idx", "resource/mmap.grp"),
        "scene": ("resource/sdx", "resource/smp"),
        "battle": ("resource/wdx", "resource/wmp"),
        "head": ("resource/hdgrp.idx", "resource/hdgrp.grp"),
        "eft": ("resource/eft.idx", "resource/eft.grp"),
    }
    for path in (source / "fight").glob("fight*.idx"):
        if re.fullmatch(r"fight[0-9]+", path.stem):
            banks["fight/" + str(int(path.stem[5:]))] = ("fight/" + path.name, "fight/" + path.stem + ".grp")
    compact = {}
    omitted = set()
    removed_heads = set()
    dropped = 0
    count = 0
    for bank, (idx, grp) in banks.items():
        if not (source / idx).is_file() or not (source / grp).is_file():
            continue
        if bank.startswith("fight/") and bank in attacks:
            # The group has a complete action table and all four directions.
            omitted.update((idx, grp))
            continue
        roots = [base]
        if bank == "battle" or bank.startswith("fight/"):
            roots.append("fighters")
        elif bank == "eft":
            roots.append("vfx")
        elif bank == "head" and (base, "head") not in paths:
            roots.append("portraits")
        rows = {}
        numbered_poses = set()
        for root in roots:
            if root in numbered and bank.startswith("fight/"):
                continue    # Numbered groups never patch individual GRP frames.
            poses = bank == "battle" and (root, "stances") in paths
            records = indexes.get(paths.get((root, "stances" if poses else bank)), {}).get("sprites", [])
            if len({r["id"] for r in records}) != len(records):
                raise ValueError(f"Duplicate sprite ID in {root}/{bank}")
            for row in records:
                sid = row["id"]
                if (poses or root == "fighters" and bank == "battle") and not stances[0] <= sid < stances[1]:
                    continue
                if bank == "head":
                    # These roles share a number but have distinct classic faces.
                    special = {93: "ninja", 140: "you-ju"}.get(sid)
                    if special and special not in row.get("portraits", {}):
                        continue
                size = sizes.get(root + "/" + row["image"])
                scale = row.get("scale")
                period = row.get("period", 1)
                if (size and scale in (1, 2, 4, 8) and max(size) <= 8192
                        and size == (row.get("width"), row.get("height"))
                        and all(n % scale == 0 for n in size)
                        and all(abs(row.get(k, 9999)) <= 8192 for k in ("x", "y"))
                        and (period in (2, 4, 8, 16, 32) if row.get("grid") else period == 1)
                        and all(sizes.get(root + "/" + v) == size for v in row.get("portraits", {}).values())):
                    rows[sid] = row
                    if poses:
                        numbered_poses.add(sid)
        if not rows:
            continue
        if bank == "battle" and shared and "stances" in base_banks:
            # SMAP draws the battlefield. Omit WMP only when every roster
            # member has all four numbered poses, including non-attackers.
            heads = roster_heads(source)
            if heads and all(stances[0] + 4 * head + face in numbered_poses for head in heads for face in range(4)):
                omitted.update((idx, grp))
                continue
        offsets = (source / idx).read_bytes()
        raw = (source / grp).read_bytes()
        unused = unused_stances(source, stances) if bank == "battle" else set()
        buildings = source / "resource/building.002"
        sort_ids = set()
        if bank == "world" and buildings.is_file():
            sort_ids = {value // 2 for value, in struct.iter_unpack("<h", buildings.read_bytes()) if value > 0}
        result, ends = bytearray(), bytearray()
        start = 0
        for sid, (end,) in enumerate(struct.iter_unpack("<I", offsets)):
            if not start <= end <= len(raw):
                raise ValueError(f"Invalid sprite offset in {idx}")
            record = raw[start:end]
            row = rows.get(sid)
            if record and row and ((base in numbered and layout.numbered_tile(bank, row))
                                   or zlib.crc32(record) == row.get("source")):
                info = legacy.world_tile_info(record, row) if bank == "world" else None
                if info is not None:
                    row["world"] = info
                if bank != "world" or info is not None:
                    record = struct.pack("<4x4sI", b"KHD1", zlib.crc32(record))
                    count += 1
                    if bank == "head":
                        removed_heads.add(sid)
            elif sid in unused and row is None:
                record = b""
                dropped += 1
            elif bank in ("world", "scene", "battle") and row is None and record[:4] == b"\x01\0\x01\0":
                # Even invisible landmarks participate in the original depth
                # partition. Keep their anchor and an empty row, without pixels.
                record = record[:8] + b"\0" if sid in sort_ids else b""
            result.extend(record)
            ends.extend(struct.pack("<I", len(result)))
            start = end
        if start != len(raw):
            raise ValueError(f"Unexpected trailing sprite data in {grp}")
        if raw != result:
            compact[idx], compact[grp] = bytes(ends), bytes(result)
            if bank == "world":
                name = paths[base, "world"]
                encoded[name].data = json.dumps(indexes[name], separators=(",", ":")).encode()
    # The special portrait fallback uses these three loose files together.
    if not {93, 111, 140} <= removed_heads:
        removed_heads.difference_update({93, 111, 140})
    print(f"Removed {count:,} replaced classic sprites and {dropped} unused battle poses")
    omitted.update(f"head/{i}.{suffix}" for i in removed_heads for suffix in ("png", "webp"))
    return compact, omitted
