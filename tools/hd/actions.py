"""Register new SMP poses against the original motions, including multi-event scenes."""
from __future__ import annotations

from functools import lru_cache

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from .assemble import layout_bounds, pieces, reference, split_assembly, split_grid
from .biome import contact
from .characters import EVENT_PARTS
from .collections import PARTS
from .legacy import Sprite
from .palette import match_green


# A clip with several columns uses the same step in each column. Offset zero
# refers to the event's grid anchor, regardless of a frame's drawing pivot.
MOTIONS = {
    2529:16, 2553:6, 2559:7, 2577:6, 2620:9, 2734:15,
    2861:14, 2875:8, 2884:8, 2892:13, 2931:13, 2987:32,
    3063:12, 3080:13, 3098:7, 3114:18, 3158:10, 3171:9,
    3194:11, 3210:15, 3225:18, 3302:23, 3351:21, 3410:35,
    3445:56, 3538:9, 3592:12, 3703:16, 3724:22, 3768:22,
    3812:17, 3832:13, 3845:29, 3932:51, 4006:10, 4027:38,
}
POSES = {
    "excavation": [3351,3352,3353,3354,3355,3356,3357,3358,3360,3361,3362,3363,3364,3365,3366,3367],
    "rising": [3445,3446,3447,3448,3449,3450,3451,3452,3453,3454,3455,3456,3457,3458,3459,3460],
    "bewildered": [3461,3462,3463,3464,3465,3466,3467,3468,3469,3470,3471,3472,3473,3474,3475,3476],
    "gathering": [3477,3478,3479,3480,3481,3482,3483,3485,3486,3487,3489,3490,3491,3492,3493,3494],
    "corridors": [3845,3861,3865,3873,4006,3982,3739,3318,3368,3369,3370,3371,3870,3863,3864,3319],
    "entry": [4027,4028,4029,4030,4031,4032,4033,4034,4035,4036,4037,4040,4042,4045,4046,4047],
    "extraction": [3932,3933,3934,3935,3936,3937,3938,3939,3940,3941,3942,3945,3950,3953,3956,3958],
    "triumph": [3960,3961,3963,3965,3968,3969,3970,3971,3972,3973,3974,3975,3976,3978,3979,3980],
    "recovery": [3495,3497,3498,3496,None,None,None,None,3592,3593,3594,3595,3596,3597,3598,3599],
    "sabre": [3600,3602,3603,3592,3832,3833,3834,3835,3836,3838,3839,3840,3841,3842,3843,3844],
    "toss": [3812,3813,3814,3815,3816,3817,3818,3819,3820,3821,3822,3823,3824,3825,3826,3827],
    "cutting": [3724,3725,3726,3727,3728,3729,3730,3731,3732,3734,3736,3741,3742,3743,3744,3745],
    "kitchen": [3768,3769,3770,3771,3772,3773,3774,3775,3776,3777,3778,3779,3780,3781,3782,3783],
    "braise": [3784,3785,3786,3787,None,3828,None,None,2529,2533,2535,2539,None,"stool",None,None],
    "accounting": [*range(2553,2566),None,None,None],
    "salute": [2734,2735,2736,2737,2738,2739,2740,2744,None,None,2741,2742,2743,2745,2746,2747],
    "remedies": [2577,2579,2581,None,3114,3118,3127,3225,2620,3214,3216,3222,3410,3411,3412,3413],
    "longmen": list(range(3302,3318)),
    "juggling": [3322,3323,3324,None,3703,3704,3705,3708,3709,3710,3711,3714,3716,3717,3718,None],
    "drinkers": [2861,2862,2866,2867,2868,2869,2871,2861,2875,2876,2877,2879,2881,2875,2876,2879],
    "guqin": [2892,2893,2894,2895,2896,2897,2898,2899,2900,2901,2902,2903,2904,2892,2897,2900],
    "rehearsal-green": [*range(2931,2943),None,None,None,None],
    "rehearsal": [*[None]*12,3372,3373,3374,3375],
    "stumble": [2987,2988,2989,2992,2993,2995,2996,2997,2998,2999,3002,3003,3005,3006,2987,2997],
    "serpent": [3063,3064,3065,3066,3067,3068,3069,3073,3098,3099,3100,3101,3102,3103,3104,3098],
    "manuscript": [3081,3082,3083,3084,3086,3087,3088,3089,3090,3091,3092,2884,2885,2887,2889,2890],
    "prayer": [3158,3159,3160,3161,3162,3163,3171,3172,3173,3174,3175,3176,3177,3178,3179,3158],
    "courtyard": [3194,3195,3196,3197,3198,3199,3200,3201,3202,3203,2891,2884,3080,3081,2875,3098],
}
TABLES = {
    2861:[(i,x-1,y) for i,x,y in PARTS[1229]],
    2884:[(1316,0,-2),(1317,0,-1),(1318,0,0)],
    2892:PARTS[1463],
    3302:PARTS[1229],
}


