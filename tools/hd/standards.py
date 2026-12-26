"""The fourteen SMP standards. Seven independent poses per flag, no runtime animation code."""
from __future__ import annotations

import numpy as np
from PIL import Image, ImageDraw

from .assemble import split_grid
from .inventory import Lettering
from .legacy import Sprite


# In DOS order. These are inscriptions on the cloth, not modernized scene names.
SCROLLS = ("武當","峨嵋","少林","崑崙","崆峒","泰山派","嵩山派","衡山派","恒山派","華山派")
SILKS = [(191,115,22),(102,100,102),(34,60,161),(145,56,134),
         *[(235,222,193)]*5,(186,30,28),(241,179,46),(185,170,153),(61,49,43),(39,64,165)]
INKS = [(41,29,20)]*5+[(255,218,99),(43,29,20),(21,40,78),(255,215,89),(255,222,128)]

# Center lines of the two trailing ribbons at six-pixel intervals. The third
# pose crosses the ribbons. Keeping the tracks separate preserves that twist.
RIBBONS = [
    ([13,12,11,12,15,17,18,16,14,12,8,4,2,2,3], [14,14,16,18,22,26,26,26,23,19,16,16]),
    ([13,10,5,4,2,4,4,6,8,8,10,10,8,5,2], [14,13,12,12,14,17,19,20,20,17,14,15]),
    ([14,12,10,8,6,6,6,6,8,10,12,13,14], [15,15,18,20,20,20,16,13,10,9,10,11,8,5,2]),
    ([13,12,7,6,7,10,13,14,14,14,12,8,7], [14,13,11,10,11,10,10,10,7,3,1,1,1,2]),
    ([13,12,10,12,13,14,14,11,8,7,6,6,4,4,4], [14,14,14,15,17,18,18,17,15,12,12,11,11]),
    ([13,14,16,18,14,9,6,6,8,10,10,8,5,2], [14,15,17,19,22,22,21,18,16,14,16,18,18]),
    ([13,13,12,14,15,14,12,9,6,6,6,8,8,7,4], [14,14,14,15,16,18,20,20,18,16,13,12,13]),
]

# Width, hoist-to-fly offset of the upper and lower hems, and curvature per pose.
FALLS = ((22,-2,-7,1.8),(19,-8,-17,1.2),(22,-4,-10,-1.1),(20,-4,-10,.7),
         (23,-2,-17,-1.7),(22,-10,-14,-1.2),(24,1,-6,1.5))


def smooth(points, x):
    indices=np.arange(len(points))
    vals=np.interp(x,indices,points)
    radius=max(3,round(.32*len(vals)/len(points)))
    kernel=np.ones(radius*2+1)/(radius*2+1)
    for _ in range(3):
        padded=np.pad(vals,(radius,radius),mode="edge")
        vals=np.convolve(padded,kernel,"valid")
    return vals


def pennant_edges(source,x):
    # Read the gold cloth profile before tracing the other three standards.
    # Leave out red fringe, the finial and the pole.
    r,g,b,a=np.array(source.image).astype(int).transpose(2,0,1)
    cloth=(a>0) & (g>55) & (r>b+32)
    cloth[57:] = False
    cloth[:,:10] = False
    cols=np.flatnonzero(cloth.any(0))
    top=cloth[:,cols].argmax(axis=0)
    bottom=cloth.shape[0]-cloth[::-1,cols].argmax(axis=0)
    return cols[-1]+.7,smooth(top,x-cols[0]),smooth(bottom,x-cols[0])


def fabric(size,color,t):
    y,x=np.mgrid[:size[1],:size[0]]
    angle=x/size[0]*2*np.pi
    fold=np.sin(1.8*angle-t*.86+.64*np.cos(y*.017))
    stitch=np.sin(.88*x+.38*y)*np.sin(.85*y-.35*x)
    weave=np.sin(x*2.65)*.01+np.cos(y*2.57)*.011+.014*stitch
    shade=1+.09*fold+.055*np.sin(3.8*angle-.6*t+.45*np.sin(y*.035))+weave
    shine=np.power((1+fold)/2,10)
    a=np.array(color)*shade[...,None]+shine[...,None]*[17,15,10]
    return Image.fromarray(a.clip(0,255).astype("uint8")).convert("RGBA")


