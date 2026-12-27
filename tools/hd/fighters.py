"""Match Dragon R characters to published fighter artwork by name."""
from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass
import re
from struct import unpack_from

import yaml

# Explicit name variants in the two supplied catalogs. Slot 0 is the player
# template, whose raw name is replaced by the opening script.
ALIASES = {"張三豐":"張三丰", "定閑":"定閒", "狄云":"狄雲", "花鐵干":"花鐵幹",
           "鐘靈":"鍾靈", "陸天樞":"陸天抒", "云中鶴":"雲中鶴", "流云使":"流雲使",
           "恒山弟子":"恆山弟子", "恒山醫生":"恆山醫生"}

# Reimagined docs/legacy-fighter-review.md, "Shared art that stays".
# The catalog assigns these costumes to two distinct people. Only the
# named owner has actually been painted. Check the name even for equal IDs.
PAINTED_FOR = {24:"岳不群", 127:"謝遜", 128:"張無忌", 141:"程靈素",
               144:"胡斐", 145:"田歸農", 179:"閻基"}


@dataclass(frozen=True)
class Role:
    role: int
    name: str
    frames: tuple[int, ...]


def canonical(name):
    return ALIASES.get(name.strip(), name.strip())


def role_name(role):
    return "小蝦米" if role.role == 0 and role.name == "資" else canonical(role.name)


def match_names(rows, catalog, published):
    """Every owner of a Dragon frame must resolve to the same painted head."""
    names = {role_name(row) for row in rows}
    if not names or any(not name or "?" in name or "�" in name for name in names):
        return None
    candidates = defaultdict(set)
    for item in catalog:
        other = canonical(item["名稱"])
        head = item["頭像ID"]
        if head in published and other in names and PAINTED_FOR.get(head,other) == other:
            candidates[other].add(head)
    if names != candidates.keys():
        return None
    choices = set.union(*candidates.values())
    return next(iter(choices)) if len(choices) == 1 else None


def identities(data, repo, catalog=None, published=None):
    if catalog is None:
        catalog = yaml.safe_load((repo / "config/chess_roles.yaml").read_text(encoding="utf-8-sig"))["角色列表"]
    if published is None:
        published = {int(p.stem[5:]) for p in (repo/"assets/resource/fight").glob("fight*.zip")}
    owners = defaultdict(list)
    for i, pos in enumerate(range(data.offsets[0],data.offsets[1],182)):
        head, = unpack_from("<h", data.catalog, pos+2)
        name = data.name(pos+8)
        counts = unpack_from("<5h", data.catalog, pos+50)
        if min(counts) < 0 or max(counts) > 512:
            raise ValueError(f"Invalid animation counts for Dragon role {i}")
        owners[head].append(Role(i,name,counts))
    for head, rows in sorted(owners.items()):
        yield head, rows, match_names(rows, catalog, published)


def strips(archive):
    if "sprites@2x" not in archive.namelist():
        raise ValueError(f"Need 2x fighter export in {archive.filename}")
    counts = {}
    for line in archive.read("fightframe.txt").decode("utf-8-sig").splitlines():
        if not line.strip():
            continue
        style, count = map(int,line.split(","))
        if style not in range(5) or style in counts or not 0 < count <= 512:
            raise ValueError(f"Invalid fighter strip in {archive.filename}")
        counts[style] = count
    return {style:(sum(n*4 for k,n in counts.items() if k < style),count)
            for style,count in sorted(counts.items())}


def pivots(archive):
    """Read sparse, absolute pose numbers. Duplicate anchors are ambiguous."""
    anchors = {}
    for line in archive.read("index.txt").decode("utf-8-sig").splitlines():
        if not line.strip():
            continue
        match = re.fullmatch(r"\s*([0-9]+)\s*:\s*(-?[0-9]+)\s*,\s*(-?[0-9]+)\s*",line)
        if not match:
            raise ValueError(f"Invalid pivot in {archive.filename}: {line}")
        key,x,y = map(int,match.groups())
        if key in anchors or max(abs(x),abs(y)) > 2048:
            raise ValueError(f"Duplicate or invalid pivot {key} in {archive.filename}")
        anchors[key] = (x,y)
    return anchors
