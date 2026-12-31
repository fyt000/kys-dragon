"""MMAP landmarks and vegetation share their original footprints and draw depth."""
from __future__ import annotations

from math import isqrt

import numpy as np
from PIL import Image, ImageFilter

from .assemble import split_grid
from .legacy import Sprite, decode
from .palette import INDICES
from .terrain import soften

LANDMARKS = {
    "summits": [1362,1363,1374,1375,1376,1377,1381,1383,1386],
    "cloisters": [1390,1395,1404,1405,1406,1407,1408,1410,1412],
    "defiles": [1388,1399,1413,1417,1419,1420,1443,1446,1447],
    "monuments": [1360,1364,1365,1367,1378,1380,1385,1400,1403],
    "hamlets": [1354,1356,1357,1359,1366,1368,1369,1370,1371,1372,1373,1379,1382,1384,1389,1391],
    "outposts": [1392,1393,1394,1396,1397,1398,1401,1402,1409,1414,1415,1444,1445,1448,1449,1436],
    "enclaves": [1416,1418,1421,1422,1423,1348,1349,1352,1411],
    "rooftops": [1424,1425,1426,1427,1428,1429,1430,1431,1432,1433,1434,1435,1437,1438,1439,1440],
    "karst": [1194,1195,1196,1197,1198,1199,1200,1201,1202],
    "alpine": [1203,1204,1205,1206,1207,1208,1209,1210,1211],
    "hummocks": [1183,1184,1185,1186,1187,1188,1189,1212,1213],
    "dunelands": [1176,1177,1178,1179,1180,1181,1182,1242,1243],
    "sandstone": [1001,1002,1003,1004,1239,1240,1241,1244,1245],
    "caravanserai": [1005,1006,1007,1190,1191,1192,1193,1441,None],
}


def paintings(masters, sheets):
    for name,ids in sheets.items():
        size = isqrt(len(ids))
        crops = split_grid(masters/f"set-{name}.png",size,size)
        for sid,im in zip(ids,crops,strict=True):
            if sid is not None:
                yield sid,im


def indices(data,sid):
    raw = np.asarray(decode(data.raw("world",sid),INDICES).image)
    return np.where(raw[:,:,3]>0,raw[:,:,0].astype(int),256)


def registered(data,out,sid,image,folder="overworld"):
    src = data.sprite("world",sid)
    if image.size != tuple(d*4 for d in src.image.size) or not image.getbbox():
        raise ValueError(f"MMAP {sid} has the wrong canvas or no pixels")
    out.add("world",sid,Sprite(image,src.x,src.y,4),folder=folder)


def soft_contact(mask, radius=1):
    """Blur with transparent padding, fading to zero at the fixed canvas edge."""
    h,w = mask.shape
    pad = int(radius*3)+1
    a = soften(np.pad(mask,pad),((w+2*pad)*4,(h+2*pad)*4),radius)
    a = a[4*pad:-4*pad,4*pad:-4*pad]
    y,x = np.indices(a.shape,dtype=np.float32)
    edge = np.minimum(np.minimum(y+.5,h*4-y-.5),np.minimum(x+.5,w*4-x-.5))
    return a*np.clip(edge/(radius*6),0,1)


def profile(mask, radius=4):
    """Smooth the two borders where each screen column enters/leaves the shape."""
    valid = mask.any(0)
    columns = np.arange(mask.shape[1])
    if not valid.any():
        raise ValueError("Cannot fit a transparent landmark")
    kernel = np.hanning(radius*2+1)
    def smooth(v):
        a = np.interp(columns,columns[valid],v[valid])
        return np.convolve(np.pad(a,radius,mode="edge"),kernel/kernel.sum(),mode="valid").astype(np.float32)
    return smooth(mask.argmax(0)),smooth(len(mask)-mask[::-1].argmax(0))


def fit_ridge(ink,reference,summit=False):
    """Align the exposed sides of tall ridges where players pass behind them.

    Fit left and right independently, using neighboring rows for a smooth
    displacement. Leave the bottom of the painting fixed at the entrance.
    """
    pixels = np.asarray(ink.convert("RGBa"))
    alpha = pixels[:,:,3]>125
    left,right = profile((reference>.42).T,28)
    l,r = profile(alpha.T,28)
    h,w = alpha.shape
    y,x = np.indices((h,w),np.float32)
    along = np.clip((x-left[:,None])/np.maximum(1,right-left)[:,None],0,1)
    strength = np.clip((.87-y/h)/.20,0,1)
    if summit:
        # On temple peaks the top 36% contains the hall, steps and gate.
        # Only fit the cliff below them where it occludes a passing actor.
        strength *= np.clip((y/h-.36)/.12,0,1)
    # The outer fifth moves with its own side. Retain the internal gap
    # between pinnacles by interpolating a single monotonic transform.
    shift = (l-left)[:,None]*(1-along)+(r-right)[:,None]*along
    shift[:28] = shift[28]
    u = np.clip(x+strength*shift.clip(-28,28),0,w-1)
    i = u.astype(int)
    rows = np.arange(h)[:,None]
    a = pixels[rows,i]
    b = pixels[rows,np.minimum(i+1,w-1)]
    out = a+(b.astype(np.float32)-a)*(u-i)[:,:,None]
    return Image.frombytes("RGBa",(w,h),np.uint8(out).tobytes()).convert("RGBA")


