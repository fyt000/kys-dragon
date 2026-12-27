"""Read-only comparison of Dragon's fighter banks and the published HD strips."""
from __future__ import annotations

from base64 import b64encode
from collections import Counter, defaultdict
from html import escape
from io import BytesIO
from zipfile import ZipFile

import yaml
from PIL import Image

from .fighters import canonical, identities, pivots, role_name, strips
from .legacy import drawable
from .pack import write_changed, write_json

STYLE = ["醫療", "拳掌", "御劍", "耍刀", "奇門"]


def check_strips(archive):
    """Validate sparse mirrored strips without inventing any fallback moves."""
    names = archive.namelist()
    if len(set(names)) != len(names):
        raise ValueError(f"Duplicate file in {archive.filename}")
    actions = strips(archive)
    mirrored = "mirror-x" in names
    anchors = pivots(archive)
    poses = {n for n in names if n.endswith(".webp") and n[:-5].isdecimal()}
    required = {start+i for start, length in actions.values()
                for i in range(length * (2 if mirrored else 4))}
    if not required or {f"{n}.webp" for n in required} != poses or required != anchors.keys():
        raise ValueError(f"Unexpected numbered assets or pivots in {archive.filename}")
    for n in required:
        with Image.open(BytesIO(archive.read(f"{n}.webp"))) as im:
            if (im.format != "WEBP" or im.n_frames != 1 or max(im.size) > 2048
                    or not im.convert("RGBA").getchannel("A").getbbox()):
                raise ValueError(f"Empty or invalid pose {archive.filename}/{n}")
    return dict(actions=[actions.get(i,(0,0))[1] for i in range(5)],
                mirrored=mirrored, stored=len(poses), logical=sum(n*4 for _,n in actions.values()))


def compare_actions(dragon, donor):
    return [dict(style=STYLE[i], dragon=n, donor=other,
                 result="same" if n == other else "absent" if not other else "extra" if not n else "retime")
            for i,(n,other) in enumerate(zip(dragon,donor,strict=True)) if n or other]


def compare_fighters(data, repo):
    root = repo / "assets/resource/fight"
    current = yaml.safe_load((repo / "config/chess_roles.yaml").read_text("utf-8-sig"))["角色列表"]
    names = defaultdict(set)
    for r in current:
        names[canonical(r["名稱"])].add(r["頭像ID"])
    donors = {}
    for path in sorted(root.glob("fight*.zip")):
        head = int(path.stem.removeprefix("fight"))
        with ZipFile(path) as z:
            donors[head] = check_strips(z)
    source = {int(p.stem[5:]) for p in (data.root / "fight").glob("fight*.idx")}
    owners = {h:(rows,match) for h,rows,match in identities(data,repo,current,donors)}
    rows = []
    for head in sorted(source | owners.keys()):
        group,candidate = owners.get(head,([],None))
        counts = sorted({o.frames for o in group})
        original = data.fight(head) if head in source else []
        painted = donors.get(candidate)
        candidates = set()
        missing_zips = set()
        missing_names = set()
        matched = []
        for o in group:
            wanted = role_name(o)
            registered = names.get(wanted,set())
            if not registered:
                missing_names.add(wanted)
            missing_zips.update(registered - donors.keys())
            variants = registered & donors.keys()
            candidates.update(variants)
            if candidate in variants:
                matched.append(o.role)
        notes = []
        checks = []
        if not group:
            notes.append("No Dragon role owns this bank")
        elif len(group) != len(matched):
            notes.append("No unambiguous painted owner for all names")
        if len({r.name for r in group}) > 1:
            notes.append("Multiple names use this head")
        if len(counts) > 1:
            notes.append("Multiple frame layouts")
        if head not in source:
            notes.append("No Dragon animation bank")
        elif not original or any(sum(c)*4 != len(original) for c in counts):
            notes.append("Archive length and role counts differ")
        if any(not drawable(r) for r in original):
            notes.append("Missing or empty Dragon frames")
        if not painted:
            notes.append("No corresponding published strip")
            if missing_zips:
                notes.append("Unpublished " + ", ".join(f"fight{n:03}.zip" for n in sorted(missing_zips)))
        else:
            checks = [compare_actions(c,painted["actions"]) for c in counts]
        problems = {item["result"] for check in checks for item in check}
        if head not in source:
            status = "no-bank"
        elif not painted:
            status = "no-match"
        elif notes:
            status = "review"
        elif "absent" in problems:
            status = "missing-style"
        elif "retime" in problems:
            status = "retime"
        else:
            status = "aligned"
        rows.append(dict(head=head,roles=[dict(id=o.role,name=o.name,frames=o.frames) for o in group],
                         roleMatches=matched, otherNames=sorted(candidates-{candidate}),
                         missingZips=sorted(missing_zips), missingNames=sorted(missing_names),
                         bank=head in source, slots=len(original), pictures=sum(map(drawable,original)),
                         appearance=candidate, donor=painted, actions=checks, notes=notes, status=status))
    summary = dict(dragonBanks=len(source),published=len(donors),roleHeads=len(owners),
                   candidates=sum(r["bank"] and bool(r["donor"]) for r in rows),
                   byStatus=dict(Counter(r["status"] for r in rows)),
                   missingStyles=sum(r["bank"] and any(a["result"]=="absent" for t in r["actions"] for a in t)
                                     for r in rows),
                   alignedNames=[r["head"] for r in rows if r["status"]=="aligned"])
    return dict(summary=summary,rows=rows)


