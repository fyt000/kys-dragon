"""The portable HD format. An entry always has an independently drawable base image."""
from __future__ import annotations

from collections import defaultdict
from functools import lru_cache
import hashlib
from io import BytesIO
import json
import math
from pathlib import Path
import re
from zipfile import ZipFile, ZipInfo

from PIL import Image

from .legacy import GameData, Sprite

VERSION = 1
SAFE_IMAGE = re.compile(r"art/[a-z0-9_-]+/[a-zA-Z0-9_.-]+[.](webp|png)")
SAFE_BANK = re.compile(r"(world|scene|battle|head|eft|cloud|fight/[0-9]{1,4})")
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
        if (not (bank == "battle" or bank.startswith("fight/"))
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


class Writer:
    def __init__(self, data: GameData, output: Path):
        self.data, self.output = data, output
        self.entries = defaultdict(dict)
        self.tilesets = defaultdict(list)
        self.clips = []
        self.blobs = {}

    def put(self, folder: str, image: Image.Image, lossless=True):
        if not re.fullmatch("[a-z0-9_-]{1,100}", folder):
            raise ValueError(f"Invalid art folder {folder}")
        if not 0 < min(image.size) <= max(image.size) <= 8192:
            raise ValueError("Image exceeds the format's maximum size")
        image = image.convert("RGBA")
        key = (folder, image.size, lossless, hashlib.sha256(image.tobytes()).digest())
        if key not in self.blobs:
            buf = BytesIO()
            image.save(buf, "WEBP", lossless=lossless, quality=85 if not lossless else 70, method=4)
            raw = buf.getvalue()
            name = f"art/{folder}/{hashlib.sha256(raw).hexdigest()[:20]}.webp"
            write_changed(checked_path(self.output, name), raw)
            self.blobs[key] = name
        return self.blobs[key]

    def _art(self, sprite, folder, lossless):
        if (sprite.scale not in (1, 2, 4, 8) or any(n % sprite.scale for n in sprite.image.size)
                or max(abs(sprite.x), abs(sprite.y)) > 8192):
            raise ValueError("Invalid sprite size or anchor")
        return dict(scale=sprite.scale, x=int(sprite.x), y=int(sprite.y),
                    width=sprite.image.width, height=sprite.image.height,
                    image=self.put(folder, sprite.image, lossless))

    def add_png(self, bank, sid, encoded, x, y, scale, folder):
        """Store a finished, registered PNG without another encoding pass."""
        if not SAFE_BANK.fullmatch(bank) or sid in self.entries[bank] or not self.data.raw(bank, sid):
            raise ValueError(f"Invalid or duplicate sprite {bank}/{sid}")
        name = f"art/{folder}/{hashlib.sha256(encoded).hexdigest()[:20]}.png"
        with Image.open(BytesIO(encoded)) as image:
            if (not SAFE_IMAGE.fullmatch(name) or image.format != "PNG" or scale not in (1, 2, 4, 8)
                    or any(not 0 < n <= 8192 or n % scale for n in image.size)
                    or max(abs(x), abs(y)) > 8192):
                raise ValueError(f"Invalid PNG sprite {bank}/{sid}")
            record = dict(id=sid, source=self.data.crc(bank, sid), x=x, y=y, scale=scale,
                          width=image.width, height=image.height, image=name)
        write_changed(checked_path(self.output, name), encoded)
        self.entries[bank][sid] = record

    def portrait(self, head, key, image):
        """Register another face at the same legacy ID, size and anchor."""
        entry = self.entries.get("head", {}).get(head)
        if (not entry or not PORTRAIT_KEY.fullmatch(key) or key == "original"
                or key in entry.get("portraits", {}) or image.size != (entry["width"], entry["height"])):
            raise ValueError(f"Invalid or duplicate portrait {head}/{key}")
        entry.setdefault("portraits", {})[key] = self.put("portraits", image)

    def tileset(self, bank, sid, cols, rows, sprite, rules, *, layer=0, folder="landscape", lossless=True):
        if bank not in ("scene","battle"):
            raise ValueError("Connected tiles require a map bank")
        record = dict(id=sid, layer=layer, cols=cols, rows=rows, art=self._art(sprite, folder, lossless), rules=rules)
        validate_tileset(record)
        self.tilesets[bank].append(record)

    def add(self, bank, sid, sprite: Sprite, *, folder="tiles", occlusion=None, grid=None, period=1,
            lossless=True, match_battle=False):
        if not SAFE_BANK.fullmatch(bank) or sid in self.entries[bank]:
            raise ValueError(f"Invalid bank or duplicate sprite {bank}/{sid}")
        raw = self.data.raw(bank, sid)
        if not raw:
            raise ValueError(f"Cannot replace absent sprite {bank}/{sid}")
        record = dict(id=sid, source=self.data.crc(bank, sid), **self._art(sprite, folder, lossless))
        if occlusion is not None:
            if occlusion.size != sprite.image.size:
                raise ValueError("Occlusion must match the color image")
            record["occlusion"] = self.put(folder, occlusion.convert("L").convert("RGBA"))
        if grid is not None:
            if period not in (2, 4, 8, 16, 32) or grid.size != tuple(v * period for v in sprite.image.size):
                raise ValueError("Unexpected variant grid dimensions")
            record.update(grid=self.put(folder, grid, lossless), period=period)
        self.entries[bank][sid] = record
        if match_battle and bank == "scene" and raw == self.data.raw("battle", sid):
            if sid in self.entries["battle"]:
                raise ValueError(f"Duplicate battle sprite {sid}")
            self.entries["battle"][sid] = dict(record)

    def finish(self, label):
        banks = {}
        if not self.entries or self.tilesets.keys() - self.entries.keys():
            raise ValueError("Empty bank or missing base sprites for connected art")
        for bank, entries in sorted(self.entries.items()):
            index = {"version": VERSION, "bank": bank, "sprites": [entries[s] for s in sorted(entries)]}
            if bank == "eft":
                index["clips"] = self.clips
            if bank in self.tilesets:
                for sheet in self.tilesets[bank]:
                    validate_tileset(sheet, entries)
                index["tilesets"] = self.tilesets[bank]
            write_json(checked_path(self.output, bank + "/index.json"), index)
            banks[bank] = len(entries)
        summary = {"version": VERSION, "label": label, "banks": banks, "logicalTile": [36, 18]}
        write_json(checked_path(self.output, "pack.json"), summary)
        return summary


class Pack:
    def __init__(self, root: Path):
        self.root = root
        self.manifest = read_index(root, "pack.json")
        if self.manifest.get("version") != VERSION or self.manifest.get("logicalTile") != [36, 18]:
            raise ValueError("Unsupported pack or logical grid")
        if not isinstance(self.manifest.get("banks"), dict) or not self.manifest["banks"]:
            raise ValueError("Expected non-empty bank counts")
        self.entries = {}
        self.tilesets = {}
        self.clips = []
        self.files = {"pack.json"}
        for bank, count in self.manifest["banks"].items():
            if not SAFE_BANK.fullmatch(bank) or type(count) is not int or count <= 0:
                raise ValueError(f"Invalid bank {bank}")
            file = f"{bank}/index.json"
            self.files.add(file)
            index = read_index(root, file)
            if index.get("version") != VERSION or index.get("bank") != bank or len(index["sprites"]) != count:
                raise ValueError(f"Inconsistent index {bank}")
            if bank == "eft":
                self.clips = index.get("clips", [])
            for entry in index["sprites"]:
                sid = entry["id"]
                key = bank, sid
                if type(sid) is not int or key in self.entries or sid < 0:
                    raise ValueError(f"Duplicate or invalid record {key}")
                if type(entry.get("source")) is not int or not 0 <= entry["source"] < 2**32:
                    raise ValueError(f"Invalid source for {key}")
                validate_combat(entry,bank)
                self._read_art(entry, key)
                if "fighters" in entry:
                    poses = entry["fighters"]
                    if (not (bank == "battle" or bank.startswith("fight/"))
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
            checked_path(self.root, name)
            self.files.add(name)

    @lru_cache(maxsize=256)
    def image(self, name):
        with Image.open(self.root / name) as im:
            if max(im.size) > 8192:
                raise ValueError(f"Oversized sprite {name}")
            return im.convert("RGBA")

    def sprite(self, data, bank, sid, point=None):
        entry = self.entries.get((bank, sid))
        if not entry or entry["source"] != data.crc(bank, sid):
            return data.sprite(bank, sid)
        image = self.image(entry["image"])
        if point is not None and "grid" in entry:
            x, y = (int(n) % entry["period"] for n in point)
            w, h = image.size
            image = self.image(entry["grid"]).crop((x*w, y*h, (x+1)*w, (y+1)*h))
        return Sprite(image, entry["x"], entry["y"], entry["scale"])

    def check(self, data):
        mismatches = []
        for (bank, sid), entry in self.entries.items():
            if not data.raw(bank, sid) or data.crc(bank, sid) != entry["source"]:
                mismatches.append([bank, sid])
        art = list(self.entries.items())
        art.extend((key, pose) for key, entry in self.entries.items() for pose in entry.get("fighters", {}).values())
        art.extend(((bank, "tileset"), layer["art"]) for bank, layers in self.tilesets.items() for layer in layers)
        for (bank, sid), entry in art:
            size = self.image(entry["image"]).size
            if "width" in entry and size != (entry["width"], entry["height"]):
                raise ValueError(f"Wrong sprite size for {bank}/{sid}")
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
                accent = self.entries["eft",sid].get("accent")
                if accent and (accent["age"]!=age or accent["duration"]!=len(frames)):
                    raise ValueError(f"Wrong EFT accent timing for {sid}")
            seen.add(eid)
        return {"sprites": len(self.entries), "files": len(self.files), "effects": len(seen),
                "bytes": sum((self.root / f).stat().st_size for f in self.files), "mismatches": mismatches}

    def export(self, destination):
        # Only the manifest's transitive file set. No private input, obsolete
        # artwork, scripts or saved games can travel with a pack by accident.
        destination.parent.mkdir(parents=True, exist_ok=True)
        with ZipFile(destination, "w") as archive:
            for name in sorted(self.files):
                archive.writestr(ZipInfo("hd/" + name), (self.root / name).read_bytes())

    def baseline(self, output: Path):
        """A native pack with one independently drawable image per original ID."""
        if output.resolve() == self.root.resolve():
            raise ValueError("Use a separate output for the baseline")
        writer = Writer(None, output)
        copied = set()
        for (bank,sid),record in self.entries.items():
            name = record["image"]
            if name not in copied:
                write_changed(checked_path(output,name), (self.root / name).read_bytes())
                copied.add(name)
            writer.entries[bank][sid] = {key:record[key] for key in
                ("id","source","image","x","y","scale","width","height") if key in record}
        writer.clips = [{key:c[key] for key in ("id","start","count")} for c in self.clips]
        return writer.finish("KYS · Original picture IDs")


def merge(packs: list[Pack], output: Path, label: str):
    """Merge unique IDs. A conflict is never resolved by parameter order."""
    banks = defaultdict(dict)
    clips, images = {}, {}
    tilesets = defaultdict(list)
    for pack in packs:
        for key, entry in pack.entries.items():
            bank, sid = key
            if sid in banks[bank] and entry != banks[bank][sid]:
                raise ValueError(f"Conflicting sprite {bank}/{sid}")
            banks[bank][sid] = entry
        for bank, layers in pack.tilesets.items():
            for layer in layers:
                if layer not in tilesets[bank]:
                    tilesets[bank].append(layer)
        for clip in pack.clips:
            if clips.setdefault(clip["id"], clip) != clip:
                raise ValueError(f"Conflicting clip {clip['id']}")
        for name in sorted(pack.files):
            if name.startswith("art/"):
                original = pack.root / name
                if images.setdefault(name, original) != original and images[name].read_bytes() != original.read_bytes():
                    raise ValueError(f"Conflicting image path {name}")
    for name, original in images.items():
        write_changed(checked_path(output, name), original.read_bytes())
    out = Writer(None, output)
    out.entries, out.clips, out.tilesets = banks, [clips[i] for i in sorted(clips)], tilesets
    return out.finish(label)
