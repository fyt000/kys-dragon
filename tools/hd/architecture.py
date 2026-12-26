"""Material projection for legacy walls, gates, rails and cavern assemblies.

All surface fitting happens at bake time. A wall can still be drawn by ID at
any grid point, even if the neighboring cell is empty or changes in a script.
"""
from __future__ import annotations

import numpy as np
from PIL import Image

from .legacy import drawable
from .surfaces import (contour, coordinates, cutout, put, sample_clamped, smooth,
                       swatches, tone)
from .terrain import repeatable, rgba, sample, soften

WALL_RANGES = ((701,1139), (1410,1436), (1505,1619), (1816,1849), (1942,2027),
               (2030,2031), (2116,2169), (2204,2219), (2237,2285),
               (2293,2307), (2351,2364))
CAVES = ((1623,1736,0), (1862,1941,1), (2028,2029,1), (2032,2033,1),
         (2036,2115,2), (2230,2230,1), (2371,2372,2), (2377,2378,0))
WINDOW = {706,825,826,830,831,832,833,834,835,936,937,938,962,963,964,965,
          966,967,968,969,970,971,1004,1005,1011,1012,1013,1014,1015,1016,
          1017,1018,1084,1085,1086,1112}
WOOD_WINDOW = {849,850,893,894,905,906,912,913,943,951,952,1102,1103,1127,
               1570,1571,1585,1586,1607}
WRITING = {896,897,898,899,900,901,908,915,2237,2240,*range(2351,2365)}


def mix(a,b,weight):
    t = np.clip(weight,0,1)[...,None]
    return a*(1-t)+b*t


def smooth_columns(values, width=2):
    a = np.pad(values,width,mode="edge")
    return np.convolve(a, np.ones(2*width+1)/(2*width+1),mode="valid")


def edges(solid,x):
    """Fit slopes to exposed runs, keeping short branches at a junction."""
    h,w = solid.shape
    keep = solid.any(axis=0)
    if not np.any(keep):
        keep = np.ones(w,bool)
    i = np.arange(w)+.5
    def fill(line):
        line = np.interp(i,i[keep],line[keep])
        return np.interp(x,i,smooth_columns(line,1))
    top = fill(solid.argmax(axis=0))
    foot = fill(h-solid[::-1].argmax(axis=0))
    if w < 2:
        normal = np.zeros_like(x)
    else:
        # A flat corner, a plane advancing right and one advancing left share
        # one set of parameters. Ignore short vertical steps at a jamb.
        normal = (np.gradient(foot,axis=1)+np.gradient(top,axis=1))*x.shape[1]/w
        normal = np.clip(normal,-1,1)
    return top,foot,normal



def wall_line(solid):
    """Find the dominant ±1:2 face, excluding cap overhangs and the return at either end."""
    h,w=solid.shape
    if w<14 or h<31:
        return None
    top=solid.argmax(axis=0)
    foot=h-solid[::-1].argmax(axis=0)
    body=solid.any(axis=0) & ((foot-top)>.59*h)
    if body.sum()<12:
        return None
    x=np.arange(w)[body]+.5
    # Score each of the two possible planes against the original contour.
    # A corner has two short runs. Leave short faces on the junction path.
    best=None
    for slope in (-.5,.5):
        starts,ends=top[body]-slope*x,foot[body]-slope*x
        a,b=np.median(starts),np.median(ends)
        score=(np.abs(starts-a)<.9).sum()+(np.abs(ends-b)<1.1).sum()
        if score>=max(23,len(x)*1.16) and (best is None or score>best[0]):
            best=score,float(slope),round(a*2)/2,round(b*2)/2
    return best and best[1:]

