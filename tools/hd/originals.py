"""The DOS inventory atlas lives at the end of the original SMP bank."""
from __future__ import annotations

from base64 import b64encode
from hashlib import sha256
from html import escape
from pathlib import Path
import struct
import zlib
from zipfile import ZipFile

import numpy as np

from .legacy import decode
from .pack import write_changed, write_json
from .numbered import png

FIRST = 4131
COUNT = 237
PALETTE = "534ac556653edae875a34321baa9d0f63291291f101d346ef1ae75ab25e78f3a"
ATLAS = "05983b9ea1abadc13c1f3963504f082f088ec859a8cf3c2b5e10c06608b23f07"
EXAMPLES = [0,1,36,37,40,47,54,67,73,83,88,101,120,160,185,207,220,236]


# The older game still has a complete atlas in MMAP. Dragon reused other
# slots for NPCs in SMP and WMP. Never alias a picture just by its integer.
OLD_FIRST = 3501
OLD_COUNT = 200
OLD_ATLAS = "bddedc8e837ef9fa7fa756a7d9c175565443a290fb527bfb75d593b25238775b"
OLD_R_ITEMS = "45e20e1247a6f7531c60171f3c4e8ed81d71644a377b69d6871575dc1ac98c53"
DRAGON_NAMES = "25e57d7b64c2b3ef8fa6ad460b87d06bde0da283770867a57151c9fd93d1d11f"


def catalog_entry(catalog,offset,item,first):
    pos=offset+190*item
    if pos+190>len(catalog) or pos<0 or struct.unpack_from("<h",catalog,pos)[0]!=item:
        raise ValueError(f"R item record number differs at {item}")
    def string(begin,end):
        value=catalog[pos+begin:pos+end].split(b"\0")[0].decode("cp950")
        return value.replace("\r","").replace("\n","").strip()
    return dict(item=item,picture=first+item,name=string(2,22),
                alternate=string(22,42),description=string(42,72))


def historical_cards(data):
    cards=data.bank["world"][OLD_FIRST:OLD_FIRST+OLD_COUNT]
    if len(cards)!=OLD_COUNT or sha256(b"".join(cards)).hexdigest()!=OLD_ATLAS:
        raise ValueError("Expected the original DOS cards in Dragon MMAP")
    return cards


def historical_records(data,root):
    """Bind an optional, locally supplied original KYS R catalogue to MMAP."""
    index = (root/"RANGER.IDX").read_bytes()
    catalog = (root/"RANGER.GRP").read_bytes()
    if len(index)!=24:
        raise ValueError("Expected the original DOS R index")
    base,limit=struct.unpack_from("<ii",index,4)
    if (base<0 or limit-base!=OLD_COUNT*190 or
            sha256(catalog[base:limit]).hexdigest()!=OLD_R_ITEMS):
        raise ValueError("Expected the original DOS KYS item records")
    cards=historical_cards(data)
    # Some DOS indices have thousands of trailing zeroes after the last sprite.
    end=np.fromfile(root/"MMAP.IDX","<i4")[OLD_FIRST-1:OLD_FIRST+OLD_COUNT]
    raw=(root/"MMAP.GRP").read_bytes()
    if (len(end)!=OLD_COUNT+1 or end[0]<0 or end[-1]>len(raw) or (np.diff(end)<0).any()
            or any(raw[a:b]!=card for a,b,card in zip(end[:-1],end[1:],cards,strict=True))
            or sha256((root/"MMAP.COL").read_bytes()).hexdigest()!=PALETTE):
        raise ValueError("Historical MMAP pictures or palette do not match Dragon")
    return [catalog_entry(catalog,base,i,OLD_FIRST) for i in range(OLD_COUNT)]


