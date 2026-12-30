"""Reassemble the scripted stone gate, the blue doorway and the Golden Snake sword."""
from __future__ import annotations

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from .actions import Sequence, frame_layout, over, position, projected, visible
from .assemble import pieces, reference, split_assembly
from .legacy import Sprite
from .motion_props import indices, sparks, trace


def seal(data,out,art):
    seq = Sequence(data,out,3845)
    first = seq.frames[0]
    bounds = first.bounds
    gate = position(art[3845],bounds)
    ruined = projected(position(art[3873],seq.frames[-1].bounds),bounds)
    bright = np.asarray(first.image).astype(int)
    for j,src in enumerate(seq.frames):
        now = np.asarray(projected(src,bounds)).astype(int)
        if j<18:
            canvas = gate.image.copy()
            # An arc glances off the door in frames 1..8. The crack begins
            # to grow on frame 12, without moving the surrounding stones.
            diff = now[:,:,:3].mean(2)-bright[:,:,:3].mean(2)
            delta = Sprite(Image.fromarray(now.astype("uint8")),first.x,first.y)
            glint = (diff>35)&(now[:,:,0]>185)&(now[:,:,3]>0)
            fracture = (diff<-8)&(now[:,:,3]>0)
            if j>=12:
                edge = trace(delta,fracture,color=(206,190,165),softness=.38,opacity=.61)
                canvas.alpha_composite(edge,(2,2))
                ink = trace(delta,fracture,color=(30,26,26),softness=.35,opacity=.88)
                canvas.alpha_composite(ink)
            else:
                canvas.alpha_composite(trace(delta,glint,color=(207,229,245),softness=.74))
                canvas.alpha_composite(trace(delta,glint,color=(255,255,244),softness=.31))
        else:
            # Hold both piers in place as the center disintegrates. The
            # animated alpha footprint is a physical aperture in the tile.
            intermediate = {18:3863,19:3864,20:3865,21:3865,22:3870,23:3870}
            model = intermediate.get(j,3873)
            fragment = projected(position(art[model],seq.frames[model-3845].bounds),bounds)
            canvas = ruined.copy()
            if j<=23:
                canvas.alpha_composite(fragment)
            coverage = Image.fromarray(now[:,:,3].astype(np.uint8)).resize(canvas.size,Image.Resampling.BICUBIC)
            coverage = coverage.filter(ImageFilter.GaussianBlur(1.6))
            if j<24:
                canvas = Image.composite(canvas,Image.new("RGBA",canvas.size),coverage)
            covered = (now[:,:,3]>0)&(bright[:,:,3]>0)
            yy,xx = np.mgrid[:first.image.height,:first.image.width]
            rubble = covered & (yy>60)&(xx>23)&(xx<52)&(now[:,:,0]>120)&(np.abs(now[:,:,0]-bright[:,:,0])>25)
            rubble &= np.asarray(projected(seq.frames[-1],bounds))[:,:,3]==0
            dust = Sprite(Image.fromarray(now.astype(np.uint8)),first.x,first.y)
            canvas.alpha_composite(trace(dust,rubble,color=(163,148,122),softness=.72,opacity=1.2))
        seq.emit(j,Sprite(canvas,first.x,first.y,4))


def field(sheet,original,phase):
    """Move the blue surface in the fitted metal frame. Return just the event art."""
    p = np.array(sheet)
    r,g,b,a = p.astype(int).transpose(2,0,1)
    # Use the painted edge instead of the pixelated portal mask.
    ir,ig,ib,ia = np.asarray(original).astype(int).transpose(2,0,1)
    window = (ib>ir+70)&(ib>ig+55)&(ia>0)
    y,x = np.indices(window.shape)
    window &= (x<=41)&(y<58)
    window = Image.fromarray(window.astype("uint8")*255).resize(sheet.size,Image.Resampling.BILINEAR)
    possible = np.asarray(window.filter(ImageFilter.MaxFilter(19)))>0
    distance = np.maximum(0,b-np.maximum(r,g))
    alpha = np.clip((distance-8)/40.,0.,1.)*possible
    yy,xx = np.mgrid[:sheet.height,:sheet.width]
    yy = yy/4
    xx = xx/4
    u = (xx-29)/12
    v = (yy+u*6-36)/25
    radius = np.sqrt(u*u+v*v)
    angle = np.arctan2(v,u)
    theta = phase*(2*np.pi/10)
    wave = np.sin(23*radius+angle*2+theta)*.56+np.cos(15*radius+angle*3+theta)*.44
    shine = (.5+.5*wave)**3
    fill = np.stack((19+42*shine,33+91*shine,162+87*shine),axis=-1)
    blended = .50*p[:,:,:3]+.50*fill
    weight = (.89*alpha)[:,:,None]
    p[:,:,:3] = (weight*blended+(1-weight)*p[:,:,:3]).clip(0,255)
    return Image.fromarray(p)


