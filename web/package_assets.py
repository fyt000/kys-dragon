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
import sys
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile, ZipInfo

from fontTools import subset
from fontTools.ttLib import TTFont
from art_package import ArtSources, compact_banks, layout, prepare_art, webp, webp_name


REQUIRED = ("kysmod.ini", "save/ranger.idx", "save/ranger.grp", "save/allsin.grp",
            "save/alldef.grp", "resource/chinese.ttf", "resource/eng.ttf",
            "resource/kdef.grp", "list/effect.bin")
PACK_ROOTS = ("hd", "portraits", "fighters", "vfx")
RUNTIME = ("kysmod.ini", "cc/*.txt", "list/leave.bin", "list/levelup.bin", "list/effect.bin",
           "list/match.bin", "list/*.txt", "resource/*", "music/*.mid", "music/*.mp3",
           "music/*.sf2", "sound/*.wav", "fight/*.grp", "fight/*.idx", "head/*.png", "head/*.webp",
           "item/*.png", "item/*.webp", "save/ranger.idx", "save/ranger.grp", "save/allsin.grp", "save/alldef.grp")
BIOME_FIELDS = ("masks relief panes rims lotus accents meadow dunes powder waves canopy cloud "
                "glints mist ridges frost foam puddles embers slate ochre crag basalt").split()


def biome_group(name: str) -> str:
    # Keep stable boundaries so changing a material only invalidates its family.
    name = Path(name).stem
    if name == "relief":
        return "biomes-relief"
    if name in ("interiors", "surfaces", "panes", "embers", "slate", "ochre", "crag", "basalt"):
        return "biomes-interiors"
    if name in ("meadow", "dunes", "powder", "canopy", "ridges", "frost"):
        return "biomes-ground"
    if name in ("waves", "cloud", "glints", "mist", "foam", "puddles"):
        return "biomes-weather"
    return "biomes-base"


def runtime_files(source: Path):
    """Keep player saves and unregistered art out of both delivery formats."""
    for pattern in RUNTIME:
        for path in sorted(source.glob(pattern)):
            if path.is_file() and path != source / "resource/pack.json":
                yield path.relative_to(source).as_posix(), path


def stance_range(source: Path) -> tuple[int, int]:
    ini = source / "kysmod.ini"
    settings = ini.read_bytes() if ini.is_file() else b""
    def constant(key: bytes, default: int) -> int:
        match = re.search(rb"(?im)^\s*" + key + rb"\s*=\s*(\d+)", settings)
        return int(match[1]) if match else default
    return constant(b"BEGIN_BATTLE_ROLE_PIC", 2553), constant(b"ITEM_BEGIN_PIC", 3501)


def numbered_fighter_files(root: Path, bank: str, count: int):
    """KYS binary tables own the strip. Text mirrors and contacts are optional."""
    folder = layout.folder(bank)
    directory = root / folder
    timing = (directory / "fightframe.ka").read_bytes()
    offsets = (directory / "index.ka").read_bytes()
    if len(timing) != 10 or len(offsets) != 4 * count:
        raise ValueError(f"Inconsistent KYS offsets or frame counts: {directory}")
    frames = struct.unpack("<5h", timing)
    tables = layout.frame_files(frames)
    if not count or 4 * sum(frames) != count:
        raise ValueError(f"Expected four complete directions in {bank}")
    yield f"{folder}/fightframe.ka", "fighters-index"
    yield f"{folder}/index.ka", "fighters-index"
    if (directory / "index.txt").is_file():
        tables["index.txt"] = "".join(f"{i}: {x}, {y}\n" for i, (x, y) in
                                      enumerate(struct.iter_unpack("<hh", offsets))).encode()
    for filename in ("index.txt", "fightframe.txt"):
        path = directory / filename
        if path.is_file():
            if path.read_bytes().splitlines() != tables[filename].splitlines():
                raise ValueError(f"Inconsistent KYS offsets or frame counts: {path}")
            yield f"{folder}/{filename}", "fighters-index"

    anchors = directory / "anchors.json"
    records = None
    if anchors.is_file():
        data = json.loads(anchors.read_bytes())
        records = data["sprites"]
        if data["version"] != 1 or data["bank"] != bank or len(records) != count:
            raise ValueError(f"Invalid HD bank index: {anchors}")
        if "frames" in data and data["frames"] != list(frames):
            raise ValueError(f"Expected four complete directions matching fightframe.ka in {bank}")
        yield f"{folder}/anchors.json", "fighters-index"
    for sid in range(count):
        row = records[sid] if records is not None else {}
        stem = f"{folder}/{sid}"
        image = row.get("image", stem + ".webp")
        if ((records is not None and row.get("id") != sid) or row.get("scale", 4) != 4
                or row.get("fighters") or image not in (stem + ".webp", stem + ".png")):
            raise ValueError(f"Expected one numbered 4x frame at {bank}/{sid}")
        if not (root / image).is_file():
            raise ValueError(f"Missing numbered fighter frame: {root / image}")
        yield image, f"fighters-{bank.replace('/', '-')}"


