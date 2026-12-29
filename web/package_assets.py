"""Package a local Dragon data tree into compressed bundles for demand loading."""
from __future__ import annotations

import argparse
from base64 import b64encode
from collections import defaultdict
import gzip
import hashlib
import io
import json
from pathlib import Path
import re
import shutil
import struct
from zipfile import ZIP_STORED, ZipFile, ZipInfo

from PIL import Image
from fontTools import subset
from fontTools.ttLib import TTFont


PACK_ROOTS = ("hd", "portraits", "fighters")
ART_ROOTS = {*PACK_ROOTS, "biomes"}
BIOME_FIELDS = ("masks relief rims lotus accents meadow dunes powder waves canopy cloud "
                "glints mist ridges frost foam puddles embers slate ochre crag basalt").split()


def runtime_art(source: Path) -> dict[str, str]:
    """Only ship installed runtime banks and the pictures those banks reference."""
    files = {}
    for root in PACK_ROOTS:
        manifest = f"{root}/pack.json"
        if not (source / manifest).is_file():
            continue
        pack = json.loads((source / manifest).read_bytes())
        if pack.get("version") != 1 or pack.get("logicalTile") != [36, 18] or not pack.get("banks"):
            raise ValueError(f"Invalid HD manifest: {manifest}")
        files[manifest] = "art-index"
        for bank, count in sorted(pack["banks"].items()):
            if not re.fullmatch(r"[a-z0-9_-]+(?:/[0-9]+)?", bank):
                raise ValueError(f"Invalid HD bank: {bank}")
            index = f"{root}/{bank}/index.json"
            data = json.loads((source / index).read_bytes())
            if data["version"] != 1 or data["bank"] != bank or len(data["sprites"]) != count:
                raise ValueError(f"Invalid HD bank index: {index}")
            files[index] = "art-index"
            # Keep neighboring IDs together, even when filenames are hashes.
            records = sorted(data["sprites"], key=lambda row: row["id"])
            records.extend(sheet["art"] for sheet in data.get("tilesets", []))
            for record in records:
                paths = [record["image"], record.get("grid"), record.get("occlusion"),
                         *record.get("portraits", {}).values(),
                         *(pose["image"] for pose in record.get("fighters", {}).values())]
                for path in filter(None, paths):
                    if not re.fullmatch(r"art/[a-z0-9_-]+/[A-Za-z0-9_.-]+\.(?:webp|png)", path):
                        raise ValueError(f"Invalid HD image path: {path}")
                    # Missing replacements use the same original-ID fallback as native.
                    if (source / root / path).is_file():
                        files[f"{root}/{path}"] = f"{root}-{path.split('/')[1]}"
    if "hd/pack.json" in files and (source / "biomes/biome.json").is_file():
        # The v1 kit uses fixed file names. Do not publish arbitrary PNGs from
        # this folder, or run material-channel and mask values through lossy WebP.
        for name in ["biome.json", "interiors.json", *(f"{field}.png" for field in BIOME_FIELDS)]:
            if (source / "biomes" / name).is_file():
                files[f"biomes/{name}"] = "biomes"
    return files


def add_art(source: Path, groups: dict) -> int:
    sizes = defaultdict(int)
    chunks = defaultdict(int)
    total = 0
    for relative, group_name in runtime_art(source).items():
        data = (source / relative).read_bytes()
        if group_name not in ("art-index", "biomes"):
            limit = 512 * 1024 if group_name.startswith("portraits-") else 2 * 1024 * 1024
            if sizes[group_name] and sizes[group_name] + len(data) > limit:
                chunks[group_name] += 1
                sizes[group_name] = 0
            sizes[group_name] += len(data)
            group_name += f"-{chunks[group_name]}"
        groups[group_name].append(("/game/" + relative, data))
        total += len(data)
    return total


