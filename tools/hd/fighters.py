"""Match Dragon R characters to published fighter candidates for review."""
from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass
from struct import unpack_from

import yaml

# Explicit name variants in the two supplied catalogs. Slot 0 is the player
# template, whose raw name is replaced by the opening script.
ALIASES = {"張三豐":"張三丰", "定閑":"定閒", "狄云":"狄雲", "花鐵干":"花鐵幹",
           "鐘靈":"鍾靈", "陸天樞":"陸天抒", "云中鶴":"雲中鶴", "流云使":"流雲使",
           "恒山弟子":"恆山弟子"}


@dataclass(frozen=True)
class Role:
    role: int
    name: str
    frames: tuple[int, ...]


def identities(data, repo):
    catalog = yaml.safe_load((repo / "config/chess_roles.yaml").read_text(encoding="utf-8-sig"))
    roles = {r["角色ID"]:r for r in catalog["角色列表"]}
    owners = defaultdict(list)
    for i, pos in enumerate(range(data.offsets[0],data.offsets[1],182)):
        head, = unpack_from("<h", data.catalog, pos+2)
        name = data.name(pos+8)
        counts = unpack_from("<5h", data.catalog, pos+50)
        if min(counts) < 0 or max(counts) > 512:
            raise ValueError(f"Invalid animation counts for Dragon role {i}")
        owners[head].append(Role(i,name,counts))
    for head, rows in sorted(owners.items()):
        candidates = set()
        for row in rows:
            other = roles.get(row.role, {})
            name = "小蝦米" if row.role == 0 else ALIASES.get(row.name,row.name)
            if other.get("名稱") == name:
                candidates.add(other["頭像ID"])
        if len(candidates) != 1:
            yield head, rows, None
        else:
            yield head, rows, candidates.pop()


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
