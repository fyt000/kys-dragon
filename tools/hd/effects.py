"""Build a Dragon-only EFT pack. Frame IDs and timing come from the local game."""
from __future__ import annotations

from collections import defaultdict
from pathlib import Path
from struct import unpack_from
from tempfile import TemporaryDirectory
import math
import subprocess

import numpy as np
from PIL import Image

from .legacy import drawable, header
from .pack import Pack, Writer, write_json


def references(data):
    """Read AmiNum and the actual skill and thrown-item names from R."""
    links = defaultdict(list)
    for kind,first,size,length,offset in (("magic",3,136,10,26),("item",1,190,20,74)):
        for i,p in enumerate(range(data.offsets[first],data.offsets[first+1],size)):
            if kind=="item" and unpack_from("<h",data.catalog,p+82)[0]!=4:
                continue
            name = data.name(p+2,length)
            effect, = unpack_from("<h",data.catalog,p+offset)
            if name and effect>=0:
                links[effect].append(dict(kind=kind,id=i,name=name))
    # Direct calls to emitBattleEffect in kys_battle.cpp.
    for eid,name in ((0,"醫療"),(30,"用毒"),(36,"解毒")):
        links[eid].insert(0,dict(kind="action",name=name))
    return links


def measure(path,raw):
    w,h,x,y = header(raw)
    pad = 8 if drawable(raw) else 0
    with Image.open(path) as image:
        if image.mode!="RGBA" or image.size!=((w+2*pad)*4,(h+2*pad)*4):
            raise ValueError(f"Unexpected EFT geometry {path.name}")
        rgba = np.asarray(image)
    alpha = rgba[:,:,3]
    if bool(alpha.any())!=drawable(raw) or np.any(alpha[[0,-1],:]) or np.any(alpha[:,[0,-1]]):
        raise ValueError(f"Missing, clipped or unexpected effect {path.name}")
    x,y = x+pad,y+pad
    if not pad:
        return x,y,None
    # Evaluate the actual painted frame. This is metadata only. The pack
    # contains standalone color images even without the optional renderer.
    sy,sx = np.nonzero(alpha)
    colors = rgba[sy,sx,:3].astype(float)
    weights = alpha[sy,sx].astype(float)*(colors.max(axis=1)+24)
    area = float(weights.sum()/(255*279*16))
    cx = int(round(float(np.average(sx+.5,weights=weights))/4-x))
    cy = int(round(float(np.average(sy+.5,weights=weights))/4-y))
    chroma = colors.max(axis=1)-colors.min(axis=1)
    tint = np.average(colors,axis=0,weights=weights*(chroma+30))
    r,g,b = (int(v) for v in np.clip(tint*255/max(1,tint.max()),20,255))
    return x,y,(area,cx,cy,(r<<16)|(g<<8)|b)


def annotate(eid,slots,entries,metrics,links):
    visible = [(i,metrics[sid]) for i,sid in enumerate(slots) if metrics[sid] is not None]
    if not visible:
        raise ValueError(f"All poses of EFT {eid} are blank")
    peak,values = max(visible,key=lambda v:v[1][0])
    max_area,x,y,color = values
    # Deep ink and wound effects should never emit a bright light.
    if eid not in (11,12,13,14,34,35,37):
        radius = min(64,round(16+math.sqrt(max_area)*.94))
        for i,(area,cx,cy,tint) in visible:
            power = math.sqrt(area/max_area)
            if area<1.5:
                continue
            # Let the light follow the moving brush while keeping a persistent
            # origin for the sparks. No random samples from the game.
            entries[slots[i]]["accent"] = dict(x=round((x*2+cx)/3), y=round((y*2+cy)/3),
                radius=radius, strength=round(99*power), motes=min(18,4+round(math.sqrt(max_area)*.38)),
                color=color, seed=eid+1, age=i, duration=len(slots))
    return dict(id=eid,start=slots.start,count=len(slots),peak=peak,
                names=list(dict.fromkeys(link["name"] for link in links)),references=links)


def bake_effects(data,destination,masters,baker,archive=False):
    writer = Writer(data,destination)
    refs = references(data)
    metrics = {}
    with TemporaryDirectory() as tmp:
        folder = Path(tmp)/"frames"
        subprocess.run([baker.resolve(),data.root,masters,folder],check=True)
        for i,raw in enumerate(data.bank["eft"]):
            path = folder/f"{i}.png"
            x,y,metrics[i] = measure(path,raw)
            writer.add_png("eft",i,path.read_bytes(),x,y,4,"eft")
    for eid,n in enumerate(data.lengths):
        if n:
            writer.clips.append(annotate(eid,data.clip(eid),writer.entries["eft"],metrics,refs[eid]))
    writer.finish("KYS Dragon · EFT")
    pack = Pack(destination)
    report = pack.check(data)
    if report["mismatches"]:
        raise ValueError("Source effects changed during packaging")
    if archive:
        pack.export(destination.with_name(destination.name+".zip"))
    report.update(holds=[i for i,m in metrics.items() if m is None],
                  unassigned=list(range(sum(data.lengths),len(metrics))),
                  scheduled=sum(data.lengths), referenced=sum(bool(c["names"]) for c in writer.clips),
                  accents=sum("accent" in e for e in pack.entries.values()))
    write_json(destination/"review.json",report)
    return report
