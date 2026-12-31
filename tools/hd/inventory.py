"""Redraw the Dragon inventory, indexed by verified R record and legacy picture."""
from __future__ import annotations

from base64 import b64encode
from functools import lru_cache
from hashlib import sha256
from html import escape
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

from .assemble import split_grid
from .legacy import Sprite
from .numbered import png
from .originals import (ATLAS, COUNT, DRAGON_NAMES, EXAMPLES, FIRST, OLD_FIRST, PALETTE,
                        catalog_entry, historical_cards, historical_records)
from .pack import write_changed, write_json


# These are positions in the R item name, zero based. The brush glyph is
# often the first character, but e.g. 九陽真經 uses 陽 and 一陽指書 uses 書.
LETTER_INDEX = {
    72:2,75:1,78:1,79:1,80:1,81:1,83:1,84:1,86:1,88:1,90:1,92:1,99:3,
    102:3,103:2,107:3,114:2,121:1,123:1,127:1,129:1,143:1,165:1,
    167:1,170:4,171:4,172:3,176:3,177:2,178:1,180:2,183:3,185:2,188:1,189:2,
}
# Read each lower-right legend directly from the original. There are two
# different shapes of 八, 四 and 十二. The category color is independent.
RANKS = {
    0:"", 0xf002003c00a00f80000:"五", 0x2007c00000a00880000:"六",
    0x2001003e00400380000:"七", 0x5002801401100880000:"八", 0x4007801400a00980000:"九",
    0x2001003e00400200000:"十", 0x800438f8010008f80000:"十二", 0x800400fbe10008000000:"十一",
    0x40021c7c008f84000:"十二", 0xf805403e01100f80000:"四", 0x3800000000f80000:"二",
    0x7000001c00000f80000:"三", 0xf805403601100f80000:"四", 0x5002801400a00880000:"八",
}
RANK_COLORS = ((252,252,252),(252,232,84),(236,200,40),(148,44,148))
LEGACY = [3639,3640,3641,3643,3660,3662,3663,3664,3665,3666,3667,3668,3669,3670,3673,3674,3682,3687,3690,3691,3693,3695,3697,3699,3700]


def corner(image):
    pixels = np.asarray(image)[31:38,25:38,None,:3]
    mask = (pixels==np.asarray(RANK_COLORS)).all(-1)
    number = int.from_bytes(np.packbits(mask.any(-1)).tobytes(),"big")
    if number not in RANKS or (mask.any((0,1))).sum()>1:
        raise ValueError("Unexpected DOS manual marking")
    return RANKS[number], RANK_COLORS[mask.sum((0,1)).argmax()] if number else None


def binding(n):
    if 64<=n<=66: return "taupe"
    if n==78 or 113<=n<=134: return "ivory"
    if 67<=n<=85 or n==93: return "parchment"
    if 86<=n<=112: return "blue"
    if 135<=n<=143 or 158<=n<=166: return "red"
    if 144<=n<=157: return "silver"
    if 167<=n<=186 and n not in (174,182): return "green"
    if 187<=n<=193 or n in (220,221): return "white"
    return None


def item_records(data):
    """Identity comes from R, with the matching pictures checked in all three banks."""
    if data.item_start != FIRST or data.offsets[2]-data.offsets[1] != COUNT*190:
        raise ValueError("Expected Dragon DOS 1.2 item configuration")
    atlas = data.bank["scene"][FIRST:FIRST+COUNT]
    if sha256(b"".join(atlas)).hexdigest()!=ATLAS:
        raise ValueError("Expected the authentic Dragon DOS 1.2 item pictures")
    if sha256((data.resource/"mmap.col").read_bytes()).hexdigest()!=PALETTE:
        raise ValueError("Unexpected DOS palette")
    records=[catalog_entry(data.catalog,data.offsets[1],n,FIRST) for n in range(COUNT)]
    if sha256("\n".join(r["name"] for r in records).encode("utf8")).hexdigest()!=DRAGON_NAMES:
        raise ValueError("R names do not match the Dragon DOS item pictures")
    for obj,raw in zip(records,atlas,strict=True):
        n,name,sid=obj["item"],obj["name"],obj["picture"]
        if any(raw!=data.raw(bank,sid) for bank in ("world","battle")):
            raise ValueError(f"Different item drawing in another bank at {sid}")
        cover = binding(n)
        if cover is not None:
            obj["cover"] = cover
        if cover and cover!="silver":
            rank,color = corner(data.sprite("scene",sid).image)
            pos = LETTER_INDEX.get(n,0)
            obj.update(glyph=name[pos].replace("圣","聖"),character=pos,rank=rank,color=color)
        yield obj