def frame_layout(first, step):
    if step not in range(MOTIONS[first]):
        raise ValueError(f"Invalid step {step} in SMP action {first}")
    if first == 2884:
        # The writer's right half never changes. The other event advances.
        return [(2883,0,0), (2884+step,0,-1)]
    return [(sid+step,x,y) for sid,x,y in EVENT_PARTS.get(first,[(first,0,0)])]


def projected(sprite, bounds, dx=0, dy=0):
    """Put a registered image on an arbitrary logical rectangle without rescaling it."""
    l,t,r,b = map(int,bounds)
    k = sprite.scale
    out = Image.new("RGBA", ((r-l)*k,(b-t)*k))
    out.alpha_composite(sprite.image, ((dx-sprite.x-l)*k,(dy-sprite.y-t)*k))
    return out


def over(canvas, sprite, bounds, dx=0, dy=0):
    l,t,*_ = bounds
    k = sprite.scale
    canvas.alpha_composite(sprite.image, ((dx-sprite.x-l)*k,(dy-sprite.y-t)*k))


def pose_art(masters, sheets):
    images = {}
    for name, ids in sheets.items():
        crops = split_grid(masters/f"set-{name}.png",4,len(ids)//4)
        for n,image in zip(ids,crops,strict=True):
            if n is None or n in images:
                continue
            images[n] = image
    return images


def position(image, bounds, k=4):
    l,t,r,b = map(int,bounds)
    return Sprite(image.resize(((r-l)*k,(b-t)*k),Image.Resampling.LANCZOS),-l,-t,k)


def visible(sprite, mask=None):
    if mask is None:
        mask = sprite.image.getchannel("A")
    elif isinstance(mask,np.ndarray):
        mask = Image.fromarray(mask)
    box = mask.getbbox()
    if not box:
        raise ValueError("Motion has no visible pixels")
    x,y,r,b = box
    return x-sprite.x,y-sprite.y,r-sprite.x,b-sprite.y


def key(sprite):
    # One replacement for every truly identical pose, including blank margins.
    return sprite.x,sprite.y,sprite.image.size,sprite.image.tobytes()


def rim(sprite, color, width=1):
    k = sprite.scale
    alpha = sprite.image.getchannel("A")
    outline = alpha.filter(ImageFilter.MaxFilter(1+2*round(width*k)))
    layer = Image.new("RGBA",alpha.size,color)
    layer.putalpha(outline.filter(ImageFilter.GaussianBlur(.32*k)))
    layer.alpha_composite(sprite.image)
    return Sprite(layer,sprite.x,sprite.y,k)


class Sequence:
    """Keep identical poses identical, split synchronized frames in map coordinates."""
    def __init__(self, data, out, first):
        self.data,self.out,self.first = data,out,first
        self.steps = range(MOTIONS[first])
        self.frames = [reference(data,frame_layout(first,j)) for j in self.steps]
        self.alias = {}
        seen = {}
        for j,source in enumerate(self.frames):
            self.alias[j] = seen.setdefault(key(source),first+j)

    def layout(self, j):
        return frame_layout(self.first,j)

    def emit(self, j, sprite):
        layout = self.layout(j)
        if len(layout) == 1:
            parts = {layout[0][0]:sprite}
        else:
            # Freeze the cut at the writer's sleeve. Only the brush hand
            # changes, while event 2883 remains on screen for the whole clip.
            cut = pieces(self.data,self.layout(0) if self.first == 2884 else layout)
            canvas = projected(sprite,layout_bounds(cut))
            parts = split_assembly(cut,canvas,sprite.scale)
        for sid,part in parts.items():
            if sid == 2884:
                sid += j
            if sid == 2883 and j:
                continue
            self.out.add("scene",sid,part,folder="events",lossless=True)


def read_sprite(out, sid):
    rec = out.entries["scene"][sid]
    with Image.open(out.output/rec["image"]) as im:
        return Sprite(im.convert("RGBA"),rec["x"],rec["y"],rec["scale"])


def on_table(seq, paintings, read):
    """Find the actor by subtracting the matching RLE furniture in map coordinates.

    Keep the painted desk still. Legacy poses duplicate part of the desk for
    overlap. A part with only tabletop pixels still needs its own drawing.
    """
    n = seq.first
    table = TABLES[n]
    src_table = reference(seq.data,table)
    placements = [(read(p.sid),p.dx,p.dy) for p in pieces(seq.data,table)]
    for j in seq.steps:
        source = seq.frames[j]
        box = tuple(map(int,source.bounds))
        base = projected(src_table,box)
        rgba = np.array(source.image)
        actor = (rgba[:,:,3] > 0) & (rgba!=np.asarray(base)).any(axis=2)
        if n == 2861:
            # The lower bench has a few different pixels at the left leg.
            actor[34:,:] = False
            actor[:,:3] = False
        sid = seq.alias[j]
        fg = position(paintings[sid],visible(source,actor))
        plate = Image.new("RGBA",tuple(d*4 for d in source.image.size))
        for sprite,dx,dy in placements:
            over(plate,sprite,box,dx,dy)
        # Only keep the opaque tabletop directly under the original event.
        # Including the furniture's outer shadow twice would darken the join.
        a = np.array(plate)
        a[(a[:,:,3]<250) | ~((rgba[:,:,3]>0).repeat(4,0).repeat(4,1))] = 0
        canvas = Image.fromarray(a)
        over(canvas,fg,box)
        sp = Sprite(canvas,source.x,source.y,4)
        if not j:
            fixed = sp
        if n == 2884:
            sp = limited_motion(fixed,sp,(-34,-54,-18,-26),.75)
        if n == 2892:
            sp = limited_motion(fixed,sp,(4,-38,29,-16),1.25)
        seq.emit(j,sp)

def limited_motion(fixed, moving, box, softness=1):
    """Replace a moving hand or sleeve while locking the rest of the painting."""
    k = fixed.scale
    l,t,r,b = box
    mask = Image.new("L",fixed.image.size)
    ImageDraw.Draw(mask).rectangle(((l+fixed.x)*k,(t+fixed.y)*k,
                                    (r+fixed.x)*k,(b+fixed.y)*k),255)
    mask = mask.filter(ImageFilter.GaussianBlur(softness*k))
    frame = projected(moving,fixed.bounds)
    return Sprite(Image.composite(frame,fixed.image,mask),fixed.x,fixed.y,k)


def performers(seq, paintings):
    n = seq.first
    for j,src in enumerate(seq.frames):
        sid = seq.alias[j]
        if sid in (2578,2580):
            k = 4
            # The blue and amber alternates trace exactly the prone pose.
            base = position(paintings[2579],(-11,-24,17,8),k)
            buf = projected(base,src.bounds)
            sp = rim(Sprite(buf,src.x,src.y,k),(104,192,232) if sid==2578 else (252,124,0))
        else:
            bounds = list(visible(src))
            if n == 2734:
                # The HD version shows a non-graphic bow over the same 15 steps.
                sid = {2744:2743,2748:2747}.get(sid,sid)
            if n == 2734 and sid >= 2743:
                p = np.asarray(src.image).astype(int)
                body = (p[:,:,3]>0) & ~((p[:,:,0]>140)&(p[:,:,1]<35)&(p[:,:,2]<35))
                bounds = list(visible(src,body))
            has_shadow = n not in (2553,3080,3098)
            if has_shadow and bounds[3]-bounds[1] >= 36:
                bounds[3] -= 2
            sp = position(paintings[sid],bounds)
            if n == 2553:
                if not j:
                    still = sp
                sp = limited_motion(still,sp,(-10,-42,5,-24),1.1)
            if n == 2559:
                if not j:
                    still = sp
                sp = limited_motion(still,sp,(-11,-45,13,-24),1.4)
            if n in (2931,3171):
                sp = match_green(seq.data,n+j,sp)
            if has_shadow:
                sp = contact(sp,width=.85,depth=.32,lift=2)
        seq.emit(j,sp)


def bake_actions(data,out,masters,font):
    from .gates import bake_gates
    from .motion_props import motion_props
    from .performances import bake_performances

    paintings = pose_art(masters,POSES)
    read = lru_cache(None)(lambda sid: read_sprite(out,sid))
    for n in (2553,2559,2577,2734,2861,2875,2884,2892,2931,2987,3063,3080,3098,3158,3171,3194,3302,3703):
        seq = Sequence(data,out,n)
        if n in TABLES:
            on_table(seq,paintings,read)
        else:
            performers(seq,paintings)
    motion_props(data,out,paintings,read,font)
    bake_performances(data,out,paintings,read)
    bake_gates(data,out,paintings)
    for sid in range(3372,3376):
        src = data.sprite("scene",sid)
        sp = contact(position(paintings[sid],visible(src)),depth=.26)
        out.add("scene",sid,sp,folder="events")
