"""Draw the reference objects as placed. The exports retain every physical ID."""
from __future__ import annotations

from PIL import Image, ImageEnhance
from .biome import add_scene, contact
from .assemble import reference, split_grid, split_assembly, pieces
from .characters import shi_potian
from .legacy import Sprite, drawable


def along(first, count, direction=(0,1)):
    a,b = direction
    return [(first+i,i*a,i*b) for i in range(count)]


def across(first,count):
    return along(first,count,(-1,0))


def table(first):
    return [(first,0,0),(first+1,0,1),(first+2,-1,1),(first+3,-1,0)]


# Relative offsets observed in the original map, independent of scene number.
PARTS = {
    1204:along(1204,3), 1207:along(1207,3,(1,0)),
    1211:[(1211,0,0),(1212,-1,0),(1213,0,-1)],
    1229:[(1229,0,0),(1230,0,1),(1231,1,1),(1232,1,0)],
    1239:along(1239,2), 1241:along(1241,2), 1272:table(1272),
    1286:along(1286,3)+[(1289+i,-1,i) for i in range(3)],
    1313:across(1313,3), 1322:across(1322,3), 1326:along(1326,3),
    1329:along(1329,3)+[(1332+i,1,i) for i in range(4)]+[(1336,0,3)],
    1345:across(1345,2), 1351:[(1351,0,0),(1352,0,-1),(1353,-1,0),(1354,-1,-1)],
    1357:[(1357,0,0),(1358,1,0),(1359,1,1),(1360,1,2),(1361,0,2)],
    1364:along(1364,3)+[(1367+i,1,i) for i in range(3)],
    1370:along(1370,2),1372:across(1372,2),1374:along(1374,3),1377:across(1377,2),
    1379:table(1379),1440:across(1440,2),1446:along(1446,3),
    1460:across(1460,3),1463:along(1463,3),1468:along(1468,3),
    1620:along(1620,2),1740:along(1740,2,(-1,1)),
    1771:along(1771,2),1773:along(1773,2,(-1,1)),1806:along(1806,2,(0,-1)),
    2170:along(2170,3),2173:across(2173,3),2180:along(2180,2,(0,-1)),
    2327:across(2327,2),2329:across(2329,2),2369:along(2369,2),
    2461:[(2461,0,0),(2462,0,-1),(2463,0,1)],
    2479:along(2479,2),2485:along(2485,3),
}

