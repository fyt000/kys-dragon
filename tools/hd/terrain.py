"""Project connected materials onto legacy terrain and preserve tile boundaries."""
from __future__ import annotations

from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

from .legacy import Sprite, drawable
from .pack import Writer


def quadrants(path: Path):
    with Image.open(path) as im:
        x, y = im.width // 2, im.height // 2
        return [np.array(im.crop((i*x+3, j*y+3, (i+1)*x-3, (j+1)*y-3)).convert("RGB"), dtype=np.float32)
                for j in range(2) for i in range(2)]


def rgba(rgb, alpha):
    return Image.fromarray(np.clip(np.dstack((rgb, alpha)), 0, 255).astype(np.uint8))


def sample(texture, x, y):
    h, w = texture.shape[:2]
    return texture[np.floor(y*h).astype(int) % h, np.floor(x*w).astype(int) % w]


def soften(mask, dims, radius):
    img = Image.fromarray(np.asarray(np.clip(mask*255., 0, 255), dtype=np.uint8))
    if radius:
        img = img.filter(ImageFilter.GaussianBlur(radius))
    img = img.resize(dims, Image.Resampling.BICUBIC)
    return np.asarray(img, dtype=np.float32) / 255.


def repeatable(texture):
    """Blend the two pairs of cut edges inside the swatch, away from tile borders."""
    result = texture.copy()
    for axis in (0, 1):
        a = np.swapaxes(result, 0, axis)
        span = len(a) // 6
        weight = np.linspace(0, 1, span, dtype=np.float32)[:, None, None]
        weight = weight*weight*(3-2*weight)
        a[:span] = a[-span:]*(1-weight) + a[:span]*weight
        result = np.swapaxes(a[:-span], 0, axis)
    return result.copy()


def fine_grain(texture, radius, strength):
    """Keep surface grain while suppressing a visible motif every 36 pixels."""
    blur = Image.fromarray(np.uint8(texture)).filter(ImageFilter.GaussianBlur(radius))
    low = np.asarray(blur,np.float32)
    return texture + (low.mean(axis=(0,1)) - low)*strength


def water_swatch(masters):
    """Share the same 18 by 9 period between open water and MMAP shore pieces."""
    with Image.open(masters/"garden-border.png") as im:
        water = np.asarray(im.convert("RGB"),np.float32)[386:484,740:936]
    return repeatable(water)*[.85,.82,.9]+[8,12,12]


def ground_materials(r, g, b, solid, sid):
    """Use one DOS palette classification for painting and environment masks."""
    # The white glint at palette 225 is still part of the water.
    water = ((b > r + 27) & (b > g + 10)) | ((r==228)&(g==240)&(b==248))
    ice = (np.abs(r-g) <= 4) & (np.abs(g-b) < 8) & (r >= 140)
    green = (g > r) & ~water
    dark = ((r < 125) & ~green & ~water & ~ice) | ((sid >= 37) & (sid <= 71) & ~green)
    # Small dark flecks in sand use palette 196, also found on soil.
    # A few flecks should darken the sand grain, never switch materials.
    sandy = np.all((r[solid]>=120)&(r[solid]<=196)&(r[solid]>g[solid])&(g[solid]>b[solid]))
    if sandy and np.any(solid) and np.mean(dark[solid])<.05:
        dark[:] = False
    sand = ~(water | green | dark | ice)
    return green, sand, dark, water, ice, sandy