def runtime_art(source: Path, overrides: dict[str, Path] | None = None) -> dict[str, tuple[Path, str]]:
    """Only ship installed runtime banks and the pictures those banks reference."""
    files: dict[str, tuple[Path, str]] = {}
    first_stance, stance_end = stance_range(source)
    base = "resource" if (source / "resource/pack.json").is_file() else "hd"
    for root in (base, "portraits", "fighters", "vfx"):
        is_override = bool(overrides and root in overrides)
        root_dir = overrides[root] if is_override else (source / root)
        manifest = f"{root}/pack.json"
        if not (root_dir / "pack.json").is_file():
            if is_override:
                raise ValueError(f"Missing HD manifest override: {root_dir / 'pack.json'}")
            continue
        pack = json.loads((root_dir / "pack.json").read_bytes())
        if pack.get("version") not in (1, 2) or pack.get("logicalTile") != [36, 18] or not pack.get("banks"):
            raise ValueError(f"Invalid HD manifest: {manifest}")
        if root == "fighters":
            has_fight = any(b.startswith("fight/") and c > 0 for b, c in pack["banks"].items())
            has_stance = False
            if not has_fight and pack["banks"].get("battle", 0) > 0:
                battle_idx = root_dir / "battle/index.json"
                if battle_idx.is_file():
                    bdata = json.loads(battle_idx.read_bytes())
                    has_stance = any(first_stance <= row.get("id", -1) < stance_end for row in bdata.get("sprites", []))
            if not has_fight and not has_stance:
                raise ValueError(f"No fighter poses in {root_dir}")
        if root == "vfx" and pack["banks"].get("eft", 0) <= 0:
            raise ValueError(f"No EFT bank in {root_dir}")
        files[manifest] = (root_dir / "pack.json", "art-index")
        missing = root_dir / "fight/MISSING.md"
        if missing.is_file() and any(b.startswith("fight/") for b in pack["banks"]):
            files[f"{root}/fight/MISSING.md"] = (missing, "fighters-index")
        for bank, count in sorted(pack["banks"].items()):
            if not layout.SAFE_BANK.fullmatch(bank):
                raise ValueError(f"Invalid HD bank: {bank}")
            if pack["version"] == 2 and bank.startswith("fight/"):
                for name, group in numbered_fighter_files(root_dir, bank, count):
                    files[f"{root}/{name}"] = (root_dir / name, group)
                continue
            relative = layout.index_path(bank, pack["version"])
            index_file = root_dir / relative
            index = f"{root}/{relative}"
            data = json.loads(index_file.read_bytes())
            if data["version"] != 1 or data["bank"] != bank or len(data["sprites"]) != count:
                raise ValueError(f"Invalid HD bank index: {index}")
            group = {"head": "portraits", "eft": "vfx"}.get(bank, "hd")
            if bank.startswith("fight/") or root == "fighters":
                group = "fighters"
            index_group = f"{group}-index" if group in ("fighters", "vfx") else "art-index"
            files[index] = (index_file, index_group)
            if pack["version"] == 2:
                for name, expected in layout.standard_files(data):
                    path = root_dir / name
                    if path.read_bytes() != expected:
                        raise ValueError(f"Inconsistent KYS offsets or frame counts: {path}")
                    files[f"{root}/{name}"] = (path, index_group)
            records = sorted(data["sprites"], key=lambda row: row["id"])
            records.extend(sheet["art"] for sheet in data.get("tilesets", []))
            for record in records:
                for path in layout.art_paths(record):
                    if not layout.SAFE_IMAGE.fullmatch(path):
                        raise ValueError(f"Invalid HD image path: {path}")
                    # Missing replacements use the same original-ID fallback as native.
                    art_file = root_dir / path
                    if art_file.is_file():
                        rel = f"{root}/{path}"
                        category = record.get("category", path.split("/")[1] if path.startswith("art/") else bank)
                        if not re.fullmatch(r"[a-z0-9_-]+", category) and not bank.startswith("fight/"):
                            raise ValueError(f"Invalid art category: {category}")
                        if group == "fighters" or category == "fighters":
                            group_name = f"fighters-{bank.replace('/', '-')}"
                        else:
                            group_name = f"{group}-{category}"
                        files.setdefault(rel, (art_file, group_name))
    if f"{base}/pack.json" in files and (source / "biomes/biome.json").is_file():
        # Only declared channels are public. Both the packer and renderer prefer WebP.
        names = ["biome.json", "interiors.json", "surfaces.json"]
        for field in BIOME_FIELDS:
            suffix = ".webp" if (source / "biomes" / (field + ".webp")).is_file() else ".png"
            names.append(field + suffix)
        for name in names:
            biome_file = source / "biomes" / name
            if biome_file.is_file():
                files[f"biomes/{name}"] = (biome_file, biome_group(name))
    return files


