"""Register published fighter poses on Dragon's original WMP and fight IDs."""
from __future__ import annotations

from pathlib import Path
from hashlib import sha256
from tempfile import TemporaryDirectory
from zipfile import ZipFile
import json
import math
import subprocess

from .fighter_evidence import EXACT, source_match
from .fighter_redraw import read_sheets, register_sheet, source_key
from .fighter_review import STYLE, compare_fighters
from .fighters import PAINTED_FOR, Role, pivots, role_name, strips
from .legacy import drawable
from .pack import Pack, Writer, read_index, write_json


def frame_map(count, available, contact=None):
    """Resample the visual strip only. The R record still drives every tick."""
    if min(count,available) < 1 or (contact is not None and not 0 <= contact < available):
        raise ValueError("Invalid strip length or contact marker")
    if count == 1:
        return [0]
    frames = [(i*(available-1)*2 + count-1)//(2*(count-1)) for i in range(count)]
    # Keep endpoints and retain the artist's extended pose during a shorter move.
    if contact is not None and count > 2 and contact not in frames:
        closest = min(range(1,count-1), key=lambda i:abs(i*(available-1)-contact*(count-1)))
        frames[closest] = contact
    return frames


def shared_move(raw, start, other, count):
    """Recognize two exact reuse patterns in the original drawing records.

    Dragon sometimes interchanges the first two poses (e.g. Hu Fei). This
    establishes shared artwork only. Both moves keep their own R offsets.
    """
    n = 4*count
    if min(start,other) < 0 or count < 1 or max(start,other) + n > len(raw):
        return False
    a, b = raw[start:start+n], raw[other:other+n]
    if a == b:
        return "same drawings per facing"
    if count >= 2 and a[:2] == b[1::-1] and a[2:] == b[2:]:
        return "same sequence with first two poses exchanged"
    # A second DOS layout duplicates the very first record, then repeats
    # the remaining 4n-1 records verbatim. Check *all* bytes including pivots.
    if ({start,other} == {0,n} and len(raw)==2*n and count>=2 and raw[0]==raw[1]
            and raw[2:n+1] == raw[n+1:]):
        return "doubled opening and repeated sequence"
    return False


def repeated_strip(raw, counts):
    """Prove an unused second copy without giving the owner a new R skill."""
    n = sum(counts)
    if n and len(raw) == 8*n and sum(bool(x) for x in counts) == 1:
        proof = shared_move(raw, 0, 4*n, n)
        if proof and all(map(drawable, raw)):
            return proof
    return None


def physical_strip(data, row, layouts, actions, contacts, originals):
    """Different role skills can reference the same physical drawing range."""
    if not originals or len(actions) != 1:
        return None
    donor, (offset, n) = next(iter(actions.items()))
    raw = data.fight(row["head"])
    # No owner may cross a facing boundary or interpret these as utility
    # pictures. A second set of IDs needs the full duplication proof.
    if (not donor or any(c[0] or not any(c) or 4*sum(c)>len(raw)
                         or not set(c) <= {0,n} for c in layouts)):
        return None
    repeat = repeated_strip(raw, (n,))
    if len(raw) != 4*n and not repeat:
        return None
    proof = source_match(data, dict(row,repeat=repeat), actions, 0, n, originals)
    if donor not in proof:
        return None
    row["repeat"] = repeat
    result = dict(count=n, start=0, available=n, donor=donor, offset=offset,
                  frames=list(range(n)), proof=proof[donor])
    if donor in contacts:
        result["contact"] = contacts[donor]
    return result


def plan_moves(raw, counts, actions, contacts, historical=None):
    plans = []
    for style,count in enumerate(counts):
        if not count:
            continue
        start = sum(counts[:style])*4
        plan = dict(style=style, start=start, count=count)
        plans.append(plan)
        if start+count*4 > len(raw) or not all(map(drawable,raw[start:start+4*count])):
            plan["fallback"] = "incomplete original strip"
            continue
        donor = style
        if style not in actions:
            same = {i:proof for i in actions if counts[i] == count and
                    (proof:=shared_move(raw,start,sum(counts[:i])*4,count))}
            if not same and historical and style != 0:
                same = historical(start, count)
            if len(same) != 1:
                plan["fallback"] = "no matching action"
                continue
            donor,plan["reuse"] = same.popitem()
        offset, n = actions[donor]
        frames = frame_map(count,n,contacts.get(donor))
        plan.update(donor=donor, offset=offset, available=n, frames=frames)
        if donor in contacts:
            plan["contact"] = contacts[donor]
    return plans


def calibration(root, head, stored):
    aliases = json.loads((root/"catalog.json").read_text("utf8"))["aliases"]
    key = aliases.get(str(head),head)
    doc = json.loads((root/f"fight{key:03}.json").read_text("utf8"))
    scale = doc["scale"]
    if not .5 <= scale <= 2:
        raise ValueError(f"Invalid calibration scale for {head}")
    poses = {}
    for pose in doc["poses"]:
        a,b = pose["frames"]
        x,y = pose["root"]
        if not (0 <= a <= b < 10240 and math.isfinite(x) and math.isfinite(y)):
            raise ValueError(f"Invalid pose for {head}")
        for i in range(a,b+1):
            if i in poses:
                raise ValueError(f"Duplicate calibration for {head}/{i}")
            feet = pose["feet"]
            if (len(feet)>2 or any(len(pair)!=2 for pair in feet)
                    or any(not math.isfinite(c) or abs(c)>512 for pair in feet for c in pair)):
                raise ValueError(f"Invalid sole coordinates for {head}/{i}")
            poses[i] = (x,y,feet)
    period = doc.get("repeatAfter")
    if period is not None:
        if type(period) is not int or period <= max(poses) or period % 4:
            raise ValueError("Invalid repeated calibration")
        poses.update({i+period:p for i,p in poses.items()})
    if poses.keys() != stored:
        raise ValueError(f"Pose calibration differs from fight{head:03}.zip")
    return scale, poses


def contact_frames(archive, actions):
    result = {}
    if "melee-contact.txt" in archive.namelist():
        for line in archive.read("melee-contact.txt").decode("utf-8-sig").splitlines():
            if line.strip():
                key,frame = map(int,line.split(","))
                if key not in actions or key in result or not 0 <= frame < actions[key][1]:
                    raise ValueError(f"Invalid contact in {archive.filename}")
                result[key] = frame
    return result


def prepare(data, row, actions, contacts, terrain, originals=None):
    head = row["head"]
    counts = {tuple(o["frames"]) for o in row["roles"]}
    first = min(actions)
    row["moves"] = []
    if not row["bank"]:
        row["reason"] = "no Dragon fight archive"
    elif len(counts) != 1:
        shared = physical_strip(data, row, counts, actions, contacts, originals)
        if shared:
            row["physical"] = shared
        else:
            row["reason"] = "shared head with different R layouts"
    else:
        def historical(start, count):
            return source_match(data, row, actions, start, count, originals)
        row["moves"] = plan_moves(data.fight(head),counts.pop(),actions,contacts,
                                  historical if originals else None)
    usable = [m for m in row["moves"] if "donor" in m]
    if "physical" in row:
        usable.append(row["physical"])
    if usable:
        first = usable[0]["donor"]
    elif "reason" not in row:
        row["reason"] = "no complete matching action"
    row.update(stance=first, wmp=data.battle_start + head*4)
    # WMP stances use the configured head range, never a layout tile. Keep
    # these separate from fight frames even on machines with WMP_4_PIC=0.
    ids = range(row["wmp"],row["wmp"]+4)
    if any(n in terrain or not drawable(data.raw("battle",n)) for n in ids):
        raise ValueError(f"Unsafe standing range for Dragon head {head}")
    for face in range(4):
        yield "battle", row["wmp"]+face, first, face, 0
        for move in usable:
            start = move["start"] + face*move["count"]
            for k,pose in enumerate(move["frames"]):
                yield f"fight/{head}", start+k, move["donor"], face, pose
                if row.get("repeat"):
                    yield f"fight/{head}", start+k+4*move["count"], move["donor"], face, pose


def source_pose(actions, mirror, style, face, frame):
    offset,count = actions[style]
    if not (0 <= face < 4 and 0 <= frame < count):
        raise ValueError("Pose outside strip")
    flip = mirror and face >= 2
    return offset + (face-2 if flip else face)*count + frame, flip


def register(data, writer, repo, row, baker, terrain, originals=None, sheet=None):
    head = row["appearance"]
    with ZipFile(repo / "assets/resource/fight" / f"fight{head:03}.zip") as z, TemporaryDirectory() as tmp:
        folder = Path(tmp)
        actions = strips(z)
        anchors = pivots(z)
        scale, poses = calibration(repo/"assets/fighter-calibration",head,anchors.keys())
        mirror = "mirror-x" in z.namelist()
        jobs = {}
        outputs = []
        # Don't leave superseded donor art in the unpacked distribution.
        skip = set()
        if sheet and row["roles"]:
            counts = row["roles"][0]["frames"]
            for style,count in enumerate(counts):
                if str(style) in sheet["moves"]:
                    start = 4*sum(counts[:style])
                    skip.update(range(start,start+(8 if row.get("repeat") else 4)*count))
        for bank,sid,style,face,k in prepare(data,row,actions,contact_frames(z,actions),terrain,originals):
            if (bank=="battle" and sheet and "stance" in sheet) or (bank!="battle" and sid in skip):
                continue
            pose,flip = source_pose(actions, mirror, style, face, k)
            dx,dy = anchors[pose]
            x,y,feet = poses[pose]
            # Each Reimagined game unit spans two physical pixels. Two such
            # units fit in a Dragon unit. Root marks are in the former space.
            job = (pose,2*(dx+x),2*(dy+y),scale,int(flip))
            index = jobs.setdefault(job,len(jobs))
            soles = [[round((fx-x)*scale*(-.5 if flip else .5),3),round((fy-y)*scale*.5,3)]
                     for fx,fy in feet]
            outputs.append((bank,sid,index,soles))
        if not jobs:
            row.update(imported=0,scale=scale)
            return
        for pose in {key[0] for key in jobs}:
            name = f"{pose}.webp"
            (folder/name).write_bytes(z.read(name))
        lines = "".join(" ".join(map(str,item))+"\n" for item in jobs)
        result = subprocess.run([baker],cwd=tmp,text=True,input=lines,check=True,stdout=subprocess.PIPE)
        registered = [tuple(map(int,line.split())) for line in result.stdout.splitlines()]
        if len(registered) != len(jobs) or any(len(p)!=2 for p in registered):
            raise ValueError(f"Incomplete fighter render for {head}")
        for bank,sid,index,soles in outputs:
            writer.add_png(bank,sid,(folder/f"{index}.png").read_bytes(),*registered[index],4,"fighters")
            writer.entries[bank][sid]["feet"] = soles
    row["imported"] = sum(bank!="battle" for bank,_,_,_ in outputs)
    row["scale"] = scale


def describe(row):
    row["names"] = list(dict.fromkeys(role_name(Role(r["id"],r["name"],tuple(r["frames"]))) for r in row["roles"]))
    if not row["names"]:
        return "unassigned Dragon bank"
    targets = [PAINTED_FOR[n] for n in row["otherNames"] if n in PAINTED_FOR]
    if targets:
        return "borrowed artwork painted for " + ", ".join(targets)
    if row["otherNames"]:
        return "ambiguous or shared Dragon bank"
    if row["missingZips"]:
        return "no published fighter archive for this catalog entry"
    return "no published name match"


def register_feng(data, writer, kit, row, baker, terrain):
    """Layer F740 over the reviewed shared D140 redraw for R140 alone."""
    if (row["roles"] != [dict(id=111, name="游駒", frames=(0,0,0,0,10)),
                         dict(id=140, name="風清揚", frames=(0,0,10,0,0))]
            or row["slots"] != 40 or not row.get("physical", {}).get("redraw")
            or row.get("stance") != "redraw"):
        raise ValueError("Expected Dragon's registered D140 polearm for R111 and R140")
    if "740" in read_index(kit/"assets/fighter-calibration", "catalog.json")["aliases"]:
        raise ValueError("F740 needs its own calibration")
    for path, digest in (
        ("resource/fight/fight740.zip", "17e5eb0490864c46b25e16157f5a159d36744914cfd371f75a9ad79b3da96c78"),
        ("fighter-calibration/fight740.json", "e5f4b6ac14ab2dc26fc55de43c19e13cf232b334e3db44a574f70285a1296d31"),
    ):
        if sha256((kit/"assets"/path).read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unexpected F740 input: {path}")
    # Reuse the calibrated mirror, filtering and sole registration. The
    # temporary index shares the output blob store, never the numbered rows.
    alternate = Writer(data, writer.output)
    sword = dict(head=140, appearance=740, roles=row["roles"][1:], bank=True)
    register(data, alternate, kit, sword, baker, terrain)
    if (sword["imported"] != 40 or sword["moves"][0]["frames"] != list(range(10))
            or sword["moves"][0]["donor"] != 2):
        raise ValueError("Expected four complete ten-frame 御劍 facings")
    for bank, entries in alternate.entries.items():
        for sid, pose in entries.items():
            base = writer.entries[bank][sid]
            base["fighters"] = {"feng-qingyang": {k:v for k,v in pose.items() if k not in ("id","source")}}
    row["fighters"] = {"feng-qingyang": sword}


def bake_fighters(data, repo, destination, baker, archive=False, originals=None, redraws=None, feng=None):
    if originals is not None and not any(originals.glob("fight???.zip")):
        raise ValueError("Expected pre-HD fighter ZIPs for --pixel-kits")
    writer = Writer(data,destination)
    rows = compare_fighters(data,repo)["rows"]
    terrain = {int(n)//2 for n in data.battles.ravel() if n >= 0}
    sheets = read_sheets(redraws,rows) if redraws is not None else {}
    for row in rows:
        reason = describe(row)
        sheet = sheets.get(row["head"])
        row["catalogStatus"] = row["status"]
        if row["bank"]:
            row["sourceKey"] = source_key(data,row)
        layouts = {tuple(r["frames"]) for r in row["roles"]}
        if row["bank"] and len(layouts)==1:
            row["repeat"] = repeated_strip(data.fight(row["head"]),layouts.pop())
        if row["appearance"] is None:
            row.update(reason=reason, imported=0, moves=[])
        else:
            register(data,writer,repo,row,baker.resolve(),terrain,originals,sheet)
        if sheet:
            register_sheet(data,writer,row,baker.resolve(),terrain,redraws,sheet)
        row["status"] = ("original" if "stance" not in row else "stance" if not row["imported"]
                         else "complete" if row["imported"]==row["slots"] else "partial")
    if feng is not None:
        register_feng(data, writer, feng, next(r for r in rows if r["head"] == 140), baker.resolve(), terrain)
    writer.finish("KYS Dragon · Fighters with redraws" if redraws is not None else "KYS Dragon · Name-matched fighters")
    pack = Pack(destination)
    checked = pack.check(data)
    if checked["mismatches"]:
        raise ValueError("Source fighter banks changed while packaging")
    moves = [m for row in rows for m in row["moves"] if "donor" in m or m.get("redraw")]
    shared_redraws = sum(bool(r.get("physical",{}).get("redraw")) for r in rows)
    matched = [r for r in rows if r["appearance"] is not None]
    summary = dict(sourceBanks=sum(r["bank"] for r in rows), originalFrames=sum(r["slots"] for r in rows),
                   matched=len(matched), differentHead=sum(r["head"]!=r["appearance"] for r in matched),
                   stances=sum(4 for r in rows if "stance" in r), actions=len(moves)+shared_redraws,
                   redraws=[r["head"] for r in rows if "redraw" in r],
                   redrawnActions=sum(bool(m.get("redraw")) for m in moves)+shared_redraws,
                   retimed=sum(m["count"]!=m["available"] for m in moves),
                   shared=sum(m.get("donor",m["style"])!=m["style"] for m in moves),
                   historical=sum(m.get("reuse")==EXACT for m in moves),
                   costumeVariants=sum("costume stances" in m.get("reuse","") for m in moves),
                   sharedLayouts=sum("physical" in r for r in rows),
                   duplicateFrames=sum(r["imported"]//2 for r in rows if r.get("repeat")),
                   animated=sum(bool(r["imported"]) for r in rows),
                   complete=sum(bool(r["imported"]) and r["slots"]==r["imported"] for r in rows),
                   frames=sum(r["imported"] for r in rows),
                   fallback=[r["head"] for r in rows if "stance" not in r], **checked)
    write_json(destination/"matches.json",dict(summary=summary,styles=STYLE,rows=rows))
    if archive:
        pack.export(destination.with_name(destination.name+".zip"))
    return summary
