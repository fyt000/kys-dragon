"""Extract independent, old-ID images for engines without the Dragon HD loader."""
from __future__ import annotations

from collections import defaultdict
from io import BytesIO
from pathlib import Path
import json
import re
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

from .assemble import DETAILS, FURNITURE, PART_HEIGHTS
from .collections import PARTS
from .characters import EVENT_PARTS
from .bamboo import BRANCHES
from .legacy import GameData, drawable
from .world_map import depth_offset
from .pack import PORTRAIT_KEY, Pack, checked_path, read_index, write_changed, write_json

FOLDERS = {"scene": "smp", "battle": "wmp", "world": "mmap",
           "head": "hdgrp", "eft": "eft", "cloud": "cloud"}


def folder(bank):
    if bank.startswith("fight/"):
        return f"fight/fight{int(bank.split('/')[1]):03}"
    return FOLDERS[bank]


def png(image):
    buf = BytesIO()
    image.save(buf, "PNG", compress_level=4)
    return buf.getvalue()


def grouped_parts(entries,bank="scene"):
    layouts = FURNITURE + DETAILS + list(PARTS.values())
    if bank == "scene":
        from .actions import MOTIONS, frame_layout
        motions = set(MOTIONS) & EVENT_PARTS.keys()
        layouts.extend(parts for first,parts in EVENT_PARTS.items()
                       if first not in motions and first!=2883)
        for first in sorted(motions | {2884}):
            for j in range(MOTIONS[first]):
                layout = frame_layout(first,j)
                if first in (4006,4027):
                    layout.append((4026,-2,0))
                layouts.append(layout)
    return [layout for layout in layouts
            if isinstance(layout, list) and all(n in entries for n, _, _ in layout)]


def biome_indices(root):
    from .biome_kit import KINDS
    indices = {"biome.json": read_index(root, "biome.json")}
    for name in ("interiors.json", "surfaces.json"):
        if (root/name).is_file():
            indices[name] = read_index(root, name)
    if (any(index["version"] != 1 for index in indices.values())
            or indices["biome.json"]["tile"] != [36, 18]
            or indices["biome.json"]["materials"] != list(KINDS)
            or indices.get("surfaces.json", {}).get("density", 2) != 2):
        raise ValueError("Unsupported biome kit")
    return indices


def biome_images(indices):
    """Only known runtime textures, even if other files live in the same folder."""
    from .biome_kit import CAVERN, FIELDS, LIGHT, WEATHER
    names = [*FIELDS, *LIGHT, *WEATHER, "accents", "rims", "lotus", "masks"]
    if "interiors.json" in indices:
        names.extend(CAVERN)
        if indices["interiors.json"].get("basalt"):
            names.append("basalt")
    if any("relief" in row for row in indices["biome.json"].get("world", [])):
        names.append("relief")
    if any("pane" in row for bank in ("scene", "battle")
           for row in indices.get("surfaces.json", {}).get(bank, [])):
        names.append("panes")
    return [name+".png" for name in names]


def numbered_biomes(root, dest, sources):
    from .biome_kit import MAP_BANKS, write_guides, write_surfaces
    indices = biome_indices(root)
    materials = indices["biome.json"]
    shared = not materials.get("battle")
    def source(bank):
        return "scene" if bank == "battle" and shared else bank

    # Filter all sidecars against the same surviving material bindings.
    matches = {bank: {r["id"]: r["source"] for r in materials.get(source(bank), [])
                      if ids.get(r["id"]) == r["source"]} for bank, ids in sources.items()}
    counts = {bank: len(ids) for bank, ids in matches.items()}
    if not sum(counts.values()):
        raise ValueError("No matching HD map IDs and source CRCs in biome kit")
    # WMP can borrow SMP only when all the borrowed rows survived the export.
    if shared and "battle" in matches and matches["battle"].items() <= matches.get("scene", {}).items():
        del matches["battle"]
    for name, index in indices.items():
        selected = {bank: [r for r in index.get(source(bank), []) if ids.get(r["id"]) == r["source"]]
                    for bank, ids in matches.items()}
        for bank in MAP_BANKS:
            if bank in index or selected.get(bank):
                index[bank] = selected.get(bank, [])
        if name == "surfaces.json":
            write_surfaces(dest/name, index)
        else:
            write_json(dest/name, index)
    for name in biome_images(indices):
        write_changed(dest/name, checked_path(root, name).read_bytes())
    write_guides(dest)
    return counts