def originals(data,zipfile,output):
    """Verify, then privately extract pictures and both independent identifiers."""
    keys = ("sdx","smp","mmap.col","ranger.idx","ranger.grp","mmap.idx","mmap.grp","wdx","wmp")
    with ZipFile(zipfile) as archive:
        contents = {}
        for name in keys:
            matches = [f for f in archive.infolist() if Path(f.filename).name.lower()==name]
            if len(matches)!=1 or matches[0].file_size>32*1024*1024:
                raise ValueError(f"Missing, ambiguous or oversized {name}")
            contents[name]=archive.read(matches[0])
    sdx,smp,pal,idx,catalog = (contents[name] for name in keys[:5])
    ends = [0,*np.frombuffer(sdx,"<i4").tolist()]
    if (len(ends)!=FIRST+COUNT+1 or sorted(ends)!=ends or ends[-1]!=len(smp)
            or sha256(smp[ends[FIRST]:]).hexdigest()!=ATLAS or sha256(pal).hexdigest()!=PALETTE):
        raise ValueError("Expected the Dragon DOS 1.2 inventory records and palette")
    if data.item_start != FIRST or (data.resource/"mmap.col").read_bytes()!=pal:
        raise ValueError("Different local item layout or palette")
    base,limit = struct.unpack_from("<ii",idx,4)
    if limit-base!=COUNT*190:
        raise ValueError("Unexpected item catalog layout")
    for index,group in (("mmap.idx","mmap.grp"),("wdx","wmp")):
        offsets = [0,*np.frombuffer(contents[index],"<i4").tolist()]
        if (len(offsets)<=FIRST+COUNT or sorted(offsets)!=offsets or offsets[-1]!=len(contents[group])
                or any(contents[group][offsets[n]:offsets[n+1]] != smp[ends[n]:ends[n+1]]
                       for n in range(FIRST,FIRST+COUNT))):
            raise ValueError(f"DOS item pictures differ in {group}")
    records = []
    images = {}
    for n in range(COUNT):
        sid = FIRST+n
        name = catalog_entry(catalog,base,n,FIRST)["name"]
        raw = smp[ends[sid]:ends[sid+1]]
        if (any(raw!=data.raw(bank,sid) for bank in ("scene","world","battle"))
                or name != catalog_entry(data.catalog,data.offsets[1],n,FIRST)["name"]):
            raise ValueError(f"Local item mismatch at {n}, SMP {sid}")
        original = decode(raw,data.palette)
        if original.image.size!=(40,40):
            raise ValueError(f"Unexpected icon dimensions {sid}")
        images[sid]=png(original.image)
        records.append(dict(item=n, name=name, picture=sid, image=f"{sid}.png", crc32=zlib.crc32(raw),
                            sha256=sha256(raw).hexdigest()))
    for sid,buf in images.items():
        write_changed(output/f"{sid}.png",buf)
    summary = dict(items=COUNT,distinct=len({r["sha256"] for r in records}),
                   first=FIRST,last=FIRST+COUNT-1,palette=PALETTE,recordsSha256=ATLAS)
    write_json(output/"items.json",dict(summary=summary,items=records))
    write_changed(output/"index.html",gallery(records,images).encode("utf-8"))
    write_changed(output/"sample.html",gallery([records[n] for n in EXAMPLES],images,True).encode("utf-8"))
    return summary


def gallery(records,images,compact=False):
    cells = []
    for r in records:
        sid = r["picture"]
        src = b64encode(images[sid]).decode("ascii")
        cells.append(f'<figure><img alt="{sid}" src="data:image/png;base64,{src}"><figcaption>'
                     f'{escape(r["name"])}<small>{r["item"]} · SMP {sid}</small></figcaption></figure>')
    search = "" if compact else """<h2>蒼龍逐日 DOS 1.2 · 物品</h2>
      <input type="search" placeholder="物品名稱、物品編號或圖號" oninput="
      for(let f of document.querySelectorAll('figure'))f.hidden=!f.textContent.includes(this.value.trim())">
      <p>237 original images at 40 × 40 pixels. Item ID · picture ID.</p>"""
    css = "" if compact else "body{padding:18px;background:#182123;color:#efe4d0}input{font:inherit;padding:6px}"
    return """<!doctype html><meta charset="utf-8"><title>Dragon DOS 1.2 · 物品</title>
    <meta name="viewport" content="width=device-width,initial-scale=1">
    <style>body{margin:auto;font:14px/1.4 system-ui;max-width:1500px}
    main{display:grid;grid-template-columns:repeat(auto-fit,minmax(108px,1fr));gap:7px}
    img{width:80px;height:80px;image-rendering:pixelated}figure{margin:0;text-align:center;padding:8px 0;
    border-radius:var(--radius,8px);background:var(--card,#263336)}
    small{display:block;font-size:11px;color:var(--muted-foreground,#d4b57e)}
    figcaption{font-weight:500}""" + css + "</style>" + search + "<main>"+"".join(cells)+"</main>"
