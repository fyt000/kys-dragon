"""One-time initialization of Dragon's environment metadata.

The original artwork and ID ranges informed these heuristics. Maintain the
reviewed JSON and atlases per picture, including each new floor tile.
"""
from __future__ import annotations

from collections import Counter
from io import BytesIO
import json
from pathlib import Path
from zipfile import ZipFile, ZipInfo

import numpy as np
from PIL import Image, ImageFilter

from .architecture import CAVES, WINDOW, WOOD_WINDOW, vault_ceiling, wall_line
from .biome_surfaces import surface_record
from .collections import MUD_BASE, WATER_BASE
from .landscape import shore_cases
from .overworld import LANDMARKS
from .pack import Pack, checked_path, write_changed, write_json
from .terrain import ground_materials, quadrants, repeatable, rgba, sample, soften
from .world_surface import ROADS

# The numeric order is part of the public mask format. Only mixed-material
# pictures need masks. All other pictures carry a single type in the index.
KINDS = ("none", "grass", "sand", "snow", "water", "soil", "paving", "floor",
         "cave", "wall", "tree", "object", "person", "rock", "road", "lily")
FIELDS = ("meadow", "dunes", "powder", "waves")
LIGHT = ("canopy", "cloud", "glints", "mist")
WEATHER = ("ridges", "frost", "foam", "puddles")
CAVERN = ("embers", "slate", "ochre", "crag")
GUIDES = ("BIOMES.md", "PORTING.md")
MAP_BANKS = ("scene", "battle", "world")
SIZE = 512
DUNES = {*LANDMARKS["dunelands"], 1244, 1245}

# Centers measured on the registered replacement canvases, in logical
# pixels from top left. Export offsets from the actual record's pivot.
# A row of votive candles shares one broad spill around its smaller flames.
SOURCES = {
    1262: (25, 27, 54), 1292: (24, 13, 53), 1321: (24, 27, 54),  # braziers
    1277: (14, 13, 51), 1298: (15, 11, 49), 1472: (14, 12, 56),
    1348: (16, 13, 57), 1349: (16, 13, 57), 1350: (16, 13, 57),
    1484: (18, 15, 52), 1485: (19, 15, 52),
    1745: (17, 7, 39), 1746: (17, 8, 40),
    2426: (3, 1, 29), 2427: (6, 9, 34),
    2448: (2, 7, 54), 2449: (11, 7, 54), 2451: (11, 6, 54),
    **{sid: (20, 5, 62) for sid in range(2490, 2494)},
}