def align_landmark(src,painted,sid,rigid,dune):
    """Register the painting on the original canvas at its original pivot."""
    w,h = src.image.size
    dims = w*4,h*4
    ink = painted.resize(dims,Image.Resampling.LANCZOS)
    # A per-column silhouette fit bends even a perfectly straight wall
    # wherever the old skyline crosses a roof, a tree or a gate. Buildings
    # and their courtyards must share one transform, including the eaves.
    if rigid:
        if sid in (1374,1407,1410):
            reference = soften(np.asarray(src.image)[:,:,3]>0,dims,.56)
            return fit_ridge(ink,reference,summit=True)
        return ink
    old = np.asarray(src.image)[:,:,3]>0
    reference = soften(old,dims,.56)
    if sid in (1201,1399,1419,1420,1446):
        ink = fit_ridge(ink,reference)
    original_top,original_bottom = profile(reference>.45,6)
    pixels = np.array(ink)
    top,bottom = profile(pixels[:,:,3]>125,8)
    y,x = np.indices((dims[1],dims[0]),dtype=np.float32)
    # Compare in logical units. Keep the base fully registered even on
    # a steep slope, where shifting it would encroach on the next cell.
    height = np.maximum(1,original_bottom-original_top)
    f = ((y-original_top)/height).clip(0,1)
    rise = (top-original_top).clip(-.4*height,.4*height)
    fall = (bottom-original_bottom).clip(-.4*height,.4*height)
    if 1354<=sid<=1449:
        # Keep the original limited fit on the natural landmarks in this bank.
        rise = rise.clip(-7,7)
        fall = fall.clip(-9,9)
    if dune:
        # A painted ridge runs uninterrupted between its endpoints. A
        # column-by-column warp would turn the ridge into a row of bumps.
        rise *= .08
        fall *= .10
    source_y = y + (1-f)**2*rise + f*f*fall
    source_y = np.clip(source_y,0,dims[1]-1)
    i = source_y.astype(int)
    a = pixels[i,np.arange(dims[0])]
    b = pixels[np.minimum(i+1,dims[1]-1),np.arange(dims[0])]
    rgb = a + (b.astype(np.float32)-a)*(source_y-i)[:,:,None]
    # Protect the surrounding tiles. Soft coverage follows the original
    # silhouette with a small allowance for painted grass and eaves.
    guard = soften(old,dims,.85)
    outside = np.clip((guard-.035)/.165,0,1)
    rgb[:,:,3] *= outside
    return Image.fromarray(np.rint(rgb).clip(0,255).astype(np.uint8))


