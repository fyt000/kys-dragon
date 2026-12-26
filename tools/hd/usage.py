"""Scan actual layouts to locate reusable pictures and test optional rule coverage."""
from __future__ import annotations

from collections import Counter, defaultdict

import numpy as np

from .assemble import DETAILS, FURNITURE
from .collections import PARTS
from .legacy import GameData
from .pack import Pack
from .pure_map import choices, static_tiles


def usage(data: GameData, pack: Pack | None = None, reference=70):
    """Count decoded placements, before any camera, extension, script or lighting."""
    if not 0 <= reference < len(data.scenes):
        raise ValueError("Reference scene outside the current game")
    path = data.root / "save/allsin.grp"
    sheets = []
    covered = set()
    if pack:
        covered = {sid for (bank,sid),record in pack.entries.items()
                   if bank == "scene" and record["source"] == data.crc(bank,sid)}
        for sheet in pack.tilesets.get("scene",[]):
            # Native selection skips a rule if its required pictures failed binding.
            if sheet["id"] in covered:
                sheets.append(dict(sheet,rules=[rule for rule in sheet["rules"]
                    if all(r["id"] in covered for r in rule["match"])]))
    sheet_id = {id(s):i for i,s in enumerate(sheets)}
    hits = [Counter() for _ in sheets]
    occurrences = defaultdict(Counter)
    ground = Counter()
    groups = [layout for layout in FURNITURE + DETAILS + list(PARTS.values()) if isinstance(layout,list)]
    assemblies = [Counter() for layout in groups]
    maps = []
    for i,m in enumerate(data.scenes):
        draws = list(static_tiles(path,i,layered=True))
        ids = set()
        for sid,x,y,z,layer in draws:
            ids.add(sid)
            occurrences[sid][i] += 1
            if layer == 0:
                ground[sid] += 1
        for n,group in enumerate(groups):
            sid,x0,y0 = group[0]
            for layer,x,y in np.argwhere(m[1:3]//2 == sid):
                if all(0 <= x+dx-x0 < 64 and 0 <= y+dy-y0 < 64
                       and m[1+layer,x+dx-x0,y+dy-y0]//2 == part
                       for part,dx,dy in group):
                    assemblies[n][i] += 1
        eligible = [r for r in draws if r[4] in (0,1) and m[4,r[1],r[2]] == 0]
        selected = choices(eligible,sheets) if sheets else {}
        for sheet,col,row in selected.values():
            hits[sheet_id[id(sheet)]][i] += 1
        maps.append(dict(scene=i,name=data.names[i],ids=len(ids),placements=len(draws),
                         hdIds=len(ids & covered),hdPlacements=sum(sid in covered for sid,*_ in draws),
                         conditionalPlacements=len(selected)))
    reused = {sid for sid,counts in occurrences.items() if reference in counts and len(counts)>1}
    others = {i for sid in reused for i in occurrences[sid] if i!=reference}
    summary = dict(scenes=len(maps),ids=len(occurrences),hdIds=len(covered & occurrences.keys()),
                   placements=sum(row["placements"] for row in maps),
                   hdPlacements=sum(row["hdPlacements"] for row in maps),
                   ground=sum(ground.values()),conditionalScenes=sum(m["conditionalPlacements"]>0 for m in maps),
                   reference=reference,referenceIds=maps[reference]["ids"],reusedIds=len(reused),otherScenes=len(others))
    return dict(summary=summary,scenes=maps,
                pictures=[dict(id=sid,placements=c.total(),ground=ground[sid],scenes=sorted(c),hd=sid in covered)
                          for sid,c in sorted(occurrences.items(),key=lambda pair:(-pair[1].total(),pair[0]))],
                assemblies=[dict(parts=group,occurrences=c.total(),scenes=sorted(c))
                            for group,c in zip(groups,assemblies)],
                tilesets=[dict(id=s["id"],layer=s.get("layer",0),cols=s["cols"],rows=s["rows"],
                               placements=c.total(),scenes=sorted(c)) for s,c in zip(sheets,hits)])


def neighbors(data, bank, sid):
    """Find every directed contact of this ID in the same layer and bank."""
    result = [Counter() for _ in range(4)]
    locations = []
    for layer in data.layers():
        if layer.bank != bank:
            continue
        a = layer.ids
        x,y = np.where(a==sid)
        if not len(x):
            continue
        locations.append(dict(layer=layer.key,count=len(x),example=[int(x[0]),int(y[0])]))
        for counter,(dx,dy) in zip(result,((-1,0),(0,1),(1,0),(0,-1))):
            i,j = x+dx,y+dy
            keep = (i>=0)&(j>=0)&(i<a.shape[0])&(j<a.shape[1])
            counter.update(map(int,a[i[keep],j[keep]]))
    return dict(bank=bank,id=sid,locations=locations,
                neighbors={k:v.most_common() for k,v in zip(("-x","+y","+x","-y"),result)})
