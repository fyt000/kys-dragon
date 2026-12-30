"""Read the published biome-kit-v5 runtime art. Only environment ZIPs are inputs."""
from __future__ import annotations

from functools import lru_cache
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from .legacy import Sprite


class Kits:
    def __init__(self, repo: Path):
        self.root = repo / "assets/resource"
        self.anchors = {}

    @lru_cache(maxsize=768)
    def raw(self, kit, sid):
        with ZipFile(self.root / f"kit-{kit}.zip") as z:
            if kit not in self.anchors:
                if z.read("kit_schema.txt").strip() != b"biome-kit-v5":
                    raise ValueError(f"Unsupported kit version in {kit}")
                self.anchors[kit] = {
                    int(i): tuple(int(n) for n in xy.split(","))
                    for i, xy in (line.split(":") for line in z.read("index.txt").decode().splitlines())
                }
            return Image.open(BytesIO(z.read(f"{sid}.webp"))).convert("RGBA")

    def sprite(self, kit, sid):
        im = self.raw(kit, sid)
        x, y = self.anchors[kit][sid]
        # Kit logical coordinates are 72x36, density 2. Dragon's grid is
        # 36x18, density 4, with a 1-based legacy origin. Preserve half-unit
        # pivots with up to 2 pixels of transparent leading padding.
        return registered(im, x*2-4, y*2-4)

    def face(self, kit, sid, size):
        """An unprojected elevation. Never reuse a donor's footprint as a mask."""
        image = self.raw(kit,sid)
        if image.size!=size or image.getchannel("A").getextrema()!=(255,255):
            raise ValueError(f"Unexpected wall face in {kit} {sid}")
        return np.asarray(image.convert("RGB"),np.float32)

    def swatch(self, kit, start, period=4):
        """Unproject a whole run of painted 2:1 diamonds into map space."""
        n = 96
        out = np.empty((period*n, period*n, 3), np.float32)
        yy, xx = np.mgrid[:n, :n].astype(np.float32)
        # Dragon's first coordinate travels down-left. Kit rows advance
        # down-left, and the second Dragon coordinate advances down-right.
        u = (xx + .5) / n
        v = (yy + .5) / n
        x = np.clip((72 + (v-u)*72).astype(int), 0, 143)
        y = np.clip(((v+u)*36).astype(int), 0, 71)
        for i in range(period):
            for j in range(period):
                tile = np.asarray(self.raw(kit, start + i * period + j))
                if tile.shape != (72, 144, 4):
                    raise ValueError(f"Expected 144x72 ground in {kit} {start}")
                sample = tile[y, x, :3].copy()
                # A few boundary samples fall on the transparent half of the
                # diamond. Move those inward along the shorter screen axis.
                missing = tile[y,x,3] < 64
                yi = np.where(y < 36, y+1, y-1)
                sample[missing] = tile[yi, x, :3][missing]
                out[j*n:(j+1)*n,i*n:(i+1)*n] = sample
        return out


def registered(im, x, y, scale=4):
    """Preserve a physical pivot exactly in an integer logical canvas."""
    px, py = -x % scale, -y % scale
    w = (im.width + px + scale - 1) // scale * scale
    h = (im.height + py + scale - 1) // scale * scale
    padded = Image.new("RGBA", (w, h))
    padded.paste(im, (px, py))
    return Sprite(padded, (x+px)//scale, (y+py)//scale, scale)


def mirror_mask(bits):
    """Transpose Dragon's (x, y) for the NESW bits on the other grid."""
    return ((bits & 1) << 3) | ((bits & 2) << 1) | ((bits & 4) >> 1) | ((bits & 8) >> 3)


# These encode the sockets on the original pictures, including posts next
# to a doorway. A different arrangement in a mod still uses the same shape.
GARDEN = {
    872: 10, 873: 10, 874: 5, 875: 5, 877: 6, 879: 12, 880: 3,
    881: 6, 882: 12, 883: 3, 884: 9,
}
HALL = {
    857: 10, 858: 10, 859: 5, 860: 5, 861: 14, 862: 7, 864: 13,
    865: 11, 866: 6, 867: 12, 868: 3, 869: 9,
}


def contact(sprite, width=.76, intensity=103, depth=.18, lift=2):
    """Two soft ellipses below a solid object. Leave the depth mask separate."""
    im = sprite.image
    k = sprite.scale
    pad = 6*k
    cx, cy = pad + im.width/2, im.height - k*lift
    rx = max(k*3, im.width*width/2)
    ry = min(11*k, max(2*k, rx*depth))
    size = (im.width+pad*2, im.height+pad*2)
    a = Image.new("L", size)
    for fraction, weight in [(1.18, intensity//2), (.75, intensity)]:
        x, y = rx*fraction, ry*fraction
        ImageDraw.Draw(a).ellipse((cx-x,cy-y,cx+x,cy+y),fill=weight)
    out = Image.new("RGBA", size, (16, 20, 24))
    out.putalpha(a.filter(ImageFilter.GaussianBlur(k*1.5)))
    out.alpha_composite(im, (pad,0))
    return Sprite(out, sprite.x+6, sprite.y, k)


def fit(image, original, scale=4, *, height=None, base=None):
    h = height or int(original.image.height / original.scale)
    w = max(1, round(h * image.width / image.height))
    # Align to the original contact, allowing a more natural aspect ratio.
    y = h + (original.y - original.image.height // original.scale if base is None else base)
    x = round(original.x + (w - original.image.width / original.scale) * .5)
    return Sprite(image.resize((w*scale, h*scale), Image.Resampling.LANCZOS), x, y, scale)


def add_scene(out, sid, sp, folder, *, lossless=True, mask=True):
    occlusion = sp.image.getchannel("A").point(lambda a: 255 if a >= 155 else 0) if mask else None
    out.add("scene", sid, sp, folder=folder, occlusion=occlusion, match_battle=True, lossless=lossless)


def palace_panels(kits):
    """Share one continuous carved elevation across each facing's three bays."""
    v, u = np.mgrid[101:203, 27:45]
    donor = np.where(u < 36, 53-u, 89-u)
    for sid, picture, left, slope in ((851, 177, 54, -1), (854, 176, 20, 1)):
        bay = kits.sprite("palace-estate", picture)
        if bay.image.size != (148, 264):
            raise ValueError("Unexpected palace bay registration")
        # Work in the elevation of the 18x9 long face at 4x density.
        # Extend each outer carving inward by reflection, replacing both
        # rings and the meeting stiles from transom to sill in one piece.
        rgb = np.array(bay.image)
        rise = np.arange(72)[::slope]//2
        rgb[v+rise[u], left+u, :3] = rgb[v+rise[donor], left+donor, :3]
        panel = Sprite(Image.fromarray(rgb), bay.x, bay.y, bay.scale)
        for offset in range(3):
            yield sid+offset, panel


def structures(data, out, kits):
    for table, kit, base in [(GARDEN, "mountain-sect", 32),
                             (HALL, "mountain-sect", 80)]:
        for sid, ports in table.items():
            if data.sprite("scene", sid):
                add_scene(out, sid, kits.sprite(kit, base + mirror_mask(ports)), "walls")
    for sid, panel in palace_panels(kits):
        add_scene(out, sid, panel, "walls")
    for sid, picture in {870: 170, 871: 165}.items():
        add_scene(out, sid, kits.sprite("palace-estate", picture), "walls")
