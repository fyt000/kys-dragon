"""Render assembled legacy or replacement sprites on the original isometric grid."""
from __future__ import annotations

import math
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

from .legacy import GameData, Sprite, header

BG = (32, 38, 42, 255)


def place(target, sprite: Sprite | None, x, y, scale):
    if sprite is None:
        return
    left, top = (x - sprite.x) * scale, (y - sprite.y) * scale
    w, h = (round(v * scale / sprite.scale) for v in sprite.image.size)
    if min(w, h) < 1 or left + w <= 0 or top + h <= 0 or left >= target.width or top >= target.height:
        return
    image = sprite.image
    if scale != sprite.scale:
        filter = Image.Resampling.NEAREST if sprite.scale == 1 else Image.Resampling.LANCZOS
        image = image.resize((w, h), filter)
    target.alpha_composite(image, (left, top))


def scene_ids(data: GameData, scene):
    return sorted({int(n) // 2 for n in np.unique(data.scenes[scene, :3]) if n > 1})


def cells(size):
    for low in range(size):
        yield low, low
        for high in range(low + 1, size):
            yield high, low
            yield low, high


def render(data: GameData, bank="scene", scene=70, at=(31, 9), size=(640, 440), scale=1,
           fetch=None, events=True, only=None, player=None):
    if bank not in ("world", "scene", "battle"):
        raise ValueError("Only map banks can be assembled")
    raw = data.world if bank == "world" else (data.scenes if bank == "scene" else data.battles)[scene]
    width, height = size
    cx, cy = at
    # As in the standalone reader, resolve coverage before downsampling.
    density = max(4,scale) if bank=="world" and fetch else scale
    canvas = Image.new("RGBA", (width * density, height * density), "black" if bank=="world" else BG)
    n = raw.shape[1]

    def draw(sid, x, y, z=0):
        if bank == "scene" and sid == 1941:
            sid,z = 0,z+50
        dx = width // 2 + ((y - cy) - (x - cx)) * 18
        dy = height // 2 + ((x - cx) + (y - cy)) * 9 - z
        if sid >= 0 and (only is None or sid in only):
            sprite = fetch(bank, sid, (x, y)) if fetch else data.sprite(bank, sid)
            place(canvas, sprite, dx, dy, density)

    if bank == "world":
        from .world_map import depth_offset, placements
        def offset(sid):
            w,h,_,y = header(data.raw(bank,sid))
            return depth_offset(w,h,y) if w>0 and h>0 else None
        for sid,x,y,layer in placements(raw,at,size,offset,player):
            draw(sid,x,y)
        if density!=scale:
            return canvas.resize((width*scale,height*scale),Image.Resampling.LANCZOS)
        return canvas

    has_heights = bank == "scene"
    for x, y in np.ndindex(n, n):
        if not has_heights or (raw[4, x, y] <= 0 and raw[0, x, y] > 1):
            draw(int(raw[0, x, y]) // 2, x, y)
    for x, y in cells(n):
        z = int(raw[4, x, y]) if has_heights else 0
        if z > 0:
            draw(int(raw[0, x, y]) // 2, x, y)
        if raw[1, x, y] > 0:
            sid = int(raw[1, x, y]) // 2
            draw(sid, x, y, z)
        if has_heights:
            if raw[2, x, y] > 0:
                draw(int(raw[2, x, y]) // 2, x, y, int(raw[5, x, y]))
            slot = int(raw[3, x, y])
            if events and 0 <= slot < len(data.events[scene]):
                picture = int(data.events[scene, slot, 5]) // 2
                if picture > 0:
                    draw(picture, x, y, z)
    return canvas


def sheet(items, columns=8, cell=(154, 158), zoom=2):
    items = list(items)
    w, h = cell
    canvas = Image.new("RGBA", (columns * w, max(1, math.ceil(len(items) / columns)) * h), BG)
    pen = ImageDraw.Draw(canvas)
    for i, (label, sprite) in enumerate(items):
        left, top = i % columns * w, i // columns * h
        pen.rectangle([left + 1, top + 1, left + w - 2, top + h - 2], fill=(48, 57, 61))
        pen.text((left + 7, top + 5), str(label), fill=(237, 220, 176), font_size=14)
        if not sprite:
            continue
        im = sprite.image
        k = min(zoom / sprite.scale, (w - 6) / im.width, (h - 27) / im.height)
        target = tuple(max(1, round(v * k)) for v in im.size)
        im = im.resize(target, Image.Resampling.NEAREST if k >= 1 else Image.Resampling.LANCZOS)
        canvas.alpha_composite(im, (left + (w - im.width) // 2, top + 22 + (h - 24 - im.height) // 2))
    return canvas


def save(image, path: Path):
    path.parent.mkdir(parents=True, exist_ok=True)
    image.save(path)
    print(f"{path}  {image.width} x {image.height}")
