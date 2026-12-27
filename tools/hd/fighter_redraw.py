"""Register Dragon-specific transparent sheets on existing R and WMP slots.

Private recipes name complete strips, never individual replacement IDs. The
baker aligns drawn cells and independent trail layers on one world pivot.
"""
from __future__ import annotations

from hashlib import sha256
from io import BytesIO
import json
import math
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

from PIL import Image

from .legacy import drawable
from .pack import checked_path, read_index


def source_key(data, row):
    """Invalidate registration if an owner, facing, pivot or R range changes."""
    head = row["head"]
    start = data.battle_start + 4*head
    src = [head,row["roles"],start,[data.crc("battle",i) for i in range(start,start+4)],
           [data.crc(f"fight/{head}",i) for i in range(row["slots"])]]
    return sha256(json.dumps(src,sort_keys=True,separators=(",",":")).encode()).hexdigest()


def read_sheets(root, rows):
    sheets = {}
    heads = {r["head"] for r in rows}
    for path in sorted(root.glob("*.json")):
        if not re.fullmatch("[0-9]{3}",path.stem):
            raise ValueError(f"Expected NNN.json for a fighter sheet: {path.name}")
        head = int(path.stem)
        doc = read_index(root,path.name)
        if (not isinstance(doc,dict) or type(doc.get("version")) is not int or doc["version"]!=1
                or type(doc.get("head")) is not int or doc["head"]!=head
                or head not in heads or head in sheets):
            raise ValueError(f"Unrecognized fighter sheet {path.name}")
        sheets[head] = doc
    for path in root.glob("*.png"):
        if not re.fullmatch("[0-9]{3}",path.stem) or int(path.stem) not in sheets:
            raise ValueError(f"No registration for fighter sheet {path.name}")
    if not sheets:
        raise ValueError(f"No fighter sheets found in {root}")
    return sheets


def number(x):
    return type(x) in (int,float) and abs(x)<=8192 and math.isfinite(x)


def png(root, name, limit, digest=None):
    path = checked_path(root,name)
    raw = path.read_bytes()
    if digest is not None and sha256(raw).hexdigest()!=digest:
        raise ValueError(f"Sheet changed since registration: {name}")
    with Image.open(BytesIO(raw)) as image:
        if (image.format!="PNG" or image.n_frames!=1 or image.mode!="RGBA" or max(image.size)>limit):
            raise ValueError(f"Expected a transparent RGBA PNG for {name}")
        low,high = image.getextrema()[3]
        if low or not high:
            raise ValueError(f"Missing transparency or empty layer in {name}")
        size = image.size
    return raw,size


def check_cell(cell, size, scale):
    x,y,w,h = cell["rect"]
    if (any(type(i) is not int for i in (x,y,w,h)) or min(x,y)<0 or min(w,h)<1
            or x+w>size[0] or y+h>size[1] or max(w,h)*scale>2048):
        raise ValueError("Cell outside the sheet or too large")
    cx,cy = cell["root"]
    feet = cell["feet"]
    # A jumping pose can be entirely above the ground pivot.
    if (not all(map(number,(cx,cy))) or max(x-cx,cx-x-w,y-cy,cy-y-h)*scale>256
            or not isinstance(feet,list) or len(feet)>2 or
            any(not all(map(number,(u,v))) or not x<=u<x+w or not y<=v<y+h
                or max(abs(u-cx),abs(v-cy))*scale>256 for u,v in feet)):
        raise ValueError("Invalid ground contact or cell pivot")


def sheet_ranges(data, row, doc):
    """Bind a private drawing to its complete owner list and physical R ranges."""
    layouts = {tuple(r["frames"]) for r in row["roles"]}
    owners = doc.get("names") if len(row["names"])>1 else [doc.get("name")]
    if (not row["bank"] or not layouts or not row["names"] or owners!=row["names"]
            or ("name" in doc)==("names" in doc) or doc["source"]!=source_key(data,row)):
        raise ValueError(f"Redraw does not match Dragon owners, R layout or source records for {row['head']}")
    if len(layouts)==1:
        counts = layouts.pop()
        return {str(i):(4*sum(counts[:i]),n) for i,n in enumerate(counts) if n}
    # Several R styles may select exactly the same pictures. Require an
    # explicit shared drawing, one non-utility action per owner, and no
    # leftover slots. A partial overlap cannot be baked onto one set of IDs.
    n, remainder = divmod(row["slots"],4)
    if (not n or remainder or row["appearance"] is not None or row.get("repeat")
            or any(c[0] or [v for v in c if v]!=[n] for c in layouts)):
        raise ValueError(f"Incompatible shared R ranges for {row['head']}")
    return {"shared":(0,n)}


