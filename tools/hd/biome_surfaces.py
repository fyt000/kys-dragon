"""Initial surface estimates for the original Dragon artwork.

Assess new tiles individually in the reviewed kit. These rules only describe
the paintings used for the one-time bake.
"""
from __future__ import annotations

import numpy as np

from .architecture import family as wall_family, wall_line
from .overworld import LANDMARKS, TREES
from .world_surface import STONES


# Label the pictured object, including every piece of a split painting.
# A source sheet often contains unrelated items (a sconce beside a meal).
PROP_GROUPS = {
    "planter": [*range(953, 962), 1293, 1295, 1319, 1437, 1473, 1474],
    "grass": [*range(1143, 1164), 2315],
    "hedge": [1164, 1165, 1166, 1167, 1170, 1171, 1172, 1173, 1176, 1178],
    "flowers": [1168, 1169, 1174, 1175, 2233, *range(2316, 2326)],
    "lotus": [1177],
    "reeds": [*range(1179, 1196)],
    "cabinet": [*range(1196, 1202), *range(1225, 1229), 1254, 1255, 1270, 1271, 1438, 1440, 1441, 1850, 1851],
    "bookshelf": [1202, 1203, 1217, 1218, 1223, 1224],
    "screen": [*range(1204, 1210), *range(1219, 1223)],
    "well": [1210, 1362],
    "altar": [1211, 1212, 1213, 1368, 1369, 2461, 2462, 2463, *range(2455, 2461)],
    "table": [*range(1229, 1233), 1251, 1258, *range(1265, 1269), *range(1272, 1277),
              1294, *range(1313, 1319), 1338, 1342, 1343, 1344, *range(1372, 1375),
              *range(1379, 1383), *range(1460, 1466), *range(1468, 1471), 2856,
              1740, 1741, 1761, 1773, 1774, *range(2170, 2179), 2180, 2181],
    "wallShelf": [2405, 2406, 2407],
    "crate": [1233, 1234, 1245, 1246, 1770, 2288, 2428],
    "bed": [1235, 1236, 1237, *range(1239, 1243), *range(1286, 1292), *range(1326, 1337),
            1771, 1772, 2369, 2370, 2730, 3829],
    "seat": [1238, 1243, 1244, 1250, 1252, 1256, 1257, 1278, 1299, 1300, 1337, *range(1339, 1342),
             1370, 1371, *range(1375, 1379), 1454, 1455, 1456, 1457, 1764, 1765, 1766],
    "jar": [1247, 1260, 1261, 1756, 1757, 1758, 1760, 1767, 2326, *range(2336, 2351), 2424],
    "sack": [1248, 1249, 2446],
    "brazier": [1262, 1292, 1321, 1745, 1746, 2427],
    "candle": [1277, 1484, 1485, 2426, *range(2490, 2494)],
    "lantern": [1298, 1348, 1349, 1350, 1472],
    "sconce": [2448, 2449, 2451],
    "rack": [*range(1279, 1283), 1284, *range(1307, 1313), 1450, 1451, 1768, 2412, 2413, 2414],
    "vase": [1283, 1296, 1297, 1320, 2441, 2442],
    "chest": [1285, 1304, 1305, 1306, *range(1475, 1479), *range(1747, 1751), 2035, 2333],
    "instrument": [1302, *range(1322, 1326), 1480, 1481, 2445, 2479, 2480],
    "sword": [2415, 2478],
    "statue": [1345, 1346, 1466, 1467, 1806, 1807, 2485, 2486, 2487, 3274],
    "incense": [1351, 1352, 1353, 1354],
    "timber": [1355, 1356, 2439],
    "stove": [*range(1357, 1362), 1446, 1447, 1448],
    "training": [1363, *range(1386, 1392)],
    "marker": [1385, 1620, 1621, 2286, 3350],
    "cart": [1392, 1393],
    "mat": [1449, 1458, 1459, 1471, 2287, 3168, 3169],
    "stoneBlock": [1269],
    "boulder": [*range(1486, 1503), 2367, 2368],
    "stoneSeat": [1742, 1743, 1744],
    "bones": [*range(1751, 1756)],
    "snowRock": [*range(1775, 1787)],
    "snowdrift": [*range(1790, 1804)],
    "tomb": [*range(2327, 2331)],
    "lectern": [2331, 2332],
    "evergreen": [1394, 1395, 1396, 1397, 1399, 1400, 1401, 1622],
    "autumn": [1398, 1402, 1403, 1404, 1405, 1858, 1859, 1860, 1861, 2292],
    "bareTree": [1406, 1407],
    "snowpine": [1787, 1788, 1789],
    "bambooGrove": [1813, 1814, 1815],
    "palms": [2182, 2183],
    "blossoms": [2289, 2290, 2291],
    "orchard": [2365, 2366],
    "hanging": [*range(2401, 2405), 2408, 2411, 2416, 2417, 2418, 2419, 2420, 2421, 2422, 2475, 2476],
    "utensils": [2425, *range(2431, 2435), 2443, 2481, 2482, 3830, 3831],
    "food": [1253, 1364, 1365, 1366, 1367, 2429, 2430, *range(2435, 2439), 2440, 2483, 2484],
    "web": [*range(2464, 2472)],
    "ornament": [2472, 2473, 2477, 2488, 3524, 3528],
    "creature": [2638, 2639, 2640, 2641, 3376, 3527],
    "earth": [3348, 3349],
    "boat": [3555, 3556, 3557, 3558],
    "cloud": [3559, 3560, 3561, 3562],
    "gate": [885, 887, 889, 890, 1804, 1805, 2231, 2232, 4026],
}
PROPS = {sid: name for name, ids in PROP_GROUPS.items() for sid in ids}
PLACES = {sid: name for group in (LANDMARKS, TREES, STONES)
          for name, ids in group.items() for sid in ids if sid is not None}
