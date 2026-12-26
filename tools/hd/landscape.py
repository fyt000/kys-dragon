"""Cut connected paintings into actual ground tiles. There are no scene layers here."""
from __future__ import annotations

import numpy as np
from PIL import Image, ImageFilter

from .legacy import Sprite
from .terrain import rgba


def ramp(v):
    a = np.clip(v, 0, 1)
    return a*a*(3-2*a)


def diamonds(out, sid, cols, rows, k, sample, rules):
    """Every frame is one old ground footprint, including its effective pivot.

    Adjacent diamonds overlap by less than a pixel. Both sides sample the
    same point in the painting there. No grid lines or giant scene sprites.
    """
    w, h = 36*k, 18*k
    sheet = Image.new("RGBA", (w*cols,h*rows))
    yy, xx = np.mgrid[:h,:w].astype(np.float32)
    x, y = (xx+.5)/k - 18, (yy+.5)/k - 9
    a = (np.abs(x) + np.abs(y)*2 <= 18+2/k)*255
    for j in range(rows):
        for i in range(cols):
            color = sample(i,j,x,y)
            sheet.paste(rgba(color,a), (i*w,j*h))
    out.tileset("scene",sid,cols,rows,Sprite(sheet,17,16,k),rules)


def shore_cases():
    """The 46 nonempty edge/corner combinations, including narrow channels.

    A diagonal shore matters only when neither adjacent cardinal side is a
    shore. Interior corners extend the two half-blocks to their intersection.
    """
    from itertools import combinations
    sides = [(-1,0),(1,0),(0,-1),(0,1)]
    masks = []
    for edges in range(16):
        free = [(a,b) for a in (0,1) for b in (2,3) if not edges & ((1<<a)|(1<<b))]
        for n in range(len(free)+1):
            for diagonals in combinations(free,n):
                if not (edges or n):
                    continue  # Existing water PNG and its ordinary variants
                match = [dict(id=179)]
                for i,(di,dj) in enumerate(sides):
                    if edges & (1<<i):
                        match.append(dict(id=36,dx=di,dy=dj))
                for a,b in diagonals:
                    match.append(dict(id=36,dx=sides[a][0],dy=sides[b][1]))
                for a in sorted({a for pair in diagonals for a in pair}):
                    match.append(dict(id=179,dx=sides[a][0],dy=sides[a][1]))
                masks.append((edges,diagonals,match))
    masks.sort(key=lambda k: (len(k[2]),k[0].bit_count()))
    return masks


