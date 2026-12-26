"""Validate legacy picture coverage and rebuild each map using only numbered PNGs."""
from __future__ import annotations

from collections import Counter
from hashlib import sha256
from html import escape
from pathlib import Path
from io import BytesIO

from PIL import Image

from .legacy import drawable
from .pack import read_index, write_changed, write_json
from .pure_map import render, static_tiles


def coverage(used, available, valid):
    refs = set(used)
    return {"ids": len(refs), "drawable": len(refs & valid),
            "covered": len(refs & available & valid), "missing": sorted((refs & valid)-available),
            "noPixels": sorted(refs-valid)}


def validate_pngs(data, root, bank):
    index = read_index(root, "index.json")
    if index["bank"] != bank or index.get("tilesets") or index["logicalTile"] != [36,18]:
        raise ValueError(f"Expected the baseline {bank} PNG directory")
    seen = set()
    digests = set()
    for obj in index["sprites"]:
        i = obj["id"]
        if (type(i) is not int or i in seen or not drawable(data.raw(bank,i))
                or data.crc(bank,i) != obj["source"] or obj["image"] != f"{i}.png"
                or obj["kind"] != "hd" or "grid" in obj or "occlusion" in obj):
            raise ValueError(f"Invalid or stale {bank} entry {i}")
        scale = obj["scale"]
        if (type(scale) is not int or scale not in (2,4,8)
                or any(type(obj[n]) is not int or abs(obj[n])>8192 for n in ("x","y"))):
            raise ValueError(f"Invalid placement for {bank} picture {i}")
        raw = (root / obj["image"]).read_bytes()
        with Image.open(BytesIO(raw)) as image:
            if (image.format != "PNG" or image.mode != "RGBA" or image.size != (obj["width"],obj["height"])
                    or any(n % scale for n in image.size) or not image.getchannel("A").getbbox()):
                raise ValueError(f"Invalid or transparent {bank} picture {i}")
        digests.add(sha256(raw).digest())
        seen.add(i)
    valid = {n for n,raw in enumerate(data.bank[bank]) if drawable(raw)}
    if set(index.get("noPixels",())) & valid:
        raise ValueError("Real picture declared as a no-pixel marker")
    return seen, valid, len(digests)


def scenes(data, root: Path, output: Path, density=1, audit_only=False):
    """Fail on missing static art. Events, scripts and unused records get their own counts."""
    tiles = root / "smp"
    available, valid, distinct = validate_pngs(data, tiles, "scene")
    records = []
    used = Counter()
    allsin = data.root / "save/allsin.grp"
    for n in range(len(data.scenes)):
        rows = list(static_tiles(allsin,n,layered=True))
        ids = Counter(row[0] for row in rows)
        used.update(ids)
        entry = coverage(ids,available,valid)
        if entry["missing"]:
            raise ValueError(f"Scene {n} lacks pictures {entry['missing']}")
        entry.update(scene=n, name=data.names[n], placements=len(rows),
                     visiblePlacements=sum(c for i,c in ids.items() if i in valid))
        if not audit_only:
            canvas = render(rows,tiles,density=density,whole=True)
            canvas = canvas.convert("RGB", dither=Image.Dither.NONE)
            entry.update(image=f"{n:03}.webp", thumb=f"thumbs/{n:03}.webp", size=list(canvas.size))
            for field in ("image","thumb"):
                if field=="thumb":
                    canvas.thumbnail((500,276),Image.Resampling.LANCZOS)
                buf = BytesIO()
                canvas.save(buf,"WEBP",quality=91 if field=="image" else 83,method=3)
                write_changed(output / entry[field],buf.getvalue())
            canvas.close()
        records.append(entry)
    events = {int(v)//2 for v in data.events[:,:,5:8].flatten() if v > 1}
    scripts = {i for i,*_ in data.script_pictures()}
    summary = dict(scenes=len(records), allPlacements=used.total(), drawablePlacements=sum(
        row["visiblePlacements"] for row in records), static=coverage(used,available,valid),
        emptyPlacements={i:used[i] for i in sorted(used.keys()-valid)},
        sceneBank={"slots":len(data.bank["scene"]),"drawable":len(valid),"covered":len(available),
                   "distinctPNGs":distinct})
    report = dict(summary=summary, scenes=records, eventSlots=coverage(events,available,valid),
                  literalScripts=coverage(scripts,available,valid),
                  referenced=coverage(used.keys()|events|scripts,available,valid),
                  unassigned=sorted(valid-available))
    write_json(output / "coverage.json",report)
    if not audit_only:
        write_changed(output / "index.html",gallery(records,summary).encode("utf-8"))
    return summary


def gallery(records,summary):
    details = (f'{len(records)} scenes · {summary["static"]["covered"]:,} drawable IDs · '
               f'{summary["drawablePlacements"]:,} placements · PNGs only')
    cards = []
    for r in records:
        title = f'{r["scene"]:03}　{escape(r["name"])}'
        cards.append(f'<a href="{r["image"]}" title="{title}"><img src="{r["thumb"]}" loading="lazy" '
                     f'alt="{title}"><b>{title}</b><span>{r["drawable"]} IDs · '
                     f'{r["visiblePlacements"]:,} placements</span></a>')
    return """<!doctype html><html lang="zh-Hant"><meta charset="utf-8">
    <meta name="viewport" content="width=device-width,initial-scale=1"><title>蒼龍逐日 · 場景</title>
    <style>*{box-sizing:border-box}body{margin:0 auto;max-width:1900px;background:#101919;color:#f4ead8;
    font:15px/1.55 system-ui}header{padding:20px;display:flex;align-items:center;gap:20px;flex-wrap:wrap}
    h1{font:28px serif;margin:0}p{margin:0;color:#c7b481}input{padding:.6em 1em;border:1px solid #566;
    border-radius:5px;background:#1a2827;color:#fff;font:inherit;margin-left:auto}
    main{display:grid;gap:16px;padding:0 20px 32px;grid-template-columns:repeat(auto-fill,minmax(min(100%,344px),1fr))}
    a{padding:12px 14px;background:#1f2c2b;border-radius:8px;text-decoration:none;color:inherit}
    a:hover{box-shadow:0 0 0 2px #c49957}img{width:100%;height:auto;aspect-ratio:1.9;object-fit:contain;
    display:block;mix-blend-mode:lighten}span{float:right;font-size:12px;color:#dfc595}
    </style><header><div><h1>蒼龍逐日　場景</h1><p>""" + details + """</p></div>
    <input type="search" placeholder="場景編號或名稱" oninput="
    for(let a of document.querySelectorAll('a'))a.hidden=!a.title.includes(this.value.trim())"></header>
    <main>""" + "".join(cards) + "</main></html>"