WALL_ART = {*range(2401, 2409), *range(2411, 2423), *range(2464, 2472), 2475, 2476, 2478}


def floor_surface(sid, finish):
    """Family and reflected light gain, 0..255. Ambient light is independent."""
    if 572 <= sid <= 575:
        return "mat", 0
    if finish in ("carpet", "hearth"):
        return "carpet", 0
    if finish == "wood":
        return "wood", 94 if sid < 621 else 66
    if sid == 571:
        return "polishedStone", 218
    if sid in (569, 570):
        return "clayTile", 72
    if 624 <= sid <= 626:
        return "cobble", 24
    if 679 <= sid <= 682:
        return "snowPaving", 18
    if 479 <= sid <= 493 or 593 <= sid <= 608:
        return "steps", 40
    return ("stone", 118) if finish else ("paving", 80)


def surface_family(bank, sid, folder, kind, finish):
    if bank == "world":
        if sid >= 3501 and folder == "overworld":
            return "sceneAlias"
        if 851 <= sid <= 872:
            return "bridge"
        if 839 <= sid <= 845:
            return "flowers"
        if 1052 <= sid <= 1069:
            return "autumn"
        if 1153 <= sid <= 1155 or 1172 <= sid <= 1174:
            return "cactus"
        if sid in (1165, 1166):
            return "sandstone"
        if 1146 <= sid <= 1171:
            return "palms"
        if 1222 <= sid <= 1238:
            return "conifers"
        if sid in (1244, 1245):
            return "dunelands"
        if sid == 1442:
            return "marker"
        if folder == "props" and sid in (3830, 3831, 3832):
            return PROPS[sid-1]
        return PLACES.get(sid, folder if kind == "object" else kind)
    if sid in (495, 497) or 637 <= sid <= 674:
        return "marshGround"
    if sid == 494:
        return "steppingStone"
    if sid in PROPS:
        return PROPS[sid]
    if kind == "wall":
        return "bamboo" if folder == "bamboo" else wall_family(sid)
    if kind == "object":
        return folder
    return finish or kind