def register_sheet(data, writer, row, baker, terrain, root, doc):
    head = row["head"]
    ranges = sheet_ranges(data,row,doc)
    bank = f"fight/{head}"
    start = data.battle_start + head*4
    if any(i in terrain or not drawable(data.raw("battle",i)) for i in range(start,start+4)):
        raise ValueError(f"Unsafe stance range for {head}")
    mirror,scale,cells = doc["mirror"],doc["scale"],doc["cells"]
    cutoff = doc.get("cutoff",0)
    if (type(mirror) is not bool or not number(scale) or not .125<=scale<=2
            or not isinstance(cells,list) or not cells or not isinstance(doc["moves"],dict)
            or not doc["moves"] or type(cutoff) is not int or not 0<=cutoff<255
            or not isinstance(doc["sha256"],str)):
        raise ValueError(f"Invalid redraw settings for {head}")
    sheet,size = png(root,f"{head:03}.png",8192,doc["sha256"])
    for cell in cells:
        factor = cell.get("scale",scale)
        if not number(factor) or not .125<=factor<=2:
            raise ValueError(f"Invalid cell scale for {head}")
        check_cell(cell,size,factor)

    directions = 2 if mirror else 4
    jobs, outputs, effects = {}, {}, {}
    moves = {str(m["style"]):m for m in row["moves"]}

    def schedule(target, sid, face, cell_id, fx=None, flash=0, behind=False, outline=None):
        if type(cell_id) is not int or not 0<=cell_id<len(cells):
            raise ValueError(f"Unknown cell in redraw for {head}")
        if type(flash) is not int or not 0<=flash<=255 or (behind and fx is None):
            raise ValueError(f"Invalid flash or trail order for {head}")
        if outline is None:
            outline = [0,0,0,0]
        if (not isinstance(outline,list) or len(outline)!=4 or
                any(type(c) is not int or not 0<=c<=255 for c in outline)):
            raise ValueError(f"Invalid outline color for {head}")
        cell = cells[cell_id]
        flip = face>=directions
        x,y = cell["root"]
        factor = cell.get("scale",scale)
        line = [cell_id,x,y,factor,int(flip),*outline,*cell["rect"],cutoff,flash,int(behind)]
        if fx is None:
            line.append(-1)
        else:
            i,u,v,k = fx
            if (type(i) is not int or not 0<=i<10240 or not all(map(number,(u,v,k)))
                    or not .125<=k<=2):
                raise ValueError(f"Invalid trail registration for {head}")
            if i not in effects:
                effects[i] = png(root,f"{head:03}/{i}.png",2048)[0]
            line.extend(fx)
        job = jobs.setdefault(tuple(line),len(jobs))
        soles = [[round((u-x)*factor*(-.25 if flip else .25),3),round((v-y)*factor*.25,3)]
                 for u,v in cell["feet"]]
        if (target,sid) in outputs or not drawable(data.raw(target,sid)):
            raise ValueError(f"Duplicate or missing pose {target}/{sid}")
        outputs[target,sid] = job,soles

    stance = doc.get("stance")
    if "stance" in doc:
        if not isinstance(stance,list) or len(stance)!=directions:
            raise ValueError(f"Incomplete stance for {head}")
        for face in range(4):
            schedule("battle",start+face,face,stance[face%directions])
    elif row.get("stance") is None:
        raise ValueError(f"Head {head} has no existing stance")
    for key,spec in doc["moves"].items():
        if key not in ranges:
            raise ValueError(f"Invalid style {key}")
        first,count = ranges[key]
        sequence = spec["cells"]
        fx = spec.get("fx",{})
        flash = spec.get("flash",{})
        outline = spec.get("outline",{})
        behind = spec.get("behind",[])
        if (not count or not isinstance(sequence,list) or len(sequence)!=directions*count
                or not isinstance(fx,dict) or not isinstance(flash,dict) or not isinstance(outline,dict)
                or not isinstance(behind,list) or any(type(i) is not int or str(i) not in fx for i in behind)
                or (fx.keys()|flash.keys()|outline.keys())-{str(i) for i in range(len(sequence))}):
            raise ValueError(f"Timeline does not match Dragon head {head} style {key}")
        for face in range(4):
            for j in range(count):
                i = (face%directions)*count+j
                sid = first+face*count+j
                pose = sequence[i],fx.get(str(i)),flash.get(str(i),0),i in behind,outline.get(str(i))
                schedule(bank,sid,face,*pose)
                if row.get("repeat"):
                    schedule(bank,sid+4*count,face,*pose)
        moves[key] = dict(start=first,count=count,available=count,redraw=True,
                          cells=sequence,trails={k:v[0] for k,v in fx.items()},flash=flash,
                          behind=behind,outline=outline)
        if key!="shared":
            moves[key]["style"] = int(key)
    if moves.keys()!=ranges.keys() or any("fallback" in m for m in moves.values()):
        raise ValueError(f"Sheet must cover all unassigned actions for {head}")

    with TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder/"sheet.png").write_bytes(sheet)
        for i,encoded in effects.items():
            (folder/f"fx{i}.png").write_bytes(encoded)
        lines = "".join(" ".join(map(str,j))+"\n" for j in jobs)
        result = subprocess.run([baker,"--sheet"],cwd=tmp,text=True,input=lines,capture_output=True)
        if result.returncode:
            raise ValueError(f"Redraw failed for {head}: {result.stderr.strip()}")
        pivots = [tuple(map(int,line.split())) for line in result.stdout.splitlines()]
        if len(pivots)!=len(jobs) or any(len(p)!=2 for p in pivots):
            raise ValueError(f"Incomplete registered sheet for {head}")
        for (target,sid),(index,feet) in outputs.items():
            writer.add_png(target,sid,(folder/f"{index}.png").read_bytes(),*pivots[index],4,"fighters")
            writer.entries[target][sid]["feet"] = feet

    if stance is not None:
        row.update(stance="redraw",wmp=start)
    row.pop("reason",None)
    if "shared" in moves:
        row["physical"] = moves.pop("shared")
        row["physical"]["proof"] = "Each owner selects the entire bank as a single attack"
    row.update(imported=len(writer.entries[bank]),moves=[moves[k] for k in sorted(moves)],
               redraw=dict(mirror=mirror,scale=scale,stance=stance is not None,sha256=doc["sha256"],
                           basis=doc.get("provenance",{}).get("basis",""),
                           styles=sorted(int(k) for k in doc["moves"] if k!="shared"),cells=len(cells)))
