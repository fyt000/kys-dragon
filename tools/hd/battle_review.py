"""Private comparison of all original battle fields, using native SDL captures."""
from __future__ import annotations

import json
from pathlib import Path
from struct import unpack_from
import subprocess
from tempfile import TemporaryDirectory

import numpy as np

from .legacy import drawable, layer_ids
from .pack import Pack, write_changed, write_json

PRESETS = {
    "classic": ["--classic"], "base": ["--no-biomes"],
    "golden": ["--battle-biomes", "--light", "golden", "--weather", "auto", "--at-ms", "2300"],
    "night": ["--battle-biomes", "--light", "night", "--weather", "rain", "--at-ms", "1250"],
}


def encounters(data):
    # TWarData in kys_records.h, not the similarly named war1.sta.
    records = (data.resource / "war.sta").read_bytes()
    if len(records) % 186:
        raise ValueError("Truncated war.sta")
    result = [[] for _ in data.battles]
    for slot, p in enumerate(range(0, len(records), 186)):
        field = unpack_from("<h", records, p+12)[0]
        if not 0 <= field < len(result):
            raise ValueError(f"Unknown WMP field {field} for encounter {slot}")
        name = records[p+2:p+12].split(b"\0")[0].decode("cp950", "replace").strip()
        result[field].append(dict(slot=slot, name=name))
    return result


def coverage(data, pack, bindings):
    table = {b["id"]: b["source"] for b in (bindings.get("battle") or bindings["scene"])}
    used, fields = set(), []
    for layers in data.battles:
        ids = {int(i) for n, layer in enumerate(layers)
               for i in np.unique(layer_ids(layer, n == 0)) if i >= 0 and drawable(data.raw("battle", i))}
        used.update(ids)
        fields.append(sorted(ids))
    for i in used:
        crc = data.crc("battle", i)
        if pack.entries.get(("battle", i), {}).get("source") != crc or table.get(i) != crc:
            raise ValueError(f"No matching terrain or environment binding for WMP {i}")
        if not bindings.get("battle") and data.raw("battle", i) != data.raw("scene", i):
            raise ValueError(f"Incompatible SMP alias for WMP {i}")
    return fields, len(used)


def review(data, kit: Path, pack: Pack, destination: Path, cli: Path, existing: Path | None = None):
    references = encounters(data)
    fields, nids = coverage(data, pack, json.loads((kit/"biome.json").read_text(encoding="utf-8")))
    views = []
    with TemporaryDirectory() as scratch:
        work = Path(scratch)
        for mode, flags in PRESETS.items():
            directory = Path(f"{existing}-{mode}") if existing else work/mode
            if not existing:
                args = [cli.resolve(), "--mod", data.root, "--save-dir", work/"slots",
                        "--run", "examples/qingcheng.jsonl", "--steps", "11", "--battle-views",
                        "--size", "1600x900", "--capture", directory, *flags]
                if mode != "classic":
                    args += ["--hd", pack.root]
                if "--battle-biomes" in flags:
                    args += ["--biomes", kit]
                subprocess.run(args, check=True, stdout=subprocess.DEVNULL)
            frames = [json.loads(line) for line in (directory/"frames.jsonl").read_text().splitlines()]
            if len(frames) != len(fields)+1 or frames[0]["location"] != 2:
                raise ValueError(f"Incomplete battle sweep for {mode}")
            for i, row in enumerate(frames):
                field = i-1
                name = ("0011.png" if not i else f"0011-battle-{field:03}.png")
                if row["file"] != name or (row["width"],row["height"]) != (1600,900):
                    raise ValueError(f"Unexpected capture {name}")
                view = row.get("battleView", {})
                if i and view.get("id") != field:
                    raise ValueError(f"Wrong layout in {name}")
                env = row.get("environment")
                if (mode in ("golden", "night")) != bool(env) or (env and env["light"] != mode):
                    raise ValueError(f"Wrong environment in {name}")
                if env and (env["timeMs"] != int(flags[-1]) or (mode=="night" and env["weather"]!="rain")):
                    raise ValueError(f"Wrong weather clock in {name}")
                if mode == "classic":
                    views.append(dict(id=field, encounters=references[field] if i else [],
                                      ids=fields[field] if i else [], camera=[view.get("x"),view.get("y")],
                                      rng=row["rng"], images={}))
                v = views[i]
                if v["camera"] != [view.get("x"),view.get("y")] or row["rng"] != v["rng"]:
                    raise ValueError(f"Camera or gameplay drift in {name}")
                if i and mode == "base":
                    v["depth"] = view["depthCrc"]
                if i and env and v["depth"] != view["depthCrc"]:
                    raise ValueError(f"Changed WMP blocking depth on layout {field}")
                path = f"{mode}/{'replay' if not i else str(field)}.png"
                raw = (directory/name).read_bytes()
                if env and raw == (destination/v["images"]["base"]["path"]).read_bytes():
                    raise ValueError(f"Unlit layout {field}")
                write_changed(destination/path,raw)
                v["images"][mode] = dict(path=path, weather=env and env["weather"])
    summary = dict(layouts=len(fields), encounters=sum(map(len,references)), used=sum(map(bool,references)),
                   ids=nids, depthChecks=len(fields)*2, frames=len(views)*len(PRESETS))
    doc = dict(summary=summary,views=views)
    write_json(destination/"review.json",doc)
    template = Path(__file__).with_suffix(".html").read_text(encoding="utf-8")
    write_changed(destination/"index.html",template.replace("/*DATA*/",json.dumps(doc).replace("<","\\u003c")).encode())
    return summary
