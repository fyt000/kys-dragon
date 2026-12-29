"""Bake the Dragon portrait bank without borrowing a fighter ID as a face."""
from __future__ import annotations

from collections import defaultdict
import csv
from hashlib import sha256
from io import BytesIO
from pathlib import Path
import subprocess
from struct import unpack_from
from tempfile import TemporaryDirectory
import zlib

from PIL import Image
import yaml

from .fighter_redraw import png
from .fighters import Role, identities, match_names
from .legacy import Sprite, WIDTHS, records
from .pack import Pack, PORTRAIT_KEY, Writer, read_index, write_json


def table(name):
    with Path(__file__).with_name(name).open(encoding="ascii", newline="") as stream:
        yield from csv.DictReader(stream)


def guards():
    seen = set()
    for cell in table("dragon_portraits.csv"):
        first, last, head = (int(cell[key]) for key in ("first", "last", "head"))
        key = cell["portrait"]
        if (not 0 <= first <= last or head < 0 or not PORTRAIT_KEY.fullmatch(key) or key == "original"
                or len(cell["packed"]) != 20 or len(bytes.fromhex(cell["packed"])) != 10):
            raise ValueError(f"Invalid portrait signature {cell}")
        for role in range(first, last+1):
            if role in seen:
                raise ValueError(f"Duplicate portrait guard for R{role}")
            seen.add(role)
            yield dict(id=role, head=head, packed=cell["packed"], portrait=key)


def speakers():
    seen = set()
    for cell in table("dragon_speakers.csv"):
        row = {k:int(v, 0) if k != "portrait" else v for k, v in cell.items()}
        key = row["script"], row["talk"], row["head"]
        if (key in seen or min(key) < 0 or
                not (row["first"] == row["last"] == -1 and PORTRAIT_KEY.fullmatch(row["portrait"])
                     or 0 <= row["first"] <= row["last"] and not row["portrait"])):
            raise ValueError(f"Invalid speaker guard {row}")
        seen.add(key)
        yield row


def dialogue(data):
    """Only literal opcode 1 has a stable script, line and portrait."""
    for sid, raw in enumerate(data.scripts):
        words = unpack_from(f"<{len(raw)//2}h", raw)
        pc = 0
        while pc < len(words) and 0 <= words[pc] < len(WIDTHS):
            op = words[pc]
            if pc + WIDTHS[op] > len(words):
                break
            if op == 1 and words[pc+2] >= 0:
                yield sid, words[pc+1], words[pc+2]
            pc += WIDTHS[op]