def banks(out, surface):
    masks = shore_cases()
    rules = []
    for i,(_,_,match) in enumerate(masks):
        rules.append(dict(match=match,col=i%8,row=i//8))

    # A continuously sampled central tile connects the lips to standard water.
    entry = out.entries["scene"][179]
    with Image.open(out.output / entry["image"]) as src:
        base = np.asarray(src.convert("RGB"),np.float32)
    def sample(i,j,x,y):
        if i+j*8 >= len(masks):
            return base
        u,v = .5+y/18-x/36,.5+y/18+x/36
        d = [u,1-u,v,1-v]
        edges,diagonals,_ = masks[i+j*8]
        arms = [a for a in range(4) if edges & (1<<a)]
        # For each border, take a cross-section of the painted coping. Keep
        # only the first part of the water at the rim, then blend into the
        # same material as all of the freely placeable interior cells.
        parts = [surface(0,5,x,y),surface(10,5,x,y),surface(5,0,x,y),surface(5,10,x,y)]
        result = base.copy()
        nearest = np.full_like(x,1.0)
        def arm(which, distance):
            nonlocal result, nearest
            weight = ramp((.74-distance)/.33) * (distance<nearest)
            nearest = np.minimum(nearest,distance)
            result = result*(1-weight[:,:,None]) + parts[which]*weight[:,:,None]
        for a in arms:
            arm(a,d[a])
        for a,b in diagonals:
            arm(a,np.where(d[a]>=d[b],d[a],1))
            arm(b,np.where(d[b]>d[a],d[b],1))
        for a in (0,1):
            for b in (2,3):
                if a in arms and b in arms:
                    corner = surface(10*a,10*(b-2),x,y)
                    joint = ramp((.87-np.maximum(d[a],d[b]))/.32) * ramp((.67-np.minimum(d[a],d[b]))/.23)
                    result = result*(1-joint[:,:,None]) + corner*joint[:,:,None]
        return result
    diamonds(out,179,8,6,4,sample,rules)


def meadow(out, k=2):
    """Sample the actual ID 36 variant at the join, including its fine detail."""
    entry = out.entries["scene"][36]
    period = entry["period"]
    w, h = 36*k, 18*k
    with Image.open(out.output / entry["grid"]) as src:
        grid = src.convert("RGBA").resize((w*period,h*period), Image.Resampling.BOX)
    # A diamond's outermost sample can be just outside the grass alpha.
    # Extend the closest covered pixel on the same scanline through the gutter.
    pixels = np.array(grid).reshape(period,h,period,w,4).transpose(2,0,1,3,4)
    solid = pixels[:,:,:,:,3] > 0
    left, right = solid.argmax(-1), w-1-solid[:,:,:,::-1].argmax(-1)
    x = np.clip(np.arange(w),left[...,None],right[...,None])
    colors = np.take_along_axis(pixels[...,:3],x[...,None],axis=3).astype(np.float32)
    return lambda i,j: colors[i % period, j % period]


def prototype(data, match):
    """Register a painted material to a matching example once at bake time."""
    first = match[0]
    maps = data.scenes
    locations = np.argwhere(maps[:,first.get("layer",0)]//2 == first["id"])
    for scene,i,j in locations:
        i,j = int(i)-first.get("dx",0),int(j)-first.get("dy",0)
        for r in match:
            x,y = i+r.get("dx",0), j+r.get("dy",0)
            w,h = r.get("w",1),r.get("h",1)
            if (x < 0 or y < 0 or x+w > 64 or y+h > 64 or
                    not np.all(maps[scene,r.get("layer",0),x:x+w,y:y+h]//2 == r["id"])):
                break
        else:
            return i,j
    return 0,0


def pond(out, masters, grass):
    with Image.open(masters / "garden-border.png") as src:
        # Match the painted diamond's four tips to the outer 11x11 footprint,
        # including the whole coping and one narrow band of mossy soil.
        image = src.convert("RGB")
        picture = np.asarray(image.transform((1680,840), Image.Transform.AFFINE,
                             (.886,0,834-840*.886,0,.896,457-420*.896),Image.Resampling.BICUBIC))
        border = np.asarray(image)
    def surface(i,j,x,y):
        u = 840 + (x+18*(j-i))*4
        v = 420 + (y+9*(i+j-10))*4
        return picture[v.astype(int),u.astype(int)]
    banks(out,surface)
    # One complete painted pool uses distinct ripples, koi and lotus pads.
    # A different shape falls back to the universal shoreline cases.
    match = [dict(id=179,w=11,h=11),
             dict(id=36,dx=-1,h=11),dict(id=36,dx=11,h=11),
             dict(id=36,dy=-1,w=11),dict(id=36,dy=11,w=11)]
    diamonds(out,179,11,11,4,surface,[dict(match=match,w=11,h=11)])
    origin_x, origin_y = prototype(out.data,match)

    def border_tile(i,j,x,y):
        # Index only the surrounding grass. Blank slots over the pool are
        # never selected, even when a script changes one of the water cells.
        if 4<=i<15 and 4<=j<15:
            return np.zeros((*x.shape,3))
        u = (x+18*(j-i))*3.544
        v = (y+9*(i+j-18))*3.584
        a = ramp((821-np.abs(u))/160)*ramp((444-np.abs(v))/135)
        a *= ramp((9.5-np.maximum(np.abs(i-9 + y/18-x/36),np.abs(j-9 + y/18+x/36)))/2)
        sx,sy = np.clip(834+u,0,border.shape[1]-1),np.clip(457+v,0,border.shape[0]-1)
        rgb = border[sy.astype(int),sx.astype(int)].astype(np.float32)
        return rgb*a[:,:,None] + grass(origin_x+i-4,origin_y+j-4)*(1-a[:,:,None])
    diamonds(out,36,19,19,2,border_tile,[dict(match=match,dx=-4,dy=-4,w=19,h=19)])


def lilies(out, masters):
    """The same hedge ID is also planted in water. Change only its image there."""
    from .assemble import split_grid
    pads = list(split_grid(masters / "pond-lotus.png",4,4))
    w,h = 160,112
    # Use a prime period so two rows four cells apart do not look identical.
    arrangement = [4,9,5,7,15,6,3, 10,12,6,4,2,8,7, 7,4,11,13,6,1,5,
                   0,5,8,7,3,6,4, 6,7,15,5,4,10,12, 5,13,4,6,9,7,8, 2,6,8,4,0,5,9]
    atlas = Image.new("RGBA",(7*w,7*h))
    for n,index in enumerate(arrangement):
        plant = pads[index]
        width = [103,88,96,108,62,86,102,89,98,104,94,98,108,112,85,105][index]
        plant = plant.resize((width,round(width*plant.height/plant.width)),Image.Resampling.LANCZOS)
        x = (w-width)//2 + ((n*19)%41-20)
        y = h-24-plant.height + ((n*13)%29-14)
        cell = Image.new("RGBA",(w,h))
        shade = Image.new("RGBA",plant.size,(3,33,34))
        shade.putalpha(plant.getchannel("A").point(lambda a:a//2))
        cell.alpha_composite(shade,(x+1,y+5))
        cell = cell.filter(ImageFilter.GaussianBlur(2))
        cell.alpha_composite(plant,(x,y))
        atlas.paste(cell,((n%7)*w,(n//7)*h))
    rule = dict(match=[dict(id=1177,layer=1),dict(id=179)],phaseX=True,phaseY=True)
    out.tileset("scene",1177,7,7,Sprite(atlas,19,25,4),[rule],layer=1)


def grove(out, masters, grass):
    with Image.open(masters / "bamboo-grove.png") as src:
        texture = np.asarray(src.convert("RGB"))
    def reflected(offset,n):
        k = offset % (2*n)
        return np.where(k < n, k, 2*n-1-k)
    # Local wall-relative coordinate along the run and distance back from it.
    # All slices are ordinary ID 36 with the exact 36x18 ground bounds.
    rows = 24
    start, wall_y = prototype(out.data,[dict(id=748,layer=1),dict(id=571,w=20),dict(id=36,dy=-5,w=20,h=5)])
    end, _ = prototype(out.data,[dict(id=750,layer=1),dict(id=571,dx=-19,w=20),dict(id=36,dx=-19,dy=-5,w=20,h=5)])
    def sample(i,j,x,y):
        u = x + (j-rows-i)*18
        v = y + (j-rows+i)*9
        rgb = texture[reflected(np.floor(2*v-176).astype(int),len(texture)),
                      reflected(np.floor(2*u+1810).astype(int),texture.shape[1])]
        fade = ramp((-v-u*.5-19)/30) * ramp((v+u*.5+430)/54)
        return rgb*fade[:,:,None] + grass(i,wall_y+j-rows)*(1-fade[:,:,None])
    rules = []
    for wall in (748,750,757,758,788):
        # Require clear lawn at the back and a floor at the wall. A strip
        # of painted forest cannot appear across the walkway between rooms.
        match = [dict(id=wall,layer=1),dict(id=571),dict(id=36,dy=-5,h=5)]
        rules.append(dict(match=match,dx=-1,dy=-rows,w=3,h=rows,phaseX=True))
    diamonds(out,36,64,rows,2,sample,rules)
    # Return the two ends of the grove to meadow before the wall stops.
    # The same corner IDs select end pieces on relocated bamboo lodges.
    def ends(i,j,x,y):
        u = i + y/18 - x/36
        v = j + y/18 + x/36
        column = i+(start-5 if i<8 else end-10)
        rgb = sample(column,j,x,y)
        taper = u if i<8 else 15-u
        taper += .36*np.sin(v*2.9) + .48*np.sin(v*1.33+u*.19)
        a = ramp((taper-.15)/5.0)[:,:,None]
        return a*rgb + (1-a)*grass(column,wall_y+j-rows)
    caps = []
    for wall,dx,col in ((748,-5,0),(750,-2,8)):
        caps.append(dict(match=[dict(id=wall,layer=1),dict(id=571),dict(id=36,dy=-5,h=5)],
                         dx=dx,dy=-rows,col=col,w=8,h=rows))
    diamonds(out,36,16,rows,2,ends,caps)


def sun(masters):
    # Reuse the window-light footprints of the painting, including the
    # reflected rim and occlusion by the wooden lattice. Keep the floor live.
    with Image.open(masters / "village-empty.png") as src:
        patch = src.crop((371,578,555,678)).convert("RGB")
    v = np.array(patch, np.float32)
    yy,xx = np.mgrid[:100,:184]
    def pool(x,y,w,h):
        return ramp((1-((xx-x)/w)**2-((yy-y)/h)**2)*1.8)
    keep = np.maximum(pool(64,69,57,25),pool(129,32,54,22))
    luminance = v[:,:,[0,1]].mean(axis=2)
    light = ramp((luminance-106)/121) * keep
    film = rgba(v*.48 + np.array([135,115,88]), 224*light)
    film = film.resize((352,192),Image.Resampling.LANCZOS)
    image = Image.new("RGBA",(768,432))
    image.alpha_composite(film,(150,204))
    a = np.asarray(image)[:,:,3]
    blur = Image.fromarray(np.minimum(a.astype(float)*3,255).astype('uint8'))
    base = Image.new("RGBA",image.size,(255,191,108))
    base.putalpha(blur.filter(ImageFilter.GaussianBlur(38)))
    base.alpha_composite(image)
    return Sprite(base,111,96,4)


def threshold(masters):
    """A pool of reflected light crossing matching doors in the hall."""
    with Image.open(masters / "village-empty.png") as src:
        patch = src.crop((441,778,598,941)).convert("RGB")
    pixels = np.array(patch, np.float32)
    y,x = np.mgrid[:163,:157]
    # Two diagonal clips isolate the visible floor around the doorway.
    v = y+x*.5
    light = ramp((pixels[:,:,0]-103)/120)*ramp((pixels[:,:,1]-65)/88)
    light *= ramp((v-124)/19)*ramp((v-137+np.clip(104-x,0,84))/18)
    light *= ramp((x-26)/42)*ramp((151-x)/36)*ramp((160-y)/20)
    light = Image.fromarray((light*150).astype(np.uint8)).filter(ImageFilter.GaussianBlur(.6))
    core = Image.new("RGBA",patch.size,(255,210,153))
    core.putalpha(light)
    film = Image.new("RGBA",(348,264))
    film.alpha_composite(core,(86,46))
    glow = Image.new("RGBA",film.size,(255,181,101))
    glow.putalpha(film.getchannel("A").filter(ImageFilter.GaussianBlur(24)))
    glow.alpha_composite(film)
    return Sprite(glow,89,102,2)


def floors(out, masters):
    # Compose texture and painted values in the authoring tool. Every output
    # cell is one finished 37x22 floor image, selected before drawing.
    entry = out.entries["scene"][571]
    w,h = entry["width"],entry["height"]
    k = entry["scale"]
    period = entry["period"]
    with Image.open(out.output / entry["grid"]) as src:
        stone = src.convert("RGBA")

    def emit(cols,rows,dx,dy,light,match):
        sheet = Image.new("RGBA",(cols*w,rows*h))
        shine = light.image
        if light.scale!=k:
            shine = shine.resize(tuple(v*k//light.scale for v in shine.size), Image.Resampling.LANCZOS)
        for j in range(rows):
            for i in range(cols):
                x,y = i+dx,j+dy
                u,v = x%period*w,y%period*h
                tile = stone.crop((u,v,u+w,v+h))
                coverage = tile.getchannel("A")
                left = k*(18*(y-x)-entry["x"]+light.x)
                top = k*(9*(x+y)-entry["y"]+light.y)
                tile.alpha_composite(shine.crop((left,top,left+w,top+h)))
                tile.putalpha(coverage)
                sheet.paste(tile,(i*w,j*h))
        out.tileset("scene",571,cols,rows,Sprite(sheet,entry["x"],entry["y"],k),
                    [dict(match=match,dx=dx,dy=dy,w=cols,h=rows)])

    emit(9,5,-4,-2,sun(masters),[dict(id=571,dx=-4,dy=-2,w=9,h=5),
        dict(id=757,dx=-4,dy=-3,w=9,layer=1),
        dict(id=781,dx=1,dy=3,layer=1),dict(id=783,dx=-2,dy=3,layer=1)])
    emit(4,4,-2,-2,threshold(masters),[dict(id=781,dx=1,layer=1),
        dict(id=783,dx=-2,layer=1),dict(id=571,dx=-2,dy=-1,w=4,h=2)])


def landscape(out, masters):
    grass = meadow(out)
    pond(out, masters, grass)
    lilies(out, masters)
    grove(out, masters, grass)
    floors(out, masters)
