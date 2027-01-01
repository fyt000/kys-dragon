"""Read the original Dragon archives without rewriting any game data."""
from __future__ import annotations

from dataclasses import dataclass
from functools import lru_cache
from io import BytesIO
from pathlib import Path
import re
from struct import Struct, unpack_from
import zlib

import numpy as np
from PIL import Image

BANKS = {"world": ("mmap.idx", "mmap.grp"), "scene": ("sdx", "smp"),
         "battle": ("wdx", "wmp"), "eft": ("eft.idx", "eft.grp"),
         "head": ("hdgrp.idx", "hdgrp.grp"), "cloud": ("cloud.idx", "cloud.grp")}
HEADER = Struct("<hhhh")
PNG = b"\x89PNG\r\n\x1a\n"
# Word lengths including opcode. Mirror src/kys_script.h. Keep an explicit
# table here so the standalone asset tools work without the engine checkout.
WIDTHS = (1, 4, 3, 14, 4, 3, 5, 1, 2, 3, 2, 3, 1, 1, 1, 1, 4, 6, 4, 3, 3, 2, 1, 3,
          1, 5, 6, 4, 6, 6, 5, 4, 3, 4, 3, 5, 4, 2, 5, 2, 2, 4, 3, 4, 7, 3, 3, 3,
          3, 3, 8, 1, 1, 1, 1, 5, 2, 1, 1, 1, 6, 3, 7, 3, 1, 1, 2, 2)


def records(index: Path, group: Path) -> list[bytes]:
    offsets = np.frombuffer(index.read_bytes(), dtype="<i4")
    data = group.read_bytes()
    if not len(offsets) or offsets[0] < 0 or offsets[-1] != len(data) or (np.diff(offsets.astype(np.int64)) < 0).any():
        raise ValueError(f"Invalid offsets in {index.name}")
    return [data[int(start):int(end)] for start, end in zip([0, *offsets[:-1]], offsets)]


def header(raw: bytes) -> tuple[int, int, int, int]:
    """Return physical dimensions and the effective logical anchor (zero based)."""
    if not raw:
        return 0, 0, 0, 0
    if raw.startswith(PNG):
        with Image.open(BytesIO(raw)) as image:
            return *image.size, 0, 0
    if len(raw) < HEADER.size:
        raise ValueError("Truncated sprite header")
    w, h, x, y = HEADER.unpack_from(raw)
    # Legacy RLE pixels are 1-based. PNG and all new artwork are 0-based.
    return w, h, x - 1, y - 1


def drawable(raw: bytes) -> bool:
    w, h, _, _ = header(raw)
    return w > 0 and h > 0 and (w > 1 or h > 1)


@dataclass(frozen=True)
class Sprite:
    image: Image.Image
    x: int
    y: int
    scale: int = 1

    @property
    def bounds(self):
        return (-self.x, -self.y, self.image.width / self.scale - self.x, self.image.height / self.scale - self.y)


def decode_indices(raw: bytes) -> np.ndarray:
    """Decode an indexed RLE record. Value 256 denotes transparent pixels."""
    w, h, _, _ = header(raw)
    if w * h > 4096 * 4096:
        raise ValueError("Implausible legacy sprite dimensions")
    # Index zero is a real color. Only pixels outside runs are transparent.
    indices = np.full((h, w), 256, dtype=np.uint16)
    pos = HEADER.size
    for row in range(h):
        if pos >= len(raw):
            raise ValueError("Missing RLE row")
        end = pos + 1 + raw[pos]
        pos += 1
        if end > len(raw):
            raise ValueError("Truncated RLE row")
        column = 0
        while pos < end:
            column += raw[pos]
            pos += 1
            if pos == end:
                break
            length = raw[pos]
            pos += 1
            if length == 0:
                pos = end
                break
            if pos + length > end or column + length > w:
                raise ValueError("Invalid RLE span")
            indices[row, column:column + length] = np.frombuffer(raw, dtype=np.uint8, count=length, offset=pos)
            pos += length
            column += length
    return indices