# Repeating records have their own source CRC even when they share a painting.
SHEETS = {
    "drifts": [1794,1795,1796,1797,1798,1799,1800,1801,1802,1803,3559,3560,3561,3562,4026,3527],
    "silk": [2464,2465,2466,2467,2468,2469,2470,2471,3555,3556,3557,3558,2638,2639,2640,2641],
    "travelers": [2568,2571,2574,2583,2613,2614,2615,2636,2637,2642,2647,2648,2659,2667,2671,2679],
    "pilgrims": [2687,2698,2699,2711,2945,3024,3028,3039,3047,3054,3057,3060,3062,3076,3094,3147],
    "disciples": [3149,3151,3155,3184,3193,3379,3392,3399,3507,3522,3551,3631,3985,3992,3994,4005],
    "townsfolk": [4115,2548,2550,2566,2567,2576,2584,2606,2607,2608,2616,2617,2618,2643,2644,2645],
    "fittings": [1196,1197,1198,1199,1200,1201,1202,1203,1204,1207,1210,1211,1217,1218,1219,1220],
    "cabinets": [1221,1222,1223,1225,1226,1227,1228,1229,1233,1234,1238,1239,1241,1243,1245,1246],
    "hall": [1247,1248,1249,1252,1253,1255,1256,1257,1258,1260,1261,1262,1269,1270,1271,1272],
    "house": [1276,1278,1279,1280,1281,1282,1283,1285,1286,1292,1293,1294,1297,1298,1299,1300],
    "temple": [1302,1304,1305,1306,1307,1308,1309,1310,1311,1312,1313,1319,1320,1321,1322,1325],
    "palace": [1326,1329,1337,1338,1339,1340,1341,1345,1348,1349,1350,1351,1355,1356,1357,1362],
    "workshop": [1363,1364,1370,1372,1374,1377,1379,1385,1386,1387,1388,1389,1390,1391,1392,1393],
    "inn": [1437,1438,1440,1446,1449,1450,1451,1455,1456,1457,1458,1459,1460,1463,1468,1471],
    "relics": [1466,1467,1472,1473,1474,1475,1476,1477,1478,1480,1481,1484,1485,1620,1740,1742],
    "cave": [1743,1744,1745,1746,1747,1748,1749,1750,1751,1752,1753,1754,1755,1756,1757,1758],
    "prison": [1760,1761,1764,1765,1766,1767,1768,1770,1771,1773,1804,1805,1806,1850,1851,2035],
    "library": [2170,2173,2178,2180,2231,2232,2286,2287,2288,2326,2327,2329,2331,2332,2333,2336],
    "shrines": [2365,2366,2367,2368,2369,2461,2485,2488,2402,2403,2405,2406,2407,2411,2412,2414],
    "tools": [2415,2418,2419,2420,2421,2422,2424,2425,2426,2427,2430,2431,2432,2433,2434,2435],
    "meals": [2436,2437,2438,2439,2440,2443,2445,2446,2448,2449,2451,2455,2456,2457,2458,2459],
    "ornaments": [2460,2472,2475,2476,2477,2478,2479,2481,2482,2483,2484,493,494,495,2233,2315],
    "wild": [1143,1144,1145,1146,1147,1148,1149,1150,1151,1152,1153,1154,1155,1156,1157,1158],
    "marsh": [1159,1160,1161,1162,1163,1179,1180,1181,1182,1183,1184,1185,1186,1188,1190,1195],
    "evergreen": [1394,1395,1396,1397,1398,1399,1400,1401,1402,1403,1404,1405,1406,1407,1622,1813],
    "orchard": [1814,1815,2182,2183,1858,1859,1860,1861,2289,2290,2291,2292,1787,1788,1789,3274],
    "snowbound": [1775,1776,1777,1778,1779,1780,1781,1782,1783,1784,1785,1786,1790,1791,1792,1793],
    "hedgerow": [1164,1165,1166,1167,1170,1171,1172,1173,1176,1187,1189,1191,1192,1193,1194,1502],
    "blooms": [2316,2317,2318,2319,2320,2321,2322,2323,2324,2325,2428,2339,3168,3169,3348,3349],
    "planters": [953,954,955,956,957,958,959,960,961,3376,3350,3524,3528,3829,3830,3831],
    "stones": [1486,1487,1488,1489,1490,1491,1492,1493,1494,1495,1496,1497,1498,1499,1500,1501],
}


