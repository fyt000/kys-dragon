"""Project painted materials through the original tile silhouettes and elevations."""
from __future__ import annotations

from functools import lru_cache

import numpy as np
from PIL import Image, ImageFilter

from .legacy import Sprite, drawable
from .terrain import rgba, sample, repeatable, soften


def swatches(path, size, inset=3):
    with Image.open(path) as src:
        pixels = np.asarray(src.convert("RGB"),np.float32)
    h,w = pixels.shape[:2]
    return [pixels[round(y*h/size)+inset:round((y+1)*h/size)-inset,
                   round(x*w/size)+inset:round((x+1)*w/size)-inset]
            for y in range(size) for x in range(size)]


@lru_cache(maxsize=512)
def coordinates(w,h,k):
    y,x = np.mgrid[:h*k,:w*k].astype(np.float32)
    return (x+.5)/k, (y+.5)/k


def smooth(values, size, blur=.55):
    f = Image.fromarray(np.clip(values,0,255).astype(np.uint8))
    if blur:
        f = f.filter(ImageFilter.GaussianBlur(blur))
    return np.asarray(f.resize(size,Image.Resampling.BICUBIC),np.float32)


def cutout(solid, size, threshold=.43, softness=.17):
    # Use the interpolated coverage isocontour so diagonal material cuts
    # have one physical pixel of antialiasing at the new density.
    f = soften(solid,size,.48)
    return np.clip((f-threshold)/softness+.5,0,1)


def tone(rgb,level):
    return np.clip(rgb*level[...,None],0,255)


def contour(original, k=4):
    """Original coverage, local luminance, and straightened HD contour."""
    img = np.array(original.image,dtype=np.float32)
    w,h = original.image.size
    dims = w*k,h*k
    solid = img[...,3]>0
    lum = img[...,:3] @ np.array([.27,.61,.12],np.float32)
    mask = cutout(solid,dims)
    norm = np.maximum(.04,soften(solid,dims,.55))
    light = smooth(lum,dims)/norm
    return mask,light,lum[solid]


def sample_clamped(texture,u,v):
    h,w = texture.shape[:2]
    return texture[np.clip(v*h,0,h-1).astype(int),np.clip(u*w,0,w-1).astype(int)]


def put(out, sid, original, image, folder, k=4):
    sp = Sprite(image, original.x, original.y, k)
    out.add("scene",sid,sp,folder=folder,match_battle=True)