def pole(canvas,triangle,k):
    d=ImageDraw.Draw(canvas)
    x=6.9 if triangle else 7.1
    h=canvas.height/k
    y=h-108 if triangle else h-121
    def points(coords):
        return [(round((x+a)*k),round(b*k)) for a,b in coords]
    def line(coords,c,w=.5):
        d.line(points(coords),c,width=max(1,round(w*k)),joint="curve")
    def polygon(coords,c):
        d.polygon(points(coords),c)
    def oval(a,b,w,t,c):
        d.ellipse(points(((a-w,b-t),(a+w,b+t))),c)
    line([(0,y),(0,h-5)],"#361d14",2.92)
    line([(-.2,y),(-.2,h-5)],"#914921",1.85)
    line([(-.54,y),(-.54,h-5)],"#e5a858",.48)
    if triangle:
        oval(0,y+.2,2.68,2.73,"#422314")
        oval(-.1,y+.04,2.22,2.32,"#b57928")
        oval(-.64,y-.51,1.29,1.24,"#ecba50")
        oval(-.94,y-.97,.63,.53,"#fff9c0")
    else:
        polygon([(-1.7,y-3),(0,y-11.75),(1.68,y-3),(0,y+.2)],"#42342b")
        polygon([(-1.33,y-3),(0,y-11.25),(0,y-.2)],"#fff2d5")
        polygon([(0,y-11.25),(1.24,y-3),(0,y-.2)],"#879493")
    for z in (y+2,y+4,y+(41 if triangle else 60),h-13,h-11):
        line([(-1.94,z),(1.82,z)],"#361e12",1.18)
        line([(-1.75,z-.28),(1.65,z-.28)],"#c88839",.62)
        line([(-1.41,z-.35),(-.34,z-.35)],"#fff6be",.43)
    oval(0,h-1.8,6.55,1.45,(28,22,20,105))
    for f in (1,-1):
        polygon([(0,h-11),(f*4.3,h-8.3),(f*6,h-1.4),(0,h-3)],"#452617")
        polygon([(f*.86,h-8.4),(f*3.4,h-6.8),(f*4.63,h-3),(f*.86,h-4)],
                "#364e88" if triangle else "#95501f")
        line([(0,h-10.3),(f*4,h-7.7),(f*5.4,h-1.6)],"#d5943c",.88)
        line([(0,h-10.3),(f*4,h-7.7)],"#ffe09a",.43)
        oval(5.32*f,h-1.65,1.2,.88,"#4c2b1d")
        oval(5.2*f,h-2,.9,.5,"#dfa556")
    line([(0,h-10),(0,h-3)],"#c7933d",1.5)
    line([(-.4,h-10),(-.4,h-3)],"#ffe6a7",.38)