def add_art(encoded: dict, groups: dict) -> int:
    sizes = defaultdict(int)
    chunks = defaultdict(int)
    locations = defaultdict(dict)
    total = 0
    for art in encoded.values():
        relative, group_name, data = art.name, art.group, art.data
        if group_name not in ("art-index", "fighters-index", "vfx-index") and not group_name.startswith("biomes-"):
            if group_name.startswith("portraits-"):
                limit = 512 * 1024
            elif group_name.startswith(("fighters-", "vfx-")):
                limit = 1024 * 1024
            else:
                limit = 2 * 1024 * 1024
            # Keep equal frames in the same download, even across a chunk
            # boundary. Each retains its own path in the virtual filesystem.
            locations_for_group = locations[group_name]
            if data not in locations_for_group:
                if sizes[group_name] and sizes[group_name] + len(data) > limit:
                    chunks[group_name] += 1
                    sizes[group_name] = 0
                sizes[group_name] += len(data)
                locations_for_group[data] = chunks[group_name]
            group_name += f"-{locations_for_group[data]}"
        groups[group_name].append(("/game/" + relative, data))
        total += art.original_bytes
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
        if name == "mmap.grp":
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


def prepare_runtime(source: Path, overrides: dict, sources: ArtSources, *, keep_classic=False, compact_images=True):
    """Use identical numbered banks on desktop, web and Android."""
    files = runtime_art(source, overrides)
    encoded, indexes = prepare_art(files, sources, compact=compact_images)
    compact, omitted = {}, set()
    if not keep_classic and any(f"{root}/pack.json" in files for root in ("resource", "hd", "fighters")):
        compact, omitted = compact_banks(source, encoded, indexes, stance_range(source))
    if compact:
        omitted.update({"resource/title.grp", "resource/title.idx"})
    if (source / "resource/open.webp").is_file():
        omitted.add("resource/open.png")
    return encoded, compact, omitted


def omit_original(relative: str, omitted: set[str]) -> bool:
    # The weather field in biomes/ is independent of the retired DOS overlay.
    return relative in omitted or relative.lower() in ("resource/cloud.idx", "resource/cloud.grp")


