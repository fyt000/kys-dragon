"""Build one HD assembly, then partition its pixels among legacy anchors."""
from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

import numpy as np
from PIL import Image

from .legacy import GameData, Sprite
from .pack import Writer

# Each tuple is (sprite ID, grid X, grid Y). Relative placement is what the
# map specifies, including the almost-empty triangular piece in the bed.
FURNITURE = [
    1224, [(1235, 0, 0), (1236, -1, 0), (1237, -2, 0)], 1244, 1250,
    1251, 1254, [(1265, 0, 0), (1266, 0, 1), (1267, 1, 1), (1268, 1, 0)], 1277,
    1284, 1295, 1296, [(1316, 0, 0), (1317, 0, 1), (1318, 0, 2)],
    [(1342, 0, 0), (1343, 0, 1), (1344, -1, 1)], 1454, [(2176, 0, 0), (2177, -1, 0)], 2473,
]
DETAILS = [
    1168, 1169, 1174, 1175, 1177, 1178, 2401, 2404, 2408, 2413,
    [(2416, 0, 0), (2417, 0, 1)], 2429, 2441, 2442, 1143, 1144,
]


def split_grid(path: Path, columns: int, rows: int):
    """Find transparent gutters near nominal grid boundaries. Retain fine alpha."""
    with Image.open(path) as im:
        if "A" not in im.getbands():
            raise ValueError(f"Transparent sheet required: {path}")
        rgba = np.array(im.convert("RGBA"))
    alpha = rgba[:, :, 3]
    if alpha.min() != 0 or alpha.max() < 160:
        raise ValueError(f"Invalid transparency for {path}")

    def cuts(samples, count):
        ends = [0]
        step = len(samples) / count
        for i in range(1, count):
            a, b = round((i - .15) * step), round((i + .15) * step)
            scores = samples[a:b] + np.abs(np.arange(a, b) - step * i) / step
            cut = int(np.argmin(scores)) + a
            if samples[cut] > 0:
                raise ValueError(f"No transparent gutter near {i}/{count} in {path}")
            ends.append(cut)
        return [*ends, len(samples)]

    xs = cuts((alpha > 110).sum(axis=0), columns)
    ys = cuts((alpha > 110).sum(axis=1), rows)
    for top, bottom in zip(ys, ys[1:]):
        for left, right in zip(xs, xs[1:]):
            tile = rgba[top:bottom, left:right].copy()
            # Ignore very low alpha noise outside the cutout when computing its bounds.
            mask = tile[:, :, 3]
            box = Image.fromarray((mask > 85).astype("uint8")).getbbox()
            if not box:
                raise ValueError(f"No sprite in cell at ({left}, {top})")
            x, y, r, b = box
            mask[mask < 9] = 0
            yield Image.fromarray(tile).crop((max(0, x-1), max(0, y-1), min(right-left, r+1), min(bottom-top, b+1)))


@dataclass(frozen=True)
class Part:
    sid: int
    dx: int
    dy: int
    sprite: Sprite


# In the original maps the right edges of both devotional sculptures
# sit one vertical grid unit above the central piece. Only the assembly
# projection changes. The PNG still uses the original placement height.
PART_HEIGHTS = {2463: 18, 2487: 18}


def pieces(data, layout, bank="scene"):
    if isinstance(layout, int):
        layout = [(layout, 0, 0)]
    # Back-to-front order used by the scene renderer. Every seam gets one owner.
    parts = []
    for sid, x, y in sorted(layout, key=lambda p: (min(p[1:]), max(p[1:]), p[2])):
        original = data.sprite(bank, sid)
        if not original:
            raise ValueError(f"No original shape for {bank}/{sid}")
        height = PART_HEIGHTS.get(sid, 0) if bank == "scene" and len(layout)>1 else 0
        parts.append(Part(sid, 18*(y-x), 9*(x+y)-height, original))
    return parts