class Materials:
    def __init__(self, masters, kits):
        _, _, pond, _ = quadrants(masters / "village-materials.png")
        sand, _, snow, _ = quadrants(masters / "land-materials.png")
        with Image.open(masters / "courtyard-meadow.png") as im:
            lawn = im.convert("RGB")
        # The primary PNG must look calm when repeated with no variation at
        # all. Remove large changes in brightness from that one diamond only.
        low = np.array(lawn.filter(ImageFilter.GaussianBlur(20)), np.float32)
        field = np.array(lawn, np.float32)
        detail = field - low
        self.grass_base = repeatable(detail[223:369,670:961]) * .80 + [79,99,57]
        with Image.open(masters / "meadow-wide.png") as im:
            grass = repeatable(np.asarray(im.convert("RGB"),np.float32)) * [.85,.86,.92] + [12,10,11]
        # The standalone water diamond needs ripples at the same scale as
        # the room. Crop a repeatable swatch before fitting the 2:1 grid.
        self.water_base = water_swatch(masters)
        with Image.open(masters / "lodge-slate.png") as im:
            slate = np.array(im.convert("RGB"), dtype=np.float32) * [.92,.95,1.03] + [23,17,12]
        soil = kits.swatch("mountain-sect", 0)
        pond = repeatable(pond) * np.array([.57, .43, .33]) + np.array([13, 37, 41])
        self.textures = [grass, repeatable(sand), soil, pond, repeatable(snow)]
        plain = fine_grain(sand[70:178,84:300],4,.86)
        powder = fine_grain(snow[126:230,64:272],4,.88)
        loam = fine_grain(soil[30:144,72:300],3,.94)
        self.bases = [None,repeatable(plain),repeatable(loam),
                      None,repeatable(powder)*.5+[110,112,117]]
        self.floors = {571: slate,
                       578: kits.swatch("mountain-sect", 304)}

    def tile(self, original, sid, scale, period):
        w, h = original.image.size
        size = (w*scale, h*scale)
        yy, xx = np.mgrid[:size[1], :size[0]].astype(np.float32)
        # Half-open diamonds meet on the (18,9) lattice. Include a small
        # overlap to survive fractional device scaling and old neighbor sprites.
        x = (xx+.5)/scale - 18
        y = (yy+.5)/scale - (h-9)
        u, v = .5 + y/18 - x/36, .5 + y/18 + x/36
        color = np.array(original.image).astype(np.float32)
        r, g, b, a = color.transpose((2, 0, 1))
        solid = a > 0
        mask = (np.abs(x)*.5 + np.abs(y) <= 9.45).astype(np.float32)
        if h != 18:
            mask = np.maximum(mask, soften(solid, size, 0))
        if sid in self.floors:
            # Raised floor. Retain a dark fascia below the walking surface.
            top = (np.abs(x)*.5 + np.abs(y + 4) <= 9.35)
            mask = np.maximum(mask, top.astype(np.float32))
            shade = np.where(top, 0.93, np.where(x > 0, .48, .67))[:, :, None]
            def draw(i, j):
                repeat = 8 if sid == 571 else 4
                tile = sample(self.floors[sid], (u + 4/18 + i)/repeat, (v + 4/18 + j)/repeat)
                return rgba(tile * shade, mask * 255)
            return grid(draw, size, period)
        green, sand, dark, water, ice, sandy = ground_materials(r, g, b, solid, sid)
        weights = []
        for label in (green, sand, dark, water, ice):
            part = label & solid
            weights.append(soften(part, size, .48) if np.any(part) else np.zeros_like(x))
        weights = np.array(weights)
        weights /= np.maximum(.001, weights.sum(axis=0))
        # Keep the legacy light/dark transitions. Detail comes from one
        # continuous material in map space, never a repaint of each transition.
        intensity = np.where(green, .45 + g/193, np.where(water, .15 + b/356 + r/385,
                    np.where(ice, r/237, np.where(dark, .42+r/155, .51+r/370))))
        smooth = soften(np.clip(intensity/1.5, 0, 1)*solid, size, .65)
        lighting = 1.5 * smooth / np.maximum(.01, soften(solid, size, .65))
        lighting = np.clip(lighting, .46, 1.24)
        lighting = np.where(weights[0] > .6, .38 + .68 * lighting, lighting)
        if (sandy and np.all(sand[solid])) or np.all(dark[solid]):
            lighting = .8*np.median(lighting[mask>0])+.2*lighting
        if sid in (35,36) or np.all(ice[solid]) and h<=19:
            lighting[:] = np.median(lighting[mask>0])
        if np.all(water[solid]):
            # Keep deep-water values, but avoid a tiled pattern of identical
            # whitecaps and an abrupt seam where open ocean meets ID 261.
            light = np.median(lighting[mask>0])
            lighting = light+.32*(lighting-light)
        elif 336<=sid<=398 and np.any(ice):
            # The repeated snow field has no per-tile gradient. Continue it
            # through mixed snow/sand pieces up to the bank's contact line.
            coast = soften(solid&~ice,size,1.4)
            blend = np.clip(weights[4]-coast*3,0,1)
            lighting = lighting*(1-blend)+.986*blend
        foam = np.zeros_like(x)
        if np.any(water & solid) and np.any(solid & ~water):
            foam = np.power(4 * weights[3] * (1 - weights[3]), 2)
        if sid >= 399 and sid <= 477:
            # Original ice walls have dark vertical exposed rock between the layers.
            cliff = soften((r == g) & (g == b) & (r < 140) & solid, size, .25)
            lighting *= 1 - cliff*.42

        def draw(i, j):
            rgb = np.zeros((*x.shape, 3), np.float32)
            for k, layer in enumerate(weights):
                if not np.any(layer):
                    continue
                # Even a basic single-image consumer gets matching material
                # along opposing edges. Extra variations are a continuous patch.
                texture = self.textures[k]
                if k == 0:
                    if period == 1:
                        texture = self.grass_base
                        tx = (x/36 + (j-i)*.5)*2
                        ty = (y/18 + (j+i)*.5)*2
                    else:
                        tx = (x/36 + (j-i)*.5)/8
                        ty = (y/18 + (j+i)*.5)/8
                elif k == 3:
                    if period == 1:
                        texture = self.water_base
                        tx, ty = x/18, y/9
                    else:
                        tx, ty = (x/36+(j-i)*.5)/period*2, (y/18+(j+i)*.5)/period*2
                elif period == 1:
                    texture = self.bases[k]
                    tx, ty = u, v
                else:
                    tx, ty = (u+i)/period, (v+j)/period
                rgb += layer[:, :, None] * sample(texture, tx, ty)
            rgb *= lighting[:, :, None]
            rgb += foam[:, :, None] * np.array([90, 113, 93], dtype=np.float32)
            if np.any(water):
                rgb += weights[3, :, :, None] * np.array([-7, 8, 5], dtype=np.float32)
            return rgba(rgb, mask*255)
        return grid(draw, size, period)