def contact_profile(image, scale, kind, world, relief=None):
    """Ground contacts on the renderer's 2x grid. -1 means no opaque column.

    Preserve the same sampling phase as the alpha-tested sprite projection.
    Upright cutouts only need a single foot. Broad objects follow the lower
    contour and an MMAP landmark excludes its painted terrain skirt.
    """
    alpha = np.asarray(image.getchannel("A"))
    h, w = np.array(alpha.shape)*2//scale
    x = (2*np.arange(w)+1)*scale//4
    y = (2*np.arange(h)+1)*scale//4
    rows = np.flatnonzero((alpha[y] >= 155).sum(axis=1) >= max(1, image.width//66))
    sole = int(rows[-1]) if rows.size else 0
    foot = max(0, sole-min(h//16, 8))
    profile = dict(sole=sole)
    wall = kind == "wall"
    if not wall and not (kind == "object" and (world or w > h)):
        return profile
    solid = alpha[np.ix_(y, x)] >= 127
    if relief is not None:
        solid &= relief[:, :, 1] < 112
    base = np.where(solid.any(axis=0), h-1-solid[::-1].argmax(axis=0), -1)
    if relief is not None:
        # Smooth across 13 columns, ignoring gaps in the silhouette.
        def rolling(values):
            sums = np.cumsum(np.pad(values, (7, 6)))
            return sums[13:]-sums[:-13]
        n = rolling(base >= 0)
        contact = (rolling(np.maximum(base, 0))+n//2)//np.maximum(n, 1)
        base = np.where(base < 0, -1, np.minimum(foot, contact))
    elif not wall:
        base = np.where(base < 0, -1, np.minimum(foot, base+6))
    profile["contact"] = base.tolist()
    if wall and h >= 62:
        # A straight bay has a single 18 x 9 baseline. Use only this face
        # to cast shadows, leaving roof overhangs and end returns out.
        for start in range(w-36+1):
            run = base[start:start+36]
            sign = 1 if run[-1] > run[0] else -1
            if run.min() < h*2//3 or np.max(np.abs(2*(run-run[0])-sign*np.arange(36))) > 3:
                continue
            mid = start+18
            gaps = np.flatnonzero(~solid[1:base[mid]+1, mid][::-1])
            rise = gaps[0] if gaps.size else base[mid]
            if rise >= h*2//3:
                profile["face"] = [start, int(rise)-1]
                break
    return profile


def paper_mask(data, sid, image, scale, slope):
    """Transmission of painted paper only. Cut-through grilles use sprite alpha."""
    rgba = np.asarray(image, dtype=np.float32)
    h, w = np.array(rgba.shape[:2])*2//scale
    y, x = np.indices((h, w))
    sample = rgba[(2*y+1)*scale//4, (2*x+1)*scale//4]
    g, alpha = sample[:, :, 1], sample[:, :, 3]
    # Measure depth in the plane of the bay, never across the whole
    # bounding rectangle. This excludes the cap, plaster and brick sill.
    if 754 <= sid <= 783:
        # Bamboo panels are redrawn on a taller common canvas.
        v = ((y+.5)-slope*(x+.5-w/2)*.5)/h
        inside = (v > .23) & (v < .79)
        light = np.clip((g-88)/98, 0, 1)
    else:
        raw = np.asarray(data.sprite("scene", sid).image, dtype=np.int16)
        solid = raw[:, :, 3] > 0
        if 1572 <= sid <= 1619:
            # Match the snow-free wall plane used by the painter.
            r, green, b = raw[:, :, :3].transpose(2, 0, 1)
            solid &= ~((r >= 182) & (green >= 182) & (b >= 182) & (np.abs(b-r) < 12))
        a, top, bottom = wall_line(solid)
        v = ((y+.5)*.5-a*(x+.5)*.5-top)/(bottom-top)
        inside = (v > .15) & (v < .52) if sid in (706, 835) else (v > .065) & (v < .415)
        # Dark mullions split each bright paper panel. On the shaded
        # orientation the source painter also darkens the paper itself.
        light = np.clip((g/(.9+.14*slope)-102)/98, 0, 1)
    pixels = np.rint(np.where(inside & (alpha >= 128), light*255, 0)).astype(np.uint8)
    if not pixels.any():
        raise ValueError(f"Empty paper mask on SMP {sid}")
    return pixels


def opening_area(image, scale, paper=None):
    """Daylight admitted by cutouts and paper, relative to an open 18x18 bay."""
    alpha = np.asarray(image.getchannel("A"))
    h, w = np.array(alpha.shape)*2//scale
    solid = alpha[np.ix_((2*np.arange(h)+1)*scale//4, (2*np.arange(w)+1)*scale//4)] >= 128
    # Exclude transparent padding and the sky above sloped roof tiles.
    holes = ~solid
    for axis in (0, 1):
        holes &= np.maximum.accumulate(solid, axis)
        holes &= np.flip(np.maximum.accumulate(np.flip(solid, axis), axis), axis)
    area = int(holes.sum())*255
    if paper is not None:
        area += int(paper.sum())*4//5
    return min(255, area//(36*36))


def surface_record(data, pack, bank, entry, record, kind, interior, panes, relief):
    sid = record["id"]
    folder = entry["image"].split("/")[1]
    finish = interior["finish"] if interior else None
    item = dict(id=sid, source=record["source"])
    if kind in ("floor", "paving"):
        item["family"], item["gloss"] = floor_surface(sid, finish)
    else:
        item["family"] = surface_family(bank, sid, folder, kind, finish)
    # The same geometry is shared across placements, cameras and time of
    # day. Animated actors and grid variants keep their per-frame contacts.
    if (kind not in ("wall", "tree", "object") or record.get("flat") or
            record.get("dune") or folder == "inventory" or (folder == "events" and sid != 4026)
            or "grid" in entry):
        return item
    image = pack.image(entry["image"])
    scale = entry["scale"]
    item["size"] = [image.width*2//scale, image.height*2//scale]
    item.update(contact_profile(image, scale, kind, bank == "world", relief))
    if bank == "scene" and kind == "object" and sid in WALL_ART:
        # Tall frames already include most of the hanging height in their pivot.
        item["mount"] = {"limit": 7} if image.height >= 30*scale else {}
        if sid == 2475:
            # Center the narrow scroll between the vents of the preceding bay.
            item["mount"]["on"] = [[859, -14, 11], [860, -14, 11]]
    if kind == "tree" and item["family"] == "blossoms":
        item["petals"] = True
    if finish in ("paper", "grille"):
        mask = None
        if finish == "paper":
            mask = paper_mask(data, sid, image, scale, interior["slope"])
            item["pane"] = panes.place(np.repeat(mask[:, :, None], 3, axis=2))
        item["opening"] = opening_area(image, scale, mask)
    return item