def world_tile_info(raw: bytes, row: dict) -> dict | None:
    """Keep the overview swatch and the opaque cell centres used by worldGround."""
    if raw.startswith(PNG) or not drawable(raw):
        return None
    w, h, x, y = header(raw)
    # A mod may have recropped the HD artwork. Retain the original registration
    # in that case so its depth sort and ground checks remain unchanged.
    if (w * row["scale"], h * row["scale"], x, y) != (row.get("width"), row.get("height"), row["x"], row["y"]):
        return None
    pixels = decode_indices(raw)
    opaque = pixels[pixels < 256]
    # Original indices are one-based. Sample (dy-dx)*18 and (dx+dy)*9
    # relative to the same diamond centre as Environment::worldGround.
    cells = []
    origin_u, origin_v = x + 1, y + 1 - 8
    for v in range(origin_v % 9, h, 9):
        total = (v - origin_v) // 9
        for u in range(origin_u % 18, w, 18):
            delta = (u - origin_u) // 18
            if (total - delta) % 2 == 0 and pixels[v, u] < 256:
                cells.append([(total - delta) // 2, (total + delta) // 2])
    return dict(overviewIndex=int(opaque[0]) if opaque.size else -1, coveredCells=cells)


def decode(raw: bytes, palette: np.ndarray) -> Sprite | None:
    if not drawable(raw):
        return None
    if raw.startswith(PNG):
        return Sprite(Image.open(BytesIO(raw)).convert("RGBA"), 0, 0)
    _, _, x, y = header(raw)
    return Sprite(Image.fromarray(palette[decode_indices(raw)]), x, y)


@dataclass(frozen=True)
class Layer:
    bank: str
    scene: int
    number: int
    ids: np.ndarray

    @property
    def key(self):
        return f"{self.bank}/{self.scene}/{self.number}"


def layer_ids(words, ground=False):
    # -1 is absent. Preserve zero on the ground layer, where the banks can
    # supply different fallback materials. Never turn an empty wall into ID 0.
    return np.where(words >= (0 if ground else 2), words // 2, -1).astype(np.int16)


class GameData:
    def __init__(self, root: Path):
        self.root = root
        self.resource = root / "resource"
        settings = (root / "kysmod.ini").read_bytes()
        def constant(key, default):
            match = re.search(rb"(?im)^\s*" + key + rb"\s*=\s*(\d+)", settings)
            return int(match[1]) if match else default
        self.battle_start = constant(b"BEGIN_BATTLE_ROLE_PIC",2553)
        self.walk_start = constant(b"BEGIN_WALKPIC",2501)
        self.item_start = constant(b"ITEM_BEGIN_PIC",3501)
        self.palette = np.zeros((257, 4), dtype=np.uint8)
        self.palette[:256, :3] = np.fromfile(self.resource / "mmap.col", np.uint8).reshape(256, 3) * 4
        self.palette[:256, 3] = 255
        self.bank = {name: records(self.resource / idx, self.resource / grp)
                     for name, (idx, grp) in BANKS.items() if (self.resource / idx).is_file()}
        self.world = np.stack([np.fromfile(self.resource / (name + ".002"), "<i2").reshape(480, 480)
                               for name in ("earth", "surface", "building")])
        self.scenes = np.fromfile(root / "save/allsin.grp", "<i2").reshape(-1, 6, 64, 64)
        self.events = np.fromfile(root / "save/alldef.grp", "<i2").reshape(-1, 200, 11)
        if len(self.events) != len(self.scenes):
            raise ValueError("Scene and event counts differ")
        # Some layouts have a third, unused layer. The engine draws two.
        self.battles = np.stack([np.frombuffer(raw, "<i2", count=8192).reshape(2, 64, 64)
                                 for raw in records(self.resource / "warfld.idx", self.resource / "warfld.grp")])
        self.scripts = records(self.resource / "kdef.idx", self.resource / "kdef.grp")
        self.lengths = np.fromfile(root / "list/effect.bin", "<i2").astype(int).tolist()
        if min(self.lengths, default=-1) < 0 or sum(self.lengths) > len(self.bank["eft"]):
            raise ValueError("Invalid effect lengths")
        self.offsets = unpack_from("<6i", (root / "save/ranger.idx").read_bytes())
        self.catalog = (root / "save/ranger.grp").read_bytes()
        self.names = [self.name(pos + 2) for pos in range(self.offsets[2], self.offsets[3], 52)]

    def name(self, pos: int, size: int = 10):
        return self.catalog[pos:pos + size].split(b"\0")[0].decode("cp950", "replace").strip()

    def fighter_layouts(self):
        for i, pos in enumerate(range(self.offsets[0], self.offsets[1], 182)):
            head, = unpack_from("<h", self.catalog, pos + 2)
            counts = unpack_from("<5h", self.catalog, pos + 50)
            if min(counts) < 0 or max(counts) > 512:
                raise ValueError(f"Invalid animation counts for Dragon role {i}")
            yield head, i, self.name(pos + 8), counts

    def fight_frames(self):
        # KYS-CPP has one table per head. Use the longest real layout,
        # breaking ties by the first role (D140 = R111).
        frames = {}
        for head, _, _, counts in self.fighter_layouts():
            bank = f"fight/{head}"
            if sum(counts) > sum(frames.get(bank, ())):
                frames[bank] = counts
        return frames

    def fight(self, head: int):
        name = f"fight/{head}"
        if name not in self.bank:
            path = self.root / "fight" / f"fight{head:03}"
            self.bank[name] = records(path.with_suffix(".idx"), path.with_suffix(".grp"))
        return self.bank[name]

    def raw(self, bank: str, index: int):
        if bank == "stances":
            bank = "battle"
        group = self.fight(int(bank.split("/")[1])) if bank.startswith("fight/") else self.bank[bank]
        return group[index] if 0 <= index < len(group) else b""

    def crc(self, bank, index):
        return zlib.crc32(self.raw(bank, index))

    @lru_cache(maxsize=4096)
    def sprite(self, bank, index):
        return decode(self.raw(bank, index), self.palette)

    def layers(self):
        for bank, maps, count in (("world", [self.world], 3), ("scene", self.scenes, 3), ("battle", self.battles, 2)):
            for i, data in enumerate(maps):
                for n in range(count):
                    yield Layer(bank, i, n, layer_ids(data[n], n == 0))

    def clip(self, effect):
        if not 0 <= effect < len(self.lengths):
            raise ValueError(f"Unknown effect {effect}")
        start = sum(self.lengths[:effect])
        return range(start, start + self.lengths[effect])

    def script_pictures(self):
        """Conservative literal references. Computed instruction-50 writes stay dynamic."""
        for script, raw in enumerate(self.scripts):
            words = np.frombuffer(raw, "<i2").astype(int).tolist()
            pc = 0
            while pc < len(words):
                op = words[pc]
                if op < 0 or op >= len(WIDTHS) or pc + WIDTHS[op] > len(words):
                    break
                a = words[pc + 1:pc + WIDTHS[op]]
                pictures = []
                if op == 3:
                    pictures = a[7:10]
                elif op == 17 and a[1] in (0, 1, 2):
                    pictures = a[4:]
                elif op == 38 and a[1] in (0, 1, 2):
                    pictures = a[2:4]
                elif op in (27, 44, 62):
                    for start, end in zip(a[1::3], a[2::3]):
                        if min(start, end) >= 0:
                            pictures.extend(range(min(start, end) & ~1, max(start, end) + 1, 2))
                for sid in sorted({v // 2 for v in pictures if v > 1}):
                    yield sid, script, pc, op
                pc += WIDTHS[op]