# Registration points on the painted MMAP canvases (percent of width and
# height). Export pivot-relative logical coordinates for other renderers.
# Each mark is a window, doorway or lamp under an awning. A map may place
# the same sprite repeatedly without a separate list of map coordinates.
WINDOWS = {
    1354: ((59, 37), (69, 43)), 1356: ((64, 41),), 1357: ((49, 39), (67, 48)),
    1360: ((55, 49),), 1362: ((40, 27),), 1363: ((31, 18),),
    1364: ((24, 51), (55, 29), (79, 55)), 1365: ((46, 55),),
    1366: ((30, 54), (47, 37), (62, 38)), 1367: ((30, 41), (65, 35)),
    1368: ((53, 33), (63, 37)), 1369: ((53, 41),), 1370: ((50, 41), (61, 50)),
    1371: ((33, 48), (64, 42), (76, 40)), 1372: ((37, 43),),
    1373: ((40, 34), (64, 42)), 1374: ((49, 26),),
    1375: ((31, 39), (47, 32)), 1376: ((31, 63), (46, 31)),
    1377: ((72, 46),), 1378: ((52, 43),), 1379: ((21, 64), (62, 74)),
    1380: ((61, 43), (72, 51)), 1381: ((45, 30),), 1382: ((56, 44),),
    1383: ((49, 42), (67, 44)), 1384: ((54, 37), (68, 55)),
    1385: ((33, 46), (57, 37), (71, 51)), 1386: ((48, 35),),
    1389: ((27, 56), (67, 44)), 1390: ((54, 28),), 1391: ((56, 34),),
    1392: ((31, 50), (60, 41), (73, 51)), 1393: ((55, 42),), 1394: ((47, 54),),
    1395: ((39, 52), (53, 23)), 1396: ((43, 43), (58, 35)), 1397: ((36, 44),),
    1398: ((53, 35), (68, 38)), 1400: ((37, 30), (60, 32)), 1401: ((34, 45),),
    1402: ((42, 50),), 1403: ((28, 47), (57, 26)), 1404: ((69, 75),),
    1405: ((46, 33),), 1406: ((41, 34),), 1407: ((45, 28),),
    1408: ((46, 32), (62, 37)), 1409: ((36, 39), (64, 37)), 1410: ((45, 25),),
    1412: ((37, 32), (52, 26)), 1413: ((52, 29),),
    1414: ((34, 39), (52, 29), (69, 37)), 1415: ((64, 50),),
    1416: ((48, 38),), 1417: ((27, 73), (49, 60)), 1418: ((50, 51),),
    1422: ((32, 48), (43, 36), (44, 71), (65, 65)), 1423: ((44, 43), (57, 39)),
    1424: ((31, 48), (56, 65), (77, 55)), 1425: ((25, 55),),
    1426: ((47, 65), (74, 46)), 1427: ((27, 50), (67, 49)),
    1428: ((45, 64), (69, 51)), 1429: ((24, 48), (35, 60), (47, 46)),
    1430: ((48, 53), (76, 55)), 1431: ((72, 63),), 1432: ((54, 57),),
    1433: ((27, 52), (65, 51)), 1434: ((34, 55),), 1435: ((26, 51), (53, 60)),
    1436: ((49, 50),), 1437: ((36, 58),), 1438: ((64, 60),), 1439: ((57, 56),),
    1440: ((64, 61),), 1441: ((36, 52),), 1443: ((55, 30),),
    1444: ((28, 51), (59, 38)), 1445: ((29, 62), (62, 62)),
    1447: ((43, 52), (74, 45)), 1448: ((52, 53),), 1449: ((47, 33), (67, 49)),
}


def texture_fields(masters):
    """Make continuous map-space fields. Retain gradients across tile edges."""
    for group,names in (("fields",FIELDS),("light",LIGHT),("weather-details",WEATHER),
                        ("cavern-fields",CAVERN)):
        for name,swatch in zip(names,quadrants(masters/f"guide-{group}.png"),strict=True):
            if name=="meadow" and (masters/"guide-meadow.png").is_file():
                # The dedicated painting supplies short upright blades. Keep
                # the green midpoint of the v1 field for existing renderers.
                with Image.open(masters/"guide-meadow.png") as meadow:
                    swatch = np.asarray(meadow.convert("RGB"),np.float32)
                swatch = (swatch-swatch.mean(axis=(0,1)))*1.35+[92,151,86]
            field = repeatable(swatch)
            img = Image.fromarray(np.uint8(np.clip(field,0,255)))
            img = img.resize((SIZE,SIZE),Image.Resampling.LANCZOS)
            if group=="light" or name in ("foam", "puddles"):
                img = img.convert("L")
            yield name+".png",img