def reference_page(data, ids, columns=4, rows=4, bank="scene", w=250, h=240):
    page = Image.new("RGBA",(columns*w,rows*h),(49,61,65,255))
    for i,key in enumerate(ids):
        layout = PARTS.get(key,key) if bank == "scene" else key
        pic = reference(data,layout,bank).image
        if bank == "scene" and key >= 4368 and pic.getbbox():
            pic = pic.crop(pic.getbbox())
        scale = min((w-36)/pic.width,(h-36)/pic.height,6)
        pic = pic.resize((max(1,round(pic.width*scale)),max(1,round(pic.height*scale))),Image.Resampling.NEAREST)
        page.alpha_composite(pic,(i%columns*w+(w-pic.width)//2,i//columns*h+(h-pic.height)//2))
    return page


def references(data, destination):
    destination.mkdir(parents=True,exist_ok=True)
    for name,ids in SHEETS.items():
        reference_page(data,ids).save(destination / (name+".png"))

# A thin glass vial or hanging scroll has no shadow underneath it. Character
# shadows never enter wall masks. All silhouettes are fitted in logical units.
ACTORS = {i for group in ("travelers","pilgrims","disciples","townsfolk") for i in SHEETS[group]}
HANGING = {1620,2233,2315,2415,2418,2419,2420,2421,2422,
           2448,2449,2451,2475,2476,2478,2484,3524,3830,3831}
TREES = {i for group in ("evergreen","orchard") for i in SHEETS[group]} - {3274}


def scene_cutout(data, sid, art, *, scale=4):
    src = data.sprite("scene",sid)
    im = ImageEnhance.Color(art).enhance(.84)
    if sid in ACTORS:
        # Some actors stand in very wide animation frames. Position according
        # to the actual painted bounds while retaining the original origin.
        x,y,r,b = src.image.getbbox()
        im = art.resize(((r-x)*scale,(b-y)*scale),Image.Resampling.LANCZOS)
        actor = Sprite(im,src.x-x,src.y-y,scale)
        return {sid:contact(actor,width=.84,intensity=108,depth=.34,lift=2)}
    if 1143 <= sid <= 1163:
        # These tufts form solid barriers, including the single-tile gates at
        # 金龙帮 and 钓鱼岛. Keep the painted silhouette and original footing
        # so adjacent clumps meet and a missing clump reads as an opening.
        w,h = src.image.size
        im = im.resize((w*scale,h*scale),Image.Resampling.LANCZOS)
        tuft = Sprite(ImageEnhance.Brightness(im).enhance(.78),src.x,src.y,scale)
        return {sid:contact(tuft,width=.85,depth=.28)}
    if sid in TREES:
        # The source contains very wide crowns. Avoid exceeding their
        # original footprint on roads, bridges and around the doors.
        w,h = src.image.size
        im = ImageEnhance.Brightness(im).enhance(.88)
        im = im.resize((w*scale,h*scale),Image.Resampling.LANCZOS)
        tree = Sprite(im,src.x,src.y,scale)
        return {sid:contact(tree,width=.38,depth=.27,intensity=107,lift=1)}
    if sid in (493,494,495):
        return {sid:stepping_stone(data,sid,im,scale)}
    shadow = (sid not in HANGING and (1196<=sid<=1774 or 1806<=sid<=2369 or sid in (2485,2461,3376))
              and sid not in (1449,1484,1485))
    light = .98 if 1775<=sid<=1793 or 2316<=sid<=2325 else .90
    im = ImageEnhance.Brightness(im).enhance(light)
    return split_assembly(pieces(data,PARTS.get(sid,sid)),im,scale,shadow=shadow)


MUD_BASE = (102,76,52)
WATER_BASE = (38,89,89)


def stepping_stone(data,sid,im,k):
    # 493 is a stepped land tile. The sinkable stones are painted on top
    # of the ordinary pond or mud diamond and keep the original draw ID.
    import numpy as np
    from .terrain import rgba
    from .surfaces import coordinates
    src = data.sprite("scene",sid)
    w,h = src.image.size
    x,y = coordinates(w,h,k)
    v = np.abs(x-18)*.5+np.abs(y-(h-9))
    color = WATER_BASE if sid==494 else MUD_BASE
    base = rgba(np.broadcast_to(color,(*v.shape,3)),(v<=9.4)*255)
    if sid==493:
        base.alpha_composite(im.resize(base.size,Image.Resampling.LANCZOS))
    else:
        base.alpha_composite(im.resize((23*k,13*k),Image.Resampling.LANCZOS),(6*k,2*k))
    return Sprite(base,src.x,src.y,k)


def gate_image(painting, size):
    """Fit the complete gate once, so filtering never sees an internal edge."""
    # Discard the faint backdrop in the master, including inside the arch.
    # Keep the antialiased edge and make the wall itself fully opaque.
    alpha = painting.getchannel("A").point(lambda a: (a-90)*255/155)
    box = alpha.getbbox()
    if not box:
        raise ValueError("Empty gate painting")
    gate = painting.crop(box)
    gate.putalpha(alpha.crop(box))
    return gate.resize(size,Image.Resampling.LANCZOS)


def gate_pieces(gate, left, top, anchors):
    """Cut at the midpoints between projected map anchors, keeping every pixel."""
    k = 4
    right = left+gate.width//k
    cuts = [left] + [(a[1]+b[1])//2 for a,b in zip(anchors,anchors[1:])] + [right]
    for (sid,x,y),start,end in zip(anchors,cuts,cuts[1:]):
        strip = gate.crop(((start-left)*k,0,(end-left)*k,gate.height))
        _,t,_,b = strip.getchannel("A").getbbox()
        strip = strip.crop((0,t//k*k,strip.width,((b+k-1)//k)*k))
        yield sid,Sprite(strip,x-start,y-top-t//k,k)


def bake_entrances(out,masters):
    # Bounds and projected anchors are relative to the leftmost map cell.
    with Image.open(masters/"temple-gate.png") as source:
        temple = gate_image(source.convert("RGBA"),(288,440))
    for sid,sp in gate_pieces(temple,-18,-111,[(1804,0,0),(1805,36,-18)]):
        add_scene(out,sid,sp,"props")
    reverse = temple.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    for sid,sp in gate_pieces(reverse,-18,-93,[(2231,0,0),(2232,36,18)]):
        add_scene(out,sid,sp,"props")

    # Six garden bays with two empty cells between the inner anchors.
    with Image.open(masters/"moon-gate.png") as source:
        moon = gate_image(source.convert("RGBA"),(540,440))
    # Match the painted tile, stone and plaster tones to the straight
    # mountain-sect bays (874/875). Leave the alpha of the arch untouched.
    import numpy as np
    levels = [0,64,150,210,240,255]
    palette = [[0,59,150,222,248,255], [0,68,150,219,245,255], [0,64,140,205,237,255]]
    lut = [int(round(v)) for channel in palette for v in np.interp(range(256),levels,channel)]
    moon = moon.point(lut+list(range(256)))
    # The left plaster outline is internal to the adjoining garden wall.
    # Retain the cap overhang and cut only the return below the tiles.
    moon.paste((0,0,0,0),(0,84,35,moon.height))
    anchors = [(889,0,0),(887,18,9),(885,72,36),(890,90,45)]
    for sid,sp in gate_pieces(moon,-22,-64,anchors):
        add_scene(out,sid,sp,"building")


def bake_collections(data,out,masters,*,redraws=None):
    redraws = redraws or {}
    marker = data.sprite("scene",3529)
    if marker.image.getcolors() != [(1600,(0,0,0,255))]:
        raise ValueError("Expected the original solid black picture 3529")
    add_scene(out,3529,Sprite(Image.new("RGBA",(160,160),"black"),marker.x,marker.y,4),"props")
    for name,ids in SHEETS.items():
        paintings = split_grid(masters/f"set-{name}.png",4,4)
        for sid,picture in zip(ids,paintings,strict=True):
            if sid in (1804,1805,2231,2232,4026):
                # The temple uses one painting in bake_entrances. The portal
                # post is cut from the assembled portal in gates.py.
                continue
            if sid == 2576 and sid in redraws:
                add_scene(out, sid, shi_potian(data, sid, redraws[sid]), "people")
                continue
            if sid==1252:
                # Register the opposite facing independently, including its shadow.
                mirrored = picture.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
                add_scene(out,1250,scene_cutout(data,1250,mirrored)[1250],"props")
            if sid==2178:
                bench = picture
            elif sid==2180:
                # The second bench faces the other way and spans two cells.
                picture = bench.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
            for i,sp in scene_cutout(data,sid,redraws.get(sid, picture)).items():
                folder = "people" if i in ACTORS else "grove" if i in TREES else "props"
                add_scene(out,i,sp,folder,lossless=sid in redraws or folder=="props")


def reuse(data,out,source,bank,ids):
    """Only reuse a picture after comparing complete records, including pivots."""
    source_ids = {}
    for n in sorted(out.entries[source]):
        raw = data.raw(source,n)
        if drawable(raw):
            source_ids.setdefault(raw,n)
    for n in ids:
        if n in out.entries[bank]:
            continue
        raw = data.raw(bank,n)
        if raw in source_ids:
            original = out.entries[source][source_ids[raw]]
            # Layout-dependent alternates are never transferred across banks.
            out.copy_sprite(out.output, bank, dict({k:original[k] for k in
                ("source","image","scale","width","height","x","y","category")},id=n))
