"""SMP motion details baked into the original picture IDs, independent of EFT."""
from __future__ import annotations

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from .actions import Sequence, over, position, projected, visible
from .biome import contact
from .inventory import Lettering
from .legacy import Sprite, decode
from .palette import INDICES


def indices(data, sid):
    """Return the original 0..255 palette index, 256 for clear pixels."""
    rgba = np.asarray(decode(data.raw("scene",sid),INDICES).image)
    return np.where(rgba[:,:,3]>0,rgba[:,:,0].astype(np.int16),256)


def trace(src, mask, k=4, softness=.48, opacity=1, color=None):
    """Resolve a small isolated streak on the original timeline, in straight alpha."""
    p = np.array(src.image)
    if color is not None:
        p[:,:,:3] = color
    p[~mask] = 0
    im = Image.fromarray(p)
    # Premultiply while reconstructing the hue at the edge of a thin line.
    im = im.resize(tuple(n*k for n in im.size),Image.Resampling.BICUBIC)
    alpha = im.getchannel("A").filter(ImageFilter.GaussianBlur(k*softness))
    if color is not None:
        im = Image.new("RGBA",im.size,color)
    im.putalpha(alpha.point(lambda v: min(255,round(v*opacity))))
    return im


def sparks(src,mask,scale=4,*,color=None):
    """Small specular glints registered to their actual frame coordinates."""
    art = Image.new("RGBA",tuple(n*scale for n in src.image.size))
    draw = ImageDraw.Draw(art)
    for y,x in np.argwhere(mask):
        rgb = src.image.getpixel((int(x),int(y)))[:3] if color is None else color
        x,y = (int(x)*scale+scale//2,int(y)*scale+scale//2)
        radius = scale*(.4+max(rgb)/240)
        draw.polygon([(x-radius,y),(x-1,y-1),(x,y-radius*1.3),(x+1,y-1),
                      (x+radius,y),(x+1,y+1),(x,y+radius*1.3),(x-1,y+1)],(*rgb,210))
        draw.ellipse((x-1,y-1,x+1,y+1),(255,250,220,252))
    return art


def smoke(data,out,paintings):
    seq = Sequence(data,out,2620)
    vessel = position(paintings[2620],(-8,-57,8,-34))
    for j,src in enumerate(seq.frames):
        pix = indices(data,2620+j)
        mask = np.isin(pix,[99,102])
        canvas = projected(vessel,src.bounds)
        # A loose translucent veil around the two moving pale lines.
        cloud = trace(src,mask,softness=1.2,opacity=.66,color=(195,208,211))
        center = trace(src,mask,softness=.41,opacity=.56,color=(241,241,232))
        canvas.alpha_composite(cloud)
        canvas.alpha_composite(center)
        seq.emit(j,Sprite(canvas,src.x,src.y,4))


def digits(data,out,font):
    """The nine pressure plates of 黑龍潭, with the same footprints and ink numbers."""
    lettering = Lettering(font)
    for j,glyph in enumerate("一二三四五六七八九"):
        src = data.sprite("scene",3538+j)
        k = 8
        w,h = src.image.size
        y,x = np.mgrid[:h*k,:w*k].astype(float)
        u,v = (x+.5)/k-18,(y+.5)/k-9
        d = np.abs(u)*.5+np.abs(v)
        # Thin stone edging, weathered bronze inner square, flush pale tablet.
        noise = np.random.default_rng(3538).normal(0,4,d.shape)
        p = np.zeros((*d.shape,4),np.uint8)
        p[:,:,3] = np.where(d<=9.45,255,0)
        for radius,top,base in [(9.45,(110,120,67),(64,66,31)),(7.95,(168,134,84),(74,50,33)),
                                (7.12,(75,52,36),(160,128,91)),(6.65,(170,137,109),(133,101,79))]:
            rgb = np.array(top)+(np.array(base)-top)*(.44+v[:,:,None]/18)
            rgb += (noise+3*np.sin(x*.23+y*.47))[:,:,None]
            p[:,:,:3][d<=radius] = rgb[d<=radius].clip(0,255)
        art = Image.fromarray(p)
        ink = Image.new("RGBA",(16*k,16*k))
        lettering.stamp(ink,glyph,(8*k,8*k),(14*k,14*k),(38,23,18,255),weight=2)
        ink = ink.resize((16*k,9*k),Image.Resampling.LANCZOS)
        art.alpha_composite(ink,(10*k,round(4.5*k)))
        art = art.resize((w*4,h*4),Image.Resampling.LANCZOS)
        out.add("scene",3538+j,Sprite(art,src.x,src.y,4),folder="events")


def crocodile(data,out,paintings,read):
    """SMP 3210..3224 covers two water cells. Scripts 1055..1060 restore 179."""
    seq = Sequence(data,out,3210)
    water = read(179)
    for j,src in enumerate(seq.frames):
        pix = indices(data,3210+j)
        rect = src.bounds
        canvas = projected(water,rect,dx=-18,dy=-9)
        over(canvas,water,rect)
        canvas.alpha_composite(trace(src,(pix>=70)&(pix<=73),color=(16,49,55),softness=1.4,opacity=.8))
        if j>=2:
            sid = 3214 if j<5 else 3222 if j>=12 else 3216
            # Reveal the same head above the surface and then blink. The
            # smaller silhouette in the first few frames is partially submerged.
            box = (-10,-16,14,-4)
            if j<5:
                box = [(-11,-13,12,-2),(-11,-14,12,-3),(-11,-15,13,-4)][j-2]
            head = projected(position(paintings[sid],box),rect)
            if j<5:
                emerged = trace(src,(pix>=103)&(pix<=114),softness=1.2,opacity=1.5)
                p = np.array(head)
                p[:,:,3] = p[:,:,3].astype(float)*np.asarray(emerged)[:,:,3]/255
                head = Image.fromarray(p)
            canvas.alpha_composite(head)
        foam = (pix>=64)&(pix<=68)
        canvas.alpha_composite(trace(src,foam,color=(164,220,205),softness=.54,opacity=.75))
        seq.emit(j,Sprite(canvas,src.x,src.y,4))


def force(seq,paintings):
    """Three poses with a traveling ring, a hand flash and a short particle tail."""
    n = seq.first
    body = {3114:(-15,-46,20,3),3118:(-23,-42,19,2),3127:(-25,-39,26,-2)}
    strike = seq.frames[13]
    for j,src in enumerate(seq.frames):
        pix = indices(seq.data,n+j)
        if j>=14:
            art = sparks(src,pix<256)
        else:
            actor = 3114 if not j else 3118 if j<5 else 3127
            sp = contact(position(paintings[actor],body[actor]),width=.85,depth=.28)
            art = projected(sp,src.bounds)
            # The pulse replaces pixels in front of an otherwise fixed figure.
            # A direct comparison disambiguates white hair from the flash.
            base = projected(strike,src.bounds)
            diff = (np.asarray(base)!=np.asarray(src.image)).any(2)
            ring = (pix>=28)&(pix<=38)
            burst = (((pix>=61)&(pix<=67))|((pix>=145)&(pix<=151))|(pix==255)|(pix==99)) & diff
            if j<5:
                burst &= False
            if j:
                for mask,tone in ((ring,(255,162,36)),(burst,(153,201,249))):
                    art.alpha_composite(trace(src,mask,color=tone,softness=1.55,opacity=.62))
                    art.alpha_composite(trace(src,mask,softness=.37,opacity=1.14))
        seq.emit(j,Sprite(art,src.x,src.y,4))


def transmission(seq,paintings):
    """Keep both people perfectly still as the flash moves between the two events."""
    # Boundaries for the two figures are encoded by the original silhouette
    # substitutions on steps 4 and 11 of script 599.
    rect = (-16,-42,32,1)
    original = seq.frames[0]
    pair = projected(position(paintings[3225],original.bounds),rect)
    yy,xx = np.mgrid[:pair.height,:pair.width].astype(float)/4
    # Extend the flash partition to the painted clothing.
    rear_mask = (np.asarray(projected(seq.frames[4],rect))[:,:,:3]>=245).all(axis=2)
    front_mask = (np.asarray(projected(seq.frames[11],rect))[:,:,:3]>=245).all(axis=2)
    if min(rear_mask.sum(),front_mask.sum())<100:
        raise ValueError('Unexpected energy transfer frames')
    def strength(mask):
        field = Image.fromarray(mask.astype("uint8")*255).resize(pair.size,Image.Resampling.BILINEAR)
        return np.asarray(field.filter(ImageFilter.GaussianBlur(12)),float)
    rear = strength(rear_mask)>strength(front_mask)
    fringe = (xx>30) | ((yy<8)&(xx>17))
    back = (rear | fringe) & (xx>=16)
    back &= ~(((xx-16)/7.3)**2+((yy-9.5)/8.4)**2<1)
    mask = Image.fromarray((back*255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(1.25))
    weights = (
        (0,0),(.12,0),(.36,0),(.62,0),(1,0),(.92,0),(.96,0),(.86,0),(.70,.04),
        (.47,.15),(.29,.46),(0,1),(0,.91),(0,.76),(0,.56),(0,.32),(0,.16),(0,0))
    for j,(after,before) in enumerate(weights):
        color = Image.new("RGBA",pair.size,(230,236,255,255))
        brightness = np.asarray(mask,dtype=float)/255
        pixels = np.asarray(pair)[:,:,3]
        body = Image.composite(color,pair,Image.fromarray(
            (255*(brightness*after+(1-brightness)*before)).round().astype(np.uint8)))
        body.putalpha(pair.getchannel("A"))
        aura = Image.new("RGBA",pair.size,(209,216,255))
        glow = Image.fromarray((pixels*(brightness*after+(1-brightness)*before)).astype(np.uint8))
        aura.putalpha(glow.filter(ImageFilter.MaxFilter(9)).filter(ImageFilter.GaussianBlur(2)))
        aura.alpha_composite(body)
        seq.emit(j,Sprite(aura,16,42,4))


def relic(data,out,paintings):
    """The hovering red figurine and the stationary stool have separate anchors."""
    seq = Sequence(data,out,3410)
    stool = position(paintings["stool"],(-13,-29,15,-2))
    for j,src in enumerate(seq.frames):
        pix = indices(data,3410+j)
        canvas = projected(stool,src.bounds)
        # The moving red fabric and the purple enamel are the tracking marks.
        l,t,r,b = visible(src,(pix>=22)&(pix<=27))
        x,y,u,v = visible(src,(pix>=80)&(pix<=85))
        pose = (j%4) if j<16 else 0 if j<21 or j>32 else 3 if j<27 else 2
        art = paintings[3410+pose]
        bounds = (min(l,x-4),y-4,max(r,u+4),b)
        over(canvas,position(art,bounds),src.bounds)
        if j<16:
            yy,xx = np.mgrid[:pix.shape[0],:pix.shape[1]]
            # Preserve the blue enamel. Only the lights outside the hat move.
            halo = (xx-src.x<x-3)|(xx-src.x>u+3)|(yy-src.y<y-2)|(yy-src.y>v+2)
            trail = ((pix>=145)&(pix<=151))&halo
            canvas.alpha_composite(trace(src,trail,softness=.45,opacity=1.18))
            canvas.alpha_composite(sparks(src,pix==255,color=(218,244,255)))
        seq.emit(j,Sprite(canvas,src.x,src.y,4))


def silkworm(data,out,paintings):
    """Rebuild the small periwinkle crawl from the blue centerline in each cell."""
    seq = Sequence(data,out,2529)
    for j,src in enumerate(seq.frames):
        pix = indices(data,2529+j)
        body = (pix>=61)&(pix<=69)
        l,t,r,b = visible(src,body)
        y,x = np.where(body)
        slope = y[x>=x.max()-2].mean()-y[x<=x.min()+1].mean()
        n = 2529 if slope>3.5 else 2539 if slope>2.45 else 2533 if slope<1.45 else 2535
        sp = position(paintings[n],(l-1,t,r,b+1))
        shadow = trace(src,(pix==109)|(pix==112),softness=.85,opacity=.63,color=(17,22,31))
        over(shadow,sp,src.bounds)
        seq.emit(j,Sprite(shadow,src.x,src.y,4))


def motion_props(data,out,paintings,read,font):
    smoke(data,out,paintings)
    digits(data,out,font)
    crocodile(data,out,paintings,read)
    force(Sequence(data,out,3114),paintings)
    transmission(Sequence(data,out,3225),paintings)
    silkworm(data,out,paintings)
    relic(data,out,paintings)
