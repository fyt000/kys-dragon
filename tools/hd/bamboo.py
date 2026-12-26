"""Unproject the complete painted lodge into connected, reusable wall faces."""
from __future__ import annotations

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from .legacy import Sprite
from .terrain import grid

# Bits correspond to -X, +Y, +X, -Y on the *Dragon* grid. For example, 749
# connects the two cells to its left on the screen, 750 the two to its right.
BRANCHES = {
    748: 6, 749: 12, 750: 3, 751: 9, 752: 10, 753: 10, 754: 10, 755: 10, 756: 10,
    757: 5, 758: 5, 759: 5, 760: 5, 761: 13, 762: 5,
    763: 10, 764: 10, 765: 10, 766: 9, 767: 4, 768: 3, 769: 4, 772: 2, 773: 9,
    777: 9, 781: 5, 782: 5, 783: 5, 784: 2, 785: 12, 787: 1,
    788: 7, 789: 14, 790: 13, 791: 11,
}

# A lateral sample travels along one continuous run of cane. The crossbars at
# top and bottom are sloped slightly differently in the painting and on the grid.
def unproject(im, start, length, y, slope, height, width=288):
    return im.transform((width,224), Image.Transform.AFFINE,
                        (length/width, 0, start, slope*length/width, height/224, y),
                        Image.Resampling.BICUBIC)


def materials(im):
    dark = unproject(im, 1199, 155.4, 428.3, -.515, 113.0)
    light = unproject(im, 821, 198.0, 678.5, .517, 119.0)
    for face in (dark, light):
        # Clamp the repeating edges to fine vertical seams. This seam is well
        # away from the horizontal split between the placed sprites.
        a = np.array(face)
        n = 7
        weight = np.linspace(0, 1, n)[None,:,None]
        a[:, :n] = (1-weight)*a[:, -n:] + weight*a[:, :n]
        face.paste(Image.fromarray(a[:,:-n]).resize(face.size, Image.Resampling.LANCZOS))
    gate_l = unproject(im, 898, 34.0, 429.2, -.46, 117, 72)
    gate_r = unproject(im, 1008, 37, 377.7, -.46, 117.5, 72)
    gate_inner = unproject(im, 1046, 35, 799, .5, 115.0, 72)
    pane = unproject(im, 743, 35, 266.5, -.52, 112.0, 72)
    return [np.asarray(v) for v in (dark, light, gate_l, gate_r, gate_inner, pane)]


def joint(im):
    # This upright is shared by three intersecting planes in the painting.
    # Cut it only once, then overlap the end of each arm with it.
    post = im.crop((761,497,781,629)).resize((36,240),Image.Resampling.LANCZOS)
    alpha = Image.new("L", post.size)
    ImageDraw.Draw(alpha).polygon([(2,12),(16,2),(31,5),(35,12),(35,22),(32,29),
        (32,201),(35,210),(34,226),(28,233),(16,237),(2,230),(2,206),(5,200),
        (5,32),(2,26)],fill=255)
    post.putalpha(alpha.filter(ImageFilter.GaussianBlur(.7)))
    return post


def panel(sid, faces, post):
    period = 4 if sid in (752,753,757,758) else 1
    size = 112, 320
    yy, xx = np.mgrid[:size[1],:size[0]]
    x = (xx+.5)/4 - 14
    y = (yy+.5)/4 - 72
    bits = BRANCHES[sid]
    dark, light, gate_l, gate_r, interior, pane = faces
    def draw(i, j):
        # An entire 4-cell-long wall is sampled at once, before the half-cell
        # wings, corners and junctions are assigned to their original IDs.
        img = np.zeros((*x.shape,4),np.uint8)
        shade = np.zeros_like(x)
        for ray, side, slope in ((1,1,-.5), (8,-1,.5), (2,1,.5), (4,-1,-.5)):
            if not bits & ray:
                continue
            t = x*side
            v = (y - slope*x + 63) / 56
            inside = (t > -.32) & (t < 9.42) & (v >= 0) & (v < 1)
            if not np.any(inside):
                continue
            tex = dark if slope < 0 else light
            u = (x+9 + (j*18 if slope>0 else -i*18))/72
            if sid in (781,782,783,767,769,787):
                tex = gate_l if sid in (781,767,769) else gate_r
                u = (x+9.5)/19
            elif sid in (763,764,765,772,784):
                tex = interior
                u = (.5+x/19) if sid in (763,764,784) else (.5-x/19)
            elif sid in (754,755,756,759,760,762):
                tex = pane
                u = .5+x/19 if slope<0 else .5-x/19
            rows = (v[inside]*tex.shape[0]).astype(int)
            cols = (np.floor(u[inside]*tex.shape[1]).astype(int) % tex.shape[1])
            img[inside,:3] = tex[rows, cols, :3]
            img[inside,3] = 255
            # Contact darkens the floor around the sill. It is kept out of
            # the occluder, so the shadow cannot erase an actor's feet.
            distance = np.hypot(np.maximum(np.maximum(-t,t-9),0), y-slope*x+7)
            shade = np.maximum(shade, np.exp(-distance**2/28)*121)
        result = Image.new("RGBA",size,(22,14,21))
        result.putalpha(Image.fromarray(shade.astype(np.uint8)))
        result.alpha_composite(Image.fromarray(img))
        if bits not in (10,5):
            result.alpha_composite(post,(38,29))
        return result

    _, variants = grid(draw, size, period)
    # The ordinary ID should be able to repeat indefinitely without baking
    # rows of identical sun flecks into a mod's walls. Keep the bright face
    # of the painting exclusive to Dragon's optional four-cell strip.
    light = np.clip(dark[:,::-1].astype(np.float32) * [1.13,1.16,1.13] + [7,6,2],0,255).astype(np.uint8)
    return Sprite(draw(0,0),14,72,4),variants,period


def bamboo(data, out, masters):
    with Image.open(masters / "village-empty.png") as src:
        if src.size != (1672,941):
            raise ValueError("Expected the registered 1672x941 empty lodge")
        im = src.convert("RGB")
    faces = materials(im)
    post = joint(im)
    for sid in BRANCHES:
        if not data.sprite("scene", sid):
            continue
        sp, atlas, period = panel(sid, faces, post)
        mask = sp.image.getchannel("A").point(lambda a: 255 if a>=155 else 0)
        out.add("scene",sid,sp,folder="bamboo",occlusion=mask,grid=atlas,
                period=period,match_battle=True)
