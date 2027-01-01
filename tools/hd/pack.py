"""The portable HD format. Each entry represents one independently placeable sprite."""
from __future__ import annotations

from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from copy import deepcopy
from functools import lru_cache
from io import BytesIO
import json
import math
from pathlib import Path
import re
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from PIL import Image

from .delivery import rewrite_images, webp, webp_name
from .layout import (SAFE_BANK, SAFE_IMAGE, art_paths, folder as bank_folder, index_path,
                     install_folder, numbered_sprite, numbered_tile, standard_files, tile_images, validate_fighter_group)
from .legacy import GameData, Sprite, world_tile_info

VERSION = 2
PORTRAIT_KEY = re.compile(r"[a-z0-9_-]{1,48}")


def no_duplicates(pairs):
    result = {}
    for k, v in pairs:
        if k in result:
            raise ValueError(f"Duplicate key in HD index: {k}")
        result[k] = v
    return result


def checked_path(root, name):
    path = root / name
    if not path.resolve().is_relative_to(root.resolve()):
        raise ValueError(f"Path escapes HD pack: {name}")
    return path


def read_index(root, name):
    path = checked_path(root, name)
    if path.stat().st_size > 16 * 1024 * 1024:
        raise ValueError(f"Index too large: {name}")
    return json.loads(path.read_text("utf-8"), object_pairs_hook=no_duplicates)


def validate_region(area):
    if not isinstance(area, dict) or "id" not in area:
        raise ValueError("Tile region needs a tile ID")
    for k, v in area.items():
        low, high = {"layer": (0, 1), "id": (0, 16383), "dx": (-63, 63), "dy": (-63, 63),
                     "w": (1, 64), "h": (1, 64)}.get(k, (1, 0))
        if type(v) is not int or not low <= v <= high:
            raise ValueError(f"Invalid tile region {area}")


def validate_combat(entry, bank):
    if "feet" in entry:
        feet = entry["feet"]
        if (not (bank in ("battle", "stances") or bank.startswith("fight/"))
                or not isinstance(feet,list) or len(feet)>2
                or any(not isinstance(p,list) or len(p)!=2 for p in feet)
                or any(type(c) not in (int,float) or not math.isfinite(c) or abs(c)>64
                       for p in feet for c in p)):
            raise ValueError(f"Invalid sole contacts for {bank}/{entry['id']}")
    if "accent" in entry:
        effect = entry["accent"]
        limits = {"x":(-512,512),"y":(-512,512),"radius":(1,96),"strength":(1,255),
                  "motes":(0,32),"color":(0,0xffffff),"seed":(0,0xffffffff),
                  "age":(0,511),"duration":(1,512)}
        if (bank!="eft" or not isinstance(effect,dict)
                or any(type(effect.get(k)) is not int or not low<=effect[k]<=high
                       for k,(low,high) in limits.items()) or effect["age"]>=effect["duration"]):
            raise ValueError(f"Invalid EFT accent for {bank}/{entry['id']}")


def validate_tileset(sheet, ids=None):
    art, cols, rows = sheet["art"], sheet["cols"], sheet["rows"]
    if (not sheet["rules"] or type(cols) is not int or type(rows) is not int
            or type(sheet.get("layer",0)) is not int or sheet.get("layer",0) not in (0,1)
            or type(sheet["id"]) is not int or not 0 <= sheet["id"] <= 16383
            or not 0 < cols <= 128 or not 0 < rows <= 128
            or art["scale"] not in (1,2,4,8) or art["width"] % (cols*art["scale"])
            or art["height"] % (rows*art["scale"]) or "occlusion" in art or "grid" in art):
        raise ValueError("Invalid connected tile geometry")
    needed = {sheet["id"]}
    for rule in sheet["rules"]:
        match = rule["match"]
        if not match:
            raise ValueError("A connected tile needs neighbors")
        for region in match:
            validate_region(region)
            needed.add(region["id"])
        for field,limit in (("dx",63),("dy",63),("w",128),("h",128),("col",127),("row",127)):
            value = rule.get(field,0)
            if type(value) is not int or not -limit <= value <= limit:
                raise ValueError(f"Invalid tile offset {field}")
        w,h = rule.get("w",1),rule.get("h",1)
        col,row = rule.get("col",0),rule.get("row",0)
        if (min(w,h) <= 0 or min(col,row) < 0 or type(rule.get("phaseX",False)) is not bool
                or type(rule.get("phaseY",False)) is not bool
                or (not rule.get("phaseY") and row+h > rows) or (not rule.get("phaseX") and col+w > cols)):
            raise ValueError("Rule points outside a tile sheet")
    if ids is not None and needed - set(ids):
        raise ValueError(f"No base entry for connected IDs {sorted(needed-set(ids))}")


