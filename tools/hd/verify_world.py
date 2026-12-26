"""Verify numbered world art against the private original map and sprite headers."""
from __future__ import annotations

from collections import Counter, defaultdict, deque
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

from .legacy import HEADER, layer_ids
from .verify import validate_pngs
from .world_review import review
from .pack import write_json
from .world_map import SIDE, World, placements
from .world_surface import ROADS


def movement(data):
    """Dragon evaluateWorldStep, on engine X,Y axes. No HD pixels affect collision."""
    earth = data.world[0]
    bx,by = (np.fromfile(data.resource/f"build{axis}.002","<i2").reshape(earth.shape) for axis in "xy")
    free = (bx==0)&(earth!=838)&~((earth>=612)&(earth<=670))
    free[[0,-1],:] = False
    free[:,[0,-1]] = False
    afloat = ((earth>=358)&(earth<=362))|((earth>=506)&(earth<=670))|((earth>=1016)&(earth<=1022))
    # Static connectivity from the DOS 1.2 starting village exit. Do not
    # assume that an unoccupied pixel or even a free cell is reachable.
    start = (235,358)
    if not free[start]:
        raise ValueError("The Dragon starting location is blocked")
    connected = np.zeros_like(free)
    connected[start] = True
    queue = deque([start])
    while queue:
        x,y = queue.popleft()
        for a,b in ((x+1,y),(x-1,y),(x,y-1),(x,y+1)):
            if free[a,b] and not connected[a,b]:
                connected[a,b] = True
                queue.append((a,b))
    # The data file buildx stores the COLUMN of each anchor (engine Y).
    # Old data has some stale references. Keep these cells blocked as-is.
    valid = (bx>0)&(bx<SIDE)&(by>=0)&(by<SIDE)
    linked = (data.world[2,by[valid],bx[valid]]>0)
    stats = dict(free=int(free.sum()),connected=int(connected.sum()),sea=int((connected&afloat).sum()),
                 footprintCells=int((bx!=0).sum()),linkedCells=int(linked.sum()))
    return connected,afloat,stats


