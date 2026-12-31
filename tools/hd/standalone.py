"""Minimal numbered KYS sprite reader. Requires Pillow, no engine or original data."""
import json
import zlib
from functools import cached_property, lru_cache
from pathlib import Path

from PIL import Image


class Tiles:
    def __init__(self, root, bank="smp"):
        self.root = Path(root) / bank
        self.index = json.loads((self.root / "index.json").read_text("utf-8"))
        self.entries = {e["id"]: e for e in self.index["sprites"]}
        self.roles = {row["id"]: row for row in self.index.get("roles", [])}
        self.speakers = {(s["script"], s["talk"], s["head"]): s for s in self.index.get("speakers", [])}

    @lru_cache(maxsize=96)
    def image(self, name):
        with Image.open(self.root / name) as image:
            return image.convert("RGBA")

    @cached_property
    def _environment(self):
        folder = self.root.parent / "biomes"
        bank = self.index["bank"]
        if bank not in ("scene", "battle", "world") or not (folder / "biome.json").is_file():
            return {}
        rows = {}
        for name in ("biome.json", "interiors.json", "surfaces.json"):
            if not (folder / name).is_file():
                continue
            index = json.loads((folder / name).read_text("utf-8"))
            if name == "biome.json":
                if bank == "battle" and not index.get("battle"):
                    bank = "scene"
                for row in index.get(bank, []):
                    entry = self.entries.get(row["id"])
                    if entry and entry["kind"] == "hd":
                        rows[row["id"]] = dict(row, material=index["materials"][row["kind"]])
            else:
                for row in index.get(bank, []):
                    base = rows.get(row["id"])
                    if base:
                        base.update(row)
        return rows

    def environment(self, sid):
        """Look up material, finish and surface together. Unregistered pictures return None."""
        row = self._environment.get(sid)
        if row and any(k in row for k in ("mask", "size", "relief", "pane")):
            entry = self.entries[sid]
            size = self.image(entry["image"]).size
            if "mask" in row and tuple(row["mask"][2:]) != size:
                return None
            for key in ("size", "relief", "pane"):
                if key in row and tuple(n * entry["scale"] for n in row[key][-2:]) != tuple(n * 2 for n in size):
                    return None
        return row

    def _variant(self, head, role, packed):
        row = self.roles.get(role)
        if row and row["head"] == head and bytes.fromhex(row["packed"]) == packed:
            return row["portrait"]

    def _face(self, head, key):
        entry = self.entries[head]
        path = entry.get("portraits", {}).get(key)
        if path:
            try:
                return self.image(path)
            except FileNotFoundError:
                pass
        return self.image(entry["image"])

    def portrait(self, head, role=None, packed=None):
        """Pass the zero-based R index and all ten name bytes when known."""
        return self._face(head, self._variant(head, role, packed))

    def speaker(self, head, script, talk, raw, roles=None):
        """Use the packed talk record and a map of R index to (head, ten name bytes)."""
        row = self.speakers.get((script, talk, head))
        if not row or raw is None or zlib.crc32(raw) != row["crc32"]:
            return self.portrait(head)
        if row["first"] < 0:
            return self._face(head, row["portrait"])
        key = None
        for i in range(row["first"], row["last"]+1):
            current, packed = roles.get(i, (None, None)) if roles else (None, None)
            choice = self._variant(current, i, packed)
            if current != head or not choice or (key and key != choice):
                return self.portrait(head)
            key = choice
        return self._face(head, key)

    def paint(self, canvas, sid, x, y, *, scale=4, origin=(0,0), variants=False):
        """x and y are original cell coordinates. origin is a physical pixel point."""
        e = self.entries[sid]
        image = self.image(e["image"])
        if variants and "grid" in e:
            w,h = image.size
            l,t = (x % e["period"])*w, (y % e["period"])*h
            image = self.image(e["grid"]).crop((l,t,l+w,t+h))
        if scale != e["scale"]:
            size = tuple(v*scale//e["scale"] for v in image.size)
            image = image.resize(size, Image.Resampling.LANCZOS if e["kind"]=="hd" else Image.Resampling.NEAREST)
        left = origin[0] + ((y-x)*18 - e["x"])*scale
        top = origin[1] + ((x+y)*9 - e["y"])*scale
        canvas.alpha_composite(image,(left,top))


if __name__ == "__main__":
    import argparse
    args = argparse.ArgumentParser(description="Draw the original three-piece KYS bed with base PNGs alone.")
    args.add_argument("destination",type=Path)
    args.add_argument("--root",type=Path,default=Path(__file__).resolve().parent)
    opts = args.parse_args()
    tiles = Tiles(opts.root)
    canvas = Image.new("RGBA",(384,384))
    for i in (2,1,0):
        tiles.paint(canvas,1235+i,-i,0,origin=(112,304))
    canvas.save(opts.destination)
