"""Private, offline playback of native combat packs against the local DOS art."""
from __future__ import annotations

from collections import defaultdict
import csv
from functools import lru_cache
from hashlib import sha256
import json
import os
from pathlib import Path
import re
from zipfile import ZipFile

from . import fighter_issues
from .fighter_import import contact_frames
from .fighter_review import check_strips
from .fighters import strips
from .numbered import png
from .pack import Pack, write_changed


@lru_cache(maxsize=1)
def classic_pivots():
    """The renderer compiles these same zero-based points into the game."""
    result = defaultdict(list)
    with Path(__file__).with_name("dragon_pivots.csv").open(encoding="ascii",newline="") as f:
        for row in csv.DictReader(f):
            bank = result[int(row["head"])]
            if int(row["id"]) != len(bank):
                raise ValueError("Classic fighter pivots must follow archive order")
            bank.append((int(row["crc32"],16),int(row["x"]),int(row["y"])))
    return result


def classic_pivot(data, bank, sid, crc):
    if bank == "battle":
        head,face = divmod(sid-data.battle_start,4)
        poses = classic_pivots().get(head)
        if not poses or data.battle_start+4*(head+1)>data.item_start:
            return None
        sid = face*(len(poses)//4)
    elif bank.startswith("fight/"):
        head = int(bank.split("/")[1])
        poses = classic_pivots().get(head)
        if not poses or len(data.fight(head))!=len(poses) or not 0<=sid<len(poses):
            return None
    else:
        return None
    source,x,y = poses[sid]
    return [x,y] if source==crc else None


def pair(data, pack, dest, bank, sid, variant=None):
    source = data.sprite(bank,sid)
    original = None
    if source is not None:
        name = f"original/{bank}/{sid}.png"
        write_changed(dest/name,png(source.image))
        original = [name,source.x,source.y,1,data.crc(bank,sid)]
        if point := classic_pivot(data,bank,sid,original[4]):
            original.append(point)
    key = "stances" if bank == "battle" and "stances" in pack.manifest["banks"] else bank
    entry = pack.entries.get((key,sid))
    replacement = None
    if entry is not None:
        if not pack.matches(data, key, sid):
            raise ValueError(f"Outdated {bank}/{sid}")
        if variant:
            entry = entry["fighters"][variant]
        path = Path(os.path.relpath(pack.root/entry["image"],dest)).as_posix()
        replacement = [path,entry["x"],entry["y"],entry["scale"]]
    return [sid,original,replacement]


def published(repo, head, styles, destination):
    """Private reference only. No unmatched poses enter the game or either ZIP."""
    path = repo/"assets/resource/fight"/f"fight{head:03}.zip"
    with ZipFile(path) as z:
        info = check_strips(z)
        actions = strips(z)
        contacts = contact_frames(z,actions)
        digest = sha256(z.read("index.txt"))
        draws = []
        for style,(offset,count) in actions.items():
            images = []
            for i in range(count*(2 if info["mirrored"] else 4)):
                pose = offset+i
                raw = z.read(f"{pose}.webp")
                image = f"published/{head:03}/{pose}.webp"
                write_changed(destination/image,raw)
                digest.update(raw)
                images.append(image)
            draws.append(dict(name=styles[style],count=count,offset=offset,paths=images,contact=contacts.get(style)))
        digest.update(json.dumps(draws,sort_keys=True).encode())
        return dict(mirror=info["mirrored"],moves=draws,revision=digest.hexdigest()[:16])


def roster(data, pack, destination, findings, flags, repo, sources):
    report = json.loads((pack.root/"matches.json").read_text("utf8"))
    for entry in report["rows"]:
        n = entry["head"]
        stance = data.battle_start+n*4
        idle = [pair(data,pack,destination,"battle",stance+i) for i in range(4)]
        redraw = entry.get("redraw")
        moves = [dict(name="站姿",kind="WMP",key="idle",count=1,frames=idle,redraw=bool(redraw and redraw["stance"]))]
        layouts = {tuple(r["frames"]) for r in entry["roles"]}
        skills = fighter_issues.starting_skills(data,entry["roles"])
        by_style = {m["style"]:m for m in entry["moves"]}
        records = {}

        def action(i):
            if i not in records:
                records[i] = pair(data,pack,destination,f"fight/{n}",i)
            return records[i]

        if entry["bank"] and len(layouts)==1:
            counts = next(iter(layouts))
            for style,count in enumerate(counts):
                if not count:
                    continue
                start = sum(counts[:style])*4
                frames = [action(i) for i in range(start,start+4*count)]
                m = by_style.get(style,{})
                reason = m.get("fallback",entry.get("reason",""))
                if reason=="no matching action":
                    m["startingSkills"] = skills.get(style,"")
                    reason = fighter_issues.original_action(m)
                if m.get("redraw"):
                    reason = f'Dragon redraw · {count} poses per facing'
                elif "donor" in m:
                    reason = f'{m["available"]} → {count} poses per facing'
                    if m.get("reuse"):
                        reason += " · " + m["reuse"]
                    if "contact" in m:
                        reason += f' · marked pose {m["contact"]}'
                moves.append(dict(name=report["styles"][style],key=str(style),kind=f"fight{n:03}",
                                  count=count,frames=frames,native=m.get("donor")==style or bool(m.get("redraw")),
                                  redraw=bool(m.get("redraw")),
                                  note=reason,poses=m.get("frames",[])))
                if m.get("redraw"):
                    moves[-1].update(cells=m["cells"],trails=m.get("trails",{}),
                                     flash=m.get("flash",{}),behind=m.get("behind",[]),
                                     outline=m.get("outline",{}))
        if "physical" in entry:
            strip = entry["physical"]
            count = strip["count"]
            painted = bool(strip.get("redraw"))
            moves.append(dict(name="Shared poses",key="shared",kind=f"fight{n:03}",
                              count=count,frames=[action(i) for i in range(4*count)],
                              native=painted,redraw=painted,note=strip["proof"],poses=strip.get("frames",[])))
            if painted:
                moves[-1].update({k:strip[k] for k in ("cells","trails","flash","behind","outline")})
            if "feng-qingyang" in entry.get("fighters", {}):
                moves[0]["name"] = "游駒 · 站姿"
                moves[-1]["name"] = "游駒 · 奇門"
                key = "feng-qingyang"
                moves.append(dict(name="風清揚 · 站姿", key=key+"-idle", kind="WMP", count=1,
                                  frames=[pair(data,pack,destination,"battle",stance+i,key) for i in range(4)]))
                moves.append(dict(name="風清揚 · 御劍", key=key, kind=f"fight{n:03}", count=count,
                                  frames=[pair(data,pack,destination,f"fight/{n}",i,key) for i in range(4*count)],
                                  native=True, note="Reimagined F740 · R140 · marked pose 6", poses=list(range(count))))
        row_issues = fighter_issues.issues(entry,report["styles"],flags.pop(n,[]))
        if any(q["move"]=="raw" for q in row_issues):
            count = max(entry["slots"],max((4*sum(c) for c in layouts),default=0))
            moves.append(dict(name="Raw IDs",kind=f"fight{n:03}",key="raw",count=count,
                              frames=[action(i) for i in range(count)],single=True,redraw=bool(redraw),
                              note="Original bank order. Empty slots have no drawing in the archive."))
        status = ("original" if "stance" not in entry else "stance" if not entry["imported"]
                  else "complete" if entry["imported"]==entry["slots"] else "partial")
        names = list(dict.fromkeys([*entry["names"],*(r["name"] for r in entry["roles"] if r["id"])]))
        fighter = dict(id=n,names=names,source=entry["appearance"],category=status,moves=moves,
                        raw=entry["slots"],used=entry["imported"],reason=entry.get("reason",""),
                        roles=[r["id"] for r in entry["roles"]],redraw=redraw,
                        mirrored=redraw["mirror"] if redraw else (entry["donor"] or {}).get("mirrored"))
        source_ids = []
        if repo and row_issues:
            if fighter["source"] is not None:
                source_ids.append(fighter["source"])
            source_ids.extend(entry["otherNames"])
            for head in source_ids:
                if head not in sources:
                    sources[head] = published(repo,head,report["styles"],destination)
        for issue in row_issues:
            issue["references"] = {h:sources[h]["revision"] for h in source_ids}
            fighter_issues.register(issue,fighter)
            findings.append(issue)
        yield fighter


def effects(data, pack, destination):
    for clip in pack.clips:
        slots = data.clip(clip["id"])
        frames = [pair(data,pack,destination,"eft",i) for i in slots]
        if len(frames)!=clip["count"] or slots.start!=clip["start"]:
            raise ValueError(f'Wrong timeline for effect {clip["id"]}')
        yield dict(id=clip["id"],names=clip.get("names",[]),category="effect",peak=clip.get("peak",0),
                   moves=[dict(name="EFT",kind="eft",count=len(frames),frames=frames)])


def review(data, fighters, destination, vfx=None, replay=None, flags=None, repo=None):
    match = re.search(rb"(?im)^\s*BATTLE_SPEED\s*=\s*(\d+)", (data.root/"kysmod.ini").read_bytes())
    custom = defaultdict(list)
    if flags:
        for f in json.loads(flags.read_text("utf-8-sig")):
            custom[f["head"]].append(f)
    findings,sources = [],{}
    doc = dict(fighters=list(roster(data,Pack(fighters),destination,findings,custom,repo,sources)),
               issues=findings,sources=sources,
               effects=list(effects(data,Pack(vfx),destination)) if vfx else [],
               speed=int(match[1]) if match else 10, replay=[])
    if custom:
        raise ValueError(f"No such Dragon head for review: {list(custom)}")
    if replay:
        for mode,path in replay.items():
            captures = [json.loads(line) for line in (path/"frames.jsonl").read_text().splitlines()]
            signature = [(r["file"],r["step"],r["rng"],r["location"],r["width"],r["height"],
                          r.get("environment")) for r in captures]
            if not signature or (doc["replay"] and signature!=expected):
                raise ValueError(f"Gameplay or timing mismatch for {mode}")
            expected = signature
            sizes = {(r["width"],r["height"]) for r in captures}
            if len(sizes)!=1:
                raise ValueError(f"Inconsistent capture dimensions for {mode}")
            doc["run"] = dict(size=sizes.pop(),steps=sorted({r["step"] for r in captures}),
                              effects=sorted({int(m[1]) for r in captures
                                              if (m:=re.search(r"-eft([0-9]+)-",r["file"]))}))
            paths = []
            for row in captures:
                name = row["file"]
                if row["location"]!=2 or not re.fullmatch(r"[a-z0-9-]+\.png",name):
                    raise ValueError("Expected battle captures only")
                target = f"qingcheng/{mode}/{name}"
                write_changed(destination/target,(path/name).read_bytes())
                paths.append(target)
            doc["replay"].append(dict(label=mode,paths=paths))
    doc["summary"] = fighter_issues.publish(destination,findings)
    template = Path(__file__).with_suffix(".html").read_text("utf8")
    body = json.dumps(doc,ensure_ascii=False,separators=(",",":")).replace("<","\\u003c")
    write_changed(destination/"index.html",template.replace("/*DATA*/",body).encode("utf8"))
    return {**{k:len(doc[k]) for k in ("fighters","effects","replay")},"review":doc["summary"]}
