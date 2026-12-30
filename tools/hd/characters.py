"""Painted SMP actors and event groups, independent of all combat archives."""
from __future__ import annotations

from PIL import Image
from .assemble import pieces, split_assembly, split_grid
from .biome import contact, fit
from .legacy import Sprite
from .palette import match_green


# Relative positions are in the original 36 x 18 isometric coordinate system.
def east(s,n):
    return [(s+i,0,i) for i in range(n)]

def right(s):
    return [(s,0,0),(s+1,-1,0)]

def north_square(s):
    return [(s,0,0),(s+1,-1,0),(s+2,-1,1),(s+3,0,1)]

EVENT_PARTS = {
    2847:right(2847),2849:east(2849,3),2852:right(2852),2854:right(2854),
    2857:east(2857,2),2859:right(2859),2954:right(2954),3040:east(3040,2),
    3050:east(3050,2),3180:east(3180,3),3395:east(3395,3),3406:east(3406,3),
    3721:east(3721,3),2731:east(2731,3),
    2545:right(2545),3142:[(3142,0,0),(3143,0,1),(3144,1,1),(3145,1,0)],
    3205:east(3205,2),3275:north_square(3275),3279:north_square(3279),
    3283:[(3283,0,0),(3284,-1,0),(3285,0,1)],3290:north_square(3290),
    3298:right(3298),3302:[(3302,0,0),(3325,0,1)],2883:[(2883,0,0),(2884,0,-1)],
    2892:[(2892,0,0),(2905,0,1),(2918,0,2)],3098:[(3098,0,0),(3105,0,1)],
    3724:[(3724,0,0),(3746,0,1)],3768:[(3768,0,0),(3790,0,1)],
    3225:[(3225,0,0),(3243,-1,0)],
    3845:[(3845,0,0),(3874,-1,0),(3903,-2,0)],
    4006:[(4006,0,0),(4016,-1,0)],4027:[(4027,0,0),(4065,-1,0)],
}


