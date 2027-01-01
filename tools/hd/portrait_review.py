"""Private Dragon portrait review against the packed records and native draws."""
from __future__ import annotations

from collections import Counter, defaultdict
from html import escape
from io import BytesIO

from PIL import Image

from .legacy import records
from .pack import read_index, write_changed, write_json
from .portraits import assignments, dialogue, read_roster, speakers


def selected(data, pack):
    """Resolve expected choices independently of the GUI and saved authoring report."""
    roles = read_roster(data)
    alts = assignments(roles, set(dialogue(data)), records(data.resource/"talk.idx", data.resource/"talk.grp"))
    heads = [pack.entries["head", i] for i in range(len(data.bank["head"]))]
    for i, entry in enumerate(heads):
        if (entry["source"] != data.crc("head", i) or
                (entry["x"], entry["y"], entry["scale"], entry["width"], entry["height"]) != (0, 60, 4, 240, 240)):
            raise ValueError(f"Unregistered portrait H{i}")
    for key, head in alts.items():
        if key not in heads[head].get("portraits", {}):
            raise ValueError(f"Missing H{head} alternate {key}")
    for row in roles:
        entry = heads[row["head"]]
        row["image"] = entry["portraits"][row["portrait"]] if "portrait" in row else entry["image"]
    cues = list(speakers())
    for cue in cues:
        role = cue["first"]
        cue["image"] = (roles[role]["image"] if role >= 0
                        else heads[cue["head"]]["portraits"][cue["portrait"]])
    return {"heads":heads, "roles":roles, "speakers":cues}


def native_checks(pack, rows, folder):
    """Compare every opaque and antialiased pixel on the native black capture background."""
    result = {}
    for bank, choices in rows.items():
        pages = sorted(folder.glob(f"*-{bank}-*.png"))
        if len(pages) != (len(choices) + 49)//50:
            raise ValueError(f"Incomplete or duplicate --portrait-sheets pages for {bank}")
        for number, path in enumerate(pages):
            start = number*50
            if not path.name.endswith(f"-{bank}-{start:03}.png"):
                raise ValueError(f"Unexpected portrait page {path.name}")
            with Image.open(path) as page:
                if page.size != (3200,1800):
                    raise ValueError("Capture portrait sheets at --size 3200x1800")
                rgb = page.convert("RGB")
            for i, row in enumerate(choices[start:start+50]):
                r, c = divmod(i, 10)
                x, y = (10+80*c)*4, (2+90*r)*4
                source = pack.image(row["image"])
                if source.size != (240,240):
                    raise ValueError("Expected a 4x portrait")
                expected = Image.new("RGB", source.size)
                expected.paste(source, mask=source.getchannel("A"))
                actual = rgb.crop((x, y, x+240, y+240))
                if actual.tobytes() != expected.tobytes():
                    label = row["talk"] if bank == "speakers" else row["id"]
                    raise ValueError(f"Native portrait differs for {bank} {label} in {path.name}")
        result[bank] = len(choices)
    return result


def findings(rows):
    roles = rows["roles"]
    items = []

    def note(status, reason, ids=(), heads=()):
        items.append(dict(status=status, roles=list(ids),
                          heads=sorted(set(heads) | {roles[i]["head"] for i in ids}), reason=reason))

    note("review", "R92 and R93 both say 李沅芷. R93 has a male flag, 62 HP and the ninja bank. "
         "Battle 18 lists both. No direct script call to that battle was found.", [92, 93])
    note("shared fighter", "R111 游駒 and R140 風清揚 share archive 140. The optional sword poses apply to R140 only.", [111, 140])
    note("intentional", "R30 and R55 both depict 郭靖. Packed heads 30 and 55 are identical.", [30, 55], [30])
    note("class", "Four island classes share one face per costume. Names and enemy slots stay independent.", range(497, 578))
    note("dialogue", "The innkeeper uses head 111. The shipped loose 111 PNG belongs to 游駒.", heads=[111])
    note("dialogue", "Reviewed H201 and H208 speakers use alternate faces. Ambiguous lines retain their numbered portraits.",
         heads=[201, 208])
    note("unused", "Heads 231 and 233 have no R owner or literal dialogue. Their packed designs differ from the loose duplicates.",
         heads=[231, 233])
    # Check remaining shared classes from the actual rows. A sex flag by
    # itself is unreliable in this mod and never changes a portrait.
    shared = defaultdict(list)
    for r in roles:
        if "portrait" not in r and not 497 <= r["id"] <= 577:
            shared[r["head"]].append(r)
    for head, group in sorted(shared.items()):
        ids = [r["id"] for r in group]
        if len({r["sex"] for r in group}) > 1:
            common = Counter(r["sex"] for r in group).most_common(1)[0][0]
            unusual = [r for r in group if r["sex"] != common]
            labels = ", ".join(f'R{r["id"]} {r["name"]}' for r in unusual)
            usage = "" if any(r["battles"] for r in unusual) else " Absent from enemy rosters."
            note("flag", f"H{head} has mixed sex flags. {labels} differs from the majority.{usage}", ids)
        names = list(dict.fromkeys(r["name"] for r in group))
        if len(names) > 1:
            note("class", f"H{head} shares a drawing for " + " / ".join(names), ids)
    return items