def runtime_payload(source, compact, omitted, sources, *, compact_images=True):
    """Package loose files once, preserving byte-checked classic portraits."""
    for name, path in runtime_files(source):
        raw = path.read_bytes()
        dest, data = name, compact.get(name, raw)
        skip = omit_original(name, omitted)
        if not skip and name.endswith(".png") and name not in {"head/93.png", "head/111.png", "head/140.png"}:
            dest = webp_name(name)
            if (source / dest).is_file():
                skip = True
            else:
                data, _ = webp(raw, compact=compact_images)
        if skip or name in compact or name.endswith((".png", ".webp")):
            sources.save(name, path, raw, None if skip else dest)
        if not skip:
            yield dest, data, len(raw)


def write_game(game: ZipFile, source: Path, sources: ArtSources, overrides: dict, *, prefix="", compact_images=True):
    """Write the allowlisted HD game data into a Windows distribution or Android game.zip."""
    for name in REQUIRED:
        if not (source / name).is_file():
            raise ValueError(f"Missing {source / name}. Check the HD game data.")
    encoded, compact, omitted = prepare_runtime(source, overrides, sources, compact_images=compact_images)
    # Complete numbered strips can be the only HD bank and require no classic pixels.
    if not compact and not any(name.endswith("/fightframe.ka") for name in encoded):
        raise ValueError("No matching HD sprite banks. Check the HD pack against the game data.")

    def add(name, data):
        method = ZIP_STORED if name.endswith((".webp", ".png")) else ZIP_DEFLATED
        game.writestr(prefix + name, data, compress_type=method)

    for art in encoded.values():
        add(art.name, art.data)
    for name, data, _ in runtime_payload(source, compact, omitted, sources, compact_images=compact_images):
        add(name, data)
    manifest = [(entry.filename, entry.file_size, entry.CRC) for entry in game.infolist()]
    sources.snapshot(json.dumps(sorted(manifest)).encode(), compact=compact_images)


