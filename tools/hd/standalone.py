"""Minimal numbered KYS sprite reader. Requires Pillow, no engine or original data."""
import json
from functools import lru_cache
from pathlib import Path

from PIL import Image


class Tiles:
    def __init__(self, root, bank="smp"):
        self.root = Path(root) / bank
        self.index = json.loads((self.root / "index.json").read_text("utf-8"))
        self.entries = {e["id"]: e for e in self.index["sprites"]}

    @lru_cache(maxsize=96)
    def image(self, name):
        with Image.open(self.root / name) as image:
            return image.convert("RGBA")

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