def family(sid):
    if sid<=740:
        return "lattice" if sid<=721 else "joinery"
    if 792<=sid<=806 or 1518<=sid<=1525:
        return "stakes"
    if 808<=sid<=835 or 893<=sid<=901 or 1595<=sid<=1607:
        return "terracotta"
    if 836<=sid<=850 or sid in (889,890,1038):
        return "chalk"
    if 885<=sid<=888:
        return "eaves"
    if sid in (905,906,907,912,913,914,951,952,1127) or 922<=sid<=971 or 990<=sid<=1018:
        return "brick"
    if 974<=sid<=989:
        return "column"
    if 1021<=sid<=1027 or 2241<=sid<=2254:
        return "vermilion"
    if 1049<=sid<=1051 or 2030<=sid<=2031:
        return "bars"
    if 1071<=sid<=1112:
        return "lime"
    if 1410<=sid<=1428 or 2293<=sid<=2295:
        return "marble"
    if 1429<=sid<=1436 or 2148<=sid<=2169 or sid in (2298,2307):
        return "rail"
    if 1505<=sid<=1556:
        return "boards"
    if 1557<=sid<=1586:
        return "foundation"
    if 1816<=sid<=1849:
        return "iron"
    if 1942<=sid<=1961:
        return "ochre"
    if 1963<=sid<=2027:
        return "canvas"
    if 2116<=sid<=2144 or 2255<=sid<=2279:
        return "ruin"
    if 2204<=sid<=2219 or 2351<=sid<=2364:
        return "tomb"
    if sid in (2237,2240):
        return "sign"
    return "joinery"