def review(data, pack, output, *, fighters=None, native=None):
    rows = selected(data, pack)
    audit = read_index(pack.root, "portrait-audit.json")
    if (any([r["image"] for r in rows[k]] != [r["image"] for r in audit[k]] for k in ("heads", "roles"))
            or audit["speakers"] != list(speakers())
            or any(any(row[k] != record.get(k) for k in ("head", "packed", "id", "battles"))
                   for row, record in zip(rows["roles"], audit["roles"], strict=True))):
        raise ValueError("The authoring audit and registered artwork disagree")
    checked = native_checks(pack, rows, native) if native else {}
    issues = findings(rows)
    island = rows["roles"][497:578]
    summary = dict(heads=len(rows["heads"]), roles=len(rows["roles"]), speakers=len(rows["speakers"]),
                   alternate=sum(len(e.get("portraits", {})) for e in rows["heads"]),
                   guarded=sum("portrait" in r for r in rows["roles"]),
                   island=dict(roles=len(island), faces=len({r["image"] for r in island}),
                               absent=[r["id"] for r in island if not r["battles"]]),
                   sources=dict(Counter(h["source"]["kind"] for h in audit["heads"])), native=checked)
    write_json(output/"review.json", dict(summary=summary, findings=issues))
    gallery(data, pack, output, audit, rows, issues, fighters)
    return summary


