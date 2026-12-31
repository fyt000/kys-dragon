"""Bake the same walking poses at independent MMAP and SMP scales."""
from __future__ import annotations

import numpy as np
from PIL import Image, ImageDraw

from .assemble import split_grid
from .biome import contact, registered as registered_sprite
from .collections import reuse
from .legacy import Sprite, decode
from .overworld import indices, registered, soft_contact
from .palette import INDICES
from .terrain import rgba, soften

# The last cell of every eight-pose strip is a repeat of its first pose.
WALKS = {
    "worldstride": [*range(2501,2508),None,*range(2508,2515),None],
    "worldturn": [*range(2515,2522),None,*range(2522,2529),None],
    "resting": [2529,2530,2531,2532,2533,2535,2536,2537,
                2541,2542,2543,2544,2545,2547,2548,2549],
}


def place(tile,art,box):
    l,t,r,b = box
    tile.alpha_composite(art.resize(((r-l)*4,(b-t)*4),Image.Resampling.LANCZOS),(l*4,t*4))


def world_masks(data, sid):
    src = data.sprite("world",sid)
    p = indices(data,sid)
    y = np.arange(p.shape[0])[:,None]
    # The traveler's hair and the original shadows share the dark gray ramp.
    # Limit removal to ground level, keeping dark boots and the moving hands.
    if sid==4003:
        shade = (y>=p.shape[0]-10)&(p==114)
    else:
        shade = (y>=p.shape[0]-7)&(p>=112)&(p<=114)
    drops = (y<src.y-42)&(p>=99)&(p<=104) if sid!=4003 else np.zeros_like(shade)
    body = (p<256)&~shade&~drops
    return body, shade, drops, p


def on_foot(data,sid,art,reference=None,frame=0):
    src = data.sprite("world",sid)
    body, shade, drops, p = world_masks(data, sid)
    dims = tuple(n*4 for n in src.image.size)
    tile = Image.new("RGBA",dims,(19,15,10))
    coverage = soft_contact(shade,.8)
    tile.putalpha(Image.fromarray(np.uint8(np.minimum(165,coverage*(250 if sid==4003 else 154)))))
    if reference is not None:
        pose, pivot = reference.pose(art)
        left = src.x * 4 - pivot
        top = src.y * 4 - reference.anchor(frame)
        # Move the original shadow with the feet and allow wide strides.
        shadow_top = top + pose.height - Image.fromarray(body).getbbox()[3] * 4
        x, y = min(left, 0), min(top, shadow_top)
        size = max(tile.width, left + pose.width) - x, max(tile.height + shadow_top, top + pose.height) - y
        canvas = Image.new("RGBA", size)
        canvas.alpha_composite(tile, (-x, shadow_top - y))
        canvas.alpha_composite(pose, (left - x, top - y))
        return registered_sprite(canvas, src.x * 4 - x, src.y * 4 - y)
    place(tile,art,Image.fromarray(body).getbbox())
    pen = ImageDraw.Draw(tile)
    for row,col in np.argwhere(drops):
        x,y = int(col)*4,int(row)*4
        pen.ellipse((x,y,x+3,y+3),fill=tuple(data.palette[p[row,col]]))
    return Sprite(tile, src.x, src.y, 4)


def scene_body(data, sid):
    src = decode(data.raw("scene", sid), INDICES)
    pixels = np.asarray(src.image)
    body = pixels[:, :, 3] > 0
    # Only ground-level 114 is the checkerboard shadow. Keep dark hair.
    body[-7:] &= pixels[-7:, :, 0] != 114
    return src, body