def write_changed(path: Path, data: bytes):
    if path.is_file() and path.read_bytes() == data:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".pending")
    tmp.write_bytes(data)
    tmp.replace(path)


def write_json(path, content):
    write_changed(path, (json.dumps(content, ensure_ascii=False, indent=2, sort_keys=True) + "\n").encode("utf-8"))


def missing_attacks(data, frames):
    """List missing role slots for artists without inventing playable frames."""
    rows = []
    for head, role, name, counts in data.fighter_layouts():
        installed = frames.get(f"fight/{head}", (0,) * 5)
        for style, count in enumerate(counts):
            if count and not installed[style]:
                rows.append(f"| {name} | R{role} | fight{head:03} | {style} |")
    if not rows:
        return ""
    return "\n".join(["# 缺少攻击动作 · Missing attacks", "",
                      "保留四向站姿。下列角色缺少对应招式的战斗帧，空槽不播放动作。", "",
                      "| 角色 | Role | Group | Missing slot |", "| --- | --- | --- | --- |", *rows, ""])


def add_world_samples(index, data):
    """Keep buried ground dry in ports that don't have the original MMAP archive."""
    if data is None or index["bank"] != "world":
        return
    for row in index["sprites"]:
        if not numbered_tile("world", row):
            continue
        raw = data.raw("world", row["id"])
        if raw:
            info = world_tile_info(raw, row)
            if info is not None:
                row["world"] = info
            else:
                row.pop("world", None)