def gallery(data, pack, output, audit, rows, issues, fighters):
    """One local page, no server, private material excluded from both pack formats."""
    from os.path import relpath
    from urllib.parse import quote

    def link(path):
        try:
            return quote(relpath(path.resolve(), output.resolve()).replace("\\", "/"))
        except ValueError:  # On another drive
            return path.resolve().as_uri()

    def picture(url, kind):
        if not url:
            return ""
        return f'<img class="{kind}" src="{escape(url)}" loading="lazy" alt="{kind}">'

    # Emit each packed original once in the private review directory.
    for h in audit["heads"]:
        buf = BytesIO()
        data.sprite("head", h["id"]).image.save(buf, "PNG")
        write_changed(output/"packed"/f'{h["id"]}.png', buf.getvalue())

    def card(bank, slot, head, path, title, detail, tags, extra=""):
        stance = ""
        if fighters:
            n = data.battle_start + head*4 + 1
            poses = "stances" if "stances" in fighters.manifest["banks"] else "battle"
            sprite = fighters.entries.get((poses, n))
            if sprite and fighters.matches(data, poses, n) and audit["heads"][head]["owners"]:
                if slot == "R140" and head == 140:
                    sprite = sprite.get("fighters", {}).get("feng-qingyang", sprite)
                stance = link(fighters.root/sprite["image"])
        loose = data.root/"head"/f"{head}.png"
        images = (picture(f"packed/{head}.png", "packed"), picture(link(loose) if loose.is_file() else "", "loose"),
                  picture(link(pack.root/path), "selected"), picture(stance, "fighter"))
        parts = ''.join(f'<div>{img or "—"}<small>{label}</small></div>' for img, label in
                        zip(images, ("DOS","Loose","In game","Fighter")))
        return (f'<article data-kind="{bank}" data-tags="{escape(tags)}"><header><b>{escape(title)}</b>'
                f'<code>{slot} · H{head}</code></header><div class="art">{parts}</div>'
                f'<p>{escape(detail)}</p><small>{escape(extra)}</small></article>')

    cards = []
    for r in rows["roles"]:
        i, h = r["id"], r["head"]
        source = audit["roles"][i]["source"]["file"]
        tags = " ".join(x["status"] for x in issues if i in x["roles"])
        if "portrait" in r:
            tags += " override"
        if 497 <= i <= 577:
            tags += " island"
        battles = ", ".join(map(str, r["battles"])) or "none"
        stats = f'R flag {r["sex"]} · {r["maxHP"]} HP · Enemy rosters · {battles}'
        cards.append(card("roles", f"R{i}", h, r["image"], r["name"], r.get("portrait", "Numbered") + " · " + source,
                          tags, stats))
    for h in audit["heads"]:
        sid = h["id"]
        cards.append(card("heads", f"#{sid}", sid, h["image"], h["source"]["file"],
                          f'{len(h["owners"])} role rows · {len(h["dialogue"])} literal lines', h["source"]["kind"],
                          "CRC32 " + format(h["crc32"], "08x")))
    for s in rows["speakers"]:
        key = rows["roles"][s["first"]]["portrait"] if s["first"] >= 0 else s["portrait"]
        cards.append(card("speakers", f'T{s["talk"]}', s["head"], s["image"], key,
                          f'Script {s["script"]} · Talk {s["talk"]}', "override", "CRC32 " + format(s["crc32"], "08x")))
    notes = "".join(f'<li><strong>{escape(i["status"])}</strong> · {escape(i["reason"])}</li>' for i in issues)
    page = """<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Dragon portrait review</title><style>
*{box-sizing:border-box}body{margin:0 auto;padding:18px;max-width:1560px;background:#101b20;color:#efeade;
font:15px/1.45 system-ui,sans-serif}h1{font:600 26px Georgia,serif;margin:6px 0}p{margin:5px 0 2px}
nav,header{display:flex;align-items:center;gap:10px;flex-wrap:wrap}nav{position:sticky;top:0;padding:12px 0;background:#101b20}
select,input{font:inherit;background:#1c3036;border:1px solid #577579;padding:7px;color:inherit;border-radius:6px}
main{display:grid;grid-template-columns:repeat(auto-fill,minmax(min(100%,332px),1fr));gap:14px}
article{padding:14px;background:#1b2c32;border:1px solid #31464c;border-radius:10px}
header{justify-content:space-between}header b{font-size:18px}code,strong,summary{color:#f4cb87}
small{color:#acbfbc}details{margin-top:8px}summary{cursor:pointer}
.art{margin:12px 0;display:grid;grid-template-columns:1fr 1fr 1.3fr 1fr;gap:3px}
.art div{height:116px;border-radius:5px;background:#0d181e;display:flex;flex-direction:column;
align-items:center;justify-content:flex-end;padding:4px}.art img{object-fit:contain;width:100%;height:86px;object-position:bottom}
.art small{margin-top:4px}.packed,.loose{image-rendering:pixelated}
</style><h1>蒼龍逐日 · Portrait review</h1>
<div>Packed R names and original IDs · Fighter shows the physical WMP stance · Battle numbers are roster entries</div>
<details><summary>Review notes and retained sharing</summary><ul>NOTES</ul></details>
<nav><select aria-label="Section" id="kind"><option value="roles">R records</option><option value="heads">Numbered heads</option>
<option value="speakers">Dialogue guards</option></select><select aria-label="Filter" id="group">
<option value="">All</option><option value="review">Identity review</option><option value="override">Overrides</option>
<option value="island">Island</option><option value="class">Shared class</option><option value="shared fighter">Shared fighter</option>
<option value="flag">Mixed flags</option>
<option value="published">Published art</option><option value="dragon">Dragon art</option></select>
<input id="search" type="search" placeholder="Name, R497, H93, script…" aria-label="Find a portrait"><span id="count"></span></nav>
<main>CARDS</main><script>
const pick=id=>document.getElementById(id), kind=pick('kind'), group=pick('group'), search=pick('search');
const cards=[...document.querySelectorAll('article')].map(el=>[el,el.textContent.toLowerCase()]);
function update(){let n=0; const term=search.value.trim().toLowerCase();
for(const [el,text] of cards){el.hidden=el.dataset.kind!==kind.value || !el.dataset.tags.includes(group.value) || !text.includes(term);
if(!el.hidden)n++}pick('count').textContent=n+' entries'}
kind.onchange=()=>{group.value='';update()};group.onchange=search.oninput=update;update()
</script></html>"""
    write_changed(output/"index.html", page.replace("NOTES", notes).replace("CARDS", "".join(cards)).encode("utf-8"))