def carpets(sid,x,y,cloth,brocade):
    # Each bit is an original hem facing -X, +Y, +X or -Y. At a corner,
    # fold the same border around the mitre at equal projected distance.
    if 306 <= sid <= 313 or 544 <= sid <= 551:
        turn = sid-306 if sid<400 else sid-544
    elif 579 <= sid <= 586:
        turn = (sid-580)%8
    else:
        turn = -1
    u,v = .5+y/18-x/36,.5+y/18+x/36
    material = sample( cloth, u, v )
    rgb = material.copy()
    if turn != -1:
        dist = np.array([u,1-v,1-u,v])
        along = np.array([v,u,1-v,1-u])
        arms = [(turn//2)%4] if turn%2 else [(turn//2)%4,(turn//2-1)%4]
        closest = np.full_like(x,1.)
        for arm in arms:
            d,t = dist[arm],along[arm]
            band = sample_clamped(brocade, t%1,.06+np.clip((d-.025)/.18,0.,1.)*.26)
            band = np.where(((d<.035)|(d>.195))[...,None],[219,159,66],band)
            band = np.where(((d<.008)|(d>.223))[...,None],[99,42,24],band)
            a = ((closest>d)&(d<.24))[...,None]
            rgb = np.where(a,band,rgb)
            closest = np.minimum(closest,d)
    return rgb


def slab_mask(solid, x, y, k):
    """Extrude only complete DOS diamonds with a uniform 1–4 pixel drop."""
    h,w = solid.shape
    if w not in (36,37) or not 19<=h<=22:
        return None
    # Column 37 duplicates the right tip. Allow one stray painted pixel
    # (snow on a flagstone), but keep cuts, half slabs and risers intact.
    inset = np.abs(np.minimum(np.arange(w),35)-17.5).astype(int)
    inset = (inset+1)//2
    row = np.arange(h)[:,None]
    expected = (row>=inset)&(row<h-inset)
    if np.count_nonzero(solid!=expected)>1:
        return None
    # Keep the top overlap at tile joins. The exposed lower edge ends
    # exactly at the projected foot, with one output pixel of coverage.
    side = np.abs(x)*.5
    inside = np.minimum(9.4+y-side, h-9-y-side)
    return np.clip(inside*k+.5,0,1)*(x<18)


class Ground:
    """Single-picture materials. All translations by one cell preserve phase."""
    def __init__(self,masters):
        self.floor = swatches(masters / "dragon-materials.png",4)
        self.rock = [repeatable(self.floor[i]) for i in (6,7,8,9)]
        self.fabric = repeatable(self.floor[4])
        with Image.open(masters / "courtyard-meadow.png") as src:
            grass = np.asarray(src.convert("RGB"),np.float32)
        self.grass = repeatable(grass[223:369,670:961]) * [.68,.67,.68] + [24,32,31]

    def paint(self,sid,sp,k=4):
        w,h = sp.image.size
        size = w*k,h*k
        xx,yy = coordinates(w,h,k)
        x,y = xx-18, yy-9
        u,v = .5+y/18-x/36,.5+y/18+x/36
        src = np.asarray(sp.image)
        mask,luma,lit = contour(sp,k)
        shade = np.clip(.55+.45*luma/max(1,np.median(lit)),.45,1.23)
        # Include both half-pixel tips of a full 2:1 top. A wall column or
        # stair retains the originally drawn cut instead of filling its holes.
        diamond = np.abs(x)*.5+np.abs(y)
        if (306 <= sid <= 313 or sid in (330,694) or 544 <= sid <= 551 or 579 <= sid <= 587):
            top = carpets(sid,x,y,self.fabric,self.floor[5])
            mask = np.maximum(mask,diamond<=9.4)
            rgb = np.where((diamond<=9.25)[...,None],top,top*.54)
        elif (479<=sid<=491 or 593<=sid<=608):
            # Treads and risers get different scale and value. Retain the
            # original projected step heights, including narrow half steps.
            slab = sample(self.floor[1],u*.75,v*.75)
            wall = sample(self.floor[11],(x+9)/36,(y-x*.5)/36)
            rgb = np.where((y>12+np.abs(x)*.4)[...,None],wall,slab)
            rgb = tone(rgb,np.clip((luma+12)/141,.20,1.26))
        elif sid in (497,662) or 636<=sid<=674:
            r,g,b,a = src.astype(np.float32).transpose(2,0,1)
            land = soften((g>r)&(a>0),size,.4)
            soil = sample(self.rock[1],u,v)*.66+np.array([39,39,40])
            herb = sample(self.grass,x/18,y/9)
            rgb = tone(soil*(1-land[...,None])+herb*land[...,None],shade)
            mask = np.maximum(mask,diamond<=9.4)
        elif 521<=sid<=530:
            r,g,b,a = src.astype(np.float32).transpose(2,0,1)
            land = soften((g>r)&(a>0),size,.42)
            rows = .73+.22*np.cos(np.pi*4*(u if sid%2 else v))
            dirt = tone(sample(self.rock[1],u,v),rows)
            rgb = dirt*(1-land[...,None])+sample(self.grass,x/18,y/9)*land[...,None]
            mask = np.maximum(mask,diamond<=9.4)
        elif 531<=sid<=543 or 675<=sid<=678 or 683<=sid<=686 or 690<=sid<=693:
            material = 0 if sid<600 else (2 if 683<=sid<=686 else 1)
            # The cave background is deliberately dark to separate its walls.
            base = sample(self.rock[material], u+(sid%4)*.236, v+(sid%3)*.19)
            rgb = tone(base,shade*(.88 if sid<600 else .67))
            if sid>=690:
                rgb = rgb*[.91,1.05,1.11]
            mask = np.maximum(mask,diamond<=9.4)
        else:
            wood = 576<=sid<=578 or 588<=sid<=590 or 621<=sid<=623
            if wood:
                a,b = (v,u) if 588<=sid<=590 else (u,v)
                timber = self.floor[3 if sid>=621 else 2]
                rgb = sample_clamped(timber, .08+.84*(a%1),.006+.989*((b%1)/2))
                rgb = rgb * ([.88,.84,.8] if sid>=621 else [.74,.80,.88])
            elif 572<=sid<=575:
                rgb = sample(self.floor[15],u,v)*.81
            elif sid in (624,625,626):
                rgb = sample(self.floor[9],u,v)
            elif 569<=sid<=571:
                rgb = sample(self.floor[0],(u%1)*.5,(v%1)*.5)*[.85,.67,.64]
            else:
                # Register corners of flagstones to the top diamond.
                stone = self.floor[1 if sid in (515,516,517) else 0]
                rgb = sample_clamped(stone,(u%1)*.5,(v%1)*.5)
                rgb = rgb*[.86,.88,.92]
            if 679<=sid<=682:
                white = soften((src[...,:3].min(axis=2)>163)&(src[...,3]>0),size,.5)
                rgb = rgb*(1-white[...,None])+[226,231,237]*white[...,None]
            elif 695<=sid<=698:
                rgb = tone(rgb,np.clip(luma/110,.28,1.27))
            slab = slab_mask(src[...,3]>0,x,y,k)
            if slab is not None:
                mask = slab
            elif h<=24:
                mask = np.maximum(mask,diamond<=9.4)
            fascia = np.where(x>0,.68,.76) if slab is not None else np.where(x>0,.53,.67)
            rgb = tone(rgb,np.where(diamond<=9.25,.97,fascia))
        return rgba(rgb,mask*255)


def bake_ground(data,out,masters):
    ground = Ground(masters)
    for sid in range(699):
        if sid in out.entries["scene"] or not drawable(data.raw("scene",sid)) or sid in (493,494,495):
            continue
        original = data.sprite("scene",sid)
        if sid == 0:
            # This is the pure black ceiling used by the legacy 1941 marker.
            x,y = coordinates(*original.image.size,4)
            art = rgba(np.zeros((*x.shape,3)),(np.abs(x-18)+2*np.abs(y-9)<=18.8)*255)
        else:
            art = ground.paint(sid,original)
        put(out,sid,original,art,"paving")
