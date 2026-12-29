"""Assemble an MMAP viewport from the original three .002 layers and numbered PNGs.

The map files remain with the owner of the game. Requires Python 3.11+ and Pillow.
Coordinates are engine X,Y (row,column). Omit --player for the unobstructed map.
"""
from __future__ import annotations

import argparse
from functools import lru_cache
import json
from pathlib import Path
from struct import unpack

from PIL import Image

SIDE = 480
HERE = Path(__file__).resolve().parent


def depth_offset(width, height, y):
    """The original RLE pivot is 1-based. The numbered pivot is 0-based.

    Width and height must be the unscaled logical dimensions of the original.
    Use truncation toward zero for negative offsets, as in the native renderer.
    """
    return -((width+35)//36) - int((y+2-height)/9)


def layers(resource):
    def read(name):
        words = unpack(f"<{SIDE*SIDE}h",(Path(resource)/(name+".002")).read_bytes())
        return [words[n:n+SIDE] for n in range(0,len(words),SIDE)]
    return [read(name) for name in ("earth","surface","building")]


def sort_buildings(order):
    """Match quickSortB, including equal keys on overlapping mixed-size buildings."""
    def sort(lo,hi):
        if lo>=hi:
            return
        i,j = lo,hi
        pivot = order[(lo+hi)//2][0]
        while i<=j:
            while order[i][0]<pivot:
                i+=1
            while order[j][0]>pivot:
                j-=1
            if i<=j:
                order[i],order[j] = order[j],order[i]
                i+=1
                j-=1
        sort(lo,j)
        sort(i,hi)
    sort(0,len(order)-1)


def placements(raw,at,size,offset,player=None):
    """Yield (id, X, Y, layer) in draw order. The player replaces its anchor."""
    cx,cy = at
    radius = size[0]//72+3
    rows = size[1]//18+2
    # Sorting only the visible buildings can reverse overlapping sprites
    # with identical keys. Include the original wide camera's sort inputs.
    sort_radius = max(800, size[0])//72+3
    sort_rows = max(450, size[1])//18+2
    buildings = []
    for diagonal in range(-sort_rows,sort_rows+16):
        half = int(diagonal/2)
        for i in range(-sort_radius,sort_radius+1):
            visible = -rows<=diagonal<=rows+15 and abs(i)<=radius
            x,y = cx+i+half,cy-i+diagonal-half
            if not (0<=x<SIDE and 0<=y<SIDE):
                if visible:
                    yield 0,x,y,0
                continue
            if visible:
                yield int(raw[0][x][y])//2,x,y,0
                if raw[1][x][y]>0:
                    yield int(raw[1][x][y])//2,x,y,1
            sid = int(raw[2][x][y])//2
            actor = x==cx and y==cy and player is not None
            if actor:
                sid = player
            if sid<=0:
                continue
            bias = 0 if actor else offset(sid)
            if bias is not None:
                buildings.append(((x+y+bias)*1024+y,sid if visible else 0,x,y,3 if actor else 2))
    sort_buildings(buildings)
    for key,sid,x,y,layer in buildings:
        if sid:
            yield sid,x,y,layer


class World:
    """Read only the numbered base PNGs. No HD loader, effects or layout overrides."""
    def __init__(self,tiles,resource):
        self.tiles = Path(tiles)
        index = json.loads((self.tiles/"index.json").read_text("utf-8"))
        if index["bank"]!="world":
            raise ValueError("An MMAP index is required")
        self.empty = set(index.get("noPixels",()))
        self.sort_only = {int(k):v for k,v in index.get("sortOnly",{}).items()}
        if not self.sort_only.keys()<=self.empty:
            raise ValueError("Sort-only entries cannot have a visible sprite")
        self.records = {e["id"]:e for e in index["sprites"]}
        if len(self.records)!=len(index["sprites"]) or self.records.keys()&self.empty:
            raise ValueError("Duplicate or conflicting MMAP IDs")
        self.raw = layers(resource)
        self.scale = max((r["scale"] for r in self.records.values()),default=1)
        if self.scale not in (1,2,4,8):
            raise ValueError("Invalid scale in MMAP index")

    def offset(self,sid):
        if sid in self.empty:
            # An invisible 1x1 RLE still participates in the native quicksort.
            return self.sort_only.get(sid)
        return self.records[sid]["depthOffset"]

    @lru_cache(maxsize=2048)
    def image(self,sid,density):
        record = self.records[sid]
        if record["image"]!=f"{sid}.png":
            raise ValueError(f"Invalid image path for MMAP {sid}")
        with Image.open(self.tiles/record["image"]) as file:
            image = file.convert("RGBA")
        scale = record["scale"]
        if density!=scale:
            dims = tuple(d*density//scale for d in image.size)
            image = image.resize(dims,Image.Resampling.LANCZOS if density<scale else Image.Resampling.NEAREST)
        return image,record["x"],record["y"]

    def render(self,at,*,size=(800,450),density=2,player=None):
        cx,cy = at
        if not (0<=cx<SIDE and 0<=cy<SIDE and density in (1,2,4) and min(size)>0):
            raise ValueError("Invalid MMAP viewport")
        if player is not None and (player<=0 or player not in self.records):
            raise ValueError(f"Missing player picture {player}")
        # Filtering each transparent diamond separately creates a grid of
        # partially transparent seams. Composite the source pixels first.
        scale = max(density,self.scale)
        result = Image.new("RGBA",tuple(n*scale for n in size),"black")
        for sid,x,y,layer in placements(self.raw,at,size,self.offset,player):
            if sid in self.empty:
                continue
            image,ox,oy = self.image(sid,scale)
            dx = size[0]//2 + ((y-cy)-(x-cx))*18 - ox
            dy = size[1]//2 + ((x-cx)+(y-cy))*9 - oy
            if dx<size[0] and dy<size[1] and dx*scale+image.width>0 and dy*scale+image.height>0:
                result.alpha_composite(image,(dx*scale,dy*scale))
        if density<scale:
            return result.resize(tuple(n*density for n in size),Image.Resampling.LANCZOS)
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output",type=Path)
    parser.add_argument("--resource",required=True,type=Path)
    parser.add_argument("--tiles",type=Path,default=HERE/"mmap")
    parser.add_argument("--at",type=int,nargs=2,required=True,metavar=("X","Y"))
    parser.add_argument("--player",type=int,help="MMAP player picture, such as 2501")
    parser.add_argument("--density",type=int,choices=(1,2,4),default=2)
    views = {"wide": (800,450), "standard": (640,360), "close": (512,288)}
    parser.add_argument("--world-view", choices=views, default="wide")
    args = parser.parse_args()
    world = World(args.tiles,args.resource)
    world.render(tuple(args.at),size=views[args.world_view],density=args.density,player=args.player).save(args.output)


if __name__=="__main__":
    main()