class Elevations:
    def __init__(self,masters):
        self.faces = swatches(masters / "dragon-walls.png",4)
        self.crags = swatches(masters / "dragon-caverns.png",2)
        self.materials = swatches(masters / "dragon-materials.png",4)
        self.cave = [repeatable(a) for a in self.crags[:3]]
        self.rubble = repeatable(self.materials[9])
        self.snow = np.array([218,228,235],np.float32)
        self.stone = repeatable(self.materials[8])
        self.wood = repeatable(self.materials[14])

    def cavern(self,sp,kind,k=4):
        # The void is intentional. Intrusions from a new material into the
        # black ceiling are particularly visible on long narrow corridors.
        w,h = sp.image.size
        alpha,light,values = contour(sp,k)
        x,y = coordinates(w,h,k)
        xx,yy = x-sp.x-.5, y-sp.y-.5
        if max(values)<17:
            return rgba(np.zeros((*alpha.shape,3)),alpha*255)
        ice = kind==1
        floor = sample(self.rubble,xx/18,yy/9)*(.36 if ice else .45)
        floor *= [1.,1.,1.] if ice else [1.22,.78,.55]
        # Take one facet out of the panorama. Projecting the entire panorama
        # into an 18-unit seam produces artificial stripes in long corridors.
        facet = ((int(sp.x)*13 + int(sp.y)*3 + w*7 + h) % 11)/11
        tex = sample(self.cave[kind],xx/93 + facet + yy/340,yy/69 + facet*.48)
        mineral = sample(self.stone,xx/36,yy/33)
        tex = .81*tex+.19*mineral
        if ice:
            tex = tex*[.70,.76,.79]+[4,5,6]
        # The original painting carries key relief, dark crevices and the
        # tapered feet of the rocks. The high frequencies are the new crag.
        rgb = tone(tex,np.clip(.44+light/(175 if ice else 145),.26,1.28))
        ridge = np.clip((yy+14)/12,0.,1.)
        rgb = mix(rgb,floor,ridge*np.clip(2.0-light/42,.0,1.))
        shadow = np.clip((light-1)/19,0,1)
        return rgba(tone(rgb,shadow),alpha*255)

    def wall(self,sid,sp,k=4):
        w,h = sp.image.size
        size = w*k,h*k
        raw = np.asarray(sp.image,dtype=np.float32)
        r,g,b,alpha = raw.transpose(2,0,1)
        solid = alpha>0
        snow = (r>=182)&(g>=182)&(b>=182)&(np.abs(b-r)<12)&solid
        snowy = (1572<=sid<=1619 or 1942<=sid<=1952 or 1998<=sid<=2027 or sid in (1960,2307))
        shape = solid & ~snow if snowy else solid
        mask,light,lit = contour(sp,k)
        xx,yy = coordinates(w,h,k)
        face = family(sid)
        line = wall_line(shape) if face in ("terracotta","chalk","brick","lime","foundation",
                                           "lattice","boards","stakes","eaves","ochre") else None
        if line is None:
            top,end,normal = edges(shape,xx)
        else:
            slope,start,stop = line
            top,end = start+slope*xx,stop+slope*xx
            normal = np.full_like(top,2*slope)
        x = xx-sp.x-.5
        y = yy-sp.y-.5
        span = np.maximum(1.,end-top)
        # Use a single unbroken vertical axis per wall run. At junctions
        # use the fitted local plane. One step along a face is (18, +/-9).
        u = (x+9)/18
        depth = yy-top
        v = np.clip(depth/span,0,1)
        foot = end-yy
        row = np.clip(.9+.14*normal,.67,1.1)
        relief = np.clip(.75+.25*light/max(30,np.median(lit)),.54,1.25)

        if line:
            # The upper and lower bevels of overlapping pieces are on a
            # different plane. Keep them from imprinting ribs on straight runs.
            relief = .98 + .07*(relief-.96)
        def plane(index,repeat=.3333,begin=0.,tv=None):
            return sample_clamped(self.faces[index],begin+repeat*(u%1),v if tv is None else tv)
        def color(condition,radius=.34):
            return soften(solid & condition,size,radius)
        def high(index):
            return sample_clamped(self.faces[index],xx/w,v)
        def ink():
            # Restore the original sign strokes from their palette mask.
            return np.stack([smooth(a,size,.24) for a in (r,g,b)],axis=2)
        def pillar(to):
            # Front elevation is a strip of eight round columns.
            return sample_clamped(self.crags[3],.125+to*.125,v)
        hardwood = sample(self.wood,u,v)
        granite = sample(self.rubble,u,v)*[1.01,1.03,1.08]
        if face=="lattice":
            rgb = plane(0,.302,.016)
        elif face=="stakes":
            rgb = plane(1,.28)
            rgb = mix(rgb,np.array([224,168,79]),color((r>149)&(g>78)&(b<90))*.6)
        elif face=="terracotta":
            rgb = plane(2,.323,.015)*[.92,.82,.74]
            if sid<824:
                rgb = mix(rgb,granite*.66,np.clip(foot-1,0,1)*np.clip(10-foot,0,1)*.58)
        elif face in ("chalk","lime","foundation","eaves","brick"):
            if face=="foundation":
                rgb = plane(3,.33,.33)
                rgb = mix(rgb,plane(2,.323,.015,np.clip(.38+v*.45,0,1)),np.clip((v-.735)*60,0,1))
            elif face=="chalk":
                rgb = plane(3,.33,.25)
            elif face=="eaves":
                rgb = plane(5,.33,.12)
            elif face=="brick":
                roof = 990<=sid<=1018
                rgb = plane(7 if roof else 6,.32,.051)
            else:
                rgb = plane(9 if sid>=1092 else 3,.33,.29)*[.84,.79,.76]
            if face=="eaves" or 990<=sid<=1018:
                tiles = color((g>b+6)&(r>b+2))
                rgb = mix(rgb,plane(7,.31,.03,np.minimum(.174,v)),tiles)
        elif face=="vermilion":
            panel = high(14)
            rgb = mix(panel,hardwood*.9,color((r<90)&(g<28)))
            rgb = mix(rgb,[224,167,52],color((g>68)&(r>128)&(b<75))*.72)
        elif face=="joinery":
            rgb = plane(13 if 1133<=sid<=1139 else 12,.50)
            if sid<=740 or sid in (950,1126):
                rgb = mix(rgb,hardwood,.44+np.zeros_like(x))
            if sid in (908,915):
                rgb = hardwood*.81
            post = (r>g*2.8)&(r>b*3.)&(g<33)&(r>60)
            if post.any() and sid in (911,1614,1616,1618,1619,2281,2282,2284,2285):
                rgb = mix(rgb,pillar((x/10)%1),color(post))
        elif face=="column":
            rgb = pillar(xx/w)
            cap = color((r<111)&(g<35))
            rgb = mix(rgb,hardwood*[.77,.34,.28],cap*.83)
            rgb = mix(rgb,granite*1.2,color((b>52)&(g>60)&(r>60)))
            row = 1.
        elif face=="boards":
            rgb = sample(self.materials[2 if sid<=1515 or sid>=1554 else 3],v,(u%1)*.368)
            rgb = mix(rgb,hardwood,color((g<50)&(r<105))*.70)
        elif face in ("rail","marble"):
            rgb = plane(10,.29) if face=="marble" else hardwood
            rgb = mix(rgb,plane(3,.29),color((g-b<16)&(r-b<20)&(b>65))*.58)
            rgb = tone(rgb,np.clip((light+60)/(185 if face=="marble" else 112),.32,1.54))
        elif face in ("iron","bars"):
            # Thin bars and their transparent spaces are part of the sprite.
            mask = cutout(solid,size,.34,.22)
            rgb = granite*.15 + (light*.79)[...,None]*[.92,.99,1.12]
            rgb = mix(rgb,hardwood,color((r>g+24)&(r>60)))
            rgb = mix(rgb,[209,185,150],color((r>128)&(r>g+10))*.9)
        elif face=="ochre":
            rgb = plane(10,.29)*[1.17,.86,.56]
            if h<38:
                rgb = sample(self.rubble,x/18,y/9)*[1.16,.88,.79]
                rgb = mix(rgb,hardwood,color((r>b+67)&(g>b+30)))
        elif face=="canvas":
            cloth = sample(self.materials[4],u,v)
            folds = 1.02+.04*np.cos(11*u)+.03*np.cos(8*u)
            rgb = tone(cloth*[1.09,1.32,1.12]+[11,21,0],folds)
            gold = sample_clamped(self.materials[5],u%1,.12+np.clip(foot/10,0,1)*.33)
            rgb = mix(rgb,gold,(foot<11)*np.clip((v-.67)*6,0,1))
            rgb = mix(rgb,hardwood,color((g<35)&(r<96)))
            if sid in (1991,1992,1993,1994,2023,2024):
                rgb = mix(rgb,plane(12,.5),color((np.abs(r-g)<35)&(b>14)))
        elif face=="ruin":
            rgb = plane(10,.31)*[.98,.79,.72]
            rgb = mix(rgb,hardwood,color((r>b+35)&(g<70)))
            rgb = mix(rgb,granite*.21,color((r<47)&(g<35)))
        elif face=="tomb":
            rgb = plane(10,.39)*[1.05,.77,.40]
            # The tops of the bent golden columns are independent pieces.
            if h<32:
                rgb = tone(rgb,np.clip(light/105,.26,1.05))
        elif face=="sign":
            rgb = hardwood
        else:
            raise ValueError(f"Unknown wall {sid}")
        if sid in WOOD_WINDOW:
            # Frames sit entirely above the sill. Palette tests by themselves
            # also select scattered brown pixels in the plaster and brick.
            above = np.clip((.422-v)*128,0,1)
            lattice = plane(12,.5,0,np.clip(v*1.36,.0,.55))
            rgb = mix(rgb,lattice,above)
            relief = np.ones_like(light)
        if sid in WINDOW:
            # The window or grille can span more than one physical ID.
            # Preserve all openings and use the painted surround for detail.
            opening = (g<45)&(r<59)&(b<57)
            metal = color(opening)
            rgb = mix(rgb,granite*.42,metal)
            if sid in (706,835,936,937,938,1004,1005,1084,1085,1086,1112):
                inside = (v>.145)&(v<.52)
                trim = color((r>g+27)|(r<58))
                rgb = mix(rgb,plane(15,.5,0,(v-.145)*1.75),trim*inside)
        rgb = tone(rgb,relief*row)
        if sid in WRITING:
            script = ink()
            if sid>=2351:
                region = np.clip((light-87)/38,0,1)
                region = np.maximum(region,color((r<64)&(g<39))*(v>.27)*(v<.74))
            elif sid in (908,915):
                region = color((r>110)&(g<40))
            else:
                region = np.clip((.67-v)*24,0,1) if sid<2200 else np.ones_like(v)
            rgb = mix(rgb,script*1.27,region)
        if snowy:
            rgb = mix(rgb,self.snow+sample(self.stone,u,v)*.15,color(snow))
        return rgba(rgb,mask*255)


def bake_walls(data,out,masters):
    painter = Elevations(masters)
    for ranges in (CAVES,WALL_RANGES):
        for start,stop,*kind in ranges:
            for sid in range(start,stop+1):
                if sid in out.entries["scene"] or not drawable(data.raw("scene",sid)):
                    continue
                sp = data.sprite("scene",sid)
                if kind:
                    img = painter.cavern(sp,kind[0])
                else:
                    img = painter.wall(sid,sp)
                if img.getchannel("A").getbbox() is None:
                    raise ValueError(f"Empty projection {sid}")
                put(out,sid,sp,img,"rock" if kind else "building")