class Writer:
    def __init__(self, data: GameData | None, output: Path, *, variant=None):
        self.data, self.output = data, output
        self.variant = variant
        self.entries = defaultdict(dict)
        self.tilesets = defaultdict(list)
        self.clips = []
        self.frames = {}
        self.effects = {}
        self.items = range(0)
        if isinstance(data, GameData):
            self.items = range(data.item_start, data.item_start + (data.offsets[2] - data.offsets[1]) // 190)
            for effect, count in enumerate(data.lengths):
                if count:
                    self.add_clip(effect, data.clip(effect).start, count)
            self.frames = data.fight_frames()

    def add_clip(self, effect, start, count):
        if not 0 <= effect <= 9999 or start < 0 or not 1 <= count <= 65536:
            raise ValueError(f"Invalid clip {effect}")
        for local in range(count):
            name = f"eft/eft{effect:03}/{local}"
            if self.effects.setdefault(start + local, name) != name:
                raise ValueError(f"Overlapping clip {effect}")

    def stem(self, bank, sid, category):
        if bank == "eft":
            return self.effects.get(sid, f"eft/unassigned/{sid}")
        if bank == "world" and sid in self.items and category == "inventory":
            return f"item/{sid - self.items.start}"
        directory = bank_folder(bank)
        if self.variant:
            return f"{directory}/variants/{sid}-{self.variant}"
        if bank == "battle" and category == "fighters":
            return f"{directory}/stances/{sid}"
        return f"{directory}/{sid}"

    def put(self, stem: str, image: Image.Image, lossless=True):
        name = stem + ".webp"
        if not SAFE_IMAGE.fullmatch(name):
            raise ValueError(f"Invalid art path {name}")
        if not 0 < min(image.size) <= max(image.size) <= 8192:
            raise ValueError("Image exceeds the format's maximum size")
        buf = BytesIO()
        image.convert("RGBA").save(buf, "WEBP", lossless=lossless, quality=85 if not lossless else 70, method=4)
        write_changed(checked_path(self.output, name), buf.getvalue())
        return name

    def _art(self, sprite, stem, lossless):
        if (sprite.scale not in (1, 2, 4, 8) or any(n % sprite.scale for n in sprite.image.size)
                or max(abs(sprite.x), abs(sprite.y)) > 8192):
            raise ValueError("Invalid sprite size or anchor")
        return dict(scale=sprite.scale, x=int(sprite.x), y=int(sprite.y),
                    width=sprite.image.width, height=sprite.image.height,
                    image=self.put(stem, sprite.image, lossless))

    def add_png(self, bank, sid, encoded, x, y, scale, folder):
        """Store a finished, registered PNG without another encoding pass."""
        if not SAFE_BANK.fullmatch(bank) or sid in self.entries[bank] or not self.data.raw(bank, sid):
            raise ValueError(f"Invalid or duplicate sprite {bank}/{sid}")
        name = self.stem(bank, sid, folder) + ".png"
        with Image.open(BytesIO(encoded)) as image:
            if (not SAFE_IMAGE.fullmatch(name) or image.format != "PNG" or scale not in (1, 2, 4, 8)
                    or any(not 0 < n <= 8192 or n % scale for n in image.size)
                    or max(abs(x), abs(y)) > 8192):
                raise ValueError(f"Invalid PNG sprite {bank}/{sid}")
            record = dict(id=sid, source=self.data.crc(bank, sid), x=x, y=y, scale=scale,
                          width=image.width, height=image.height, image=name, category=folder)
        write_changed(checked_path(self.output, name), encoded)
        self.entries[bank][sid] = record

    def portrait(self, head, key, image):
        """Register another face at the same legacy ID, size and anchor."""
        entry = self.entries.get("head", {}).get(head)
        if (not entry or not PORTRAIT_KEY.fullmatch(key) or key == "original"
                or key in entry.get("portraits", {}) or image.size != (entry["width"], entry["height"])):
            raise ValueError(f"Invalid or duplicate portrait {head}/{key}")
        entry.setdefault("portraits", {})[key] = self.put(f"head/variants/{head}-{key}", image)

    def tileset(self, bank, sid, cols, rows, sprite, rules, *, layer=0, folder="landscape", lossless=True):
        if bank not in ("scene","battle"):
            raise ValueError("Connected tiles require a map bank")
        stem = f"{bank_folder(bank)}/connected/{sid}-{len(self.tilesets[bank])}"
        record = dict(id=sid, layer=layer, cols=cols, rows=rows, art=self._art(sprite, stem, lossless), rules=rules)
        record["art"]["category"] = folder
        validate_tileset(record)
        self.tilesets[bank].append(record)

    def add(self, bank, sid, sprite: Sprite, *, folder="tiles", occlusion=None, grid=None, period=1,
            lossless=True, match_battle=False):
        if not SAFE_BANK.fullmatch(bank) or sid in self.entries[bank]:
            raise ValueError(f"Invalid bank or duplicate sprite {bank}/{sid}")
        raw = self.data.raw(bank, sid)
        if not raw:
            raise ValueError(f"Cannot replace absent sprite {bank}/{sid}")
        record = dict(id=sid, source=self.data.crc(bank, sid), category=folder,
                      **self._art(sprite, self.stem(bank, sid, folder), lossless))
        if occlusion is not None:
            if occlusion.size != sprite.image.size:
                raise ValueError("Occlusion must match the color image")
            record["occlusion"] = self.put(f"{bank_folder(bank)}/masks/{sid}", occlusion.convert("L"))
        if grid is not None:
            if period not in (2, 4, 8, 16, 32) or grid.size != tuple(v * period for v in sprite.image.size):
                raise ValueError("Unexpected variant grid dimensions")
            record.update(grid=self.put(f"{bank_folder(bank)}/variants/{sid}", grid, lossless), period=period)
        self.entries[bank][sid] = record
        if match_battle and bank == "scene" and raw == self.data.raw("battle", sid):
            if sid in self.entries["battle"]:
                raise ValueError(f"Duplicate battle sprite {sid}")
            self.copy_sprite(self.output, "battle", record)

    def copy_sprite(self, root, bank, record):
        """Materialize aliases as independent files, without decoding the source art."""
        entry = deepcopy(record)
        sid = entry["id"]
        directory = bank_folder(bank)
        category = entry["category"]

        def copy(path, stem):
            target = stem + Path(path).suffix
            if not SAFE_IMAGE.fullmatch(target):
                raise ValueError(f"Invalid numbered art path {target}")
            write_changed(checked_path(self.output, target), checked_path(root, path).read_bytes())
            return target

        stem = self.stem(bank, sid, category)
        if entry["image"].startswith(("item/", "eft/")):
            # These filenames use a group-local ID. A numbered pack can be
            # moved or merged even when the original game isn't installed.
            stem = entry["image"].rsplit(".", 1)[0]
        images = tile_images(entry["image"], lambda p: (root / p).is_file())
        if Path(images[0]).stem.endswith("_0"):
            for n, image in enumerate(images):
                target = copy(image, f"{stem}_{n}")
                if n == 0:
                    entry["image"] = target
        else:
            entry["image"] = copy(images[0], stem)
        for key, subdir in (("grid", "variants"), ("occlusion", "masks")):
            if key in entry:
                entry[key] = copy(entry[key], f"{directory}/{subdir}/{sid}")
        for key, path in entry.get("portraits", {}).items():
            entry["portraits"][key] = copy(path, f"{directory}/variants/{sid}-{key}")
        for key, pose in entry.get("fighters", {}).items():
            pose["image"] = copy(pose["image"], f"{directory}/variants/{sid}-{key}")
        self.entries[bank][sid] = entry

    def finish(self, label):
        banks = {}
        if not self.entries or self.tilesets.keys() - self.entries.keys():
            raise ValueError("Empty bank or missing base sprites for connected art")
        for bank, entries in sorted(self.entries.items()):
            index = {"version": 1, "bank": bank, "sprites": [entries[s] for s in sorted(entries)]}
            counts = self.frames.get(bank)
            if counts and all(i in entries for i in range(4 * sum(counts))):
                index["frames"] = counts
            if bank == "eft":
                index["clips"] = self.clips
            if bank in self.tilesets:
                for sheet in self.tilesets[bank]:
                    validate_tileset(sheet, entries)
                index["tilesets"] = self.tilesets[bank]
            for name, payload in standard_files(index):
                write_changed(checked_path(self.output, name), payload)
            add_world_samples(index, self.data)
            write_json(checked_path(self.output, index_path(bank, VERSION)), index)
            banks[bank] = len(entries)
        summary = {"version": VERSION, "label": label, "banks": banks, "logicalTile": [36, 18]}
        write_json(checked_path(self.output, "pack.json"), summary)
        return summary


class Pack:
    def __init__(self, root: Path):
        self.root = root
        self.manifest = read_index(root, "pack.json")
        version = self.manifest.get("version")
        if version not in (1, VERSION) or self.manifest.get("logicalTile") != [36, 18]:
            raise ValueError("Unsupported pack or logical grid")
        if not isinstance(self.manifest.get("banks"), dict) or not self.manifest["banks"]:
            raise ValueError("Expected non-empty bank counts")
        self.entries = {}
        self.tilesets = {}
        self.clips = []
        self.frames = {}
        self.sequences = {}
        self.standard = {}
        self.fighter_tables = {}
        self.files = {"pack.json"}
        for bank, count in self.manifest["banks"].items():
            if not SAFE_BANK.fullmatch(bank) or type(count) is not int or count <= 0:
                raise ValueError(f"Invalid bank {bank}")
            file = index_path(bank, version)
            self.files.add(file)
            index = read_index(root, file)
            if index.get("version") != 1 or index.get("bank") != bank or len(index["sprites"]) != count:
                raise ValueError(f"Inconsistent index {bank}")
            if bank == "eft":
                self.clips = index.get("clips", [])
            for entry in index["sprites"]:
                sid = entry["id"]
                key = bank, sid
                if type(sid) is not int or key in self.entries or sid < 0:
                    raise ValueError(f"Duplicate or invalid record {key}")
                validate_combat(entry,bank)
                self._read_art(entry, key)
                if "source" in entry or version == 1 or not numbered_sprite(bank, entry):
                    if type(entry.get("source")) is not int or not 0 <= entry["source"] < 2**32:
                        raise ValueError(f"Invalid source for {key}")
                if version == 1:
                    entry["category"] = entry["image"].split("/")[1]
                if not re.fullmatch("[a-z0-9_-]+", entry.get("category", "")):
                    raise ValueError(f"Invalid art category for {key}")
                if "fighters" in entry:
                    poses = entry["fighters"]
                    if (not (bank in ("battle", "stances") or bank.startswith("fight/"))
                            or not isinstance(poses, dict) or not poses):
                        raise ValueError(f"Invalid fighter variants for {key}")
                    for label, pose in poses.items():
                        if (not PORTRAIT_KEY.fullmatch(label) or not isinstance(pose, dict)
                                or set(pose) != {"image","x","y","width","height","scale","feet"}):
                            raise ValueError(f"Invalid fighter pose {key}/{label}")
                        validate_combat(dict(pose, id=sid), bank)
                        self._read_art(pose, key)
                if "portraits" in entry:
                    variants = entry["portraits"]
                    if bank != "head" or not isinstance(variants, dict) or not variants:
                        raise ValueError(f"Invalid portrait variants for {key}")
                    for label, path in variants.items():
                        if not PORTRAIT_KEY.fullmatch(label) or label == "original":
                            raise ValueError(f"Invalid portrait key {label}")
                        self._read_art(dict(entry, image=path), key)
                self.entries[key] = entry
            if "tilesets" in index:
                if bank not in ("scene", "battle"):
                    raise ValueError(f"Unexpected tilesets in {bank}")
                ids = {e["id"] for e in index["sprites"]}
                for sheet in index["tilesets"]:
                    validate_tileset(sheet, ids)
                    self._read_art(sheet["art"], bank)
                self.tilesets[bank] = index["tilesets"]
            if version == VERSION:
                tables = self.fighter_tables if bank.startswith("fight/") else self.standard
                tables.update(standard_files(index))
                if "frames" in index:
                    self.frames[bank] = tuple(index["frames"])
        self.files.update(self.standard)

    def _read_art(self, entry, key):
        if (any(type(entry.get(k)) is not int for k in ("x", "y", "scale"))
                or entry["scale"] not in (1, 2, 4, 8) or max(abs(entry["x"]), abs(entry["y"])) > 8192):
            raise ValueError(f"Invalid sprite geometry {key}")
        if "width" in entry or "height" in entry:
            if any(type(entry.get(k)) is not int or not 0 < entry[k] <= 8192 for k in ("width", "height")):
                raise ValueError(f"Invalid sprite size {key}")
        if (("grid" in entry) != ("period" in entry) or type(entry.get("period", 2)) is not int
                or entry.get("period", 2) not in (2, 4, 8, 16, 32)):
            raise ValueError(f"Invalid variations {key}")
        for field in ("image", "occlusion", "grid"):
            if field != "image" and field not in entry:
                continue
            name = entry.get(field)
            if not isinstance(name, str) or len(name) > 256 or not SAFE_IMAGE.fullmatch(name):
                raise ValueError(f"Invalid image path {name}")
            paths = tile_images(name, lambda p: (self.root / p).is_file()) if field == "image" else (name,)
            entry[field] = paths[0]
            if len(paths) > 1:
                self.sequences[paths[0]] = paths
            for path in paths:
                checked_path(self.root, path)
                self.files.add(path)

    @lru_cache(maxsize=256)
    def image(self, name):
        with Image.open(self.root / name) as im:
            if max(im.size) > 8192:
                raise ValueError(f"Oversized sprite {name}")
            return im.convert("RGBA")

    def matches(self, data, bank, sid):
        entry = self.entries.get((bank, sid))
        if not entry:
            return False
        if self.manifest["version"] == VERSION and numbered_sprite(bank, entry):
            return True
        return entry["source"] == data.crc(bank, sid)

    def sprite(self, data, bank, sid, point=None):
        if not self.matches(data, bank, sid):
            return data.sprite(bank, sid)
        entry = self.entries[bank, sid]
        image = self.image(entry["image"])
        if point is not None and "grid" in entry:
            x, y = (int(n) % entry["period"] for n in point)
            w, h = image.size
            image = self.image(entry["grid"]).crop((x*w, y*h, (x+1)*w, (y+1)*h))
        return Sprite(image, entry["x"], entry["y"], entry["scale"])

    def check(self, data):
        for name, payload in self.standard.items():
            if checked_path(self.root, name).read_bytes() != payload:
                raise ValueError(f"Wrong KYS offsets or frame counts in {name}")
        mismatches = []
        for (bank, sid), entry in self.entries.items():
            if not self.matches(data, bank, sid) or (not numbered_sprite(bank, entry) and not data.raw(bank, sid)):
                mismatches.append([bank, sid])
            if entry["image"].startswith("item/") and int(Path(entry["image"]).stem) != sid - data.item_start:
                raise ValueError(f"Wrong item number for {bank}/{sid}")
        art = list(self.entries.items())
        art.extend((key, pose) for key, entry in self.entries.items() for pose in entry.get("fighters", {}).values())
        art.extend(((bank, "tileset"), layer["art"]) for bank, layers in self.tilesets.items() for layer in layers)
        for (bank, sid), entry in art:
            size = self.image(entry["image"]).size
            if "width" in entry and size != (entry["width"], entry["height"]):
                raise ValueError(f"Wrong sprite size for {bank}/{sid}")
            if any(self.image(path).size != size for path in self.sequences.get(entry["image"], ())):
                raise ValueError(f"Wrong animation size for {bank}/{sid}")
            if any(v % entry["scale"] for v in size):
                raise ValueError(f"Fractional logical size for {bank}/{sid}")
            if "occlusion" in entry and self.image(entry["occlusion"]).size != size:
                raise ValueError(f"Wrong occlusion size for {bank}/{sid}")
            for key, name in entry.get("portraits", {}).items():
                if self.image(name).size != size:
                    raise ValueError(f"Wrong portrait size for {sid}/{key}")
            if "grid" in entry and self.image(entry["grid"]).size != tuple(d * entry["period"] for d in size):
                raise ValueError(f"Wrong grid size for {bank}/{sid}")
        seen = set()
        for clip in self.clips:
            eid = clip["id"]
            frames = data.clip(eid)
            if eid in seen or not frames or frames.start != clip["start"] or len(frames) != clip["count"]:
                raise ValueError(f"Unexpected EFT timeline {eid}")
            if any(("eft", sid) not in self.entries for sid in frames):
                raise ValueError(f"Missing EFT frame in clip {eid}")
            for age,sid in enumerate(frames):
                entry = self.entries["eft",sid]
                if (self.manifest["version"] == VERSION
                        and entry["image"].rsplit(".", 1)[0] != f"eft/eft{eid:03}/{age}"):
                    raise ValueError(f"Wrong local frame for EFT {eid}/{age}")
                accent = entry.get("accent")
                if accent and (accent["age"]!=age or accent["duration"]!=len(frames)):
                    raise ValueError(f"Wrong EFT accent timing for {sid}")
            seen.add(eid)
        return {"sprites": len(self.entries), "files": len(self.files), "effects": len(seen),
                "bytes": sum((self.root / f).stat().st_size for f in self.files), "mismatches": mismatches}

    def _share_scene_tiles(self, data):
        banks = self.manifest["banks"]
        if data is None or not {"scene", "battle"} <= banks.keys() or "stances" in banks:
            return False
        # Only the two terrain layers address map tiles. Other WMP slots
        # contain actors and UI art that can collide with scene IDs.
        used = {int(word) // 2 for word in data.battles.flat if word > 1} | {0}
        return not self.tilesets.get("battle") and all(
            ("scene", sid) in self.entries or (("battle", sid) not in self.entries and not data.raw("battle", sid))
            for sid in used)

    def release_files(self, data, scratch, animations=None):
        """Stage the registered release paths without copying any artwork."""
        files = {name: checked_path(self.root, name) for name in self.files}
        banks = self.manifest["banks"].copy()

        def publish(index):
            name = index_path(index["bank"], VERSION)
            files[name] = scratch / name
            write_json(files[name], index)
            banks[index["bank"]] = len(index["sprites"])

        for bank in ("world", "scene"):
            if bank not in banks:
                continue
            index = read_index(self.root, index_path(bank, VERSION))
            add_world_samples(index, data)
            for row in index["sprites"]:
                row["image"] = self.entries[bank, row["id"]]["image"]
                if animations is None or not numbered_tile(bank, row):
                    continue
                stem = f"{bank_folder(bank)}/{row['id']}"
                frames = [f"{stem}_{n}.png" for n in range(8)]
                if not (animations / frames[0]).is_file():
                    continue
                # The offline baker takes a static master, never another animation.
                if Path(row["image"]).stem != str(row["id"]):
                    raise ValueError(f"Already animated: {stem}")
                del files[row["image"]]
                row["image"] = frames[0]
                for name in frames:
                    path = checked_path(animations, name)
                    with Image.open(path) as image:
                        if image.size != (row["width"], row["height"]):
                            raise ValueError(f"Wrong animation size for {name}")
                    files[name] = path
            publish(index)

        # Stock KYS-CPP tables are outputs. Only anchors.json is an input.
        for name, payload in self.fighter_tables.items():
            files[name] = scratch / name
            write_changed(files[name], payload)

        if self.clips and "eft/unassigned/index.ka" in files:
            # Unscheduled source art has no clip-local number in KYS-CPP.
            files = {n: p for n, p in files.items() if not n.startswith("eft/unassigned/")}
            index = read_index(self.root, index_path("eft", VERSION))
            index["sprites"] = [r for r in index["sprites"] if not r["image"].startswith("eft/unassigned/")]
            publish(index)

        if self._share_scene_tiles(data):
            files = {n: p for n, p in files.items() if not n.startswith("battle/")}
            del banks["battle"]

            def move_pose(name):
                relative = name.removeprefix("battle/").removeprefix("stances/")
                dest = f"fight/stances/{relative}"
                files[dest] = checked_path(self.root, name)
                return dest

            poses = [deepcopy(row) for (bank, _), row in self.entries.items()
                     if bank == "battle" and row["category"] == "fighters"]
            if poses:
                for row in poses:
                    row.pop("source", None)
                index = dict(version=1, bank="stances", sprites=poses)
                rewrite_images(index, move_pose)
                publish(index)

        if banks != self.manifest["banks"]:
            files["pack.json"] = scratch / "pack.json"
            write_json(files["pack.json"], dict(self.manifest, banks=banks))
        return files

    def export(self, destination, *, biomes=None, data=None, animations=None):
        # Only the manifest's transitive file set. No private input, obsolete
        # artwork, scripts or saved games can travel with a pack by accident.
        with TemporaryDirectory() as scratch:
            art = self
            prefix = install_folder(self.manifest["banks"])
            if self.manifest["version"] == 1:
                root = Path(scratch) / prefix
                merge([self], root, self.manifest.get("label", "KYS Dragon"), data)
                art = Pack(root)
            for bank in art.manifest["banks"]:
                if bank.startswith("fight/"):
                    validate_fighter_group(read_index(art.root, index_path(bank, VERSION)))
            files = {prefix + "/" + name: path for name, path in art.release_files(data, Path(scratch), animations).items()}
            if prefix == "resource":
                files["KYS-Dragon-HD.md"] = Path(__file__).resolve().parents[2] / "docs/artwork/KYS-Dragon-HD.md"
            if data is not None and art.frames:
                missing = missing_attacks(data, art.frames)
                if missing:
                    path = Path(scratch) / "MISSING.md"
                    path.write_text(missing, encoding="utf-8")
                    files[prefix + "/fight/MISSING.md"] = path
            if biomes:
                from .biome_export import MAP_BANKS, numbered_biomes
                ids = {bank: {sid for (b, sid), row in art.entries.items() if b == bank and numbered_tile(b, row)}
                       for bank in MAP_BANKS if bank in art.manifest["banks"]}
                if "scene" in ids and prefix + "/battle/index.json" not in files:
                    ids["battle"] = ids["scene"]
                kit = Path(scratch) / "biomes"
                numbered_biomes(biomes, kit, ids, webp_output=True)
                files.update(("biomes/" + file.name, file) for file in kit.iterdir())
            def encode(name):
                data = files[name].read_bytes()
                if name.endswith(("/index.json", "/anchors.json")):
                    index = json.loads(data)
                    rewrite_images(index, webp_name)
                    data = json.dumps(index, separators=(",", ":")).encode()
                elif name.endswith((".png", ".webp")):
                    data, _ = webp(data, exact="/masks/" in name or name.startswith("biomes/"))
                return webp_name(name), data

            if len({webp_name(name) for name in files}) != len(files):
                raise ValueError("Conflicting WebP art paths")
            destination.parent.mkdir(parents=True, exist_ok=True)
            with ZipFile(destination, "w") as archive, ThreadPoolExecutor(max_workers=6) as workers:
                for name, data in workers.map(encode, sorted(files)):
                    item = ZipInfo(name)
                    if not name.endswith(".webp"):
                        item.compress_type = ZIP_DEFLATED
                    archive.writestr(item, data)

    def baseline(self, output: Path, data=None):
        """A native pack with one independently drawable image per original ID."""
        if output.resolve() == self.root.resolve():
            raise ValueError("Use a separate output for the baseline")
        writer = Writer(data, output)
        writer.frames.update(self.frames)
        writer.clips = [{key:c[key] for key in ("id","start","count")} for c in self.clips]
        for clip in writer.clips:
            writer.add_clip(clip["id"], clip["start"], clip["count"])
        for (bank,sid),record in self.entries.items():
            writer.copy_sprite(self.root, bank, {key:record[key] for key in
                ("id","source","image","x","y","scale","width","height","category") if key in record})
        return writer.finish("KYS · Original picture IDs")


def merge(packs: list[Pack], output: Path, label: str, data=None):
    """Merge unique IDs. A conflict is never resolved by parameter order."""
    out = Writer(data, output)
    clips, seen, frames = {}, {}, {}
    sheets = defaultdict(list)
    for pack in packs:
        if output.resolve() == pack.root.resolve():
            raise ValueError("Use a separate output for the merged pack")
        for bank, counts in pack.frames.items():
            if frames.setdefault(bank, counts) != counts:
                raise ValueError(f"Conflicting frame counts for {bank}")
        for clip in pack.clips:
            if clips.setdefault(clip["id"], clip) != clip:
                raise ValueError(f"Conflicting clip {clip['id']}")
            out.add_clip(clip["id"], clip["start"], clip["count"])
        for key, entry in pack.entries.items():
            bank, sid = key
            if key in seen:
                other = seen[key]
                if (entry != other.entries[key]
                        or other.sequences.get(entry["image"]) != pack.sequences.get(entry["image"]) or any(
                        (other.root / path).read_bytes() != (pack.root / path).read_bytes()
                        for path in art_paths(entry, lambda p: (pack.root / p).is_file()))):
                    raise ValueError(f"Conflicting sprite {bank}/{sid}")
                continue
            seen[key] = pack
        for bank, layers in pack.tilesets.items():
            for layer in layers:
                image = pack.root / layer["art"]["image"]
                if not any(previous == layer and path.read_bytes() == image.read_bytes()
                           for previous, path in sheets[bank]):
                    sheets[bank].append((layer, image))
    out.frames.update(frames)
    out.clips = [clips[i] for i in sorted(clips)]
    for key, pack in seen.items():
        out.copy_sprite(pack.root, key[0], pack.entries[key])
    for bank, layers in sheets.items():
        for i, (layer, image) in enumerate(layers):
            sheet = deepcopy(layer)
            name = f"{bank_folder(bank)}/connected/{sheet['id']}-{i}{image.suffix}"
            write_changed(checked_path(output, name), image.read_bytes())
            sheet["art"]["image"] = name
            out.tilesets[bank].append(sheet)
    return out.finish(label)