def layout_bounds(parts):
    rects = [(p.dx - p.sprite.x, p.dy - p.sprite.y,
              p.dx - p.sprite.x + p.sprite.image.width, p.dy - p.sprite.y + p.sprite.image.height) for p in parts]
    return min(t[0] for t in rects), min(t[1] for t in rects), max(t[2] for t in rects), max(t[3] for t in rects)


def owner_map(parts):
    """Extend the original visible pixel ownership over the new silhouette."""
    l, t, r, b = layout_bounds(parts)
    owner = np.full((b - t, r - l), -1, dtype=np.int16)
    for i, p in enumerate(parts):
        x, y = p.dx - p.sprite.x - l, p.dy - p.sprite.y - t
        w, h = p.sprite.image.size
        owner[y:y+h, x:x+w][np.asarray(p.sprite.image.getchannel("A")) > 0] = i
    if owner.max() < 0:
        raise ValueError("Assembly has no visible pixels")
    while owner.min() < 0:
        expanded = np.pad(owner, 1, constant_values=-1)
        candidates = np.maximum.reduce([expanded[y:y+b-t, x:x+r-l] for y, x in ((0,1),(2,1),(1,0),(1,2))])
        owner = np.where(owner < 0, candidates, owner)
    return owner


def split_assembly(parts: list[Part], painting: Image.Image, scale: int, *, shadow=False,
                   foreground=None):
    """Cut one assembled, projected graphic into lossless, disjoint pieces."""
    l, t, r, b = layout_bounds(parts)
    projected = painting.resize(((r-l)*scale, (b-t)*scale), Image.Resampling.LANCZOS)
    if shadow:
        from .biome import contact
        projected = contact(Sprite(projected, -l, -t, scale), width=.9, intensity=120,
                            depth=.34, lift=min(6, (b-t)*.12)).image
        l -= 6
    if len(parts) == 1:
        p = parts[0]
        return {p.sid: Sprite(projected, p.dx-l, p.dy-t, scale)}
    owner = owner_map(parts)
    if shadow:
        owner = np.pad(owner, ((0, 12), (6, 6)), mode="edge")
    if foreground is not None:
        # Draw this rectangle after the last cell's static map layers.
        x1, y1, x2, y2 = foreground
        owner[max(0,y1-t):max(0,y2-t), max(0,x1-l):max(0,x2-l)] = len(parts)-1
    result = {}
    for i, p in enumerate(parts):
        mask = owner == i
        yy, xx = np.where(mask)
        if not len(xx):
            raise ValueError(f"Fully hidden part {p.sid} needs an independent assembly")
        x1, x2 = int(xx.min()), int(xx.max())+1
        y1, y2 = int(yy.min()), int(yy.max())+1
        region = np.array(projected.crop((x1*scale, y1*scale, x2*scale, y2*scale)))
        keep = mask[y1:y2, x1:x2].repeat(scale, 0).repeat(scale, 1)
        region[~keep] = 0
        if not region[:, :, 3].any():
            raise ValueError(f"Empty part {p.sid}")
        result[p.sid] = Sprite(Image.fromarray(region), p.dx-l-x1, p.dy-t-y1, scale)
    return result


def reference(data, layout, bank="scene"):
    parts = pieces(data, layout, bank)
    l, t, r, b = layout_bounds(parts)
    canvas = Image.new("RGBA", (r-l, b-t))
    for p in parts:
        canvas.alpha_composite(p.sprite.image, (p.dx-p.sprite.x-l, p.dy-p.sprite.y-t))
    return Sprite(canvas, -l, -t)


def object_sheet(data: GameData, out: Writer, atlas: Path, layouts, scale=4, columns=4, rows=4, folder="village"):
    for layout, source in zip(layouts, split_grid(atlas, columns, rows), strict=True):
        if layout is None:
            continue
        parts = pieces(data, layout)
        for sid, sprite in split_assembly(parts, source, scale).items():
            # A transparent brush fringe or a drop shadow shouldn't hide a player.
            mask = sprite.image.getchannel("A").point(lambda a: 255 if a >= 155 else 0)
            out.add("scene", sid, sprite, folder=folder, occlusion=mask, match_battle=True)
