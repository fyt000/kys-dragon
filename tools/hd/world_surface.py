"""Portable MMAP overlays traced in the original isometric coordinate system."""
from __future__ import annotations

import numpy as np
from PIL import Image, ImageDraw

from .overworld import indices, paintings, registered, soft_contact
from .terrain import fine_grain, quadrants, repeatable, rgba, sample, soften, water_swatch

ROADS = (*range(734,801),*range(900,908))
STONES = {
    "gravel": list(range(801,817)),
    "basalt": list(range(817,833)),
    "breccia": [*range(833,839),*range(846,851),*range(895,900)],
    "riptide": list(range(873,889)),
    "tidal": [*range(889,895),None,None,None],
}


def coordinates(src):
    w,h = (n*4 for n in src.image.size)
    y,x = np.indices((h,w),np.float32)
    return (w,h),(x+.5)/4-src.x-1,(y+.5)/4-src.y+7


def smooth_values(p,values,dims,blur):
    visible = p<256
    coverage = soften(visible,dims,blur)
    weight = soften(values*visible,dims,blur)
    return weight/np.maximum(coverage,.02)


def road(src,p,grain):
    """Path material and boundary. Both axes repeat at the next (±18,9) tile."""
    dims,x,y = coordinates(src)
    dust = sample(grain,x/36+y/18,y/18-x/36)
    solid = p<256
    edge = soften(solid,dims,.55)
    # Retain covered endpoints on narrow bends. Soft edges are confined to
    # the original canvas, so the adjacent earth diamond can still cover it.
    mask = np.clip((edge-.19)*1.81,0,1)
    shade = smooth_values(p,((203-p)/12).clip(0,1),dims,.45)
    color = [49,29,18]+shade[:,:,None]*[143,120,79]
    color += dust*.95
    color *= (.88+.12*edge)[:,:,None]
    return rgba(color,mask*255)


def ripples(src,p):
    dims,x,y = coordinates(src)
    # In the original the four ridgeline colors surround empty pixels
    # showing the base sand. Keep those gaps. Never stamp a new diamond.
    lit = np.where(p==189,1,np.where(p==190,.58,0))
    dim = np.where(p==193,1,np.where(p==192,.60,0))
    ridge = soften(lit,dims,.35)-soften(dim,dims,.35)
    # Grain travels along the ridge direction. Keep the relief subtle on
    # large stretches of the same repeated MMAP picture (especially 701).
    along = np.sin(2*np.pi*(x/18+y/9)+.11*np.sin(2*np.pi*y/9))
    light = ridge*(.89+.11*along)
    color = np.where(light[:,:,None]>0,[254,230,173],[127,78,40])
    return rgba(color,abs(light)*60)


def tracks(src,p):
    dims,_,_ = coordinates(src)
    # Snow fields are continuous underneath these very small footprints.
    deep = (p>=102)&(p<256)
    rim = (p==100)|(p==101)
    shade = soften(deep,dims,.45)
    edge = soften(rim,dims,.36)
    color = np.where((shade>edge*.44)[:,:,None],[72,84,110],[252,254,255])
    return rgba(color,shade*145+edge*90)


