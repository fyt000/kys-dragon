"""Register full-body gestures, props and scripted sword movements in the SMP archive."""
from __future__ import annotations

import numpy as np
from PIL import Image

from .actions import Sequence, limited_motion, over, planted, position, projected, visible
from .biome import contact
from .legacy import Sprite
from .motion_props import indices, sparks, trace


def kitchen(seq,art):
    """Keep the cutting table, stool and brick firebox stationary during each loop."""
    n = seq.first
    for j,src in enumerate(seq.frames):
        sid = seq.alias[j]
        if n==3724:
            # The alternate 3739 painting has a different table, apron and
            # shoulder line. Reuse the matching raised-cleaver pose.
            if sid == 3739:
                sid = 3724
            sp = position(art[sid],src.bounds)
            if not j:
                fixed = sp
            # The last three poses turn toward the plate and extend a row
            # above the first. Keep the entire head and both arms together.
            if src.bounds != fixed.bounds:
                fixed = Sprite(projected(fixed,src.bounds),src.x,src.y,4)
            moving = (-13,-64,26,-26 if j<18 else -22)
            part = limited_motion(fixed,sp,moving,1.15)
        else:
            sp = position(art[sid],src.bounds)
            if not j:
                # A few leaves go as high as -54, above the first drawing.
                rect = (-15,-54,38,7)
                fixed = Sprite(projected(sp,rect),15,54,4)
            part = limited_motion(fixed,sp,(-6,-54,36,-18),1.35)
        seq.emit(j,part)


def player(seq,art):
    n = seq.first
    for j,src in enumerate(seq.frames):
        sid = seq.alias[j]
        pix = indices(seq.data,n+j)
        mask = pix<256
        if n == 3445:
            # Dizzy stars are separate from the actor's height. Keeping them
            # in the fit makes the body grow and shrink as they move.
            effect = np.isin(pix,[*range(28,36),61,62,63,64,65,255])
        elif n == 3592:
            effect = np.isin(pix,[61,62,63,64,65,232])
        else:
            effect = np.isin(pix,[61,62,63,64,65,255])
        box = list(visible(src,mask & ~effect))
        box[3] -= 2
        if n==3445 and j>=22:
            # The dizzy stars have faded. Leave room for the outstretched
            # hands instead of fitting the trousers to the arm span.
            sp = planted(art[sid],(-12,-54,19,-4),(-6,9),(box[3]-box[1])*4)
            seq.emit(j,contact(sp,width=.6,depth=.32,lift=2))
            continue
        sp = position(art[sid],box)
        body = projected(contact(sp,width=.83,depth=.23),src.bounds)
        if effect.any():
            if n==3445:
                body.alpha_composite(sparks(src,effect))
            else:
                body.alpha_composite(trace(src,effect,softness=.85,opacity=.69,color=(156,188,255)))
                body.alpha_composite(trace(src,effect,softness=.28,opacity=1.1))
        seq.emit(j,Sprite(body,src.x,src.y,4))


def earth(seq,art,read):
    """The hole stays in the same place while the shovel and clods move."""
    for j,src in enumerate(seq.frames):
        n = seq.alias[j]
        if j==0:
            seq.emit(j,contact(position(art[n],src.bounds)))
            continue
        pix = indices(seq.data,n)
        y,x = np.mgrid[:pix.shape[0],:pix.shape[1]]
        x -= src.x
        y -= src.y
        clods = (x<-9)&(y<-31)&(pix>=179)&(pix<=196)
        soil = (x>=7)&(x<20)&(y>=-31)&(y<-9)&(pix>=179)&(pix<=201)
        # Locate hands using the red wrist wraps. No part of the static
        # soil patch sets the width of the animated body.
        left,top,_,bottom = visible(src,(pix<256)&~clods&~soil)
        right = max(visible(src,(pix>=20)&(pix<=27))[2]+1,12)
        hand = position(art[n],(left,top,right,bottom-2))
        # Script 925 shows the player one grid unit in front of event 10.
        # The original clip duplicates the left edge of that event's mound.
        # Reuse its actual painting and reveal the hollow inside it, keeping
        # the shared perimeter fixed until 3349 replaces 3348 in the script.
        mound = projected(read(3348),src.bounds,18,-9)
        hollow = projected(read(3349),src.bounds,18,-9)
        yc,xc = np.indices((mound.height,mound.width),dtype=float)/4
        xc -= src.x
        yc -= src.y
        u,v = (xc-13.5)/7.7,(yc+18.7)/5.4
        radius = np.hypot(u+v*.40,v)
        depth = min(1,max(0,(j-3)/4))
        blend = (np.clip((depth*1.22-radius)*4,0,1)*255).astype("uint8")
        canvas = Image.composite(hollow,mound,Image.fromarray(blend))
        # The event and the player can meet on the same antialiased edge.
        pixels = np.array(canvas)
        pixels[pixels[:,:,3]<245] = 0
        canvas = Image.fromarray(pixels)
        over(canvas,contact(hand,depth=.21),src.bounds)
        canvas.alpha_composite(trace(src,clods,softness=.31,opacity=1.1))
        seq.emit(j,Sprite(canvas,src.x,src.y,4))

def sword(seq,art):
    """Find the thrown sword by comparing the RLE steps in a common projection."""
    cast = position(art[3819],(-30,-53,21,-9))
    groups = [range(1,7),range(7,16)]
    for j,src in enumerate(seq.frames):
        rect = src.bounds
        frame = seq.first+j
        if j in (0,16):
            seq.emit(j,contact(position(art[frame],rect),depth=.26))
            continue
        run = groups[int(j>=7)]
        p = indices(seq.data,frame)
        rgba = np.asarray(src.image)
        matches = np.stack([(rgba==np.asarray(projected(seq.frames[i],rect))).all(2)
                            for i in run]).sum(0)
        # A sword pixel has a different position even when the wielder
        # maintains the same stance for nine consecutive frames.
        moving = (matches<=2)&(p<256)
        slash = moving & (((p>=29)&(p<=36))|(p==255))
        blade = moving & (((p>=3)&(p<=10))|((p>=99)&(p<=108)))
        if j<7:
            sp = position(art[frame],rect)
            body = projected(sp,rect)
        else:
            body = projected(contact(cast,width=.76,depth=.22),rect)
            body.alpha_composite(trace(src,blade,softness=.34,opacity=1.25))
        body.alpha_composite(trace(src,slash,softness=1.22,color=(255,145,47),opacity=.43))
        body.alpha_composite(trace(src,slash,softness=.34,opacity=1.15))
        seq.emit(j,Sprite(body,src.x,src.y,4))


def bake_performances(data,out,paintings,read):
    earth(Sequence(data,out,3351),paintings,read)
    for n in (3445,3592,3832):
        player(Sequence(data,out,n),paintings)
    sword(Sequence(data,out,3812),paintings)
    for n in (3724,3768):
        kitchen(Sequence(data,out,n),paintings)
