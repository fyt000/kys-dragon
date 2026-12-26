"""Local MMAP contact sheets. Use actual map coordinates and native sorting."""
from __future__ import annotations

from collections import defaultdict
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageChops

from .legacy import layer_ids
from .pack import write_changed, write_json
from .world_map import World, placements

LAYERS = ("Ground", "Surface", "Building")
WIDTH, HEIGHT = 288, 190
VIEWPORT = (800, 450)


def candidates(layers, empty):
    """Prefer varied surroundings and clear lines of sight. Include every used ID."""
    earth, surface, objects = layers
    occupied = (objects >= 0) & ~np.isin(objects,list(empty))
    score = np.zeros_like(earth)
    for dx,dy in ((1,0),(-1,0),(0,1),(0,-1)):
        score += earth != np.roll(earth,(dx,dy),axis=(0,1))
    score[:6] -= 8
    score[-6:] -= 8
    score[:,:6] -= 8
    score[:,-6:] -= 8
    for dx in range(4):
        for dy in range(4):
            score -= np.roll(occupied,(-dx,-dy),axis=(0,1))*4
    for layer,ids in enumerate(layers):
        ranks = score - 32*(surface>=0) if layer==0 else score
        groups = defaultdict(list)
        for row,col in np.argwhere((ids>=0) & ~np.isin(ids,list(empty))):
            groups[int(ids[row,col])].append((int(row),int(col)))
        for sid,points in sorted(groups.items()):
            points.sort(key=lambda at: -int(ranks[at]))
            yield layer,sid,points


def neighborhood(world, layer, sid, at):
    """Clip the native draw list to a crop centered on the requested picture.

    The alpha of subsequent draws determines how much of the picture is visible.
    Keep it separate so a highlight never appears through a foreground tree.
    """
    sprite,ox,oy = world.image(sid,4)
    left = WIDTH*2 - sprite.width//2
    top = HEIGHT*2 - sprite.height//2
    center_x,center_y = left+ox*4,top+oy*4
    base = Image.new("RGBA",(WIDTH*4,HEIGHT*4),"black")
    front = Image.new("L",sprite.size)
    found = False
    for n,x,y,z in placements(world.raw,at,VIEWPORT,world.offset):
        if n in world.empty:
            continue
        entry = world.records[n]
        dx = center_x + 4*((y-at[1]-x+at[0])*18-entry["x"])
        dy = center_y + 4*((x-at[0]+y-at[1])*9-entry["y"])
        if dx>=base.width or dy>=base.height or dx+entry["width"]<=0 or dy+entry["height"]<=0:
            continue
        image = world.image(n,4)[0]
        base.alpha_composite(image,(dx,dy))
        if found and (dx<left+sprite.width and dy<top+sprite.height and
                      dx+image.width>left and dy+image.height>top):
            front.paste(255,(dx-left,dy-top,dx-left+image.width,dy-top+image.height),image.getchannel("A"))
        if (x,y)==at and z==layer and sid==n:
            found = True
    if not found:
        raise ValueError(f"Missing MMAP {layer}/{sid} at {at}")
    alpha = sprite.getchannel("A")
    visible = ImageChops.subtract(alpha, ImageChops.multiply(alpha,front))
    fraction = float(np.asarray(visible).sum())/max(1,int(np.asarray(alpha).sum()))
    return fraction,base,visible


def atlas(resource,numbered,destination):
    world = World(numbered/"mmap",resource)
    layers = [layer_ids(np.asarray(words),i==0) for i,words in enumerate(world.raw)]
    destination.mkdir(parents=True,exist_ok=True)
    rows = []
    for layer,sid,points in candidates(layers,world.empty):
        best = None
        for point in points[:6]:
            fraction,image,mask = neighborhood(world,layer,sid,point)
            if best is None or fraction>best[0]:
                best = fraction,point,image,mask
            if fraction>=.97:
                break
        fraction,point,image,mask = best
        stem = f"{layer}-{sid}"
        sprite,ox,oy = world.image(sid,4)
        image.convert("RGB").resize((WIDTH*2,HEIGHT*2),Image.Resampling.LANCZOS).save(
            destination/f"{stem}.webp",quality=94,method=3)
        sprite.save(destination/f"id-{sid}.png",compress_level=2)
        mask.save(destination/f"{stem}.png",compress_level=2)
        rows.append(dict(layer=LAYERS[layer],id=sid,at=point,count=len(points),file=stem,
                         w=sprite.width//4,h=sprite.height//4,pivot=[ox,oy],visible=round(fraction,4)))
    write_json(destination/"atlas.json",rows)
    template = Path(__file__).with_name("world_atlas.html").read_text("utf-8")
    write_changed(destination/"index.html",template.replace("{{rows}}",json.dumps(rows)).encode())
    return dict(ids=len(set(r["id"] for r in rows)),cards=len(rows),
                layers={layer:sum(r["layer"]==layer for r in rows) for layer in LAYERS},
                placements=sum(r["count"] for r in rows),hidden=sum(r["visible"]==0 for r in rows))