@lru_cache(maxsize=4)
def frame(size=160):
    # Lacquered red earth backing, beveled edge and top-left brass glints.
    y,x = np.mgrid[0:size,0:size] / size
    glow = np.maximum(0,1-((x-.46)**2+(y-.35)**2)*2.4)
    d = np.minimum.reduce([x,y,1-x,1-y])
    texture = np.random.default_rng(43).standard_normal(x.shape)
    a = np.stack((74+43*glow,21+21*glow,6+6*glow),2)
    a += (texture*1.35 + np.sin(x*3+y*91)*.75)[:,:,None]
    a *= np.minimum(.62+d*3,1)[:,:,None]
    panel = Image.fromarray(a.clip(0,255).astype("uint8")).convert("RGBA")
    pen = ImageDraw.Draw(panel)
    for r,color in enumerate(("#220900","#301205","#49210b","#c08451","#eda969","#a46134","#512407","#361101")):
        pen.rectangle((r,r,size-1-r,size-1-r),outline=color)
    pen.line((6,5,size-6,5),fill="#f4bf87")
    pen.line((5,6,5,size-6),fill="#dda870")
    for i in range(4):
        pen = ImageDraw.Draw(panel)
        pen.line([(4,18),(4,4),(18,4)],fill="#ffce93",width=2)
        panel=panel.transpose(Image.Transpose.ROTATE_90)
    return panel