def landmark(src,sid,painting):
    rigid = 1354<=sid<=1449 and sid not in (1388,1399,1419,1420,1446)
    dune = 1176<=sid<=1182 or sid in (1242,1243)
    image = align_landmark(src,painting,sid,rigid,dune)
    # The water in lakes and oases must belong to the same material family
    # as the ocean and river tiles below them.
    a = np.array(image)
    r,g,b = a[:,:,:3].astype(np.int16).transpose(2,0,1)
    # Blend only the contact material. Keep the occluding rock face,
    # trunks, gate posts and walls solid even at the bottom of the sprite.
    solid = np.asarray(src.image)[:,:,3]>0
    y = np.arange(a.shape[0],dtype=np.float32)[:,None]
    if dune:
        # The crest hides actors. Keep the sky-facing edge firm and blend
        # the foot gradually into the wind-ripple layer.
        top,bottom = profile(solid.repeat(4,1),8)
        t = np.clip((y-4*top)/np.maximum(1,4*(bottom-top)),0,1)
        edge = soft_contact(solid,2.65)
        a[:,:,3] = np.uint8(a[:,:,3]*np.clip((edge-.20)*1.63+(1-t)*.48,0,1))
        a[:,:,:3] = (.82*a[:,:,:3]+.18*np.array([211,162,100])).clip(0,255)
    else:
        if rigid:
            # Only the narrow strip of lawn below the trunks meets the
            # surrounding terrain. Measure it on the new painting itself.
            _,foot = profile(a[:,:,3]>125,8)
            near = np.clip((y-foot+16)/14,0,1)
        else:
            _,foot = profile(solid.repeat(4,1),8)
            near = np.clip((y-4*foot+68)/38,0,1)
        edge = np.clip((1-soft_contact(solid,2.7))*2.1,0,1)
        leaf = np.clip((g-b-12)/24,0,1)*np.clip((g-r+12)/25,0,1)
        snow = np.clip((np.minimum(r,g)-124)/56,0,1)*np.clip((b-r+14)/19,0,1)
        if 1190<=sid<=1193 or 1202<=sid<=1207:
            # The painted snow apron can include a dark rectangular rim.
            # Dissolve the entire outer lip, including its outline.
            snow = np.maximum(snow,edge)
            lower = np.clip((4*foot-y-4)/14,0,1)
            if sid<=1193:
                # Cut away the painted outline of these shallow snow shelves.
                lower *= np.clip((soft_contact(solid,1.05)-.45)*3,0,1)
            a[:,:,3] = np.uint8(a[:,:,3]*lower)
        trim = (leaf+snow).clip(0,1)*near
        tint = leaf*near
        a[:,:,:3] = np.clip(a[:,:,:3]+tint[:,:,None]*([83,104,60]-.96*a[:,:,:3])*.66,0,255)
        a[:,:,3] = np.uint8(a[:,:,3]*(1-trim*edge*.94))
    if sid in (1005,1006,1007,1377,1378,1379,1388,1397,1404,1417,1423):
        water = ((b-np.maximum(r,g)-12)/65.).clip(0,1)
        tone = np.stack((r*.75+12,g*.62+b*.32+25,b*.66+26),2)
        if sid in (1005,1006,1007):
            # Shallow oasis water shares the cool green of the shore.
            water = np.clip((b-r-24)/42.,0,1)
            tone = np.stack((r*.63+5,g*.55+b*.15+14,b*.44+g*.22+6),2)
        weight = water[:,:,None]
        a[:,:,:3] = (weight*tone+(1-weight)*a[:,:,:3]).clip(0,255)
    return Image.fromarray(a)


def bake_landmarks(data,out,masters):
    for n,im in paintings(masters,LANDMARKS):
        registered(data,out,n,landmark(data.sprite("world",n),n,im))
    # The small red map marker is a flat primitive in the original.
    mark = data.sprite("world",1442)
    if len(mark.image.getcolors())!=1:
        raise ValueError("Expected single color MMAP 1442")
    registered(data,out,1442,Image.new("RGBA",tuple(4*z for z in mark.image.size),mark.image.getpixel((0,0))))

TREES = {
    "orchards": [1008,1009,1010,1011,1012,1013,1014,1015,1016,1099,1100,1101,1102,1103,1107,1108],
    "conifers": [1017,1018,1019,1020,1021,1022,1023,1024,1025,1026,1027,1028,1029,1030,1031,1032],
    "redmaples": [1034,1035,1036,1037,1038,1039,1040,1041,1042,1043,1044,1045,1046,1047,1048,1049],
    "palmgrove": [1125,1126,1127,1128,1129,1130,1131,1132,1133,1134,1135,1136,1137,1138,1139,1140],
    "snowpine": [1081,1082,1083,1084,1085,1086,1087,1088,1089,1090,1091,1092,1093,1094,1095,1096],
    "evercanopy": [1109,1110,1111,1112,1113,1114,1115,1118,1119,1120,1121,1122,1123,1124,1097,1098],
    "windswept": [1033,1050,1051,1104,1105,1106,1141,1142,1143,1144,1145,1077,1078,1080,1079,1070],
    "desertlife": [1157,1158,1159,1160,1161,1162,1163,1164,1167,1168,1169,1170,1171,1172,1173,1174],
    "desertbranch": [1175,1214,1215,1216,1217,1218,1219,1220,1221],
    "palms": [1071,1072,1073,1074,1075,1076,1116,None,None],
}


def tree_masks(sid,indices):
    """Separate each original contact shadow before measuring foliage and trunks."""
    p = indices
    y,x = np.indices(p.shape)
    if 1081<=sid<=1098:
        # Light grey becomes white foliage at the top of the snowbound trees.
        shade = (y>=p.shape[0]*.65)&(p>=99)&(p<=108)
    elif 1070<=sid<=1080 or 1146<=sid<=1175 or 1214<=sid<=1238:
        # Gray-green cactus stems use several of the grass palette indices.
        shade = (p>=190)&(p<=197)
    elif sid<=1051 and sid>=1034:
        shade = (p>=193)&(p<=199)
    else:
        shade = (p>=180)&(p<=187)
    return ((p<256)&~shade),shade


