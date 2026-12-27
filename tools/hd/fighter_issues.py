"""Private review queue derived from Dragon's own R layouts and the import decisions."""
from __future__ import annotations

from collections import Counter
import csv
from hashlib import sha256
from io import StringIO
import json
from struct import unpack_from

from .pack import write_changed, write_json


def layout(counts, styles):
    return " · ".join(f"{style} × {n}" for style,n in zip(styles,counts) if n) or "—"


def starting_skills(data, roles):
    """List the skills selecting each style in the initial R role records."""
    skills = {}
    for owner in roles:
        offset = data.offsets[0] + 182 * owner["id"]
        for magic in unpack_from("<10h", data.catalog, offset + 126):
            pos = data.offsets[3] + 136 * magic
            if magic <= 0 or pos + 136 > data.offsets[4]:
                continue
            style, = unpack_from("<h", data.catalog, pos + 24)
            skills.setdefault(style, {})[magic] = data.name(pos + 2)
    return {style: " · ".join(f"{i:03} {name}" for i,name in sorted(moves.items()))
            for style,moves in skills.items()}


def original_action(move):
    """The importer only calls a donor missing after the entire original passes."""
    count = move["count"]
    skills = move.get("startingSkills")
    detail = f"Dragon has {4*count} original frames ({count} per facing)."
    if skills is not None:
        detail += f" Starting R skills — {skills}." if skills else " No starting R skill selects this style."
    return detail


def issues(row, styles, flags=()):
    """Give each finding a persistent key. A layout issue is distinct from unused art."""
    head, donor = row["head"],row["appearance"]
    label = f"{head:03}"
    roles = row["roles"]
    expected = sorted({tuple(o["frames"]) for o in roles})
    count = row["slots"]
    notes = []
    offered = layout(row["donor"]["actions"],styles) if row["donor"] else "—"

    def add(kind,group,title,reason,move="idle",first=None,last=None):
        # Keep the existing archive note URL when a tail is proven to repeat.
        key = f"{label}-{'tail' if kind=='repeat' else kind}-{move}"
        notes.append(dict(key=key,head=head,kind=kind,group=group,title=title,detail=reason,
                          move=move,first=first,last=last,source=donor,offered=offered,
                          roles=[o["id"] for o in roles],names=row["names"],
                          candidates=row["otherNames"],link="index.html#review/"+key))

    if row.get("redraw"):
        sheet = row["redraw"]
        for style in sheet["styles"] or ["shared"]:
            label_text = "Shared poses" if style=="shared" else styles[style]
            add("redraw","check",f"{label_text} · Dragon redraw",
                (sheet.get("basis","")+" Check ground contacts and trails in all four facings.").strip(),
                str(style))
    elif donor is None:
        reason = row["reason"]
        if not roles:
            add("unassigned","inventory","Archive without an R owner",
                "No role selects this fight bank. Keep its original frame numbers.","raw",0,count-1)
        else:
            missing = row.get("missingZips",[])
            title = ("Borrowed costume" if reason.startswith("borrowed") else
                     "Conflicting owners" if row["otherNames"] else
                     "Missing published ZIP" if missing else "No published match")
            why = reason[0].upper()+reason[1:]+". Original poses retained."
            if missing:
                why += " Missing from Reimagined: " + ", ".join(f"fight{h:03}.zip" for h in missing)+"."
            add("identity","gap",title,why)
    elif len(row["names"])>1:
        add("owners","check","Shared costume",
            "All names resolve to this costume. Check it on each owner before changing the shared art.")

    if not row["bank"]:
        count_needed = max((4*sum(c) for c in expected),default=0)
        add("archive","gap","Missing Dragon archive",
            f"R requests {count_needed} slots. No fight{label}.idx bank exists to replace. Check the original data.",
            first=0 if count_needed else None,last=count_needed-1 if count_needed else None)
    elif len(expected)>1:
        layouts = " / ".join(layout(c,styles) for c in expected)
        if "physical" in row:
            strip = row["physical"]
            n = strip["count"]
            proof = strip["proof"]
            add("layout","check","Shared poses under different R skills",
                f"{layouts}. Every facing uses {n} poses. {proof[:1].upper()+proof[1:]}. Check each owner.",
                "raw",0,count-1)
        else:
            add("layout","gap","Conflicting R layouts",
                f"Owners use different skills in the same {count}-frame bank. {layouts}. Kept the original actions.",
                "raw",0,count-1)
    elif expected:
        n = 4*sum(expected[0])
        if count>n and row.get("repeat"):
            status = "Also exported at the second set of IDs." if row["imported"]==count else "Kept the original pictures."
            add("repeat","inventory","Repeated strip outside the R moves",
                f"{row['repeat'].capitalize()}. R uses one {n//4}-pose sequence per facing. {status}",
                "raw",n,count-1)
        elif count>n:
            add("tail","inventory","Frames outside the R moves",
                f"R addresses {n} of {count} pictures. These trailing frames are preserved in the original bank.",
                "raw",n,count-1)
        if n>count:
            add("short","gap","Dragon archive ends early",
                f"R requests {n} frames. The original bank stops at ID {count-1}. Check the offsets and source data.",
                "raw",count,n-1)
        if row["pictures"]<count:
            add("blank","check","Blank source records",
                "Inspect the original archive for intentional holds before filling any empty slots.","raw",0,count-1)
    for m in row["moves"]:
        start, length = m["start"],m["count"]
        where = (str(m["style"]),start,start+4*length-1)
        style = styles[m["style"]]
        if m.get("redraw"):
            continue
        if "donor" not in m:
            if m["fallback"]=="no matching action":
                add("style","gap",f"{style} · original frames only",
                    f"{original_action(m)} The HD pack offers {offered}. No verified match. "
                    "The game plays the original frames.",*where)
            elif start+4*length<=count:
                add("incomplete","gap",f"{style} · incomplete action",
                    "At least one original record is blank. Check the source before replacing this move.",*where)
            continue
        if m.get("reuse"):
            add("reuse","check",f"{style} · shared drawing sequence",
                f"Uses {styles[m['donor']]} based on the original records ({m['reuse']}). Check the movement.",*where)
        if m["available"]!=length:
            add("retime","timing",f"{style} · {m['available']} → {length} poses",
                "Check the contact and recovery at game speed. Dragon keeps the original duration and sound timing.",*where)
    for flag in flags:
        move = str(flag.get("style","idle"))
        if flag["name"] not in row["names"] or not flag["note"].strip():
            raise ValueError(f"Review note does not identify Dragon head {head}")
        if "issue" in flag:
            match = next((q for q in notes if q["key"]==flag["issue"]),None)
            if match:
                match["detail"] += " "+flag["note"]
        else:
            add("art","check",flag["title"],flag["note"],move)
    return notes