def web_font(data: bytes, source: Path) -> bytes:
    # Subset from actual dialogue, record names and compiled UI text, then
    # close the alphabet over SimpleCC's conversions as in KYS-CPP.
    font = TTFont(io.BytesIO(data), recalcTimestamp=False)
    points = {point for point in font.getBestCmap()
              if not (0x3400 <= point <= 0x9FFF or 0x20000 <= point <= 0x323AF)}
    # FreeType's CJK auto-hinter measures these reference glyphs even when
    # rendering other characters. Preserve the same small-size font metrics.
    points.update(map(ord, "个为主事些人他以们你來例個們军別别到制前动動即同吗吧听呢和品响嗎囗因地增大她學它对将將對就已师師席年得情想意愿我或指收政断斯新斷既时明星是時景最會有朝期来构样樣民沒没為然照物特现現球理生用田當看眼着确种第經置者能自舰著裡要說調说谁调費费起軍过还这进這通進過道還那都配里開間间际陈限除陳随際隨雷露面顾齊"))
    dialogue = (source / "resource/talk.grp").read_bytes()
    points.update(map(ord, bytes(byte ^ 0xFF if byte else 0 for byte in dialogue).decode("cp950", errors="ignore")))
    records = (source / "save/ranger.grp").read_bytes()
    offsets = struct.unpack("<6I", (source / "save/ranger.idx").read_bytes()[:24])
    for start, end, size, field, length in (
        (offsets[0], offsets[1], 182, 8, 20),
        (offsets[1], offsets[2], 190, 2, 70),
        (offsets[2], offsets[3], 52, 2, 10),
        (offsets[3], offsets[4], 136, 2, 10),
    ):
        for position in range(start, end, size):
            points.update(map(ord, records[position + field:position + field + length].decode("cp950", errors="ignore")))
    code = Path(__file__).resolve().parents[1] / "src"
    for path in [*code.rglob("*.cpp"), *code.rglob("*.h")]:
        points.update(map(ord, path.read_text(encoding="utf-8")))
    for path in [*(source / "resource").glob("*.txt"), *(source / "list").glob("*.txt")]:
        data = path.read_bytes()
        try:
            text = data.decode("utf-8-sig")
        except UnicodeDecodeError:
            text = data.decode("cp950", errors="ignore")
        points.update(map(ord, text))
    mappings = {}
    for direction in ("ST", "TS"):
        for suffix in ("Phrases", "Characters"):
            for line in (source / "cc" / f"{direction}{suffix}.txt").read_text(encoding="utf-8").splitlines():
                if "\t" in line:
                    key, value = line.split("\t", 1)
                    mappings[direction, key] = value.split(" ", 1)[0]
    previous = -1
    while previous != len(points):
        previous = len(points)
        for (_, key), value in mappings.items():
            if set(map(ord, key)) <= points:
                points.update(map(ord, value))
    selected = subset.Subsetter()
    selected.populate(unicodes=points)
    selected.subset(font)
    stream = io.BytesIO()
    font.save(stream)
    return stream.getvalue()