CAST = {
    "watch": [2570,2572,2573,2575,2585,2586,2587,2588,2589,2590,2591,2592,2593,2594,2595,2596],
    "constables": [2597,2598,2599,2600,2601,2602,2603,2604,2605,2609,2610,2611,2612,2632,2633,2634],
    "caravan": [2635,2629,2630,2631,2646,2649,2650,2651,2652,2653,2654,2655,2656,2657,2658,2662],
    "priors": [2665,2670,2674,2676,2677,2681,2682,2684,2685,2686,2688,2689,2690,2694,2695,2696],
    "porters": [2697,2701,2702,2703,2704,2705,2706,2707,2708,2709,2710,2712,2713,2714,2715,2716],
    "hermits": [2717,2718,2720,2722,2724,2725,2726,2727,2728,2729,2547,2569,2619,2952,2956,2957],
    "sentries": [2944,2946,2947,2948,2963,2965,2966,2967,2968,2970,2974,2975,2976,2978,2979,2980],
    "adepts": [2981,2982,2983,2985,2986,3021,3022,3025,3026,3027,3029,3030,3031,3032,3033,3034],
    "guests": [3035,3036,3037,3042,3044,3045,3046,3048,3049,3053,3055,3056,3058,3061,3075,3077],
    "outlaws": [3079,3093,3095,3096,3097,3112,3113,3132,3133,3134,3135,3136,3137,3138,3139,3140],
    "attendants": [3141,3146,3148,3150,3152,3153,3154,3156,3157,3183,3185,3186,3187,3188,3189,3190],
    "keepers": [3191,3192,3207,3208,3261,3262,3263,3264,3266,3300,3378,3380,3381,3382,3383,3384],
    "blademasters": [3385,3386,3387,3388,3389,3390,3391,3393,3394,3398,3400,3401,3402,3403,3404,3405],
    "ministers": [3409,3501,3502,3503,3504,3505,3506,3508,3509,3511,3512,3513,3514,3515,3516,3517],
    "ladies": [3518,3519,3520,3521,3523,3525,3526,3530,3531,3532,3533,3534,3535,3536,3537,3547],
    "messengers": [3548,3549,3550,3552,3553,3554,3563,3564,3565,3566,3567,3568,3569,3570,3571,3572],
    "guards": [3573,3574,3575,3576,3577,3578,3579,3580,3581,3582,3583,3584,3585,3586,3587,3588],
    "patrons": [3589,3590,3591,3608,3609,3611,3612,3613,3614,3615,3616,3617,3618,3619,3620,3621],
    "hunters": [3622,3623,3624,3625,3626,3627,3628,3629,3630,3632,3633,3983,3984,3986,3990,3993],
    "itinerants": [3995,3996,3997,3998,3999,4000,4001,4003,4004,4105,4106,4107,4108,4109,4111,4116],
    "abbots": [4117,4118,4119,4120,4123,4124,4126,4128,4368,4369,4370,4371,4372,4373,4374,4375],
    "chairs": [2847,2849,2852,2854,2857,2859,2954,3040,3050,3180,3395,3406,3721,3170,2731,3225],
    "dining": [2545,3142,3205,3275,3279,3283,3290,3298,3302,2861,2883,2892,3098,3724,3768,3081],
    "guardsmen": [4376,4377,4378,4379,4380,4381,4382,4383,4384,4385,4386,4387,4388,4389,4390,4391],
    "ambassadors": [4392,4393,4394,4395,4396,4397,4398,4399,4400,4401,4402,4403,4404,4405,4406,4407],
    "envoys": [4408,4409,4410,4411,4412,4413,4414,4415,4416,4417,4418,4419,4420,4421,4422,4423],
    "matrons": [4424,4425,4426,4427,4428,4429,4430,4431,4432,4433,4434,4435,4436,4437,4438,4439],
    "abbey": [4440,4441,4442,4443,4444,4445,4446,4447,4448,4449,4450,4451,4452,4453,4454,4455],
    "seekers": [4456,4457,4458,4459,4460,4461,4462,4463,4464,4465,4466,4467,4468,4469,4470,4471],
    "sashes": [4472,4473,4474,4475,4476,4477,4478,4479,4480,4481,4482,4483,4484,4485,4486,4487],
    "novices": [4488,4489,4490,4491,4492,4493,4494,4495,4496,4497,4498,4499,4500,4501,4502,4503],
    "warlords": [4504,4505,4506,4507,4508,4509,4510,4511,4512,4513,4514,4515,4516,4517,4518,4519],
    "pilots": [4520,4521,4522,4523,4524,4525,4526,4527,4528,4529,4530,4531,4532,4533,4534,4535],
    "heralds": [4536,4537,4538,4539,4540,4541,4542,4543,4544,4545,4546,4547,4548,4549,4550,4551],
    "proctors": [4552,4553,4554,4555,4556,4557,4558,4559,4560,4561,4562,4563,4564,4565,4566,4567],
    "assassins": [4568,4569,4570,4571,4572,4573,4574,4575,4576,4577,4578,4579,4580,4581,4582,4583],
    "wanderers": [4584,4585,4586,4587,4588,4589,4590,4591,4592,4593,4594,4595,4596,4597,4598,4599],
    "princesses": [4600,4601,4602,4603,4604,4605,4606,4607,4608,4609,4610,4611,4612,4613,4614,4615],
    "innkeepers": [4616,4617,4618,4619,4620,4621,4622,4623,4624,4625,4626,4627,4628,4629,4630,4631],
    "patriarchs": [4632,4633,4634,4635,4636,4637,4638,4639,4640,4641,4642,4643,4123,4124,4126,4128],
}