def check_records(data,world):
    available,wanted,unique = validate_pngs(data,world.tiles,"world")
    if wanted!=available:
        raise ValueError(f"MMAP drawable ID mismatch {sorted(wanted^world.records.keys())[:20]}")
    for sid in sorted(wanted):
        entry = world.records[sid]
        w,h,ax,ay = HEADER.unpack_from(data.raw("world",sid))
        # Derive independently from the one-based DOS header, exactly as
        # drawMMap does, before the renderer looks for a replacement image.
        bias = -((w+35)//36)-int((ay-h+1)/9)
        if (entry["scale"]!=4
                or (entry["width"],entry["height"])!=(w*4,h*4)
                or (entry["x"],entry["y"])!=(ax-1,ay-1) or world.offset(sid)!=bias):
            raise ValueError(f"MMAP {sid} no longer matches original geometry or source")
    for n in world.empty:
        raw = data.raw("world",n)
        if raw:
            w,h,_,ay = HEADER.unpack_from(raw)
            if w>0 and h>0 and world.offset(n)!=-((w+35)//36)-int((ay-h+1)/9):
                raise ValueError(f"Missing sort-only depth for MMAP {n}")
    counts = Counter()
    for i,plane in enumerate(data.world):
        ids = layer_ids(plane,i==0)
        counts.update(map(int,ids[ids>=0]))
    missing = set(counts)-wanted-world.empty
    if missing:
        raise ValueError(f"Undefined map placements {sorted(missing)}")
    return dict(records=len(wanted),distinctPNGs=unique,staticIds=len(wanted&counts.keys()),placements=sum(counts.values()),
                drawn=sum(counts[sid] for sid in wanted),blanks={n:counts[n] for n in sorted(world.empty)})


def ground_coverage(raw, world):
    """Require opaque coverage inside each projected diamond, including blank cells."""
    earth = layer_ids(raw[0], True)
    surface = layer_ids(raw[1])
    # Pixel centers relative to a 36x18 tile with the original (17,16) pivot.
    x = (np.arange(144)+.5)/4-18
    y = (np.arange(72)+.5)/4-9
    owned = np.abs(x)*.5 + np.abs(y)[:,None] < 9
    counts = Counter(map(int,earth.ravel()))
    failures, covered = [], []

    def check(sid, cells, **extra):
        alpha = Image.new("L",(144,72))
        if sid in world.records:
            image, ox, oy = world.image(sid,4)
            alpha.paste(image.getchannel("A"),((17-ox)*4,(16-oy)*4))
        missed = int(np.count_nonzero(owned & (np.asarray(alpha)!=255)))
        if missed:
            failures.append(dict(id=sid,placements=cells,holes=missed,**extra))
        elif extra:
            covered.append(dict(id=sid,placements=cells,**extra))

    for sid, cells in sorted(counts.items()):
        if sid in world.empty:
            for replacement, n in Counter(map(int,surface[earth==sid])).items():
                check(replacement,n,blank=sid)
        else:
            check(sid,cells)
    axes = []
    for dx,dy in ((1,0),(0,1)):
        first = earth[:earth.shape[0]-dx,:earth.shape[1]-dy].astype(np.int64)
        second = earth[dx:,dy:]
        axes.append(dict(contacts=first.size,pairs=len(np.unique(first*65536+second))))
    return dict(ids=len(counts.keys()-world.empty),blankOverlays=covered,interiorPixels=int(owned.sum()),
                contacts=sum(axis["contacts"] for axis in axes),axes=axes,changed=failures)


def route_pairs(raw):
    """Count ordered road and bridge neighbors. Projection is (±18, 9)."""
    surface = raw[1]//2
    route = np.isin(surface,(*ROADS,*range(851,873)))
    counts = Counter()
    for a,b in ((1,0),(0,1)):
        first,second = route[:SIDE-a,:SIDE-b],route[a:,b:]
        for x,y in np.argwhere(first&second):
            counts[(int(surface[x,y]),int(surface[x+a,y+b]),18*(b-a),
                    int(raw[0,x+a,y+b])//2)] += 1
    return counts


def touching(image1,image2,earth,offset,k):
    """Surface A is drawn first. The next earth diamond can cover its exit."""
    def alpha(sprite,x,y):
        canvas = Image.new("L",(72*k,44*k))
        if sprite is not None:
            image,ox,oy = sprite
            canvas.paste(image.getchannel("A"),((x-ox)*k,(y-oy)*k))
        return np.asarray(canvas)>127
    x = 19 if offset>0 else 37
    left = alpha(image1,x,23)
    right = alpha(image2,x+offset,32)
    visible = Image.fromarray(left&~alpha(earth,x+offset,32)).convert('L')
    return np.count_nonzero(np.asarray(visible.filter(ImageFilter.MaxFilter(3)))&right)>0


def joins(raw,classic,modern):
    pairs = route_pairs(raw)
    failures = []
    total = linked = 0
    for (n,m,dx,ground),count in pairs.items():
        old = touching(classic(n),classic(m),classic(ground),dx,1)
        new = touching(modern(n),modern(m),modern(ground),dx,4)
        if old!=new:
            failures.append(dict(a=n,b=m,dx=dx,earth=ground,old=bool(old),new=bool(new),count=count))
        total += int(old)*count
        linked += int(old)
    return dict(adjacencies=sum(pairs.values()),cases=len(pairs),touching=total,connectedCases=linked,
                changed=failures)


def potential_offsets(entry,box):
    """Enumerate anchor offsets whose projected rectangle touches the actor."""
    w,h = entry["width"]//4,entry["height"]//4
    x,y = entry["x"],entry["y"]
    left,top,right,bottom = box
    for row in range((top+y-h)//9+1,(bottom+y-1)//9+1):
        for col in range((left+x-w)//18+1,(right+x-1)//18+1):
            if (row-col)%2 or not (row or col):
                continue
            yield (row-col)//2,(row+col)//2


def player_box(world,poses):
    frames = [world.records[n] for n in poses]
    return (min(-f["x"] for f in frames),min(-f["y"] for f in frames),
            max(f["width"]//4-f["x"] for f in frames),max(f["height"]//4-f["y"] for f in frames))


def tie_in_front(world,at,player):
    """QuickSortB only needs to run on the full view if the player's key ties."""
    seen = False
    for _,x,y,layer in placements(world.raw,at,(800,450),world.offset,player):
        if layer==3:
            seen = True
        elif layer==2 and seen:
            yield x,y


def nearby(world,connected,afloat,poses,boxes):
    """Restrict expensive pixel checks to intersecting projected rectangles."""
    objects = defaultdict(list)
    front = set()
    ties = {}
    @lru_cache(maxsize=None)
    def offsets(n,boat):
        return tuple(potential_offsets(world.records[n],boxes[boat]))
    for a,b in np.argwhere(np.asarray(world.raw[2])>0):
        x,y = int(a),int(b)
        sid = world.raw[2][x][y]//2
        bias = world.offset(sid)
        if bias is None or sid in world.empty:
            continue
        for boat in (False,True):
            for dx,dy in offsets(sid,boat):
                at = x-dx,y-dy
                if not (0<at[0]<SIDE-1 and 0<at[1]<SIDE-1 and connected[at] and afloat[at]==boat):
                    continue
                key = (dx+dy+bias)*1024+dy
                if key==0:
                    if at not in ties:
                        ties[at] = set(tie_in_front(world,at,poses[boat][0]))
                    key = 1 if (x,y) in ties[at] else -1
                if key>0:
                    objects[at].append((sid,dx,dy))
                else:
                    front.add(at)
    return objects,front,len(ties)


def coverage_masks(poses,box,fetch,k):
    """Compare the same four directions in each bank at their original pivots."""
    left,top,right,bottom = box
    w,h = (right-left)*k,(bottom-top)*k

    def mask(n,dx=0,dy=0):
        tile,ox,oy = fetch(n)
        alpha = Image.new("L",(w,h))
        alpha.paste(tile.getchannel("A"),(((dy-dx)*18-ox-left)*k,((dx+dy)*9-oy-top)*k))
        return np.asarray(alpha,dtype=np.float32)/255

    actors = np.stack([mask(n) for n in poses])
    weights = actors/actors.sum(axis=(1,2),keepdims=True)
    @lru_cache(maxsize=256)
    def visible(sid,dx,dy):
        return 1-mask(sid,dx,dy)

    def measure(items):
        residual = np.ones((h,w),np.float32)
        for sid,dx,dy in items:
            residual *= visible(sid,dx,dy)
        return 1-(weights*residual).sum(axis=(1,2))
    return measure


def occlusion(data,world,classic,modern):
    # Four standing/wake poses. World collision uses only legacy data. The
    # area comparison is diagnostic, independent of the exact depth check.
    poses = {False:(2501,2508,2515,2522),True:(3715,3719,3723,3727)}
    boxes = {boat:player_box(world,ids) for boat,ids in poses.items()}
    connected,afloat,stats = movement(data)
    objects,front,ties = nearby(world,connected,afloat,poses,boxes)
    meters = {(boat,k):coverage_masks(ids,boxes[boat],fetch,k)
              for boat,ids in poses.items() for k,fetch in ((1,classic),(4,modern))}
    @lru_cache(maxsize=None)
    def compare(boat,items):
        old,new = (meters[boat,k](items) for k in (1,4))
        return old.clip(0,1),new.clip(0,1)

    scores = []
    for at,items in objects.items():
        boat = bool(afloat[at])
        old,new = compare(boat,tuple(items))
        if max(old.max(),new.max())<.005:
            continue
        delta = np.abs(old-new)
        i = int(delta.argmax())
        scores.append(dict(at=at,pose=poses[boat][i],classic=round(float(old[i]),5),
                           hd=round(float(new[i]),5),delta=round(float(delta[i]),5),
                           average=round(float(delta.mean()),5),foreground=items))
    scores.sort(key=lambda row:row["delta"],reverse=True)
    stats.update(foregroundCandidates=len(objects),frontOnly=len(front-objects.keys()),equalKeys=ties,
                 overlapCells=len(scores),posesPerCell=4)
    if scores:
        stats.update(meanDelta=round(float(np.mean([s["average"] for s in scores])),5),
                     worstDelta=scores[0]["delta"],overQuarter=sum(s["delta"]>.25 for s in scores))
    return stats,scores

def verify_world(data,numbered,destination,audit_only=False,native=None):
    world = World(Path(numbered)/"mmap",data.resource)
    content = check_records(data,world)
    def classic(n):
        sp = data.sprite("world",n)
        return (sp.image,sp.x,sp.y) if sp else None

    def modern(n):
        return None if n in world.empty else world.image(n,4)

    ground = ground_coverage(data.world,world)
    links = joins(data.world,classic,modern)
    stats,scores = occlusion(data,world,classic,modern)
    report = dict(content=content,ground=ground,joins=links,occlusion=stats)
    destination.mkdir(parents=True,exist_ok=True)
    report.update(review(data,world,destination,native,audit_only))
    write_json(destination/"world.json",dict(**report,crossings=scores))
    if ground["changed"]:
        raise ValueError(f"Ground coverage incomplete. See {destination/'world.json'}")
    if links["changed"]:
        raise ValueError(f"Road or bridge connectivity changed. See {destination/'world.json'}")
    return report
