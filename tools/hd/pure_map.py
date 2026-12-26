"""Assemble a KYS scene using ONLY its original placements and numbered PNGs.

Requires Python 3.11+ and Pillow. No game executable or project imports.
Run the extracted example with: python pure_map.py village.png
For a local map: python pure_map.py out.png --map save/allsin.grp --scene 70 --tiles smp
"""
import argparse
from collections import defaultdict
import json
from functools import lru_cache
from pathlib import Path
from struct import unpack_from
from PIL import Image

HERE = Path(__file__).resolve().parent
SIDE = 64
CELLS = SIDE * SIDE
STRIDE = 6 * CELLS * 2


def static_tiles(path, scene=70, *, layered=False, mark_raised=False):
    """Return (picture ID, cell X, cell Y, elevation) in original draw order."""
    path = Path(path)
    if path.suffix.lower() == ".json":
        for placement in json.loads(path.read_text("utf-8"))["tiles"]:
            yield placement if layered else placement[:4]
        return
    with path.open("rb") as data:
        data.seek(scene * STRIDE)
        record = data.read(STRIDE)
    if len(record) != STRIDE:
        raise ValueError(f"No complete scene {scene} in {path}")
    ground, walls, props, _, base_z, prop_z = (
        unpack_from(f"<{CELLS}h", record, i*2*CELLS) for i in range(6))
    # Packed map words are twice the picture ID. Layer 3 contains event
    # references. Do not interpret those references as static pictures.
    def cell(sid,i,j,z,layer):
        return (sid,i,j,z,layer) if layered else (sid,i,j,z)
    for n, word in enumerate(ground):
        if word > 1 and base_z[n] <= 0:
            yield cell(word//2, n//SIDE, n%SIDE, 0, 0)

    # This is the same diagonal traversal used by Dragon, including ties.
    cells = [(i,j) for i in range(SIDE) for j in range(SIDE)]
    for i,j in sorted(cells, key=lambda p: (min(p), max(p), p[1])):
        n = i*SIDE+j
        if ground[n] >= 0 and base_z[n] > 0:
            # Raised ground still draws at its original Y in the late pass.
            # A negative layer marks it ineligible for connected variants.
            yield cell(ground[n]//2, i, j, 0, -1 if mark_raised else 0)
        if walls[n] > 1:
            yield cell(walls[n]//2, i, j, base_z[n], 1)
        if props[n] > 1:
            yield cell(props[n]//2, i, j, prop_z[n], 2)


def choices(placements, sheets, pad=0):
    """Choose at most one image for each existing (cell, layer) placement."""
    cells = {(i,j,layer):sid for sid,i,j,z,layer in placements if layer in (0,1) and not z}
    origins = defaultdict(list)
    for (i,j,layer),sid in cells.items():
        origins[sid,layer].append((i,j))
    def agrees(i,j,region):
        l,t = i+region.get("dx",0),j+region.get("dy",0)
        layer = region.get("layer",0)
        return all(cells.get((x,y,layer))==region["id"] for x in range(l,l+region.get("w",1))
                   for y in range(t,t+region.get("h",1)))
    result = {}
    for sheet in sheets:
        layer = sheet.get("layer",0)
        for case in sheet["rules"]:
            first = case["match"][0]
            for cx,cy in origins[first["id"],first.get("layer",0)]:
                i,j = cx-first.get("dx",0),cy-first.get("dy",0)
                if not (0 <= i < SIDE and 0 <= j < SIDE):
                    continue
                if not all(agrees(i,j,r) for r in case["match"]):
                    continue
                for u in range(case.get("w",1)):
                    for v in range(case.get("h",1)):
                        x,y = i+case.get("dx",0)+u,j+case.get("dy",0)+v
                        if not -pad <= x < SIDE+pad or not -pad <= y < SIDE+pad:
                            continue
                        a,b = min(SIDE-1,max(x,0)),min(SIDE-1,max(y,0))
                        if layer and (a,b)!=(x,y):
                            continue
                        if cells.get((a,b,layer)) != sheet["id"]:
                            continue
                        col = case.get("col",0) + (x if case.get("phaseX") else u)
                        row = case.get("row",0) + (y if case.get("phaseY") else v)
                        result[x,y,layer] = sheet, col%sheet["cols"], row%sheet["rows"]
    return result


def render(placements, tiles, *, at=(31,9), size=(800,450), density=4, whole=False,
           connected=False, extend=False):
    """Select one image per placement, then draw in original map order."""
    tiles = Path(tiles)
    metadata = json.loads((tiles / "index.json").read_text("utf-8"))
    entries = {r["id"]: r for r in metadata["sprites"]}
    placements = [tuple(p) if len(p)==5 else (*p,None) for p in placements]
    if (connected or extend) and any(p[4] is None for p in placements):
        raise ValueError("Connected tiles require a layered map or allsin.grp")
    empty = set(metadata.get("noPixels",())) - entries.keys()
    offsets = {int(k):v for k,v in metadata.get("sceneProjection",{}).items()}
    placements = [(offsets[sid]["id"],i,j,z+offsets[sid]["lift"],layer) if sid in offsets
                  else (sid,i,j,z,layer) for sid,i,j,z,layer in placements if sid not in empty]
    ids = {p[0] for p in placements}
    if not ids or min(size) <= 0:
        raise ValueError("A map needs a positive canvas and at least one placement")
    missing = sorted(ids - entries.keys())
    if missing:
        raise ValueError(f"Missing base pictures in {tiles}: {missing}")
    k = max(entries[i]["scale"] for i in ids)
    if connected:
        if not metadata.get("tilesets") and not any("grid" in e for e in entries.values()):
            raise ValueError("This is a baseline pack. Omit --connected or select a Dragon pack.")
        k = max([k] + [obj["art"]["scale"] for obj in metadata.get("tilesets",())])
    if k not in (1,2,4,8) or density not in (1,2,4,8):
        raise ValueError("Expected integer sprite scales 1, 2, 4 or 8")

    @lru_cache(maxsize=96)
    def page(name):
        path = (tiles / name).resolve()
        if not path.is_relative_to(tiles.resolve()) or path.suffix != ".png":
            raise ValueError(f"Invalid PNG path {name}")
        with Image.open(path) as src:
            return src.convert("RGBA")

    @lru_cache(maxsize=512)
    def image(name, scale, cols, rows, i, j):
        im = page(name)
        if cols>1 or rows>1:
            w,h = im.width//cols, im.height//rows
            im = im.crop((i*w,j*h,(i+1)*w,(j+1)*h))
        if scale != k:
            im = im.resize(tuple(v*k//scale for v in im.size),
                           Image.Resampling.NEAREST if scale==1 else Image.Resampling.BICUBIC)
        return im

    def xy(i,j):
        return 18*(j-i), 9*(i+j)

    pad = 26 if extend and not whole else 0
    patches = choices(placements,metadata.get("tilesets",()),pad) if connected else {}
    if pad:
        ground = {(x,y):sid for sid,x,y,_,layer in placements if layer==0}
        apron = []
        for x in range(-pad,SIDE+pad):
            for y in range(-pad,SIDE+pad):
                if 0 <= x < SIDE and 0 <= y < SIDE:
                    continue
                sid = ground.get((min(SIDE-1,max(x,0)),min(SIDE-1,max(y,0))))
                if sid is not None:
                    apron.append((sid,x,y,0,0))
        placements = apron + placements
    draws = []
    for sid,i,j,z,layer in placements:
        e = entries[sid]
        col,row,cols,rows = 0,0,1,1
        name = f"{sid}.png"
        if (i,j,layer) in patches:
            sheet,col,row = patches[i,j,layer]
            e,cols,rows = sheet["art"],sheet["cols"],sheet["rows"]
            name = e["image"]
        elif connected and "grid" in e:
            cols = rows = e["period"]
            col,row = i%cols,j%rows
            name = e["grid"]
        x,y = xy(i,j)
        key = (name,e["scale"],cols,rows,col,row)
        draws.append((key, x-e["x"], y-e["y"]-z))
    if whole:
        x0 = min(x for _,x,_ in draws)
        y0 = min(y for _,_,y in draws)
        w = max(x + image(*key).width//k for key,x,_ in draws) - x0
        h = max(y + image(*key).height//k for key,_,y in draws) - y0
    else:
        w,h = size
        x,y = xy(*at)
        x0,y0 = x-w//2, y-h//2
    canvas = Image.new("RGBA",(w*k,h*k))
    for key,x,y in draws:
        left, top = (x-x0)*k, (y-y0)*k
        if left >= canvas.width or top >= canvas.height:
            continue
        im = image(*key)
        if left < canvas.width and top < canvas.height and left+im.width > 0 and top+im.height > 0:
            canvas.alpha_composite(im,(left,top))
    if density != k:
        canvas = canvas.resize((w*density,h*density), Image.Resampling.LANCZOS)
    page.cache_clear()
    image.cache_clear()
    return canvas


def example():
    """A new bent pond, using two original picture numbers and no local map."""
    for i in range(SIDE):
        for j in range(SIDE):
            wet = (27 <= i < 36 and 29 <= j < 35) or (24 <= i < 29 and 29 <= j < 32)
            yield (179 if wet else 36, i, j, 0, 0)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("destination",type=Path)
    source = p.add_mutually_exclusive_group()
    source.add_argument("--map",type=Path,default=HERE/"village.json",help="allsin.grp or a static layout JSON")
    source.add_argument("--example",action="store_true",help="create a new pond from IDs 36 and 179")
    p.add_argument("--scene",type=int,default=70)
    p.add_argument("--tiles",type=Path,default=HERE/"smp")
    p.add_argument("--at",type=int,nargs=2,metavar=("X","Y"))
    p.add_argument("--size",type=int,nargs=2,default=(800,450),metavar=("W","H"))
    p.add_argument("--scale",type=int,choices=(1,2,4),default=4)
    p.add_argument("--whole",action="store_true",help="fit the complete scene, including the map edges")
    p.add_argument("--connected",action="store_true",help="pick a variant for each ID from neighboring map cells")
    p.add_argument("--extend",action="store_true",help="repeat boundary terrain beyond the map in a camera view")
    opts = p.parse_args()
    if not opts.example and not opts.map.is_file():
        p.error("Provide --map with an allsin.grp or static layout file, or try --example")
    draws = list(example() if opts.example else static_tiles(opts.map,opts.scene,layered=True,mark_raised=opts.connected))
    at = opts.at or ((30,32) if opts.example else (31,9))
    canvas = render(draws,opts.tiles,at=at,size=opts.size,density=opts.scale,whole=opts.whole,
                    connected=opts.connected,extend=opts.extend)
    opts.destination.parent.mkdir(parents=True,exist_ok=True)
    canvas.save(opts.destination,compress_level=4)
    print(f"{len(draws)} placements, {len({r[0] for r in draws})} IDs, {canvas.width} x {canvas.height}")


if __name__ == "__main__":
    main()
