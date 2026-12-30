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


def thin_wall(face, ports, *, trim=False):
    """Extrude the union of the connected half-bays in legacy pivot space."""
    # Map axes a (SE) and b (SW) project to (a-b, (a+b)/2).
    # Each arm ends exactly halfway to the next tile. The shared central
    # square makes the visible front and rear envelopes meet at the mitre.
    r = 3
    arms = []
    for bit, bounds in ((1, (-9, r, -r, r)), (2, (-r, r, -r, 9)),
                        (4, (-r, 9, -r, r)), (8, (-r, r, -9, r))):
        if ports & bit:
            arms.append(bounds)
    left = min(a-d for a, _, _, d in arms)
    right = max(b-c for _, b, c, _ in arms)
    x = left + (np.arange((right-left)*4)+.5)/4
    rear, front = [], []
    for a, b, c, d in arms:
        lo = np.maximum(a-x/2, c+x/2)
        hi = np.minimum(b-x/2, d+x/2)
        rear.append(np.where(lo < hi, lo, np.inf))
        front.append(np.where(lo < hi, hi, -np.inf))
    back = np.min(rear, axis=0)
    foot = np.max(front, axis=0)
    # Keep the timber rail thickness and height identical across stone,
    # lattice and carved bays so adjoining pieces meet flush.
    height = 52
    origin = 8
    top = np.floor(back.min()-origin) + origin - height
    bottom = np.ceil(foot.max()-origin) + origin
    y = top + (np.arange((bottom-top)*4)[:, None]+.5)/4
    v = y - foot + height
    # The front plane ends at a=9 or b=9 on exposed end grain.
    plus = foot-x/2 == r
    minus = foot+x/2 == r
    u = np.where(plus, x+r, x-r)
    u = ((u+9)*4).astype(int) % 72
    # Only sample the solid margin on a narrow exposed end. Never wrap
    # the vent, glazing or medallions around the end of a bay.
    margin = 4 if trim else 17
    u = np.where(plus | minus, u, (np.abs(x)-9+r)*margin/(2*r)).astype(int)
    pixels = np.asarray(Image.fromarray(face.astype(np.uint8)).resize(
        (72, height*4), Image.Resampling.LANCZOS))
    rgb = pixels[np.clip((v*4).astype(int), 0, height*4-1), u].astype(float)
    rgb *= np.where(plus, 1., np.where(minus, .84, .69))[None, :, None]
    # Edge bands belong only to the long sides. Outlining a socket leaves
    # a dark transverse stripe every 18 pixels on an assembled rail.
    depth = y - back + height
    rear_edge = (back-x/2 == -r) | (back+x/2 == -r)
    rail = np.where(((depth < .45) & rear_edge) | ((v > -.35) & (plus | minus)), .65,
                    np.where((v > -.7) & (plus | minus), 1.16, 1.))
    rgb = np.where((v < 0)[..., None], rail[..., None]*[82, 53, 38], rgb)
    # Keep smooth antialiasing on outer wall silhouettes, but overlap
    # diagonal rear socket cuts by one physical pixel so connected caps
    # never leave a translucent hairline seam between adjacent tiles.
    seal = np.where(rear_edge, depth, depth + .25)
    alpha = np.clip(np.minimum(seal, foot-y)*4+.5, 0, 1)
    image = Image.fromarray(np.clip(np.dstack((rgb, alpha*255)), 0, 255).astype(np.uint8))
    return Sprite(image, -left-1, int(origin-top), 4)


def thin_walls(kits):
    wood = kits.face("palace-estate", 241, (128, 200)).copy()
    # Reflect the outer halves of the carved medallions across their axes,
    # replacing the pulls and meeting stiles below the transom.
    wood[77:193, 45:64] = wood[77:193, 26:45][:, ::-1]
    wood[77:193, 64:83] = wood[77:193, 83:102][:, ::-1]
    # Drop the redundant built-in brown cap trim (rows 0..10) so the shared
    # timber rail sits directly above the frieze with the same lip as HALL.
    wood = wood[11:]
    for first, ports in ((851, 10), (854, 5)):
        panel = thin_wall(wood, ports, trim=True)
        for sid in range(first, first+3):
            yield sid, panel

    stone = kits.face("mountain-sect", 406, (128, 200))
    plain = stone.copy()
    # Reflect the two adjacent stones into the opening. This preserves
    # mortar heights and the falloff of light under the timber beam.
    plain[51:86, 32:64] = stone[51:86, :32][:, ::-1]
    plain[51:86, 64:96] = stone[51:86, 96:][:, ::-1]
    # Leave clearance for the scroll frames between adjacent vents on 859.
    vented = plain.copy()
    vent = Image.fromarray(stone[51:86, 32:96].astype(np.uint8))
    vented[51:86, 31:83] = vent.resize((52, 35), Image.Resampling.LANCZOS)
    # Drop the orphaned roof-eave dentils (rows 0..11) so the timber rail
    # continues seamlessly from stone walls into adjoining lattice bays.
    plain, vented = plain[12:], vented[12:]
    for sid, ports in HALL.items():
        yield sid, thin_wall(vented if sid <= 860 else plain, ports)

    lattice = kits.face("palace-estate", 240, (128, 200))[11:]
    for sid, ports in ((870, 5), (871, 10)):
        yield sid, thin_wall(lattice, ports, trim=True)


def structures(data, out, kits):
    for sid, ports in GARDEN.items():
        if data.sprite("scene", sid):
            add_scene(out, sid, kits.sprite("mountain-sect", 32 + mirror_mask(ports)), "walls")
    for sid, wall in thin_walls(kits):
        if data.sprite("scene", sid):
            add_scene(out, sid, wall, "walls")