def grid(draw, size, period):
    first = draw(0, 0)
    if period == 1:
        return first, None
    w, h = size
    atlas = Image.new("RGBA", (w*period, h*period))
    for y in range(period):
        for x in range(period):
            atlas.paste(draw(x, y), (x*w, y*h))
    return first, atlas


def bake_terrain(data, out: Writer, masters: Path, kits, scale=4):
    materials = Materials(masters, kits)
    # Several IDs occur in three separate banks. A raw-byte match is required
    # before reusing the output. Scene ID 306 for example is a rug, not ocean.
    terrain = {}
    for sid in range(min(512, len(data.bank["world"]))):
        raw = data.raw("world", sid)
        if not drawable(raw):
            continue
        original = data.sprite("world", sid)
        if original.image.width != 36 or original.image.height < 18:
            continue
        period = 4 if sid in (0, 6, 31, 32, 35, 36, 41, 66, 67, 68, 69, 70, 71, 76, 105, 119, 154, 179,
                              254, 255, 256, 257, 335, 395, 466, 470, 511) else 1
        if sid in (35, 36, 70, 76):
            period = 16 if sid in (35,36) else 8
        if raw not in terrain:
            base, atlas = materials.tile(original, sid, scale, 1)
            if period > 1:
                _, atlas = materials.tile(original, sid, scale, period)
            terrain[raw] = (Sprite(base, original.x, original.y, scale), atlas, period)
        sp, atlas, period = terrain[raw]
        out.add("world", sid, sp, grid=atlas, period=period, folder="ground")
    for sid, raw in enumerate(data.bank["scene"]):
        if raw in terrain:
            sp, atlas, period = terrain[raw]
            out.add("scene", sid, sp, grid=atlas, period=period, folder="ground", match_battle=True)
    for sid in materials.floors:
        original = data.sprite("scene", sid)
        period = 8 if sid == 571 else 4
        floor, atlas = materials.tile(original, sid, scale, period)
        out.add("scene", sid, Sprite(floor, original.x, original.y, scale), folder="ground",
                grid=atlas, period=period, match_battle=True)