def scene_redraws(masters):
    """Optional Dragon scene sheets. Mirror the painting before fitting each SMP pivot."""
    art = {}
    abbess = masters / "set-scene-abbess.png"
    if abbess.is_file():
        # Miejue, her rear view, Emei disciple and Cheng Ying with the jade flute.
        art[2679], art[2681], art[2698], art[3622] = split_grid(abbess, 2, 2)
        art[2699] = art[2698].transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        art[3060] = art[3622].transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    swordswomen = masters / "set-scene-swordswomen.png"
    if swordswomen.is_file():
        # Yue Lingshan, her rear view and Dingxian's whole seat (2857+2858).
        art[3509], art[3583], art[2857], _ = split_grid(swordswomen, 2, 2)
        art[3571] = art[3509].transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    emei_mei = masters / "set-scene-emei-mei.png"
    if emei_mei.is_file():
        # Emei disciple from behind and Mei Chaofeng in her claw stance.
        art[2701], art[3553] = split_grid(emei_mei, 2, 1)
    jinhua = masters / "scene-jinhua-2614.png"
    if jinhua.is_file():
        # A local copy of H15's staff stance. Use SMP's dimensions and ground shadow.
        art[2644], = split_grid(jinhua, 1, 1)
    shi = masters / "set-shi-potian.png"
    if shi.is_file():
        # Scripts 375 and 392 show opposite facings of the same companion.
        art[2576], = split_grid(shi, 1, 1)
        art[3537] = art[2576].transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    return art


def actor_sprite(source,painting,k=4,*,shadow=True):
    """Ignore transparent animation gutters when sizing. Preserve the global pivot."""
    bounds=source.image.getchannel("A").getbbox()
    if not bounds:
        raise ValueError("An invisible actor requires a separate reference")
    x,y,r,b=bounds
    # A dithered oval at the feet is part of the old bounding box. Keep a
    # stable standing height and put the replacement shadow back underneath.
    w,h=r-x,b-y
    if shadow and h>=45 and w<42:
        h-=3
        y+=1
    im=painting.resize((w*k,h*k),Image.Resampling.LANCZOS)
    actor=Sprite(im,source.x-x,source.y-y,k)
    return contact(actor,width=.84,intensity=108,depth=.34,lift=2) if shadow else actor


def shi_potian(data, sid, pose):
    """Keep both standing poses the same height at their separate SMP pivots."""
    body = fit(pose, data.sprite("scene", sid), height=51, base=0)
    return contact(body, width=.84, intensity=108, depth=.34, lift=2)


def paint_group(data,sid,image):
    if 3575 <= sid <= 3578:
        body = actor_sprite(data.sprite("scene",sid),image,shadow=False)
        body = match_green(data,sid,body)
        return {sid:contact(body,width=.84,intensity=108,depth=.34,lift=2)}
    if sid in EVENT_PARTS:
        return split_assembly(pieces(data,EVENT_PARTS[sid]),image,4)
    return {sid:actor_sprite(data.sprite("scene",sid),image,shadow=sid not in (2861,3081))}


def bake_cast(data,out,masters,*,groups=None,redraws=None):
    redraws = redraws or {}
    for name in CAST if groups is None else groups:
        crops=split_grid(masters / f"set-{name}.png",4,4)
        if name == "guards":
            green = list(split_grid(masters / "set-guards-green.png",4,4))
        for slot,(sid,image) in enumerate(zip(CAST[name],crops,strict=True)):
            if name == "guards" and 3575 <= sid <= 3578:
                image = green[slot]
            if (name == "dining" and slot >= 8) or sid == 3225:
                continue  # Animated, including synchronized multi-event poses.
            # Last row of the final sheet repeats four already complete poses.
            if name=="patriarchs" and sid in (4123,4124,4126,4128):
                continue
            if sid in (4568,4570):
                continue  # identical to 4560 and 4562, handled by exact-byte reuse
            if sid == 3537 and sid in redraws:
                out.add("scene", sid, shi_potian(data, sid, redraws[sid]), folder="people")
                continue
            for i,sprite in paint_group(data,sid,redraws.get(sid, image)).items():
                out.add("scene",i,sprite,folder="people",
                        lossless=sid in redraws or sid in EVENT_PARTS or 3575 <= sid <= 3578)