def crossing(data,out,art):
    """SMP 4026 is a fixed right post. It is terrain in 104 and an event in 83."""
    layout = frame_layout(4006,0)+[(4026,-2,0)]
    parts = pieces(data,layout)
    original = reference(data,layout)
    gate = position(art[4006],original.bounds)
    stills = Sequence(data,out,4006)
    idle = np.stack([np.array(frame.image) for frame in stills.frames])
    fields = [field(gate.image,original.image,k) for k in stills.steps]
    post = None

    def emit(n,j,canvas):
        nonlocal post
        cut = split_assembly(parts,canvas,4)
        if post is None:
            post = cut[4026]
            out.add("scene",4026,post,folder="events",lossless=True)
        elif post.image.tobytes()!=cut[4026].image.tobytes():
            raise ValueError(f"Door animation crosses the fixed post on SMP {n+j}")
        other = 4016 if n==4006 else 4065
        for i,sid in ((4006,n+j),(4016,other+j)):
            out.add("scene",sid,cut[i],folder="events",lossless=True)

    for j,base in enumerate(fields):
        emit(4006,j,base)
    entering = Sequence(data,out,4027)
    for j,src in enumerate(entering.frames):
        sid = 4027+j
        p = np.asarray(src.image)
        r,g,b,a = p.astype(int).transpose(2,0,1)
        blue = (b>r+70)&(b>g+55)&(a>0)
        # The swirl jumps back to phase 0 at 4056. Fit the surviving blue
        # pixels to the ten idle frames, even when the actor covers the door.
        differences = (idle!=p).any(3)
        phase = int(np.argmin((differences&blue).sum((1,2))))
        canvas = fields[phase].copy()
        changed = differences.all(0)&(a>0)
        white = changed&(r>177)&(g>195)&(b>202)
        if sid<=4050:
            body = changed&(b<=g+26)&~((b>190)&(r<151))
            actor = {4038:4037,4039:4037,4041:4042,4043:4042,4044:4042}.get(sid,sid)
            box = visible(src,body)
            if sid>=4047:
                # The last hand and head pass through a narrowing waterline.
                actor = 4047
                dx = 4047-sid
                box = (9+dx,-69,29+dx,-20)
            hero = position(art[actor],box)
            if sid>=4048:
                placed = projected(hero,src.bounds)
                keep = trace(src,body,softness=.68,opacity=1.22).getchannel("A")
                fade = Image.composite(placed,Image.new("RGBA",placed.size),keep)
                hero = Sprite(fade,src.x,src.y,4)
            over(canvas,hero,original.bounds)

        # The splash follows the hand. Ignore the white pants before entry.
        if sid<4046:
            yy,xx = np.indices(white.shape)
            white &= (xx-src.x<15)&(yy-src.y<-37)
        if white.any():
            foam = trace(src,white,color=(140,183,255),softness=1.2,opacity=.92)
            foam.alpha_composite(trace(src,white,color=(248,252,255),softness=.34,opacity=1.1))
            over(canvas,Sprite(foam,src.x,src.y,4),original.bounds)
        emit(4027,j,canvas)


def stone_mask(data,n):
    """Subtract the same rock from the other end of the clip and isolate the player."""
    src = data.sprite("scene",n)
    p = indices(data,n)
    yy,xx = np.mgrid[:p.shape[0],:p.shape[1]]
    xx -= src.x
    yy -= src.y
    other = projected(data.sprite("scene",3982 if n<=3970 else 3932),src.bounds)
    shared = np.all(np.asarray(other)==np.asarray(src.image),axis=2)&(xx>=-1)&(yy>=-36)&(yy<-10)
    gold = (p<=10)|(p==29)
    grip = (p>=46)&(p<=59)
    drops = (p>=61)&(p<=68)&(yy<(-23 if n>=3971 else -45))
    if n<=3943:
        drops &= False
    body = (p<256)&~gold&~grip&~drops&~shared
    body &= ~((p>=97)&(p<=188)&(xx>=-1)&(yy<-10)&(yy>=-36)&(n>3970))
    body &= (xx<20)&~((p==114)&(yy>=-9))
    if n==3970:
        body &= yy<-25
    elif n>=3971:
        body &= xx<=10
    elif n<3938:
        body &= xx<visible(src,(p>=18)&(p<=27))[2]+1
    return body,drops,gold,grip