def sample_images(data, repo, row):
    head,appearance = row["head"],row["appearance"]
    samples = []
    if row["bank"]:
        original = next((data.sprite(f"fight/{head}",i) for i,raw in enumerate(data.fight(head)) if drawable(raw)),None)
        if original:
            samples.append(("Dragon",original.image))
    if row["donor"]:
        with ZipFile(repo / "assets/resource/fight" / f"fight{appearance:03}.zip") as z:
            samples.append(("Reimagined",Image.open(BytesIO(z.read("0.webp"))).convert("RGBA")))
    for name,im in samples:
        im = im.crop(im.getbbox())
        buffer = BytesIO()
        im.save(buffer,"PNG")
        src = "data:image/png;base64,"+b64encode(buffer.getvalue()).decode("ascii")
        yield f'<img alt="{name}" title="{name}" src="{src}">'


def review_html(data,repo,report):
    cards = []
    def layout(numbers):
        return " · ".join(f"{style} {n}" for style,n in zip(STYLE,numbers) if n) or "—"
    for r in report["rows"]:
        a = r["appearance"]
        destination = f'{a:03}' if r["donor"] else "—"
        pictures = "".join(sample_images(data,repo,r))
        names = " · ".join(dict.fromkeys(escape(o["name"]) for o in r["roles"])) or "Unassigned"
        frames = " / ".join(dict.fromkeys(layout(o["frames"]) for o in r["roles"])) or "—"
        offered = layout(r["donor"]["actions"]) if r["donor"] else "—"
        notes = " · ".join(r["notes"])
        if r["otherNames"]:
            notes += " · Other heads with that name " + ", ".join(map(str,r["otherNames"]))
        cards.append(f"""<article data-status="{r['status']}"><div>{pictures}</div>
        <section><small>{r['status']}</small><b>{r['head']:03} → {destination} &nbsp; {names}</b>
        <p>Dragon &nbsp; {frames}<br>Reimagined &nbsp; {offered}</p><small>{escape(notes)}</small></section></article>""")
    opts = "".join(f'<option value="{k}">{k} ({v})</option>' for k,v in sorted(report["summary"]["byStatus"].items()))
    return """<!doctype html><meta charset="utf-8"><title>Dragon fighter review</title>
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <style>body{margin:auto;max-width:1100px;font:15px/1.45 system-ui;color:#e3e6e4;background:#172122;padding:18px}
    header{position:sticky;top:0;background:#172122;padding:8px 0 16px}input,select{font:inherit;padding:6px 8px;max-width:42%}
    main{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,460px),1fr));gap:12px}
    article{display:flex;gap:12px;background:#263434;padding:14px;border-radius:8px;align-items:center}
    article[hidden]{display:none}article div{flex:none}img{width:82px;height:116px;object-fit:contain;object-position:center bottom}
    article div img[alt=Dragon]{image-rendering:pixelated}small{display:block;color:#d9b98e}b{display:block;margin:5px 0}
    p{margin:4px 0;font-size:13px}h1{font-size:23px;margin:0 0 8px}section{min-width:0;overflow-wrap:anywhere}
    @media(max-width:540px){img{width:61px;height:86px}}</style><h1>Dragon fighter candidates</h1>
    First stored pose in each archive, scaled independently. Dragon is on the left when both are present.
    Counts are per direction. Aligned means the catalog and required strip lengths agree.
    Costume, pose and contact timing still need review. No fighter is installed by this report.
    <header><input id="search" placeholder="Name or head ID"> <select id="status"><option value="">All groups</option>""" + opts + """</select>
    <span id="total"></span></header><main>""" + "".join(cards) + """</main>
    <script>const searchBox=document.getElementById("search"), filter=document.getElementById("status")
    function update(){let n=0
      for(const row of document.querySelectorAll("article")){
        row.hidden=(filter.value && filter.value!==row.dataset.status)||!row.textContent.toLowerCase().includes(searchBox.value.trim().toLowerCase())
        if(!row.hidden)n++
      }
      document.getElementById("total").textContent=n+" heads"
    }
    searchBox.oninput=filter.onchange=update
    update()</script>"""


def review(data,repo,destination):
    result = compare_fighters(data,repo)
    write_json(destination.with_suffix(".json"),result)
    write_changed(destination.with_suffix(".html"),review_html(data,repo,result).encode("utf-8"))
    return {k:v for k,v in result["summary"].items() if k != "alignedNames"}