def head_x(mask):
    return np.median(np.nonzero(mask[:max(1, len(mask) // 5)])[1]) + .5


class WalkReference:
    """Keep the crown at a consistent height relative to the map pivot."""

    def __init__(self, src, body, art):
        _, top, _, bottom = Image.fromarray(body).getbbox()
        self.height = (bottom - top) * 4
        self.scale = self.height / art.height
        self.x = (src.x - head_x(body[top:bottom])) * 4
        self.y = (src.y - top) * 4

    def pose(self, art):
        # Arms and boots shift the silhouette's centre during a stride.
        pose = art.resize(tuple(round(n * self.scale) for n in art.size), Image.Resampling.LANCZOS)
        return pose, round(self.x + head_x(np.asarray(pose)[:, :, 3] > 128))

    def anchor(self, frame):
        # Pose zero stands. Each three-frame half-step rises, lands, recovers.
        bob = (0, -1, 1, 0, -1, 1, 0)[frame]
        return self.y - bob * round(self.height / 80)


def scene_walk(data, sid, art, reference=None, frame=0):
    src, body = scene_body(data, sid)
    if reference is None:
        reference = WalkReference(src, body, art)
    pose, pivot = reference.pose(art)
    sprite = registered_sprite(pose, pivot, reference.anchor(frame))
    return contact(sprite, width=.94, intensity=126, depth=.4)


def at_sea(data,sid,art):
    # Sail and hull keep one fixed world-space registration per facing.
    # It is the wake that moves within each group of four MMAP frames.
    p = indices(data,sid)
    wake = (p>=62)&(p<=72)
    hull = (p<256)&~wake
    dims = (p.shape[1]*4,p.shape[0]*4)
    light = soften(np.where(wake,(73-p)/11,0),dims,.25)
    alpha = soften(wake,dims,.50)*145+light*100
    foam = light[:,:,None]*[124,109,91]+[97,151,164]
    tile = rgba(foam,alpha)
    place(tile,art,Image.fromarray(hull).getbbox())
    return tile


def bake_travelers(data,out,masters):
    for name,ids in WALKS.items():
        for sid,art in zip(ids,split_grid(masters/f"set-{name}.png",4,4),strict=True):
            if sid is not None:
                if 2501 <= sid <= 2528:
                    scene_id = data.walk_start + sid - 2501
                    # Use the standing pose for all seven frames of each facing.
                    frame = (sid - 2501) % 7
                    if frame == 0:
                        world_ref = WalkReference(data.sprite("world", sid), world_masks(data, sid)[0], art)
                        scene_ref = None
                    out.add("world", sid, on_foot(data, sid, art, world_ref, frame), folder="travel")
                    if data.sprite("scene", scene_id):
                        if scene_ref is None:
                            scene_ref = WalkReference(*scene_body(data, scene_id), art)
                        out.add("scene", scene_id, scene_walk(data, scene_id, art, scene_ref, frame), folder="walk")
                else:
                    out.add("world", sid, on_foot(data, sid, art), folder="travel")
    sails = list(split_grid(masters/"set-sails.png",2,2))
    for sid in range(3715,3731):
        registered(data,out,sid,at_sea(data,sid,sails[(sid-3715)//4]),"travel")

    # A small, solid magenta marker and one standing figure. The three
    # following icons are WMP interface symbols, outside the fighter ranges.
    dot = data.sprite("world",3711)
    if len(dot.image.getcolors())!=1:
        raise ValueError("Expected a flat marker at MMAP 3711")
    marker = Image.new("RGBA",tuple(n*4 for n in dot.image.size),dot.image.getpixel((0,0)))
    registered(data,out,3711,marker,"travel")
    person,*icons = split_grid(masters/"set-marks.png",2,2)
    out.add("world",4003,on_foot(data,4003,person),folder="travel")
    reuse(data,out,"world","world",[*range(2529,2553),3731,4115])
    reuse(data,out,"world","battle",[4002,4114])
    for sid,art in enumerate(icons,4368):
        src = data.sprite("battle",sid)
        tile = Image.new("RGBA",tuple(n*4 for n in src.image.size))
        place(tile,art,src.image.getbbox())
        out.add("battle",sid,Sprite(tile,src.x,src.y,4),folder="symbols")