def group(path: str) -> str:
    folder, _, name = path.partition("/")
    if folder == "cc":
        return "text-conversion"
    if folder == "fight":
        return "fight-" + str(int(Path(name).stem[5:]) // 32)
    if folder == "head":
        return "heads-" + str(int(Path(name).stem) // 64)
    if folder == "music":
        return "soundfont" if name.endswith(".sf2") else "music-" + str(int(Path(name).stem) // 8)
    if folder == "resource":
        # GameContent validates the battle records and map layouts before the
        # title. The much larger WMP sprite bank is only used when drawing.
        if name in ("war.sta", "warfld.grp", "warfld.idx"):
            return "core"
        if name == "talkutf8.txt":
            return "extras"
        for prefix, bundle in (("eft.", "effects"), ("hdgrp.", "portraits"),
                               ("talk.", "dialogue"), ("kdef.", "events"),
                               ("name.", "extras"), ("war", "battle")):
            if name.startswith(prefix):
                return bundle
        if name.endswith(".ttf"):
            return "fonts"
        if name in ("mmap.grp", "cloud.grp"):
            return "world"
        if name == "smp":
            return "scenes"
        if name == "wmp":
            return "battle"
        if name.endswith((".png", ".webp")):
            return Path(name).stem
    return folder if folder in ("save", "sound") else "core"


def digest(data: bytes) -> str:
    return b64encode(hashlib.sha256(data).digest()).decode("ascii")


def write_player_zip(assets: Path, manifest: dict, target: Path) -> None:
    """Use the Chess ZIP comment convention for direct reads of compressed bundles."""
    target.parent.mkdir(parents=True, exist_ok=True)
    offsets = []
    hashes = []
    with ZipFile(target, "w", ZIP_STORED, allowZip64=False) as archive:
        for name in sorted(manifest["bundles"]):
            data = (assets / name).read_bytes()
            expected = manifest["hashes"][name]
            if len(data) != manifest["sizes"][name] or digest(data) != expected:
                raise ValueError(f"Asset changed during packaging: {name}")
            archive.writestr(ZipInfo("assets/" + name), data)
            offsets.append(archive.fp.tell() - len(data))
            hashes.append(expected)
        index = json.dumps(offsets, separators=(",", ":")).encode("ascii")
        fingerprint = digest("".join(hashes).encode("ascii")).encode("ascii")
        comment = index + fingerprint + f"{len(index):08d}KYS1".encode("ascii")
        if len(comment) > 65535:
            raise ValueError("ZIP resource index too large")
        archive.comment = comment
    print(f"Player ZIP: {target} ({target.stat().st_size:,} bytes)")


def package(source: Path, output: Path, player_zip: Path | None = None, *, sf3: bool = False) -> None:
    if not (source / "kysmod.ini").is_file():
        raise ValueError(f"Game data is missing: {source / 'kysmod.ini'}")
    assets = output / "assets"
    # Running tabs still request bundles from their original manifest.
    # Keep prior content-hashed bundles available across deployments.
    assets.mkdir(parents=True, exist_ok=True)
    groups = defaultdict(list)
    original_bytes = add_art(source, groups)
    webp_bytes_saved = 0
    font_bytes_saved = 0
    for path in sorted(source.rglob("*")):
        if not path.is_file():
            continue
        relative = path.relative_to(source).as_posix()
        if relative.partition("/")[0].lower() in ART_ROOTS:
            continue
        if re.fullmatch(r"save/[rsd]\d+\.grp", relative, re.IGNORECASE):
            continue
        data = path.read_bytes()
        original_bytes += len(data)
        if relative == "resource/chinese.ttf":
            groups["font-fallback"].append(("/game/resource/chinese-full.ttf", data))
            selected = web_font(data, source)
            font_bytes_saved += len(data) - len(selected)
            data = selected
        # FluidSynth decodes every compressed sample on each track change.
        # Keep the original instrument bank in its own gzipped bundle by default.
        if sf3 and relative == "music/mid.sf2":
            from soundfont import convert_sf2
            data = convert_sf2(data)
        # The classic Dragon portrait fallback checks these three loose
        # files byte for byte before borrowing or suppressing a picture.
        if path.suffix.lower() == ".png" and relative.lower() not in {"head/93.png", "head/111.png", "head/140.png"}:
            stream = io.BytesIO()
            with Image.open(path) as image:
                image.save(stream, "WEBP", quality=80, method=6)
            if stream.tell() < len(data):
                webp_bytes_saved += len(data) - stream.tell()
                data = stream.getvalue()
        groups[group(relative)].append(("/game/" + relative, data))
    manifest = {"files": {}, "bundles": {}, "sizes": {}, "hashes": {}}
    total = 0
    for name, entries in sorted(groups.items()):
        raw = bytearray()
        members = []
        for path, data in entries:
            members.append([path, len(raw), len(data)])
            raw.extend(data)
        compressed = gzip.compress(raw, compresslevel=9, mtime=0)
        filename = f"{name}-{hashlib.sha256(compressed).hexdigest()[:16]}.pack.gz"
        (assets / filename).write_bytes(compressed)
        manifest["bundles"][filename] = members
        manifest["sizes"][filename] = len(compressed)
        manifest["hashes"][filename] = digest(compressed)
        for path, offset, size in members:
            manifest["files"][path] = [filename, size]
        total += len(compressed)
    startup = ["kysmod.ini", "resource/title.grp", "resource/open.png"]
    if "/game/resource/title-menu.webp" in manifest["files"]:
        startup.append("resource/title-menu.webp")
    manifest["startup"] = sorted({manifest["files"]["/game/" + name][0] for name in startup})
    # GameContent opens the script tables and the renderer discovers the
    # installed packs before the menu. Overlap these reads with initialization.
    early = ("resource/kdef.idx", "resource/talk.idx", "biomes/biome.json",
             *(f"{root}/pack.json" for root in PACK_ROOTS))
    manifest["preload"] = sorted({manifest["files"][f"/game/{name}"][0] for name in early
                                  if f"/game/{name}" in manifest["files"]} - set(manifest["startup"]))
    # Once the player uses the title menu, resolve the first map's data and
    # opening poses while they choose a slot. Leave terrain to the camera.
    play = ("/game/resource/chinese.ttf", "/game/save/ranger.grp",
            "/game/resource/mmap.grp", "/game/resource/smp")
    manifest["play"] = sorted({manifest["files"][path][0] for path in play if path in manifest["files"]}
                              | {name for name in manifest["bundles"]
                                 if name.startswith(("hd-walk-0-", "hd-travel-0-"))})
    (assets / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False,
                                                     separators=(",", ":")), encoding="utf-8")
    if player_zip is not None:
        write_player_zip(assets, manifest, player_zip)
    html = Path(__file__).with_name("index.html").read_text(encoding="utf-8")
    for script in ("save-backup", "asset-store", "resources"):
        marker = "<!-- " + script.upper().replace("-", "_") + "_SCRIPT -->"
        html = html.replace(marker, "<script>\n" +
                            Path(__file__).with_name(script + ".js").read_text(encoding="utf-8") + "\n</script>")
    launcher = {}
    def versioned(path: str, version: str):
        nonlocal html
        url = f"{path}?v={version}"
        html = html.replace("'" + path + "'", "'" + url + "'")
        launcher[url] = "sha256-" + digest((output / path).read_bytes())

    versioned("assets/manifest.json", hashlib.sha256((assets / "manifest.json").read_bytes()).hexdigest()[:16])
    # Shared and ordinary Wasm memory require different link targets.
    # Version each JS/Wasm pair independently. Both use the same assets and saves.
    for stem in ("kys-dragon", "kys-dragon-mt"):
        wasm = (output / (stem + ".wasm")).read_bytes()
        (output / (stem + ".wasm.gz")).write_bytes(gzip.compress(wasm, compresslevel=9, mtime=0))
        version = hashlib.sha256((output / (stem + ".js")).read_bytes() + wasm).hexdigest()[:16]
        for name in (stem + ".js", stem + ".wasm.gz"):
            versioned(name, version)
    # Pin an installed offline launcher until the player finishes installing
    # its replacement. An automatic update check must never switch the game
    # to a manifest whose bundles the player has not acquired.
    worker = Path(__file__).with_name("offline-worker.js").read_text(encoding="utf-8")
    revision = hashlib.sha256((json.dumps(launcher) + worker + html).encode()).hexdigest()[:16]
    script = f"dragon-sw-{revision}.js"
    html = html.replace("'dragon-sw.js'", f"'{script}'")
    (output / "index.html").write_text(html, encoding="utf-8")
    launcher["index.html"] = "sha256-" + digest((output / "index.html").read_bytes())
    (output / script).write_text(
        f"const revision = '{revision}';\nconst launcher = {json.dumps(launcher)};\n" + worker,
        encoding="utf-8")
    shutil.copyfile(Path(__file__).with_name("_headers"), output / "_headers")
    fallback = sum(size for name, size in manifest["sizes"].items() if name.startswith("font-fallback-"))
    print(f"{len(manifest['files'])} files -> {len(groups)} compressed bundles")
    print(f"Game data: {original_bytes:,} source bytes -> {total - fallback:,} compressed bytes + {fallback:,} optional font bytes")
    print(f"Title data: {sum(manifest['sizes'][name] for name in manifest['startup']):,} compressed bytes; WebP q80 saves {webp_bytes_saved:,} bytes")
    print(f"Chinese font subsetting saves {font_bytes_saved:,} uncompressed bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--player-zip", type=Path)
    parser.add_argument("--sf3", action="store_true", help="Shrink the MIDI instrument bank at the cost of slower track changes")
    args = parser.parse_args()
    package(args.source.resolve(), args.output.resolve(), args.player_zip, sf3=args.sf3)