def wildflowers(data,p):
    """Each original petal color and pair of leaf pixels stays in its place."""
    art = Image.new("RGBA",(p.shape[1]*8,p.shape[0]*8))
    pen = ImageDraw.Draw(art)
    for row,col in np.argwhere((p>=55)&(p<=58)):
        x,y = int(col)*8+4,int(row)*8+4
        if p[row,col]==58:
            pen.ellipse((x-4,y-2,x+5,y+3),fill=(25,39,12,150))
            pen.line((x+1,y+2,x-3,y-6),fill=(41,69,22,240),width=3)
        else:
            pen.ellipse((x-5,y-2,x+1,y+3),fill=(87,117,39,235))
            pen.ellipse((x-1,y-3,x+5,y+1),fill=(123,152,53,235))
    for row,col in np.argwhere((p<256)&((p<55)|(p>58))):
        x,y = int(col)*8+4,int(row)*8+4
        rgb = data.palette[p[row,col],:3].astype(int)
        pen.ellipse((x-4,y-3,x+4,y+4),fill=tuple((rgb*.53).astype(int))+(212,))
        for dx,dy in ((-2,0),(0,-2),(2,0),(0,1)):
            color = tuple((rgb*.84+[42,39,37]).astype(int))
            pen.ellipse((x+dx-2,y+dy-2,x+dx+1,y+dy+1),fill=color+(236,))
        pen.ellipse((x-1,y-2,x+1,y),fill=(255,211,115,245))
    return art.resize(tuple(d//2 for d in art.size),Image.Resampling.LANCZOS)


def bridge(src,p,sid,grain):
    dims,x,y = coordinates(src)
    cover = soften(p<256,dims,.3)
    alpha = 255*np.clip((cover-.13)/.48,0,1)
    if sid>=863:
        # The two families of wooden bridges run on opposite diagonals.
        sign = 1 if sid<=867 else -1
        u,v = y+sign*x*.5,y-sign*x*.5
        phase = (u+1.75)%4.5
        grainline = sample(grain,v/18,u/4.5)
        tone = smooth_values(p,((144-p)/8).clip(0,1),dims,.33)
        rgb = [51,24,13]+tone[:,:,None]*[149,96,51]+grainline*.7
        bevel = 1-.42*(phase<.39)+.16*((phase>=.39)&(phase<.72))
        return rgba(rgb*bevel[:,:,None],alpha)
    tone = smooth_values(p,((114-p)/14).clip(0,1),dims,.33)
    stone = [36,34,34]+tone[:,:,None]*[165,161,154]+sample(grain,y/18-x/36,y/18+x/36)
    return rgba(stone,alpha)


def rocks(src,sid,p,art,ocean):
    dims,x,y = coordinates(src)
    if sid>=895:
        # Only the ink, crevices and broken rims belong to the overlay.
        # Fade into the ambient material, even on a different sand ID.
        piece = art.resize(dims,Image.Resampling.LANCZOS)
        a = np.array(piece)
        dark = np.clip((190-a[:,:,0].astype(float))/85,0,1)
        distance = 18-np.abs(x)*.5-np.abs(y+9)
        feather = np.clip((distance-1.85)/4,0,1)
        a[:,:,3] = np.uint8(a[:,:,3]*(.19+.81*dark)*feather)
        return Image.fromarray(a)
    if sid>=873:
        wake = ((p>=61)&(p<=75))|((p>=221)&(p<=230))
        rock = (p<256)&~wake
        # Some shore cells have grass, soil or even a blank earth ID
        # underneath. The original blue runs must cover all of these.
        # Continue MMAP 261 in the same texture coordinates as its neighbors.
        base = sample(ocean,x/18,y/9)
        water = (base*.805+[ -7,8,5]).clip(0,255)
        diamond = np.abs(x)*.5+np.abs(y)<=9.45
        shape = np.maximum(soften(p<256,dims,.4),diamond)
        tile = rgba(water,255*np.clip((shape-.14)*1.6,0,1))
        foam = np.where((p>=221)&(p<=230),.85,np.where(wake,(71-p).clip(0,6)/6,0))
        foam = soften(foam,dims,.42)
        tile.alpha_composite(rgba([104,168,183]+foam[:,:,None]*[124,80,68],foam*222))
    else:
        # The dry rocks include shadows in three different substrate ramps.
        shade = (p>=180)&(p<=187)
        if sid in (804,805,811,820,826,827,830,835):
            shade |= (p>=192)&(p<=200)
        elif sid in (802,803,809,812,814,816,817,821,822,833):
            shade |= (p>=199)&(p<=203)
        rock = (p<256)&~shade
        tile = Image.new("RGBA",dims,(31,20,13))
        tile.putalpha(Image.fromarray(np.uint8(soft_contact(shade,.75)*128)))
    l,t,r,b = Image.fromarray(rock).getbbox()
    tile.alpha_composite(art.resize(((r-l)*4,(b-t)*4),Image.Resampling.LANCZOS),(4*l,4*t))
    return tile


def bake_world_surface(data,out,masters):
    sand = quadrants(masters/"land-materials.png")[0]
    texture = repeatable(fine_grain(sand[70:178,84:300],4,1))
    grain = texture-texture.mean(axis=(0,1))
    ocean = water_swatch(masters)
    stones = dict(paintings(masters,STONES))
    for sid in range(701,910):
        src = data.sprite("world",sid)
        p = indices(data,sid)
        if sid<=731:
            result = ripples(src,p)
        elif sid in (732,733,908,909):
            result = tracks(src,p)
        elif sid in ROADS:
            result = road(src,p,grain)
        elif 839<=sid<=845:
            result = wildflowers(data,p)
        elif 851<=sid<=872:
            result = bridge(src,p,sid,grain)
        else:
            result = rocks(src,sid,p,stones[sid],ocean)
        registered(data,out,sid,result,"surface")