def forest_tile(data,sid,im):
    src = data.sprite("world",sid)
    p = indices(data,sid)
    solid,shade = tree_masks(sid,p)
    l,t,r,b = Image.fromarray(solid).getbbox()
    dims = tuple(d*4 for d in src.image.size)
    tile = Image.new("RGBA",dims)
    # Tinted soil and snow shadows are semi-transparent to keep the
    # underlying diamond continuous, including beside roads and water.
    if shade.any():
        if 1081<=sid<=1098:
            color = (39,48,73)
        elif (193<=p[shade]).any():
            color = (60,32,19)
        else:
            color = (19,27,9)
        tile = Image.new("RGBA",dims,color)
        tile.putalpha(Image.fromarray(np.uint8(soft_contact(shade,1.1)*105)))
    if 1071<=sid<=1076:
        # This sheet includes a sand-colored shadow. Discard it before
        # registration, using the original indexed footprint instead.
        arr = np.array(im)
        red,green,blue = arr[:,:,:3].astype(int).transpose(2,0,1)
        sand = (red>140)&(red>green+12)&(blue<green)&(np.arange(im.height)[:,None]>.62*im.height)
        arr[sand,3] = 0
        im = Image.fromarray(arr)
        im = im.crop(im.getchannel("A").point(lambda v: 255 if v>140 else 0).getbbox())
    tree = im.resize(((r-l)*4,(b-t)*4),Image.Resampling.LANCZOS)
    tree.putalpha(tree.getchannel("A").point(lambda v: max(0,round((v-16)*255/239))))
    if 1017<=sid<=1033 or 1052<=sid<=1069 or 1222<=sid<=1238:
        # Some pine boughs are a fraction of a pixel thinner after fitting.
        # Reinforce them only over the original canopy, leaving the gaps
        # between trees transparent. Use the local foliage color at the edge.
        mask = soften(solid[t:b,l:r],tree.size,.52)
        spread = tree.convert("RGBa").filter(ImageFilter.GaussianBlur(.92)).convert("RGBA")
        rim = np.asarray(tree.getchannel("A").filter(ImageFilter.MaxFilter(3)))
        spread.putalpha(Image.fromarray(np.uint8(.83*mask*rim)))
        spread.alpha_composite(tree)
        tree = spread
    tile.alpha_composite(tree,(l*4,t*4))
    return tile


def forest(data,out,masters):
    from .assemble import pieces,reference,split_assembly
    from .actions import projected
    trees = dict(paintings(masters,TREES))
    # A path cuts the continuous forest in half. Keep the two cut sides
    # straight even when a map uses them individually against a full canopy.
    layout = [(1116,0,0),(1117,-1,1)]
    original = reference(data,layout,"world")
    united = trees.pop(1116).resize(tuple(d*4 for d in original.image.size),Image.Resampling.LANCZOS)
    cut = split_assembly(pieces(data,layout,"world"),united,4)
    for sid,part in cut.items():
        registered(data,out,sid,projected(part,data.sprite("world",sid).bounds),"forest")

    # Paired sets share the crowns and trunks. The RLE shade colors,
    # offsets and widths change with the underlying material.
    for n in range(1052,1070):
        trees[n] = trees[n-18]
    for n in range(1222,1239):
        trees[n] = trees[n-205]
    for n in range(1146,1157):
        trees[n] = trees[{1155:1080,1156:1079}.get(n,n-76)]
    for sid,im in trees.items():
        registered(data,out,sid,forest_tile(data,sid,im),"forest")


def bake_overworld(data,out,masters):
    from .collections import reuse
    bake_landmarks(data,out,masters)
    forest(data,out,masters)
    reuse(data,out,"world","world",[1165,1166])


def register_shared_frames(data,out):
    """Project byte-matched scene aliases back onto their MMAP canvases.

    Scene animation strips can have extra transparent padding and contact
    shadows. World sorting derives depth from the historical canvas itself.
    Never inherit a larger scene canvas or let a shadow change this key.
    """
    from .actions import projected
    from .legacy import header

    for sid,entry in out.entries["world"].items():
        w,h,x,y = header(data.raw("world",sid))
        k = entry["scale"]
        if (entry["width"],entry["height"],entry["x"],entry["y"])==(w*k,h*k,x,y):
            continue
        if sid<3501 or "grid" in entry or "occlusion" in entry:
            raise ValueError(f"Unexpected MMAP geometry {sid}")
        with Image.open(out.output/entry["image"]) as source:
            sprite = Sprite(source.convert("RGBA"),entry["x"],entry["y"],k)
        image = projected(sprite,(-x,-y,w-x,h-y))
        original_ink = np.asarray(sprite.image.getchannel("A"),np.float32).sum()
        if not image.getbbox() or np.asarray(image.getchannel("A"),np.float32).sum()<.90*original_ink:
            raise ValueError(f"MMAP {sid} loses too much ink when registering the scene alias")
        entry.update(width=w*k,height=h*k,x=x,y=y,category="overworld",image=out.put(f"mmap/{sid}",image))