def ribbons(canvas,kind,frame,k):
    colors={11:("#16412c","#2a8349","#a9cf75"),13:("#4b4241","#988771","#ffe7ae")}
    edge,tone,light=colors.get(kind,("#24275d","#4445b1","#b3beff"))
    draw=ImageDraw.Draw(canvas)
    for j,track in enumerate(RIBBONS[frame]):
        xs=np.arange(8*k,min(canvas.width,(8+6*(len(track)-1))*k))
        ys=smooth(track,(xs/k-8)/6)*k
        width=k*(1.44-.58*j)*(.57+.4*np.sqrt(1-np.linspace(0,1,len(xs))**4))
        def fill(offset,color):
            lower=list(zip(xs,(ys+width*offset).round().astype(int)))
            upper=list(zip(xs,(ys-width*offset).round().astype(int)))
            draw.polygon(lower+upper[::-1],color)
        fill(1,edge)
        fill(.76,tone)
        draw.line(list(zip(xs,(ys-width*.45).round().astype(int))),light,width=max(1,k//4))


def standard(data,kind,frame,crests,letters):
    k=8
    sid=2749+kind*7+frame
    source=data.sprite("scene",sid)
    w,h=source.image.size
    triangular=kind<4
    canvas=Image.new("RGBA",(w*k,h*k))
    # Rasterize with subpixel edges. Each painted character is typeset on
    # the actual cloth plane, with the pole fixed to the original pivot.
    length=56 if triangular else 78
    xs=(np.arange(w*k)+.5)/k
    ys=(np.arange(length*k)+.5)[:,None]/k
    if triangular:
        end,top,bottom=pennant_edges(data.sprite("scene",2749+frame),xs)
        extent=end-8
        amplitude=0
    else:
        width,dt,db,amplitude=FALLS[frame]
        extent=width
        p=np.clip((xs-8)/extent,0,1)
        wave=1.2*np.sin(6*p-.82*frame)*p
        top=h-118+dt*p+wave
        bottom=h-62+db*p+wave
    v=(ys-top)/np.maximum(.15,bottom-top)
    u=(xs-8)/(extent+amplitude*np.sin(v*7-.8*frame))
    seam=np.minimum.reduce([u*extent,(1-u)*extent,ys-top,bottom-ys])
    fringe=(1.15+2.1*np.maximum(0,np.sin(1.3*(ys+xs*.75)+frame))**4)
    mask=(xs>7)&(seam>-fringe)&(ys>0)
    silk=fabric((round(extent)*k,48*k if triangular else 58*k),SILKS[kind],frame)
    if triangular:
        badge=crests[kind]
        box=(20*k,25*k) if kind==2 else (16*k,24*k)
        ratio=min(box[0]/badge.width,box[1]/badge.height)
        badge=badge.resize(tuple(round(d*ratio) for d in badge.size),Image.Resampling.LANCZOS)
        px=round(silk.width*.33)-badge.width//2
        py=round(silk.height*.43)-badge.height//2
        silk.alpha_composite(badge,(px,py))
    else:
        message=SCROLLS[kind-4]
        n=len(message)
        for j,c in enumerate(message):
            x=int(silk.width*.49)
            y=round((.07+.88*(j+.5)/n)*silk.height)
            box=(min(16*k,silk.width-k*3),k*(16 if n==3 else 19))
            letters.stamp(silk,c,(x,y),box,INKS[kind-4],weight=1)
    # Crests sit well away from the pinched end of the triangular cloth.
    tex_v=(ys-top)/(37*(1-.5*u.clip(0,1))) if triangular else v
    xx=np.minimum(silk.width-1,(u.clip(0,1)*silk.width).astype(int))
    yy=np.minimum(silk.height-1,(tex_v.clip(0,1)*silk.height).astype(int))
    rgb=np.array(silk)[yy,xx]
    rgb[seam<.82]=[140,32,20,255] if kind!=9 else [55,33,28,255]
    rgb[seam<-.15]=[102,23,20,255] if kind!=9 else [41,28,25,255]
    rgb[(seam>.84)&(seam<1.22)]=[244,184,82,255]
    rgb[(seam>1.5)&(seam<1.7)]=[121,62,31,255]
    rgb[~mask]=0
    canvas.alpha_composite(Image.fromarray(rgb))
    if not triangular:
        ribbons(canvas,kind,frame,k)
    pole(canvas,triangular,k)
    return Sprite(canvas.resize((w*4,h*4),Image.Resampling.LANCZOS),source.x,source.y,4)


def bake_standards(data,out,masters,font):
    crests=list(split_grid(masters/"set-heraldry.png",4,1))
    letters=Lettering(font)
    for kind in range(14):
        for j in range(7):
            out.add("scene",2749+7*kind+j,standard(data,kind,j,crests,letters),folder="banners")