def numbered(pack: Pack, output: Path, *, banks=(), fill: GameData | None = None, ids=None, dragon=False,
             biomes: Path | None = None):
    """Export a fresh tree. 'fill' is an opt-in, local-only extraction of legacy art."""
    selected = set(banks) or set(pack.manifest["banks"])
    if "fight" in selected:
        selected.remove("fight")
        selected.update(b for b in pack.manifest["banks"] if b.startswith("fight/"))
    if not selected or selected - set(pack.manifest["banks"]):
        raise ValueError(f"Unavailable banks: {sorted(selected - set(pack.manifest['banks']))}")
    if ids is not None and len(selected) != 1:
        raise ValueError("--ids requires exactly one --bank")
    output.mkdir(parents=True, exist_ok=False)
    catalog = {"version": 1, "logicalTile": [36,18], "banks": {}, "localOriginals": fill is not None,
               "profile": "dragon" if dragon else "baseline"}
    grouped = defaultdict(dict)
    sources = {}
    for (bank, sid), record in pack.entries.items():
        grouped[bank][sid] = record
    for bank in sorted(selected):
        directory = output / folder(bank)
        records = grouped[bank]
        available = set(records)
        if fill:
            bank_data = fill.fight(int(bank.split("/")[1])) if bank.startswith("fight/") else fill.bank[bank]
            available.update(i for i, raw in enumerate(bank_data) if drawable(raw))
        if ids is not None:
            if set(ids) - available:
                raise ValueError(f"IDs unavailable in {bank}: {sorted(set(ids) - available)}")
            available = set(ids)
        directory.mkdir(parents=True)
        entries = {}
        index = {"bank": bank, "sprites": [], "logicalTile": [36,18]}
        pivots = []
        def extract(art, name):
            record = dict(art)
            poses = record.pop("fighters", {})
            if dragon and poses:
                record["fighters"] = {key: extract(pose, f"fighters/{name}-{key}") for key, pose in poses.items()}
            portraits = record.pop("portraits", {})
            if dragon and portraits:
                record["portraits"] = {}
                for key, source in portraits.items():
                    filename = f"portraits/{name}-{key}.png"
                    write_changed(directory / filename, png(pack.image(source)))
                    record["portraits"][key] = filename
            if not dragon:
                for key in ("grid", "period", "occlusion", "feet", "accent"):
                    record.pop(key,None)
            for key, subfolder in (("image",""), ("occlusion","masks/"), ("grid","variants/")):
                if key not in record:
                    continue
                source = record[key]
                record[key] = subfolder + name + ".png"
                if source.endswith(".png") and key != "occlusion":
                    encoded = checked_path(pack.root,source).read_bytes()
                else:
                    image = pack.image(source)
                    encoded = png(image.convert("L") if key=="occlusion" else image)
                write_changed(directory / record[key], encoded)
            return record
        for sid in sorted(available):
            art = records.get(sid)
            if art and (not fill or fill.crc(bank,sid) == art["source"]):
                record = extract(art,str(sid))
                record["kind"] = "hd"
            else:
                original = fill.sprite(bank,sid) if fill else None
                if not original:
                    continue
                filename = str(sid) + ".png"
                write_changed(directory / filename, png(original.image))
                record = dict(id=sid, source=fill.crc(bank,sid), kind="classic", x=original.x, y=original.y,
                              scale=1, width=original.image.width, height=original.image.height, image=filename)
            if bank in ("scene","battle") and sid in BRANCHES and record["kind"] == "hd":
                record["ports"] = BRANCHES[sid]
            if bank=="world":
                k = record["scale"]
                record["depthOffset"] = depth_offset(record["width"]//k,record["height"]//k,record["y"])
            pivots.append(f"{sid}:{record['x']},{record['y']}")
            index["sprites"].append(record)
            entries[sid] = record
        if bank=="world":
            # The two 1×1 RLE placeholders in Dragon have real SDL surfaces.
            # Their entries influence quickSortB's swaps before the blitter
            # skips them. Preserve the depth from their zero-based pivots.
            markers = {478:10,2500:14}
            index["noPixels"] = [n for n in markers if n not in entries]
            index["sortOnly"] = {str(n):depth_offset(1,1,markers[n]) for n in index["noPixels"]}
        if bank == "scene":
            # Dragon maps contain a few references to empty records and one
            # reference outside the original bank. A real entry always wins.
            index["noPixels"] = [i for i in (262,1214,2474,7500) if i not in entries]
            if entries.get(1941,{}).get("source")==2999241477 and entries.get(0,{}).get("source")==752343475:
                index["sceneProjection"] = {"1941":{"id":0,"lift":50}}
        if bank in ("scene", "battle"):
            index["assemblies"] = grouped_parts(entries,bank)
            heights = {str(i):h for i,h in PART_HEIGHTS.items() if i in entries}
            if heights:
                index["assemblyHeights"] = heights
        if bank == "eft":
            index["clips"] = [c for c in pack.clips if all(i in entries for i in range(c["start"],c["start"]+c["count"]))]
        if bank == "head" and dragon:
            from .portraits import guards, speakers
            # A partial export must never point at an omitted face or actor.
            index["roles"] = [row for row in guards()
                              if row["portrait"] in entries.get(row["head"], {}).get("portraits", {})]
            owners = {row["id"]: row["head"] for row in index["roles"]}
            index["speakers"] = []
            for row in speakers():
                head = row["head"]
                if row["first"] < 0:
                    if row["portrait"] not in entries.get(head, {}).get("portraits", {}):
                        continue
                elif any(owners.get(i) != head for i in range(row["first"], row["last"]+1)):
                    continue
                index["speakers"].append(row)
        for i, sheet in enumerate(pack.tilesets.get(bank, []) if dragon else []):
            wanted = {sheet["id"]} | {c["id"] for rule in sheet["rules"] for c in rule["match"]}
            if all(entries.get(n,{}).get("kind") == "hd" for n in wanted):
                index.setdefault("tilesets", []).append(dict(sheet,
                    art=extract(sheet["art"], f"connected/{sheet['id']}-{i}")))
        write_changed(directory / "index.txt", ("\n".join(pivots)+"\n").encode("ascii"))
        write_json(directory / "index.json",index)
        if biomes and bank in ("scene", "battle", "world"):
            sources[bank] = {i:r["source"] for i,r in entries.items() if r["kind"] == "hd"}
        catalog["banks"][bank] = {"folder":folder(bank), "hd":sum(e["kind"]=="hd" for e in entries.values()),
                                  "classic":sum(e["kind"]=="classic" for e in entries.values())}
    if biomes:
        catalog["biomes"] = numbered_biomes(biomes, output/"biomes", sources)
    write_json(output / "catalog.json", catalog)
    readme = Path(__file__).resolve().parents[2] / "docs/artwork/NUMBERED.md"
    write_changed(output / "README.md", readme.read_bytes())
    for source, target in (("standalone.py","read_tiles.py"),("pure_map.py","pure_map.py")):
        write_changed(output / target, Path(__file__).with_name(source).read_bytes())
    if "world" in selected:
        write_changed(output / "world_map.py",Path(__file__).with_name("world_map.py").read_bytes())
    return catalog


def archive_numbered(root, destination):
    """Only export the files declared in the numbered catalog. Never bundle local fills."""
    catalog = read_index(root,"catalog.json")
    if catalog["localOriginals"]:
        raise ValueError("A local classic fill cannot be bundled as an HD art release")
    files = {"catalog.json", "README.md", "read_tiles.py", "pure_map.py"}
    if "biomes" in catalog:
        from .biome_kit import GUIDES
        indices = biome_indices(root/"biomes")
        files.update("biomes/"+name for name in (*indices, *biome_images(indices), *GUIDES))
    if "world" in catalog["banks"]:
        files.add("world_map.py")
    for bank, info in catalog["banks"].items():
        if info["folder"] != folder(bank):
            raise ValueError("Inconsistent numbered folder")
        prefix = folder(bank) + "/"
        files.update(prefix+name for name in ("index.json", "index.txt"))
        index = read_index(root, prefix + "index.json")
        if any(r["kind"] != "hd" for r in index["sprites"]):
            raise ValueError("Unexpected classic fill")
        for entry in index["sprites"] + [o["art"] for o in index.get("tilesets", [])]:
            for key, pose in entry.get("fighters", {}).items():
                if (not (bank == "battle" or bank.startswith("fight/")) or not PORTRAIT_KEY.fullmatch(key)
                        or type(entry["id"]) is not int or pose["image"] != f"fighters/{entry['id']}-{key}.png"):
                    raise ValueError("Invalid numbered fighter path")
                files.add(prefix + pose["image"])
            for key, path in entry.get("portraits", {}).items():
                if (bank != "head" or not PORTRAIT_KEY.fullmatch(key) or type(entry["id"]) is not int
                        or path != f"portraits/{entry['id']}-{key}.png"):
                    raise ValueError("Invalid numbered portrait path")
                files.add(prefix + path)
            for key in ("image", "grid", "occlusion"):
                if key in entry:
                    name = prefix + entry[key]
                    if not re.fullmatch(r"(?:(?:masks|variants)/)?[0-9]+[.]png|connected/[0-9]+-[0-9]+[.]png",entry[key]):
                        raise ValueError(f"Invalid numbered image path {name}")
                    files.add(name)
    sources = [(name,checked_path(root,name)) for name in sorted(files)]
    destination.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(destination,"x") as out:
        for name,path in sources:
            item = ZipInfo(name)
            if not name.endswith(".png"):
                item.compress_type = ZIP_DEFLATED
            out.writestr(item,path.read_bytes())


def village_sample(pack, data, output, *, dragon=False):
    """Make a local working example and a separate ZIP without the game layout."""
    from .pure_map import static_tiles
    draws = list(static_tiles(data.root / "save/allsin.grp",70,layered=True))
    ids = {row[0] for row in draws}
    if any(("scene",i) not in pack.entries or pack.entries["scene",i]["source"]!=data.crc("scene",i) for i in ids):
        raise ValueError("This example needs every static village ID with matching source bytes")
    catalog = numbered(pack,output,banks=["scene"],ids=ids,dragon=dragon)
    archive = output.with_name(output.name+"-art.zip")
    archive_numbered(output,archive)
    layout = (json.dumps(dict(tiles=draws),separators=(",",":"))+"\n").encode("ascii")
    write_changed(output/"village.json",layout)
    # This second archive is explicitly local. Never walk arbitrary files.
    with ZipFile(archive) as art, ZipFile(output.with_name(output.name+"-local.zip"),"x") as sample:
        for f in art.infolist():
            sample.writestr(f,art.read(f))
        sample.writestr(ZipInfo("village.json"),layout,compress_type=ZIP_DEFLATED)
    return dict(profile=catalog["profile"],placements=len(draws),ids=len(ids),folder=str(output))
