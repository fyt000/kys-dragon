"""Check historical Dragon motion without importing an unrelated HD costume."""
from __future__ import annotations

from io import BytesIO
from struct import unpack_from
from zipfile import ZipFile

from PIL import Image

from .legacy import Sprite


THROW_COSTUMES = {143:"桃根仙",146:"桃葉仙",147:"桃花仙",148:"桃實仙"}
EXACT = "all pre-HD pictures and pivots match"


def pictures(directory, head, size):
    """Require an entire pre-HD archive. Convert one-based pivots only here."""
    path = directory / f"fight{head:03}.zip"
    if not path.is_file():
        return []
    with ZipFile(path) as archive:
        names = set(archive.namelist())
        if ("index.ka" not in names or archive.getinfo("index.ka").file_size != 4*size
                or len(names) != len(archive.namelist())
                or {p for p in names if p.endswith(".png")} != {f"{i}.png" for i in range(size)}):
            return []
        anchors = archive.read("index.ka")
        result = []
        for j in range(size):
            x,y = unpack_from("<hh", anchors, j*4)
            with Image.open(BytesIO(archive.read(f"{j}.png"))) as im:
                if im.format!="PNG" or im.n_frames!=1 or max(im.size)>2048:
                    raise ValueError(f"Invalid historical pose {path.name}/{j}")
                result.append(Sprite(im.convert("RGBA"),x-1,y-1))
        return result


def same(a, b):
    return (a and b and (a.x,a.y)==(b.x,b.y) and a.image.size==b.image.size
            and a.image.tobytes()==b.image.tobytes())


def pixels(sprite, dy=0):
    """Compare visible pixels in world coordinates despite transparent padding."""
    if not sprite:
        return {}
    image = sprite.image
    p = image.load()
    return {(x-sprite.x,y-sprite.y+dy):p[x,y] for y in range(image.height)
            for x in range(image.width) if p[x,y][3]}


def throw_match(directory, originals, painted):
    # 206 is evidence for the motion only. Never substitute its costume.
    shared = pictures(directory,206,32)
    if not shared or not all(map(same, originals, shared)):
        return False
    for first in range(0,32,8):
        # The painted costume's orange trail is one pixel lower. Exclude
        # both held costume palettes, then check all six stages of decay.
        last = first+7
        costume = {c for i in (first,last) for c in pixels(painted[i]).values()}
        rest = pixels(originals[last]).items()
        for i in range(first+1,last):
            trail = {(xy,c) for xy,c in pixels(painted[i],-1).items() if c not in costume}
            if not trail or trail != pixels(originals[i]).items()-rest:
                return False
    return True


def robe_match(directory, originals, painted):
    # 小昭 inherited 王語嫣's entire timeline with a single palette
    # substitution. Her own costume holds a dagger over part of the arc.
    shared = pictures(directory,76,40)
    if not shared:
        return False
    palette = {}
    for original,reference in zip(originals,shared):
        a,b = pixels(original),pixels(reference)
        if not a or a.keys()!=b.keys() or any(palette.setdefault(b[k],c)!=c for k,c in a.items()):
            return False
    for first in range(0,40,10):
        last = first+9
        held, dressed = pixels(originals[last]), pixels(painted[last])
        for i in range(first+4,last):
            trail = pixels(originals[i]).items()-held.items()
            if first in (0,20):  # Rear views put the blade in front of the slash.
                trail = {(xy,c) for xy,c in trail if xy not in dressed}
            if not trail or trail != pixels(painted[i]).items()-dressed.items():
                return False
    return True


def source_match(data, row, actions, start, count, directory):
    """Prove a complete four-facing match. Never guess by pose count alone."""
    head, donor = row["head"],row["appearance"]
    painted = pictures(directory,donor,4*sum(n for _,n in actions.values()))
    if not painted:
        return {}
    if row.get("repeat") == "doubled opening and repeated sequence":
        start += 1
    original = [data.sprite(f"fight/{head}",start+i) for i in range(4*count)]
    if not all(original):
        return {}
    names = row.get("names",[])
    layouts = {tuple(r["frames"]) for r in row.get("roles",[])}
    single = head==donor and start==0 and row.get("slots")==4*count
    # 王語嫣's only strip is called 醫療 by the HD catalog and 拳掌 in Dragon.
    wang = (single and head==76 and names==["王語嫣"] and actions=={0:(0,10)}
            and layouts=={(0,10,0,0,0)})
    result = {key:EXACT for key,(offset,length) in actions.items() if (key!=0 or wang)
              and length==count and all(map(same,original,painted[offset:offset+4*count]))}
    if result or not single:
        return result

    if (head==212 and set(names)=={"毒蛇","大蟒蛇"} and actions=={1:(0,8)} and count==8
            and layouts=={(0,8,0,0,0),(0,0,0,0,8)}):
        # This one archive uses fixed-size canvases with a common origin.
        if all(pixels(a)==pixels(b,5) and pixels(a) for a,b in zip(original,painted)):
            return {1:"all 32 pre-HD images match with a constant five-pixel Y offset"}
        return {}

    throw = (head in THROW_COSTUMES and names==[THROW_COSTUMES[head]]
             and actions=={1:(0,8)} and count==8 and layouts=={(0,0,0,0,8)})
    robe = (head==66 and names==["小昭"] and actions=={4:(0,10)}
            and count==10 and layouts=={(0,10,0,0,0)})
    if (throw or robe) and all(same(data.sprite("battle",data.battle_start+head*4+face),
                                    painted[count*face]) for face in range(4)):
        if throw and throw_match(directory,original,painted):
            return {1:"original throw 206, all four costume stances and all colored trail frames match"}
        if robe and robe_match(directory,original,painted):
            return {4:"palette variant of 076, all four costume stances and visible slash pixels match"}
    return {}