def package(source: Path, output: Path, player_zip: Path | None = None, *, sf3: bool = False,
            fighters: Path | None = None, vfx: Path | None = None,
            source_archive: Path | None = None, keep_classic: bool = False,
            engine: Path, development: bool = False, brotli: bool = False) -> None:
    if not (source / "kysmod.ini").is_file():
        raise ValueError(f"Game data is missing: {source / 'kysmod.ini'}")
    assets = output / "assets"
    assets.mkdir(parents=True, exist_ok=True)
    groups = defaultdict(list)
    overrides = {}
    if fighters is not None:
        overrides["fighters"] = fighters
    if vfx is not None:
        overrides["vfx"] = vfx
    sources = ArtSources(source_archive or output.parent / "web-sources", [source, output, *overrides.values()])
    encoded, compact, omitted = prepare_runtime(source, overrides, sources, keep_classic=keep_classic)
    if compact:
        for stem in ("kys-dragon", "kys-dragon-mt"):
            if b"KHD1" not in (engine / (stem + ".js")).read_bytes():
                raise ValueError("Rebuild the web engine without -PackageOnly for KHD1 sprite support")
    original_bytes = add_art(encoded, groups)
    webp_bytes_saved = sum(art.original_bytes - len(art.data) for art in encoded.values() if art.size)
    font_bytes_saved = 0
    for relative, data, original_size in runtime_payload(source, compact, omitted, sources):
        original_bytes += original_size
        if relative.endswith(".webp"):
            webp_bytes_saved += original_size - len(data)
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
        groups[group(relative)].append(("/game/" + relative, data))
    manifest = {"files": {}, "bundles": {}, "sizes": {}, "hashes": {}}
    if compact:
        manifest["spriteFormat"] = "KHD1"
    total = 0
    for name, entries in sorted(groups.items()):
        raw = bytearray()
        members = []
        offsets = {}
        for path, data in entries:
            if data not in offsets:
                offsets[data] = len(raw)
                raw.extend(data)
            members.append([path, offsets[data], len(data)])
        level = 0 if name.startswith(("hd-", "portraits-", "fighters-", "vfx-")) and not name.endswith("-index") else 9
        compressed = gzip.compress(raw, compresslevel=min(level, 1) if development else level, mtime=0)
        filename = f"{name}-{hashlib.sha256(compressed).hexdigest()[:16]}.pack.gz"
        (assets / filename).write_bytes(compressed)
        manifest["bundles"][filename] = members
        manifest["sizes"][filename] = len(compressed)
        manifest["hashes"][filename] = digest(compressed)
        for path, offset, size in members:
            manifest["files"][path] = [filename, size]
        total += len(compressed)
    cover = "resource/open.webp" if "/game/resource/open.webp" in manifest["files"] else "resource/open.png"
    startup = ["kysmod.ini", cover]
    if "/game/resource/title-menu.webp" in manifest["files"]:
        startup.append("resource/title-menu.webp")
    manifest["startup"] = sorted({manifest["files"]["/game/" + name][0] for name in startup})
    # GameContent opens the script tables and the renderer discovers the
    # installed packs before the menu. Overlap these reads with initialization.
    early = ("resource/kdef.idx", "resource/talk.idx", "resource/pack.json",
             *(f"{root}/pack.json" for root in PACK_ROOTS))
    manifest["preload"] = sorted({manifest["files"][f"/game/{name}"][0] for name in early
                                  if f"/game/{name}" in manifest["files"]} - set(manifest["startup"]))
    # These are hints for character creation. Map opens remain authoritative.
    play = ("/game/resource/chinese.ttf", "/game/save/ranger.grp",
            "/game/resource/mmap.grp", "/game/resource/smp")
    manifest["play"] = sorted({manifest["files"][path][0] for path in play if path in manifest["files"]}
                              | {name for name in manifest["bundles"]
                                 if name.startswith(("hd-walk-0-", "hd-travel-0-"))})
    manifest["biomes"] = [n for n in manifest["bundles"] if n.startswith("biomes-")]
    manifest["play"].extend(manifest["biomes"])
    # Reconstruct this reverse lookup from the member table at load time.
    file_count = len(manifest.pop("files"))
    manifest_bytes = json.dumps(manifest, ensure_ascii=False, separators=(",", ":")).encode()
    sources.snapshot(manifest_bytes)
    (assets / "manifest.json").write_bytes(manifest_bytes)
    if player_zip is not None:
        write_player_zip(assets, manifest, player_zip)
    write_launcher(output, engine, development=development, brotli=brotli)
    fallback = sum(size for name, size in manifest["sizes"].items() if name.startswith("font-fallback-"))
    print(f"{file_count} files -> {len(groups)} compressed bundles")
    print(f"Game data: {original_bytes:,} source bytes -> {total - fallback:,} compressed bytes + {fallback:,} optional font bytes")
    print(f"Title data: {sum(manifest['sizes'][name] for name in manifest['startup']):,} compressed bytes; WebP q80 saves {webp_bytes_saved:,} bytes")
    print(f"Chinese font subsetting saves {font_bytes_saved:,} uncompressed bytes")