class Lettering:
    def __init__(self,font):
        self.font=ImageFont.truetype(str(font),136)
        self.small=ImageFont.truetype(str(font),36)

    def stamp(self,canvas,text,center,box,color=(19,9,6),*,small=False,weight=1,edge=None):
        font = self.small if small else self.font
        bounds=font.getbbox(text,stroke_width=weight)
        x,y,r,b=bounds
        mask=Image.new("L",(r-x,b-y))
        ImageDraw.Draw(mask).text((-x,-y),text,font=font,fill=255,stroke_width=weight,stroke_fill=255)
        mask=mask.crop(mask.getbbox())
        ratio=min(box[0]/mask.width,box[1]/mask.height)
        mask=mask.resize(tuple(max(1,round(n*ratio)) for n in mask.size),Image.Resampling.LANCZOS)
        left=center[0]-mask.width//2
        top=center[1]-mask.height//2
        if edge:
            padded=Image.new("L",(mask.width+8,mask.height+8))
            padded.paste(mask,(4,4))
            padded=padded.filter(ImageFilter.MaxFilter(5)).filter(ImageFilter.GaussianBlur(.9))
            canvas.paste(edge,(left-4,top-4,left-4+padded.width,top-4+padded.height),padded)
        canvas.paste(color,(left,top,left+mask.width,top+mask.height),mask)

    def number(self,canvas,rank,color):
        if rank:
            ink=(222,111,223) if color==(148,44,148) else color
            width = len(rank)*24
            self.stamp(canvas,rank,(145-width//2,135),(width,24),ink,small=True,edge=(40,13,3))


def paste_item(canvas,art,box,center):
    w,h=box
    ratio=min(w/art.width,h/art.height)
    im=art.resize(tuple(max(1,round(n*ratio)) for n in art.size),Image.Resampling.LANCZOS)
    pos=center[0]-im.width//2,center[1]-im.height//2
    shadow=Image.new("L",canvas.size)
    shadow.paste(im.getchannel("A"),(pos[0]+2,pos[1]+5))
    shadow=shadow.filter(ImageFilter.GaussianBlur(4)).point(lambda a:a*.76)
    canvas.paste((25,5,0), (0,0,*canvas.size), shadow)
    canvas.alpha_composite(im,pos)


def draw_item(obj,art,covers,letters):
    n=obj.get("item")
    sid=obj["picture"]
    im=frame().copy()
    if "glyph" in obj:
        kind=obj["cover"]
        book=covers[kind]
        size={"parchment":(121,93),"taupe":(114,99),"blue":(110,100),"green":(119,95),
              "red":(119,95),"white":(125,113),"ivory":(122,108)}[kind]
        center=(79,70 if obj["rank"] else 79)
        paste_item(im,book,size,center)
        edge=(244,199,112) if kind in ("parchment","taupe","white","ivory") else (249,210,142)
        letters.stamp(im,obj["glyph"],(center[0]+2,center[1]-3),(63,64),weight=2,edge=edge)
        letters.number(im,obj["rank"],obj["color"])
    elif sid in (3699,3700):
        letters.stamp(im,str(sid-3501),(84,47),(76,30),(248,134,134),weight=4)
        letters.stamp(im,"189",(71,110),(76,30),(134,220,250),weight=4)
    else:
        graphic=art[sid]
        # Preserve differences in scale between pills, bottles, blades and suits.
        limit=133
        if n is not None:
            if n<=13: limit=[98,128,100,80,125,112,82,125,108,126,97,127,115,108][n]
            elif n in (27,200): limit=85
            elif n in (32,33,34,35,58,59,60,61,62,63): limit=107
            elif n in (194,196,197,199,201,203,204,206,208,209,210,211,212,214,216,232,233,234): limit=110
        if sid in (3639,3640,3641): limit=98
        if sid==3687: limit=77
        paste_item(im,graphic,(limit,limit),(80,79))
    return Sprite(im,-1,-1,4)

def cover_title(art,name,letters,origin,across,down):
    """Set the R name in the painted paper's coordinate system."""
    w,h=128,128*len(name)
    label=Image.new("RGBA",(w,h))
    for j,c in enumerate(name):
        letters.stamp(label,c,(64,64+128*j),(117,117),(41,21,11),weight=2)
    forward=np.array([[across[0]/w,down[0]/h,origin[0]],
                      [across[1]/w,down[1]/h,origin[1]],[0,0,1]])
    inverse=np.linalg.inv(forward)[:2,:].ravel()
    projected=label.transform(art.size,Image.Transform.AFFINE,inverse,Image.Resampling.BICUBIC)
    return Image.alpha_composite(art,projected)


def bake_inventory(data,out,masters,font):
    def parts(name):
        return list(split_grid(masters / f"set-items-{name}.png",4,4))
    art={}
    for start,name in [(0,"remedies"),(16,"wines"),(32,"blades"),(48,"weapons"),(194,"relic")]:
        art.update(enumerate(parts(name),FIRST+start))
    quest=[*range(210,223),225,228,229]
    art.update({FIRST+i:im for i,im in zip(quest,parts("treasure"),strict=True)})
    scrolls=parts("scrolls")
    art.update({FIRST+i:im for i,im in zip([*range(230,237),174,182,144],scrolls[:10],strict=True)})
    stray=parts("strays")
    art.update(zip(LEGACY[:16],parts("tokens"),strict=True))
    art.update(zip(LEGACY[16:23],stray[:7],strict=True))
    art[FIRST+219]=stray[9]
    covers=dict(zip(("taupe","parchment","blue","ivory","red","green"),scrolls[10:],strict=True))
    covers["white"]=stray[10]
    letters=Lettering(font)
    corrections=list(split_grid(masters/"set-adjust-inventory.png",4,2))
    art.update(zip([3639,3640,3641,3687,3566,FIRST+230,FIRST+214,3660],corrections,strict=True))
    items=list(item_records(data))
    art[FIRST+206]=cover_title(art[FIRST+206],items[206]["name"],letters,(160,55),(19,8),(-65,80))
    art[FIRST+214]=cover_title(art[FIRST+214],items[214]["name"],letters,(198,41),(57,21),(-149,207))
    # Preserve the DOS aliases, including the fourteen matching heavenly books.
    by_source={}
    for obj in items+[dict(picture=sid) for sid in LEGACY]:
        sid=obj["picture"]
        raw=data.raw("scene",sid)
        if raw not in by_source:
            by_source[raw]=draw_item(obj,art,covers,letters)
        sp=by_source[raw]
        for bank in ("scene","world","battle"):
            if data.raw(bank,sid)==raw:
                out.add(bank,sid,sp,folder="inventory")
    bake_historical(data,out,masters,by_source,art[3566])


def bake_historical(data,out,masters,by_source,tripod):
    """Paint the 83 missing historical designs, leaving all R identities intact."""
    cards=historical_cards(data)
    additional = [3501,3502,3503,3505,3506,3508,3509,3511,3512,3514,3515,3519,3520,3522,
                  3526,3528,3529,3531,3538,*range(3540,3593),3594,3595,3596,3598,3600,
                  3608,3609,3620,3625,3626,3630]
    drawings = {}
    for page in range(6):
        path=masters/f"set-heritage{page}.png"
        assets=split_grid(path,3,1) if page==5 else split_grid(path,4,4)
        drawings.update(zip(additional[page*16:page*16+16],assets,strict=True))
    drawings[3566]=tripod
    for sid,raw in enumerate(cards,OLD_FIRST):
        if raw not in by_source:
            art=drawings[sid]
            im=frame().copy()
            side=85 if sid in (3505,3506,3508,3512,3515,3520,3529,3531,3538) else 124
            if sid in (3608,3609,3620): side=138
            paste_item(im,art,(side,side),(80,79))
            by_source[raw]=Sprite(im,-1,-1,4)
        for bank in ("world","battle","scene"):
            if data.raw(bank,sid)==raw and sid not in out.entries[bank]:
                out.add(bank,sid,by_source[raw],folder="inventory")


def native_checks(data,pack,folder,*,classic=False):
    """Round-trip the real 4x drawIPic path, including any loose PNG overrides."""
    pages=sorted(folder.glob("*-items-*.png"))
    if not pages:
        raise ValueError(f"No --item-sheets captures in {folder}")
    checked=0
    for page,path in enumerate(pages):
        if not path.name.endswith(f"-items-{180*page:03}.png") or page*180>=COUNT:
            raise ValueError(f"Unexpected inventory page {path}")
        with Image.open(path) as im:
            if im.size!=(3200,1800):
                raise ValueError("Capture the inventory at --size 3200x1800")
            rgb=im.convert("RGB")
        for i in range(min(COUNT-180*page,180)):
            row,col=divmod(i,18)
            x,y=(22+42*col)*4,(15+42*row)*4
            crop=rgb.crop((x,y,x+160,y+160))
            sid=FIRST+180*page+i
            if classic:
                source=data.sprite("world",sid).image.resize(crop.size,Image.Resampling.NEAREST)
            else:
                source=pack.image(pack.entries["world",sid]["image"])
            if source.convert("RGB").tobytes()!=crop.tobytes():
                raise ValueError(f"Native inventory differs for item {sid-FIRST} at MMAP {sid}")
            checked+=1
    if checked!=COUNT:
        raise ValueError(f"Incomplete inventory capture, found {checked} icons")
    return checked


def comparison(data,pack,output,*,historical=None,native=None,classic=None):
    records=list(item_records(data))
    result=catalog_gallery(data,pack,output,records,"蒼龍逐日")
    if historical:
        entries=historical_records(data,historical)
        result["originalKys"]=catalog_gallery(data,pack,output/"legend",entries,"金庸群俠傳")
    if native:
        result["verifiedHD"]=native_checks(data,pack,native)
    if classic:
        result["verifiedClassic"]=native_checks(data,pack,classic,classic=True)
    return result


def catalog_gallery(data,pack,output,records,title):
    cards=[]
    for r in records:
        sid=r["picture"]
        picture=pack.entries.get(("world",sid))
        r["banks"]=[b for b in ("world","battle","scene") if data.raw(b,sid)==data.raw("world",sid)]
        if not picture or any(pack.entries[b,sid]["source"]!=data.crc(b,sid) or
                              (pack.root/pack.entries[b,sid]["image"]).read_bytes() !=
                              (pack.root/picture["image"]).read_bytes() for b in r["banks"]):
            raise ValueError(f"Inconsistent inventory binding {sid}")
        hd=pack.image(picture["image"])
        if hd.size!=(160,160) or picture["scale"]!=4 or (picture["x"],picture["y"])!=(-1,-1):
            raise ValueError(f"Wrong inventory geometry {sid}")
        old=b64encode(png(data.sprite("world",sid).image)).decode("ascii")
        new=b64encode(png(hd)).decode("ascii")
        label=escape(r["name"])
        r["image"]=f'{r["item"]}.png'
        write_changed(output/r["image"],png(hd))
        legend="　".join(t for t in (r.get("glyph"),r.get("rank")) if t)
        hint=escape(r["description"])
        cards.append(f'<figure title="{hint}"><div><img class="dos" alt="DOS {sid}" src="data:image/png;base64,{old}">'
                     f'<img alt="HD {sid}" src="data:image/png;base64,{new}"></div><figcaption>{label}'
                     f'<small>R {r["item"]} · MMAP {sid}　{legend}</small></figcaption></figure>')
    summary=dict(items=len(records),lettered=sum("glyph" in r for r in records),
                 ranked=sum(bool(r.get("rank")) for r in records),unique=len(
                     {(pack.root/pack.entries["world",r["picture"]]["image"]).read_bytes() for r in records}))
    write_json(output/"inventory.json",dict(summary=summary,items=records))
    css="""<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
      <title>蒼龍逐日 · 物品圖鑑</title><style>body{font:15px/1.4 system-ui;max-width:1700px;margin:auto;
      background:#192525;color:#f3e8d4}h1{margin:0;font:26px serif}header{padding:20px;display:flex;gap:20px;
      align-items:center;flex-wrap:wrap}input{font:inherit;padding:7px 10px;background:#293837;border:1px solid #577;
      color:#fff;border-radius:6px;margin-left:auto}main{display:grid;grid-template-columns:repeat(auto-fill,
      minmax(240px,1fr));gap:9px;padding:10px}figure{margin:0;padding:14px 0;text-align:center;background:#243535;
      border-radius:8px}figure div{display:flex;align-items:center;justify-content:center;gap:7px}
      figcaption{margin-top:7px;font-size:16px}small{display:block;color:#dec18b;font-size:13px}
      img{width:120px;max-width:46%;height:auto}img.dos{image-rendering:pixelated;width:96px;max-width:41%}
      </style>"""
    header="""<header><h1>蒼龍逐日　物品</h1>左　DOS 1.2　／　右　HD 4×
      <input type="search" placeholder="物品名稱、編號或圖號" oninput="
      for(let f of document.querySelectorAll('figure'))f.hidden=!f.textContent.includes(this.value.trim())">
      </header>"""
    css=css.replace("蒼龍逐日",title)
    header=header.replace("蒼龍逐日",title).replace("DOS 1.2","DOS" if records[0]["picture"]==OLD_FIRST else "DOS 1.2")
    write_changed(output/"index.html",(css+header+"<main>"+"".join(cards)+"</main>").encode("utf-8"))
    write_changed(output/"sample.html",(css+"<main>"+"".join(cards[i] for i in EXAMPLES if i<len(cards))+"</main>").encode("utf-8"))
    return summary