def publish(destination, findings):
    """Regenerate machine findings only. Annotations are kept outside both files."""
    priority = {"gap":0,"check":1,"timing":2,"inventory":3}
    findings.sort(key=lambda q:(priority[q["group"]],q["head"],q["key"]))
    if len({q["key"] for q in findings})!=len(findings):
        raise ValueError("Duplicate fighter review key")
    summary = dict(heads=len({q["head"] for q in findings}),issues=len(findings),
                   groups=dict(Counter(q["group"] for q in findings)),
                   kinds=dict(Counter(q["kind"] for q in findings)),
                   gaps=len({q["head"] for q in findings if q["group"]=="gap"}))
    write_json(destination/"fighter-issues.json",dict(summary=summary,issues=findings))
    text = StringIO(newline="")
    writer = csv.writer(text)
    fields = ("key","group","head","names","roles","title","detail","bank","first","last",
              "source","offered","candidates","link")
    writer.writerow(fields)

    def field(value):
        if isinstance(value,list):
            value = " / ".join(map(str,value))
        if isinstance(value,str) and value.lstrip().startswith(("=","+","-","@")):
            return "'"+value
        return value
    for q in findings:
        writer.writerow([field(q[k]) for k in fields])
    write_changed(destination/"fighter-issues.csv",text.getvalue().encode("utf-8-sig"))
    return summary


def register(issue, fighter):
    """Bind to an actual preview and flag changed evidence on a future re-import."""
    move = next((m for m in fighter["moves"] if m["key"]==issue["move"]),None)
    if not move:
        raise ValueError(f"No review strip for {issue['key']}")
    issue["bank"] = f"fight{fighter['id']:03}" if issue["kind"]=="archive" else move["kind"]
    if issue["first"] is None:
        issue.update(first=move["frames"][0][0],last=move["frames"][-1][0])
    # Original records have a CRC attached. A replacement path is content addressed.
    evidence = [issue,move["frames"]]
    if issue["kind"]=="redraw":
        evidence += [fighter["moves"][0]["frames"],fighter["redraw"]["sha256"]]
    body = json.dumps(evidence,sort_keys=True,separators=(",",":"))
    issue["revision"] = sha256(body.encode()).hexdigest()[:16]