def serpent_blade(src,gold,grip,n):
    """Reconstruct the wavy centerline, beveled gold edge and green pommel."""
    k = 4
    result = Image.new("RGBA",tuple(k*d for d in src.image.size))
    # Each cross section runs perpendicular to the longer axis of the blade.
    l,t,r,b = visible(src,gold)
    sideways = r-l>b-t
    y,x = np.nonzero(gold.T if sideways else gold)
    order = np.unique(y)
    spine = np.array([x[y==i].mean() for i in order])
    # Faint overlapping glints can leave a one-pixel interruption.
    line = np.linspace(order.min(),order.max(),max(2,int(np.ptp(order))*k))
    curve = np.interp(line,order,spine)
    kernel = np.hanning(11)
    curve = np.convolve(np.pad(curve,5,mode="edge"),kernel/kernel.sum(),mode="valid")
    draw = ImageDraw.Draw(result)
    for offset,width,color in ((0,12,"#644327"),(0,10,"#bd7214"),(.3,7,"#ffc837"),(-.45,3,"#fff5a4")):
        points = np.column_stack([curve+.5+offset,line+.5])*k
        if sideways:
            points = points[:,::-1]
        draw.line([tuple(p) for p in points],fill=color,width=width,joint="curve")
    # The original crossguard consists of two dark rows which fall outside
    # the blade's pool of gold indices. Keep the grip attached as it turns.
    if n<3969 or n>=3980:
        bottom = n>=3980
        off = -1 if bottom else 1
        center = curve[-1 if bottom else 0]
        cx = (center+.5)*k
        cy = (line[-1 if bottom else 0]+.5)*k
        h = cy-off*k*1.33
        draw.line((cx,cy,cx,h-off*k*1.75),fill="#695528",width=8)
        draw.line((cx-2,cy,cx-2,h-off*k*1.75),fill="#f9d36f",width=3)
        for dy,color,w in ((0,"#251d1c",9),(-1,"#996833",5),(-2,"#f6cb74",2)):
            draw.line([(cx-19,h+dy-3),(cx-13,h+dy),(cx+13,h+dy),(cx+19,h+dy-3)],
                      fill=color,width=w,joint="curve")
    elif 3970<=n<=3978:
        cx = (line[0]+.5)*k
        cy = (curve[0]+.5)*k
        draw.line((cx+2,cy,cx-15,cy),fill="#654322",width=8)
        draw.line((cx+2,cy-2,cx-15,cy-2),fill="#fbd577",width=2)
        draw.line((cx-4,cy-12,cx-4,cy+12),fill="#50341b",width=7)
        draw.line((cx-5,cy-11,cx-5,cy+11),fill="#daa545",width=3)
    # In the airborne pose the painted fist covers the entire pommel.
    if grip.any() and n != 3970:
        result.alpha_composite(trace(src,grip,color=(21,58,13),softness=.32,opacity=1.4))
        result.alpha_composite(trace(src,grip,softness=.25,opacity=1.2))
    return result


def golden_snake(data,out,art):
    """Script 320 awards R item 40, 金蛇劍. Keep the rock fixed through all 51 steps."""
    seq = Sequence(data,out,3932)
    rock = position(art[3982],(-1,-36,38,-11))
    # Repeated efforts change only the spray and how far the blade has
    # emerged. Use the same painting when the underlying body is unchanged.
    keyframes = {}
    for n in range(3932,3982):
        if n in art:
            body,*_ = stone_mask(data,n)
            src = data.sprite("scene",n)
            keyframes[n] = trace(src,body,k=1,softness=0)
    # After the blade comes free it pivots at the painted fists. These
    # offsets are in logical pixels, relative to the DOS grip positions.
    hand_offsets = {3970:(11,-6), 3971:(8,-1), 3978:(4,0), 3979:(7,-2)}
    for j,src in enumerate(seq.frames):
        n = 3932+j
        body,drops,gold,grip = stone_mask(data,n)
        def distance(key):
            pose = data.sprite("scene",key)
            img = projected(Sprite(keyframes[key],pose.x,pose.y),src.bounds)
            return int((np.any(np.asarray(img)!=np.asarray(target),2)).sum())
        target = trace(src,body,k=1,softness=0)
        sid = n if n in keyframes else min(keyframes,key=distance)
        box = visible(src,body)
        canvas = projected(rock,src.bounds)
        sword = serpent_blade(src,gold,grip,n)
        if 3972 <= n <= 3977:
            dx, dy = 6, 4
        elif n >= 3980:
            dx, dy = 2, 0
        else:
            dx, dy = hand_offsets.get(n, (0,0))
        # The blade passes behind the falling player's leg and forearm.
        canvas.alpha_composite(sword, (4*dx, 4*dy))
        hero = position(art[sid],box)
        over(canvas,hero,src.bounds)
        canvas.alpha_composite(sparks(src,drops,color=(201,217,250)))
        seq.emit(j,Sprite(canvas,src.x,src.y,4))


def bake_gates(data,out,art):
    seal(data,out,art)
    crossing(data,out,art)
    golden_snake(data,out,art)