def accent_sheet(path):
    """Register the transparent painting to the kit's 4 × 4 contact sheet."""
    with Image.open(path) as source:
        image = source.convert("RGBA")
    # The first row of the master leaves extra room for the lantern tassels.
    if image.size!=(1254,1254):
        raise ValueError("Expected the registered 1254 × 1254 accent master")
    cuts = (0,432,690,968,1254)
    cells = []
    atlas = Image.new("RGBA",(512,512))
    for i in range(16):
        x,y = i%4,i//4
        part = image.crop((round(x*image.width/4),cuts[y],round((x+1)*image.width/4),cuts[y+1]))
        alpha = np.array(part.getchannel("A"))
        bounds = Image.fromarray(alpha>110).getbbox()
        if not bounds:
            raise ValueError(f"Missing accent sprite {i}")
        alpha[alpha<18] = 0
        part.putalpha(Image.fromarray(alpha))
        part = part.crop(bounds)
        part.thumbnail((120,120),Image.Resampling.LANCZOS)
        cells.append(part)
        atlas.alpha_composite(part,(x*128+64-part.width//2,y*128+64-part.height//2))
    return atlas,cells


def lotuses(cells):
    """Different density, placement and flower colors along both axes."""
    sheet = Image.new("RGBA",(7*160,7*112))
    for y in range(7):
        for x in range(7):
            seed = 37*x+71*y+11*x*y
            part = cells[4+(seed%4)]
            width = 87+seed%34
            height = round(part.height*width/part.width)
            plant = part.resize((width,height),Image.Resampling.LANCZOS)
            px = 80-width//2+seed%29-14
            py = 84-height+seed%21-10
            shade = Image.new("RGBA",(160,112),(2,26,28))
            alpha = Image.new("L",shade.size)
            alpha.paste(plant.getchannel("A"),(px-2,py+4))
            shade.putalpha(alpha.filter(ImageFilter.GaussianBlur(3)).point(lambda a:a*3//5))
            shade.alpha_composite(plant,(px,py))
            sheet.alpha_composite(shade,(x*160,y*112))
    return sheet


def rim_sheet(stone):
    """Forty-six connected coping pieces plus a transparent interior.

    The bevel lies on the water side of the join. This keeps each neighboring
    ground tile drawable unchanged, even where the outer shore is one cell wide.
    """
    masks = [0]
    sheet = Image.new("RGBA",(8*144,6*72))
    yy,xx = np.indices((72,144),np.float32)
    x,y = (xx+.5)/4-18,(yy+.5)/4-9
    u,v = .5+y/18-x/36,.5+y/18+x/36
    coords = (u,1-u,v,1-v)
    inside = (np.abs(x)*.5+np.abs(y)<=9.45)
    for slot,(edges,corners,_) in enumerate(shore_cases(),1):
        bits = edges
        ds = np.stack([d if edges&(1<<i) else np.ones_like(u) for i,d in enumerate(coords)])
        for a,b in corners:
            bits |= 16 << (2*a+b-2)
            d = np.maximum(coords[a],coords[b])
            ds[a] = np.minimum(ds[a],np.where(coords[a]>=coords[b],d,1))
            ds[b] = np.minimum(ds[b],np.where(coords[b]>coords[a],d,1))
        masks.append(bits)
        distance,edge = ds.min(0),ds.argmin(0)
        along = np.where(edge<2,v,u)
        front = edge%2==1
        grain = sample(stone,along*.38+edge*.105,distance*.9)
        moss = np.clip((grain[...,1]-95)/55,0,1)
        d = distance + (grain[...,0]-128)*.00032
        joint = np.abs((along*2+.5+.032*np.sin(d*23))%1-.5)
        cut = np.clip((joint-.018)*35,0,1)
        shade = .57+.43*cut
        shade *= np.where(d < .023,1.34,np.where(d < .161,1.05,np.where(d < .188,1.38,.48)))
        shade *= np.where(front,.9,1.03)
        color = (grain*.52 + [50,46,42])*shade[...,None]
        color += moss[...,None]*[-6,3,-10]
        edge_width = np.where(front,.211,.275)
        opacity = np.clip((edge_width+.018-d)*36,0,1)
        waterline = .65*np.clip((edge_width+.12-d)*10,0,1)
        color = np.where((d<edge_width)[...,None],color,[8,34,31])
        tile = rgba(color,np.maximum(opacity,waterline)*inside*255)
        sheet.paste(tile,((slot%8)*144,(slot//8)*72))
    return masks,sheet


def classify_ground(data,bank,sid,size):
    """Apply the same DOS color tests as the Dragon terrain painter."""
    source = data.sprite(bank,sid).image
    r,g,b,a = np.asarray(source,np.float32).transpose(2,0,1)
    solid = a>0
    grass, sand, soil, water, snow, _ = ground_materials(r, g, b, solid, sid)
    weights = [soften(mask&solid,size,.48) for mask in (grass,sand,snow,water,soil)]
    codes = np.uint8(np.argmax(weights,axis=0)+1)
    if 399<=sid<=477:
        # The dark grey ramp on these icy banks is a vertical rock face.
        codes[codes==KINDS.index("soil")] = KINDS.index("rock")
    return codes


def classify(data,pack,bank,sid,entry):
    folder = entry["image"].split("/")[1]
    if bank=="scene":
        if sid==493 and folder=="props":
            return "paving"
        if sid in (494,495) and folder=="props":
            # Both stones have the same silhouette but sit in different
            # ground. Only the backing joins the adjacent water or marsh.
            rgb = np.asarray(pack.image(entry["image"]).convert("RGB"),np.int16)
            color, material = (WATER_BASE,"water") if sid==494 else (MUD_BASE,"soil")
            backing = np.max(np.abs(rgb-color),axis=2) <= 10
            return np.where(backing,KINDS.index(material),KINDS.index("rock")).astype(np.uint8)
        # Opaque black void fillers must stay black, including at night.
        if sid in (0,1702,1941,2115,3529):
            return "none"
        if 2204<=sid<=2219:
            raw = np.asarray(data.sprite(bank,sid).image)
            cover = vault_ceiling(raw)
            if np.array_equal(cover,raw[:,:,3]>0):
                return "none"
            size = entry["width"],entry["height"]
            cap = soften(cover,size,.33)/np.maximum(.01,soften(raw[:,:,3]>0,size,.33))
            return np.where(cap>.5,0,KINDS.index("wall")).astype(np.uint8)
        if folder=="paving" or sid in (571,578):
            if (531<=sid<=543 or 675<=sid<=678 or 683<=sid<=686 or 690<=sid<=693):
                return "cave"
            if (306<=sid<=313 or sid in (330,694) or 544<=sid<=551 or 565<=sid<=591 or 621<=sid<=623):
                return "floor"
            if 637<=sid<=674:
                # The marsh painter follows the DOS green edge inside the
                # diamond. Compare both weights so transparent padding cannot
                # introduce a dark outline along a shared grass edge.
                src = np.asarray(data.sprite(bank,sid).image)
                land = src[:,:,1] > src[:,:,0]
                solid = src[:,:,3] > 0
                size = entry["width"],entry["height"]
                return np.where(soften(land&solid,size,.4) > soften(~land&solid,size,.4),
                                KINDS.index("grass"), KINDS.index("soil")).astype(np.uint8)
            if sid in (497,636) or 521<=sid<=530:
                return "soil"
            return "paving"
        if folder in ("building","bamboo","walls"):
            return "wall"
        if folder=="rock":
            return "cave"
        if folder=="grove" or sid in (2365,2366):
            return "tree"
        if folder in ("people","walk"):
            return "person"
    if folder=="ground":
        return classify_ground(data,bank,sid,(entry["width"],entry["height"]))
    if folder=="forest":
        return "tree"
    if folder=="surface":
        if 873<=sid<=894:
            # Rock paintings partly replace the original foam footprint.
            # Use the painted water pixels on this already identified coast
            # overlay. No runtime screen-color tests touch characters or UI.
            with Image.open(pack.root/entry["image"]) as img:
                r,g,b,_ = np.asarray(img.convert("RGBA"),np.int16).transpose(2,0,1)
            return np.where((g>r+30)&(b>r+30),KINDS.index("water"),KINDS.index("rock")).astype(np.uint8)
        if sid<=731:
            return "sand"
        if sid in (732,733,908,909):
            return "snow"
        if 839<=sid<=845:
            return "object"
        if sid in ROADS or 851<=sid<=872:
            return "road"
        return "rock"
    if folder=="travel":
        return "person"
    return "object"


def binding(data,pack,bank,sid,entry):
    if data.crc(bank,sid)!=entry["source"]:
        raise ValueError(f"Stale {bank} source record {sid}")
    result = dict(id=sid,source=entry["source"])
    mask = None
    kind = classify(data,pack,bank,sid,entry)
    if isinstance(kind,np.ndarray):
        with Image.open(pack.root/entry["image"]) as image:
            visible = np.asarray(image.convert("RGBA"))[:,:,3]>=128
        values = np.bincount(kind[visible].ravel(),minlength=len(KINDS))
        if not values.sum():
            raise ValueError(f"{bank} {sid} has no visible material")
        if np.count_nonzero(values)>1:
            mask = kind
        kind = KINDS[values.argmax()]
    result["kind"] = KINDS.index(kind)
    if bank=="scene":
        if sid in SOURCES:
            u,v,radius = SOURCES[sid]
            result.update(lightX=u-entry["x"], lightY=v-entry["y"], radius=radius)
            if sid in (1484,1485):
                result["power"] = 118
            if sid in (2448,2449,2451):
                result["sconce"] = True
        if sid==1284:
            # Hang from the projecting right peg, only on outdoor ground.
            result.update(lantern=2,lightX=10,lightY=-23,radius=57)
        # End posts can carry a fixture but have no paper of their own.
        panes = {754,755,756,759,760,762,763,764,765,781,782,783}
        if sid in WINDOW|WOOD_WINDOW|panes:
            result["window"] = True
        if sid in (767,769,781):
            result.update(lantern=1,lightX=-3,lightY=-42,radius=55)
        if sid in (763,764,784):
            result.update(lantern=1,lightX=3,lightY=-42,radius=61)
        if sid in (754,755,756,759,760,762):
            result.update(lantern=4,lightX=0,lightY=-43,radius=41)
        if sid==1177:
            result["aquatic"] = True
        if sid==179:
            result["pond"] = True
    elif bank=="world":
        if 399<=sid<=477 and mask is not None and np.any(mask==KINDS.index("rock")):
            result["iceBank"] = True
        if 839<=sid<=845:
            result["flat"] = True
        if 851<=sid<=872:
            result["bridge"] = True
        if sid in DUNES:
            result["dune"] = True
        if sid in WINDOWS:
            result["settlement"] = True
            result["lights"] = []
            with Image.open(pack.root/entry["image"]) as im:
                alpha = im.convert("RGBA").getchannel("A")
            for u,v in WINDOWS[sid]:
                x = round(alpha.width*u/(100*entry["scale"]))
                y = round(alpha.height*v/(100*entry["scale"]))
                if alpha.getpixel((x*entry["scale"], y*entry["scale"]))<128:
                    raise ValueError(f"Unregistered light on MMAP {sid} at {u},{v}")
                result["lights"].append([x-entry["x"], y-entry["y"]])
    return result,mask


def interior_binding(data,record):
    """Register a finish on a matching SMP record, independent of its map."""
    sid = record["id"]
    kind = KINDS[record["kind"]]
    item = dict(id=sid,source=record["source"])
    if kind=="floor":
        if sid in (587,694):
            # These are ordinary carpets too. Only a connected patch
            # bounded by slate and void can show hot rock at runtime.
            finish = "hearth"
        elif 306<=sid<=313 or sid==330 or 544<=sid<=551 or 572<=sid<=575 or 579<=sid<=586:
            finish = "carpet"
        elif 576<=sid<=577 or 588<=sid<=590 or 621<=sid<=623:
            finish = "wood"
        else:
            finish = "stone"
    elif kind=="cave":
        if 675<=sid<=678 or 690<=sid<=693:
            finish = "ochre"
        elif 683<=sid<=686:
            finish = "slate"
        else:
            family = next((f for a,b,f in CAVES if a<=sid<=b),None)
            if family is None:
                return None  # The light brown paving also appears outdoors.
            finish = "slateFace" if family==1 else "ochreFace"
    elif kind=="wall" and record.get("window"):
        # Short bamboo posts hold lanterns but do not project a whole pane.
        plane = wall_line(np.asarray(data.sprite("scene",sid).image)[:,:,3]>0)
        if not plane:
            return None
        item["slope"] = 1 if plane[0]>0 else -1
        finish = "paper" if sid in WOOD_WINDOW or sid<=787 or sid==835 else "grille"
    else:
        return None
    return dict(item,finish=finish)


def relief_field(image,scale,sid,tree=False):
    """Two samples per logical pixel, aligned with the native receiver grid.

    R is the response to directional moonlight, G is the coverage of painted
    ground, B marks still water inside a landmark. None of these channels is
    alpha. An actor can still disappear behind the full registered cutout.
    """
    w,h = 2*image.width//scale,2*image.height//scale
    if w<1 or h<1:
        raise ValueError(f"Empty relief canvas for MMAP {sid}")
    rgba = image.convert("RGBA").resize((w,h),Image.Resampling.LANCZOS)
    r,g,b,a = np.asarray(rgba,np.float32).transpose(2,0,1)
    solid = a>=128
    # Work with premultiplied luminance. Uncovered RGB can contain arbitrary
    # colors from WebP decoding. Require substantial opaque support below a
    # crest so thin tree trunks and isolated petals don't turn into stars.
    def blur(values,radius):
        layer = Image.fromarray(values.clip(0,255).astype(np.uint8))
        return np.asarray(layer.filter(ImageFilter.GaussianBlur(radius)),np.float32)

    def above(values,dx,dy):
        return np.pad(values,((dy,0),(dx,0)))[:h,:w]

    luma = (r+2*g+b)*.25*a/255
    cover = np.clip((blur(a,2)-37)/128,0,1)
    close = np.maximum(0,luma-above(luma,1,2)-9)
    glow = blur(luma,1)
    broad = np.maximum(0,glow-above(glow,3,5)-14)
    crest = (.48*close+.23*broad)*cover
    y,x = np.indices((h,w),np.float32)
    y += .5
    x += .5
    rise = h-solid[::-1].argmax(axis=0)-y
    contact = np.zeros_like(a)
    water = np.zeros_like(a)
    if tree:
        canopy = np.clip((.86-y/h)*4,0,1)*np.clip((rise-1)/8,0,1)
        crest *= canopy*np.clip((g-r+18)/38,0,1)*1.08
    else:
        # The original isometric base lies along the bottom of the canvas.
        # Prioritize the lower skirt on steep peaks. The upper edges of a
        # low camp are grass too, except where pine trees break the skyline.
        inset = w*.25-np.abs(x-w*.5)*.5-np.abs(y-h+w*.25)
        depth = np.minimum(inset,rise)
        skirt = np.clip(1.25-depth/min(36,w*.15),0,1)
        steep = h>w*.72
        near = np.clip((y/h-.45)*6,0,1) if steep else 1
        if sid in DUNES:
            # Sand continues under a low ridge on both sides. Keep the
            # bright lip, then taper into actual substrate and cast shadow.
            pad = 30
            interior = blur(np.pad(a,pad),9)[pad:-pad,pad:-pad]
            contact = np.clip((249-interior)/96,0,1)
            crest.fill(0)
            # At 4x the material pass samples the lower-right texel, at
            # 2x it samples a box average. A filtered alpha cutoff here
            # leaves isolated unshaded dots along diagonal dune edges.
            if scale==4:
                alpha = np.asarray(image.convert("RGBA").getchannel("A"))
                solid |= alpha.reshape(h,2,w,2).max(axis=(1,3))>=128
        elif 1190<=sid<=1193 or 1202<=sid<=1207:
            # A snow shelf or alpine peak has a painted white skirt. Only
            # fade the light, cool pixels near the foot of each column.
            # Keep dark rock faces, vertical snow streaks and the crest.
            snow = np.clip((np.minimum(r,g)-92)/74,0,1)*np.clip((b-r+18)/24,0,1)
            hem = np.clip(1.5-rise/(17 if sid>=1202 else 11),0,1)
            contact = hem*snow*np.clip((y/h-.51)*9,0,1)
        elif sid in (1001,1002,1003,1004,1208,1209,1239,1240,1241):
            # Sandstone crags have an outlined diamond, smaller boulders
            # have an irregular patch of sand. A short taper hides the ink
            # at the very edge, a longer one keeps the scattered pebbles.
            crag = sid in (1208,1209)
            hem = np.clip(1.36-rise/(18 if crag else min(15,h*.23)),0,1)
            sand = np.clip((g-53)/76,0,1)*np.clip((r-b-18)/54,0,1)
            outline = np.clip(1.5-rise/4,0,1)
            contact = np.maximum(outline,hem*sand)*np.clip((y/h-.55)*8,0,1)
        elif sid in (1356,1357,1359,1424,1425,1426,1427):
            snow = np.clip((b-r+6)/16,0,1)*np.clip((b-g+15)/20,0,1)
            contact = skirt*np.clip((y/h-.51)*10,0,1)*snow
        elif sid in (1354,1368,1369,1370,1393,1409,1415,1419,1420,1444,1445):
            contact = skirt*np.clip((b-55)/50,0,1)*np.clip((r-b-14)/45,0,1)*near
        elif sid!=1447:
            turf = np.clip((g-b-9)/18,0,1)*np.clip((g-r+22)/17,0,1)
            foliage = np.clip((g-r-18)/18,0,1)*np.clip((g-b-34)/28,0,1)
            turf *= 1-foliage
            if not steep:
                turf *= np.clip((g-44)/36,0,1)
            contact = turf*np.maximum(skirt,np.clip(1.1-rise/28,0,1))*near
            if sid in WINDOWS and not steep:
                # Trees outside a courtyard wall can be the same green as
                # its lawn. Only the ground below their trunks should fade.
                contact *= np.clip((12-rise)/8,0,1)
        if sid in (1005,1006,1007,1377,1378,1379,1397,1404,1415,1417,1423):
            water = np.clip((np.minimum(g,b)-r-25)/42,0,1)
            if sid in (1377,1404,1417):
                water *= np.clip((y/h-.53)*12,0,1)
        crest *= (1-contact)*(1-water)*np.clip((rise-3)/15,0,1)
        if not steep:
            crest *= 1-.84*np.clip((8-inset)/8,0,1)
        if h<35:
            crest.fill(0)
    result = np.stack((crest,contact*255,water*255),axis=2)
    result[~solid] = 0
    return np.uint8(np.rint(result).clip(0,255))


class MaskSheet:
    """Pack repeated 4× mixed-material masks once across the two banks."""
    width = 2048

    def __init__(self,*,relief=False):
        self.relief = relief
        self.images = {}
        self.x = self.y = self.h = 0

    def place(self,pixels):
        h,w = pixels.shape[:2]
        if (not w or not h or pixels.dtype != np.uint8 or
                pixels.shape[2:]!=((3,) if self.relief else ()) or
                (not self.relief and pixels.max()>=len(KINDS))):
            raise ValueError("Invalid biome mask")
        key = (w,h,pixels.tobytes())
        if key not in self.images:
            if self.x+w>self.width:
                self.x = 0
                self.y += self.h
                self.h = 0
            if w>self.width or self.y+h>=8192:
                raise ValueError("Material atlas overflow")
            self.images[key] = [self.x,self.y,w,h]
            self.h = max(self.h,h)
            self.x += w
        return self.images[key]

    def image(self):
        if self.relief:
            image = Image.new("RGB",(self.width,max(1,self.y+self.h)))
            for (w,h,blob),(x,y,_,_) in self.images.items():
                image.paste(Image.frombytes("RGB",(w,h),blob),(x,y))
            return image
        # The Windows SDL_image grayscale decoder rounds some low codes down.
        # Store RGB triplets and a decoder check strip outside every mask.
        image = Image.new("L",(self.width,max(1,self.y+self.h)+1))
        for (w,h,blob),(x,y,_,_) in self.images.items():
            image.paste(Image.frombytes("L",(w,h),blob),(x,y))
        for code in range(len(KINDS)):
            image.putpixel((code,image.height-1),code)
        return image.convert("RGB")


def write_guides(destination):
    docs = Path(__file__).resolve().parents[2] / "docs/artwork"
    for name in GUIDES:
        write_changed(destination/name, (docs/name).read_bytes())


def write_surfaces(path, surfaces):
    # One line per sprite keeps long contact arrays compact and easy to diff.
    lines = ['{"version":1,"density":2']
    for bank in MAP_BANKS:
        if bank in surfaces:
            entries = (json.dumps(row, separators=(",",":")) for row in surfaces[bank])
            lines.append(f',"{bank}":[\n' + ",\n".join(entries) + "\n]")
    write_changed(path, ("".join(lines)+"}\n").encode())


def bake_kit(data,pack: Pack,masters: Path,destination: Path,archive=False,*,kits=None):
    from .biome import Kits
    from .surfaces import swatches
    art = dict(texture_fields(masters))
    codes,art["rims.png"] = rim_sheet(repeatable(swatches(masters/"dragon-materials.png",4)[1]))
    art["accents.png"],cells = accent_sheet(masters/"guide-accents.png")
    art["lotus.png"] = lotuses(cells)
    index = dict(version=1,tile=[36,18],materials=list(KINDS),rims=codes,
                 lotusPivot=[19,25],world=[],scene=[])
    # Leave the strict version-1 manifest usable by earlier renderers.
    interiors = dict(version=1,scene=[])
    surfaces = dict(scene=[], world=[])
    if kits:
        # The four bays are already continuous. Wrap only along the wall.
        basalt = Kits(kits).face("mountain-cave",50,(512,208))
        art["basalt.png"] = Image.fromarray(np.uint8(basalt))
        interiors["basalt"] = True
    masks = MaskSheet()
    relief = MaskSheet(relief=True)
    panes = MaskSheet(relief=True)
    counts = Counter()
    for (bank,sid),entry in sorted(pack.entries.items()):
        if bank not in ("scene","world") or (bank=="world" and entry["image"].startswith("art/inventory/")):
            continue
        record,mask = binding(data,pack,bank,sid,entry)
        finish = interior_binding(data,record) if bank=="scene" else None
        if finish:
            interiors["scene"].append(finish)
        if mask is not None:
            record["mask"] = masks.place(mask)
        folder = entry["image"].split("/")[1]
        field = None
        if bank=="world" and sid<=1449 and folder in ("overworld","forest"):
            with Image.open(pack.root/entry["image"]) as image:
                field = relief_field(image,entry["scale"],sid,folder=="forest")
            if field.any():
                record["relief"] = relief.place(field)
            else:
                field = None
        kind = KINDS[record["kind"]]
        surface = surface_record(data,pack,bank,entry,record,kind,finish,panes,field)
        surfaces[bank].append(surface)
        counts[kind] += 1
        index[bank].append(record)
    if not (index["world"] or index["scene"]):
        raise ValueError("The pack has no world or scene art for biome bindings")
    art["masks.png"] = masks.image()
    if relief.images:
        art["relief.png"] = relief.image()
    if panes.images:
        art["panes.png"] = panes.image()
    for name,im in art.items():
        blob = BytesIO()
        im.save(blob,"PNG")
        write_changed(destination/name,blob.getvalue())
    write_json(destination/"biome.json",index)
    write_json(destination/"interiors.json",interiors)
    write_surfaces(destination/"surfaces.json", surfaces)
    write_guides(destination)
    files = sorted([*art,"biome.json","interiors.json","surfaces.json",*GUIDES])
    if archive:
        target = destination.with_name(destination.name+".zip")
        with ZipFile(target,"w") as z:
            for name in files:
                z.writestr(ZipInfo("biomes/"+name),checked_path(destination,name).read_bytes())
    return dict(world=len(index["world"]),scene=len(index["scene"]),interiors=len(interiors["scene"]),
                masks=len(masks.images),
                relief=len(relief.images),panes=len(panes.images),terrain=counts,rims=len(codes),files=files)