def read_roster(data):
    start, end = data.offsets[:2]
    if (end-start) % 182 or not 0 <= start < end <= len(data.catalog):
        raise ValueError("Invalid Dragon R layout")
    battles = (data.resource/"war.sta").read_bytes()
    if len(battles) % 186:
        raise ValueError("Invalid Dragon battle list")
    deployed = defaultdict(set)
    for pos in range(0, len(battles), 186):
        for enemy in unpack_from("<20h", battles, pos+66):
            if enemy >= 0:
                deployed[enemy].add(pos//186)
    result = []
    for i, pos in enumerate(range(start, end, 182)):
        head, = unpack_from("<h", data.catalog, pos+2)
        sex, = unpack_from("<h", data.catalog, pos+28)
        maximum, = unpack_from("<h", data.catalog, pos+36)
        result.append(dict(id=i, head=head, name=data.name(pos+8), packed=data.catalog[pos+8:pos+18].hex(),
                           sex=sex, maxHP=maximum, battles=sorted(deployed[i])))
    return result


def assignments(roster, lines, talks):
    """Require the reviewed originals at authoring time. Runtime checks each record separately."""
    alts = {}
    for row in guards():
        i = row["id"]
        if i >= len(roster) or any(row[k] != roster[i][k] for k in ("id", "head", "packed")):
            raise ValueError(f"Role changed since portrait review: R{i}")
        roster[i]["portrait"] = row["portrait"]
        if alts.setdefault(row["portrait"], row["head"]) != row["head"]:
            raise ValueError("A shared portrait belongs to more than one numbered head")
    for row in speakers():
        n, h = row["talk"], row["head"]
        if (row["script"], n, h) not in lines or n >= len(talks) or row["crc32"] != zlib.crc32(talks[n]):
            raise ValueError(f"Changed dialogue for portrait {row}")
        if row["first"] < 0:
            if alts.setdefault(row["portrait"], h) != h:
                raise ValueError(f"Conflicting speaker portrait {row}")
        else:
            group = roster[row["first"]:row["last"]+1]
            if (len(group) != row["last"]-row["first"]+1 or any(r["head"] != h for r in group)
                    or len({r.get("portrait") for r in group}) != 1 or "portrait" not in group[0]):
                raise ValueError(f"Ambiguous dialogue group {row}")
    return alts


def sources(data, repo, roster):
    # Never assume a matching number in the other game means the same person.
    catalog = yaml.safe_load((repo/"config/chess_roles.yaml").read_text("utf-8-sig"))["角色列表"]
    root = repo/"assets/resource/head"
    published = {int(p.stem) for p in root.glob("*.webp") if p.stem.isdigit()}
    out = {}
    for head, owners, _ in identities(data, repo, catalog, published):
        rows = [owner for owner in owners if "portrait" not in roster[owner.role]]
        donor = match_names(rows, catalog, published)
        # 211's red horned namesake differs from Dragon's olive fighter.
        if donor is not None and head != 211:
            out[head] = donor
    # Dialogue-only identities reviewed against the original scripts.
    # 30 and 55 are also identical in hdgrp, with no R owner for 30.
    for head, name in ((225, "韋小寶"), (242, "李文秀"), (259, "小蝦米")):
        donor = match_names([Role(-1, name, ())], catalog, published)
        if donor is None:
            raise ValueError(f"Missing or ambiguous dialogue portrait for {name}")
        out[head] = donor
    if data.raw("head", 30) != data.raw("head", 55):
        raise ValueError("Unexpected portrait in unowned head 30")
    out[30] = out[55]
    return out


def register(masters, doc, kits, donors):
    if doc["donors"] != {str(head): donor for head, donor in donors.items()}:
        raise ValueError("Published portrait assignments changed since review")
    jobs = {}
    for head, donor in donors.items():
        path = kits/"assets/resource/head"/f"{donor}.webp"
        with Image.open(path) as image:
            if image.mode != "RGBA" or image.size != (256, 256) or image.getextrema()[3] != (0, 255):
                raise ValueError(f"Unexpected published portrait {path}")
        if sha256(path.read_bytes()).hexdigest() != doc["published"].get(str(donor)):
            raise ValueError(f"Changed published portrait {donor}")
        jobs[str(head)] = (path, (0, 0, 256, 256), 0)
    for key, sheet in doc["sheets"].items():
        if not PORTRAIT_KEY.fullmatch(key):
            raise ValueError(f"Invalid sheet name {key}")
        name = key+".png"
        _, (w, h) = png(masters, name, 8192, sheet["sha256"])
        for target, rect in sheet["cells"].items():
            x, y, width, height = rect
            if (target in jobs or any(type(k) is not int for k in rect) or min(x,y) < 0
                    or min(width,height) < 120 or max(width,height) > 1920
                    or x+width > w or y+height > h):
                raise ValueError(f"Invalid or duplicate portrait cell {target} in {name}")
            jobs[target] = (masters/name, rect, 8)
    # 風清揚 has separate battle and dialogue numbers. Each still gets
    # its own CRC and numbered file, with the same face in both places.
    if "249" in jobs or "140" not in jobs:
        raise ValueError("Expected one 風清揚 portrait at head 140")
    jobs["249"] = jobs["140"]
    return jobs


def bake_cells(baker, jobs):
    """Use the fighter baker's premultiplied area filter with a fixed UI footprint."""
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        inputs, commands = {}, []
        for path, (x, y, w, h), cutoff in jobs.values():
            if path not in inputs:
                inputs[path] = len(inputs)
                (root/f"input{inputs[path]}").write_bytes(path.read_bytes())
            scale = 240 / max(w, h)
            commands.append(f"{inputs[path]} {x+w/2} {y+h} {scale} 0 {x} {y} {w} {h} {cutoff}\n")
        result = subprocess.run([str(baker.resolve()), "--portraits"], cwd=root, text=True,
                                input="".join(commands), capture_output=True, check=False)
        if result.returncode or result.stdout.splitlines() != ["30 60"]*len(commands):
            raise ValueError(f"Portrait bake failed. Rebuild kys_fighter_baker. {result.stderr}")
        for i, key in enumerate(jobs):
            raw, size = png(root, f"{i}.png", 240)
            if size != (240, 240):
                raise ValueError(f"Unexpected portrait size for {key}")
            with Image.open(BytesIO(raw)) as image:
                yield key, image.copy()


def bake_portraits(data, kits, destination, masters, baker, bundle=False, feng=None):
    roster = read_roster(data)
    doc = read_index(masters, "registration.json")
    signature = sha256(b"".join(r["head"].to_bytes(2, "little", signed=True) + bytes.fromhex(r["packed"])
                                for r in roster)).hexdigest()
    if doc["version"] != 1 or signature != doc["roster"]:
        raise ValueError("R identities changed since portrait review")
    for name in ("hdgrp.idx", "hdgrp.grp"):
        if sha256((data.resource/name).read_bytes()).hexdigest() != doc["archives"][name]:
            raise ValueError(f"Original portrait archive changed since review: {name}")
    lines = set(dialogue(data))
    talks = records(data.resource/"talk.idx", data.resource/"talk.grp")
    alts = assignments(roster, lines, talks)
    donors = sources(data, kits, roster)
    jobs = register(masters, doc, kits, donors)
    if feng is not None:
        source = feng/"assets/resource/head/740.webp"
        if sha256(source.read_bytes()).hexdigest() != "3ba592b5fa4e51f014072ffc56367c3f024f39e2afa7e36f2e1f0a1f7eea55d1":
            raise ValueError("Unexpected H740 portrait")
        for head in (140, 249):
            jobs[str(head)] = (source, (0, 0, 256, 256), 0)
            donors[head] = 740
    expected = set(map(str, range(len(data.bank["head"])))) | set(alts)
    if expected != jobs.keys():
        raise ValueError(f"Unresolved portrait cells: {sorted(expected ^ jobs.keys())}")
    writer = Writer(data, destination)
    artwork = {}
    # Bind each alternate to its original ID, including that picture's CRC.
    jobs = dict(sorted(jobs.items(), key=lambda item: (not item[0].isdigit(), item[0])))
    for key, image in bake_cells(baker, jobs):
        if key in alts:
            writer.portrait(alts[key], key, image)
        else:
            writer.add("head", int(key), Sprite(image, 0, 60, 4), folder="portraits")
        artwork[key] = dict(kind="published" if key.isdigit() and int(key) in donors else "dragon",
                            file=jobs[key][0].name)
    writer.finish("KYS Dragon · Portraits")
    pack = Pack(destination)
    result = pack.check(data)
    if result["mismatches"]:
        raise ValueError("Portrait archive mismatch")
    owners = defaultdict(list)
    for row in roster:
        key = row.get("portrait", str(row["head"]))
        entry = pack.entries["head", row["head"]]
        row["image"] = entry["portraits"][key] if "portrait" in row else entry["image"]
        row["source"] = artwork[key]
        owners[row["head"]].append(row["id"])
    report = dict(roles=roster, speakers=list(speakers()), heads=[
        dict(id=h, owners=owners[h], source=artwork[str(h)], crc32=data.crc("head", h),
             image=pack.entries["head", h]["image"],
             loose=(data.root/"head"/f"{h}.png").is_file(),
             dialogue=[(s,t) for s,t,i in sorted(lines) if i==h])
        for h in range(len(data.bank["head"]))])
    write_json(destination/"portrait-audit.json", report)
    if bundle:
        pack.export(destination.with_name(destination.name+".zip"))
    return dict(**result, roles=len(roster), guarded=sum("portrait" in row for row in roster),
                alternate=len(alts), published=len(donors), dialogue=len(report["speakers"]))