def write_launcher(output: Path, engine: Path, *, development=False, brotli=False):
    level = 1 if development else 9
    if brotli:
        from brotli import compress

    def precompress(path, source=None):
        data = (source or path).read_bytes()
        if source and brotli:
            # Write the negotiated original before its sidecars so servers
            # checking modification times recognize both as current.
            path.write_bytes(data)
        Path(str(path) + ".gz").write_bytes(gzip.compress(data, compresslevel=level, mtime=0))
        sidecar = Path(str(path) + ".br")
        if brotli:
            sidecar.write_bytes(compress(data, quality=6))
        else:
            sidecar.unlink(missing_ok=True)

    html = Path(__file__).with_name("index.html").read_text(encoding="utf-8")
    for script in ("save-backup", "asset-store", "resources", "touch-controls", "launcher"):
        marker = "<!-- " + script.upper().replace("-", "_") + "_SCRIPT -->"
        html = html.replace(marker, "<script>\n" +
                            Path(__file__).with_name(script + ".js").read_text(encoding="utf-8") + "\n</script>")
    launcher = {}
    def versioned(path: str):
        nonlocal html
        data = (output / path).read_bytes()
        version = hashlib.sha256(data).hexdigest()[:16]
        url = f"{path}?v={version}"
        if html.count("'" + path + "'") != 1:
            raise ValueError(f"Expected one launcher reference for {path}")
        html = html.replace("'" + path + "'", "'" + url + "'")
        launcher[url] = "sha256-" + digest(data)

    precompress(output / "assets/manifest.json")
    versioned("assets/manifest.json")
    for stem in ("kys-dragon", "kys-dragon-mt"):
        shutil.copyfile(engine / (stem + ".js"), output / (stem + ".js"))
        precompress(output / (stem + ".js"))
        binary = output / (stem + ".wasm")
        precompress(binary, engine / binary.name)
        versioned(stem + ".js")
        # A negotiating host sends br/gzip for .wasm. Fetch exposes decoded
        # bytes. The portable static build instead verifies explicit gzip bytes.
        wasm = stem + ".wasm.gz"
        if brotli:
            html = html.replace("'" + wasm + "'", "'" + stem + ".wasm'")
            wasm = stem + ".wasm"
        versioned(wasm)
    html = html.replace("DRAGON_INTEGRITY", json.dumps(launcher))
    # Pin an installed offline launcher until the player finishes installing
    # its replacement. An automatic update check must never switch the game
    # to a manifest whose bundles the player has not acquired.
    worker = Path(__file__).with_name("offline-worker.js").read_text(encoding="utf-8")
    revision = hashlib.sha256((json.dumps(launcher) + worker + html).encode()).hexdigest()[:16]
    script = f"dragon-sw-{revision}.js"
    html = html.replace("'dragon-sw.js'", f"'{script}'").replace("DRAGON_REVISION", revision)
    (output / "index.html").write_text(html, encoding="utf-8")
    precompress(output / "index.html")
    launcher["index.html"] = "sha256-" + digest((output / "index.html").read_bytes())
    (output / script).write_text(
        f"const revision = '{revision}';\nconst launcher = {json.dumps(launcher)};\n" + worker,
        encoding="utf-8")
    shutil.copyfile(Path(__file__).with_name("_headers"), output / "_headers")
    (output / "dragon-version.json").write_text(json.dumps(revision), encoding="ascii")
    # Remove obsolete generated files only after publishing the new launcher.
    assets = output / "assets"
    keep = json.loads((assets / "manifest.json").read_bytes())["bundles"]
    for path in assets.glob("*.pack.gz"):
        if path.name not in keep and re.search(r"-[a-f0-9]{16}\.pack\.gz$", path.name):
            path.unlink()
    for path in output.glob("dragon-sw-*.js"):
        if path.name != script and re.fullmatch(r"dragon-sw-[a-f0-9]{16}\.js", path.name):
            path.unlink()
    if not brotli:
        for stem in ("kys-dragon", "kys-dragon-mt"):
            (output / (stem + ".wasm")).unlink(missing_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--player-zip", type=Path)
    parser.add_argument("--development", action="store_true")
    parser.add_argument("--code-only", action="store_true")
    parser.add_argument("--brotli", action="store_true")
    parser.add_argument("--engine", required=True, type=Path)
    parser.add_argument("--source-archive", type=Path, default=Path.home() / ".kys-dragon/web-sources",
                        help="Private content-addressed backup of original artwork")
    parser.add_argument("--keep-classic", action="store_true", help="Retain the full classic sprite banks")
    parser.add_argument("--fighters", type=Path, help="Override the fighters HD pack directory")
    parser.add_argument("--vfx", type=Path, help="Override the EFT VFX HD pack directory")
    parser.add_argument("--sf3", action="store_true", help="Shrink the MIDI instrument bank at the cost of slower track changes")
    args = parser.parse_args()
    if args.code_only:
        if "biomes" not in json.loads((args.output / "assets/manifest.json").read_bytes()):
            parser.error("Repackage assets for the current engine before using --code-only")
        write_launcher(args.output.resolve(), args.engine, development=args.development, brotli=args.brotli)
        sys.exit(0)
    package(args.source.resolve(), args.output.resolve(), args.player_zip, sf3=args.sf3,
            engine=args.engine, development=args.development, brotli=args.brotli,
            source_archive=args.source_archive, keep_classic=args.keep_classic,
            fighters=args.fighters.resolve() if args.fighters else None,
            vfx=args.vfx.resolve() if args.vfx else None)
