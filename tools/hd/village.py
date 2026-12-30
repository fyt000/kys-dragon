"""Recipes for 小村, the opening script and the road to 青城派."""
from __future__ import annotations

from io import BytesIO
from zipfile import ZipFile

from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

from .assemble import DETAILS, FURNITURE, split_grid, pieces, split_assembly
from .biome import add_scene, contact, fit, registered


def index_text(archive):
    return {int(key): tuple(map(int, values.split(","))) for key, values in
            (line.split(":") for line in archive.read("index.txt").decode("utf-8-sig").splitlines() if ":" in line)}


def walking(data, out, kits):
    with ZipFile(kits.root / "chess-walk.zip") as walks:
        anchors = index_text(walks)
        if "sprites@2x" not in walks.namelist() or len(anchors) != 28:
            raise ValueError("Expected four 7-frame walking strips at 2x")
        for frame, (x, y) in anchors.items():
            im = Image.open(BytesIO(walks.read(f"{frame}.webp"))).convert("RGBA")
            sp = contact(registered(im, x*2, y*2+7), width=.86, intensity=122, depth=.36, lift=3)
            sid = data.walk_start + frame
            if data.sprite("scene", sid):
                out.add("scene", sid, sp, folder="walk", lossless=False)


def candle(table, frame):
    """Keep wood and candlestick registered while only the flame moves."""
    img = Image.new("RGBA", (112, 144))
    img.alpha_composite(table.resize((108,93), Image.Resampling.LANCZOS), (2,51))
    light = Image.new("RGBA", img.size)
    pen = ImageDraw.Draw(light)
    pen.ellipse((19,35,93,104), fill=(255,171,67,72))
    img.alpha_composite(light.filter(ImageFilter.GaussianBlur(12)))
    pen = ImageDraw.Draw(img)
    pen.ellipse((41,67,71,78), fill=(92,42,15),outline=(234,176,81),width=2)
    pen.ellipse((47,65,65,74), fill=(197,126,55))
    pen.rectangle((51,30,61,70),fill=(145,31,17))
    pen.rectangle((52,30,55,68),fill=(235,68,30))
    pen.ellipse((51,28,61,33),fill=(255,154,74))
    tip = [54,60,57,52][frame]
    pen.polygon([(tip,5+frame%3*3),(63,21),(61,28),(55,30),(50,25),(51,17)],fill=(255,150,37))
    pen.ellipse((53,16,59,27),fill=(255,246,181))
    return img


def roses(data, out, masters):
    plants = list(split_grid(masters / "garden-plants.png",4,4))
    rockery = list(split_grid(masters / "garden-stones.png",2,2))
    for sid,i in ((1168,12),(1169,15),(1174,14),(1175,13)):
        sp = fit(plants[i], data.sprite("scene",sid), height=32 if i!=14 else 28, base=2)
        add_scene(out,sid,contact(sp,width=.87,intensity=118,depth=.28),"hedge")
    for sid in (1177,1178):
        original = data.sprite("scene",sid)
        if sid == 1177:
            # This original ID occurs both on lawns and in the water.
            # Give the single, reusable picture a low mossy stone footing.
            bed = fit(rockery[1], original, height=18, base=4)
            add_scene(out,sid,contact(bed,width=.85,depth=.29,lift=2),"hedge")
            continue
        # Different climbers have different silhouettes. Use each variant's
        # own alpha to hide the player, never the silhouette of the base PNG.
        frames = []
        for im in plants[:12]:
            plant = ImageEnhance.Brightness(im).enhance(.89)
            sp = split_assembly(pieces(data,sid),plant,4,shadow=True)[sid]
            frames.append(sp)
        w,h = frames[0].image.size
        atlas = Image.new("RGBA",(w*4,h*4))
        order = [1,7,9,5, 10,3,0,8, 2,11,4,6, 5,9,1,7]
        for i,n in enumerate(order):
            atlas.paste(frames[(n+sid)%12].image,((i%4)*w,(i//4)*h))
        out.add("scene",sid,frames[sid%12],grid=atlas,period=4,folder="hedge",match_battle=True)


def village(data, out, masters, kits):
    furniture = list(split_grid(masters / "village-furniture.png", 4, 4))
    details = list(split_grid(masters / "village-details.png", 4, 4))
    lodge = list(split_grid(masters / "lodge-objects.png", 3, 3))
    replacements = dict(zip((1235,1224,1244,1295,1277,2473,1284,1177,1296),lodge))
    roses(data,out,masters)
    for layouts, images in [(FURNITURE, furniture), (DETAILS, details)]:
        for layout, im in zip(layouts, images, strict=True):
            sid = layout if isinstance(layout,int) else layout[0][0]
            if sid in (1143,1144,1168,1169,1174,1175,1177,1178,1250):
                continue
            if sid in replacements:
                im = ImageEnhance.Brightness(replacements[sid]).enhance(.91)
            else:
                im = ImageEnhance.Color(im).enhance(.81)
                im = ImageEnhance.Brightness(im).enhance(.92)
            shadows = sid < 2400
            result = split_assembly(pieces(data, layout), im, 4, shadow=shadows)
            for i, sprite in result.items():
                add_scene(out, i, sprite, "village")
    for frame in range(4):
        sid = 2490+frame
        sp = registered(candle(furniture[4],frame), 52, 149)
        add_scene(out, sid, contact(sp), "village")

    actors = split_grid(masters / "village-characters.png", 4, 2)
    for sid, im in zip((2549,4125,3043,3610,3019,3020,2964,1303),actors,strict=True):
        # The transparent sheet includes all seven complete figures and the
        # closed chest. The original foot shadows occupied the last few rows.
        h = {2549:52,4125:51,3043:48,3610:51,3019:50,3020:50,2964:51,1303:28}[sid]
        sp = fit(im,data.sprite("scene",sid),height=h,base=3 if sid != 1303 else 0)
        add_scene(out,sid,contact(sp, width=.94, intensity=126, depth=.4), "people",lossless=False)
