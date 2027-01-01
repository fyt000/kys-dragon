"""Web packages must preserve the same registered art and source checks as native."""
from base64 import b64encode
import gzip
import hashlib
import io
import json
from pathlib import Path
import re
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zlib
from zipfile import ZIP_STORED, ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "web"))
try:
    from PIL import Image
    import art_package
    import package_android
    import package_assets as pack
    import package_windows
    import soundfont
except ImportError as exc:
    raise unittest.SkipTest("Install web/requirements.txt to check web packages") from exc
finally:
    sys.path.pop(0)


class WebAssets(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.game = Path(scratch.name) / "game"
        self.output = self.game.parent / "dist"
        self.output.mkdir()
        self.engine = self.game.parent / "engine"
        self.engine.mkdir()
        self.put("kysmod.ini", b"settings")
        self.put("resource/title.grp", b"title")
        self.put("resource/open.png", b"")
        # A real tiny PNG exercises the classic conversion path.
        Image.new("RGBA", (2, 1)).save(self.game / "resource/open.png")
        for stem in ("kys-dragon", "kys-dragon-mt"):
            for suffix in (".wasm", ".js"):
                (self.engine / (stem + suffix)).write_bytes((stem + suffix).encode() + b"KHD1")

    def png(self, color):
        stream = io.BytesIO()
        Image.new("RGBA", (16, 12), color).save(stream, "PNG")
        return stream.getvalue()

    def put(self, path, data):
        target = self.game / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data if isinstance(data, bytes) else json.dumps(data).encode())

    def install(self, root, bank, sprites, tilesets=()):
        self.put(f"{root}/pack.json", dict(version=1, logicalTile=[36, 18], banks={bank: len(sprites)}))
        self.put(f"{root}/{bank}/index.json",
                 dict(version=1, bank=bank, sprites=sprites, tilesets=tilesets))

    def read_manifest(self):
        manifest = json.loads((self.output / "assets/manifest.json").read_bytes())
        self.assertNotIn("files", manifest)
        manifest["files"] = {path: [name, length] for name, entries in manifest["bundles"].items()
                             for path, _, length in entries}
        return manifest

    def bundle(self, **kwargs):
        pack.package(self.game, self.output, engine=self.engine, **kwargs)
        assets = self.output / "assets"
        manifest = self.read_manifest()
        decoded = {}
        for name, members in manifest["bundles"].items():
            compressed = (assets / name).read_bytes()
            self.assertEqual(len(compressed), manifest["sizes"][name])
            raw = gzip.decompress(compressed)
            for path, offset, size in members:
                self.assertEqual(manifest["files"][path], [name, size])
                self.assertNotIn(path, decoded)
                decoded[path] = raw[offset:offset+size]
        self.assertEqual(set(decoded), set(manifest["files"]))
        return manifest, decoded

    def test_hd_cover_replaces_classic_at_startup(self):
        cover = self.game / "resource/open.webp"
        Image.new("RGB", (16, 10)).save(cover, quality=80)
        manifest, decoded = self.bundle()
        path = "/game/resource/open.webp"
        self.assertEqual(decoded[path], cover.read_bytes())
        self.assertIn(manifest["files"][path][0], manifest["startup"])
        self.assertNotIn("/game/resource/open.png", decoded)

    def test_registered_art_only(self):
        self.install("hd", "world", [
            dict(id=3, image="art/trees/a.webp", occlusion="art/trees/cover.png", grid="art/trees/grid.webp"),
            dict(id=9, image="art/trees/a.webp"), dict(id=1, image="art/trees/missing.png")],
            [dict(art=dict(image="art/trees/sheet.png"))])
        self.install("portraits", "head", [dict(id=3, image="art/face/a.webp",
                                              portraits={"enemy": "art/face/b.webp"})])
        self.install("fighters", "fight/140", [dict(id=0, image="art/cast/polearm.png",
                     fighters={"feng-qingyang": dict(image="art/cast/sword.png")})])
        self.put("biomes/biome.json", dict(version=1))
        self.put("biomes/interiors.json", dict(version=1))
        self.put("biomes/surfaces.json", dict(version=1, density=2))
        pictures = ["hd/art/trees/a.webp", "hd/art/trees/cover.png", "hd/art/trees/grid.webp",
                    "hd/art/trees/sheet.png", "portraits/art/face/a.webp", "portraits/art/face/b.webp",
                    "fighters/art/cast/polearm.png", "fighters/art/cast/sword.png",
                    "biomes/masks.png", "biomes/basalt.png", "biomes/panes.png"]
        for path in pictures:
            self.put(path, self.png((80, 120, 90, 124)))
        private = ["save/r1.grp", "save/S11.GRP", "save/d2.grp", "save/backup.json",
                   "save/archive/ranger.grp", "biomes/reference.png",
                   "hd/art/trees/original.png", "hd/build.json", "portraits/art/face/unused.webp",
                   "fighters/matches.json", "fighters/art/cast/unused.png"]
        for path in private:
            self.put(path, b"private")
        manifest, decoded = self.bundle()
        for path in ["hd/pack.json", "hd/world/index.json", "portraits/pack.json",
                     "fighters/pack.json", "fighters/fight/140/index.json",
                     "portraits/head/index.json", "biomes/biome.json", "biomes/interiors.json", "biomes/surfaces.json"]:
            self.assertIn("/game/" + path, decoded)
            self.assertNotIn(manifest["files"]["/game/" + path][0], manifest["startup"])
        for path in pictures:
            img = Image.open(io.BytesIO(decoded["/game/" + path.replace(".png", ".webp")]))
            self.assertEqual((img.format, img.size, img.getchannel("A").getextrema()),
                             ("WEBP", (16, 12), (124, 124)))
            if path.startswith("biomes/") or path.endswith("cover.png"):
                self.assertEqual(img.getpixel((0, 0)), (80, 120, 90, 124))
        self.assertFalse(any(path.endswith(".png") for path in decoded))
        index = json.loads(decoded["/game/hd/world/index.json"])
        self.assertEqual(index["sprites"][0]["occlusion"], "art/trees/cover.webp")
        self.assertEqual(index["tilesets"][0]["art"]["image"], "art/trees/sheet.webp")
        fighter = json.loads(decoded["/game/fighters/fight/140/index.json"])["sprites"][0]
        self.assertEqual(fighter["fighters"]["feng-qingyang"]["image"], "art/cast/sword.webp")
        for path in private + ["hd/art/trees/missing.png"]:
            self.assertNotIn("/game/" + path, decoded)

    # 4x3 RLE, first covered pixel is palette index zero at the diamond centre.
    world_tile = struct.pack("<4h", 4, 3, 1, 8) + bytes([5, 1, 3, 0, 3, 4, 0, 0])

    def player_archives(self):
        for name in pack.REQUIRED:
            if not (self.game / name).exists():
                self.put(name, b"fixture")
        android, windows = self.output / "game.zip", self.output / "windows.zip"
        package_android.package_android(self.game, android, self.game.parent / "private", {})
        with patch.object(package_windows, "windows_files", return_value=()), \
                patch.object(Path, "home", return_value=self.game.parent):
            package_windows.package_windows(self.game, windows, self.engine, self.game.parent)
        return ((android, ""), (windows, package_windows.PREFIX))

    def test_tile_sequences_are_contiguous_and_a_single_file_takes_priority(self):
        self.put("resource/pack.json", dict(version=2, logicalTile=[36, 18], banks={"scene": 1}))
        self.put("resource/sdx", struct.pack("<I", 16))
        self.put("resource/smp", self.world_tile)
        self.put("resource/smap/index.json", dict(version=1, bank="scene", sprites=[
            dict(id=0, category="ground", x=0, y=7, scale=4, width=16, height=12, image="smap/0.png")]))
        self.put("resource/smap/index.txt", b"0: 4, 32\n")
        self.put("resource/smap/index.ka", struct.pack("<hh", 4, 32))
        for i in (0, 1, 3):
            self.put(f"resource/smap/0_{i}.png", self.png((20*i, 50, 90, 255)))
        prefix = "/game/resource/smap/"
        manifest, animated = self.bundle()
        self.assertEqual(json.loads(animated[prefix + "index.json"])["sprites"][0]["image"], "smap/0_0.webp")
        self.assertEqual(len(animated["/game/resource/smp"]), 12)
        self.assertNotIn(prefix + "0_3.webp", animated)
        self.assertEqual(manifest["files"][prefix + "0_0.webp"][0], manifest["files"][prefix + "0_1.webp"][0])
        self.put("resource/smap/0.png", self.png("red"))
        _, static = self.bundle()
        self.assertIn(prefix + "0.webp", static)
        self.assertNotIn(prefix + "0_0.webp", static)
        (self.game / "resource/smap/0.png").unlink()
        for path, folder in self.player_archives():
            with ZipFile(path) as game:
                for i in (0, 1):
                    name = f"resource/smap/0_{i}.webp"
                    self.assertEqual(game.read(folder + name), animated["/game/" + name])

    def test_numbered_groups_share_q80_art_and_lossless_masks_across_players(self):
        self.put("resource/pack.json", dict(version=2, logicalTile=[36, 18], banks={"scene": 1, "fight/8": 4}))
        self.put("resource/sdx", struct.pack("<I", 16))
        self.put("resource/smp", self.world_tile)
        tile = dict(x=0, y=7, scale=4, width=16, height=12)
        self.put("resource/smap/index.json", dict(version=1, bank="scene", sprites=[
            dict(tile, id=0, category="trees", image="smap/0.webp", occlusion="smap/masks/0.png")]))
        self.put("resource/smap/0.webp", pack.webp(self.png("green"))[0])
        self.put("resource/smap/index.txt", b"0: 4, 32\n")
        self.put("resource/smap/index.ka", struct.pack("<hh", 4, 32))
        self.put("resource/smap/999.png", b"unused")
        self.put("resource/private/draft.png", b"private")
        self.put("list/match - copy.bin", b"private")
        self.put("biomes/biome.json", dict(version=1))
        self.put("biomes/masks.png", self.png("blue"))
        self.put("resource/smap/masks/0.png", self.png("red"))
        folder = "fight/fight008/"
        frames = [dict(tile, id=i, source=42, category="fighters", image=f"{folder}{i}.png", feet=[[1, 2]]) for i in range(4)]
        self.put("resource/" + folder + "anchors.json",
                 dict(version=1, bank="fight/8", frames=[1, 0, 0, 0, 0], sprites=frames))
        for frame in frames:
            self.put("resource/" + frame["image"], self.png("orange"))
        self.put("resource/" + folder + "index.txt", "".join(f"{i}: 4, 32\n" for i in range(4)).encode())
        self.put("resource/" + folder + "index.ka", struct.pack("<hh", 4, 32) * 4)
        self.put("resource/" + folder + "fightframe.txt", b"0, 1\n")
        self.put("resource/" + folder + "fightframe.ka", struct.pack("<5h", 1, 0, 0, 0, 0))
        manifest, decoded = self.bundle()
        prefix = "/game/resource/" + folder
        expected = io.BytesIO()
        Image.new("RGBA", (16, 12), "green").save(expected, "WEBP", quality=80)
        self.assertEqual(decoded["/game/resource/smap/0.webp"], expected.getvalue())
        self.assertEqual(decoded["/game/resource/smp"], struct.pack("<4x4sI", b"KHD1", zlib.crc32(self.world_tile)))
        bundle = manifest["files"][prefix + "0.webp"][0]
        self.assertNotIn(bundle, manifest["startup"] + manifest["preload"])
        self.assertEqual({(start, size) for _, start, size in manifest["bundles"][bundle]},
                         {(0, len(decoded[prefix + "0.webp"]))})
        poses = json.loads(decoded[prefix + "anchors.json"])["sprites"]
        self.assertEqual([p["image"] for p in poses], [f"{folder}{i}.webp" for i in range(4)])
        self.assertEqual(poses[0]["feet"], [[1, 2]])
        for name in ("biomes/masks.png", "resource/smap/masks/0.png"):
            with Image.open(io.BytesIO(decoded["/game/" + name.replace(".png", ".webp")])) as image:
                self.assertEqual(image.convert("RGBA").tobytes(), Image.open(self.game / name).tobytes())
        self.assertEqual(decoded[prefix + "fightframe.txt"], b"0, 1\n")
        self.assertNotIn(prefix + "fightframe.ka", decoded)
        self.assertNotIn(prefix + "index.txt", decoded)
        self.assertEqual(json.loads(decoded[prefix + "anchors.json"])["frames"], [1, 0, 0, 0, 0])
        for target, base in self.player_archives():
            with self.subTest(player=target.name), ZipFile(target) as game:
                self.assertEqual(len(game.namelist()), len(set(game.namelist())))
                for name in ("resource/smap/999.png", "resource/private/draft.png", "list/match - copy.bin"):
                    self.assertNotIn(base + name, game.namelist())
                    self.assertNotIn("/game/" + name, decoded)
                for name, content in decoded.items():
                    if name.startswith(("/game/resource/smap/", prefix, "/game/biomes/", "/game/resource/open.webp")):
                        self.assertEqual(game.read(base + name.removeprefix("/game/")), content, name)
        self.put("resource/smap/index.ka", b"wrong")
        with self.assertRaisesRegex(ValueError, "offsets"):
            pack.runtime_art(self.game)

    def numbered_fighter(self):
        group = "resource/fight/fight008/"
        self.put("resource/pack.json", dict(version=2, logicalTile=[36, 18], banks={"fight/8": 4}))
        self.put(group + "anchors.json", dict(version=1, bank="fight/8", frames=[0, 1, 0, 0, 0], sprites=[
            dict(id=i, x=-2, y=0, scale=4, image=f"fight/fight008/{i}.webp", feet=[]) for i in range(4)]))
        for i in range(4):
            Image.new("RGBA", (16, 12), "orange").save(self.game / group / f"{i}.webp")
        self.put("fight/fight008.idx", struct.pack("<I", 3))
        self.put("fight/fight008.grp", b"old")
        return group

    def test_numbered_fighters_need_only_anchors_and_webp_to_publish_stock_tables(self):
        group = self.numbered_fighter()
        prefix = "/game/" + group
        _, bare = self.bundle()
        self.assertEqual({k[len(prefix):] for k in bare if k.startswith(prefix)},
                         {"0.webp", "1.webp", "2.webp", "3.webp", "anchors.json", "fightframe.txt", "index.ka"})
        self.assertNotIn("/game/fight/fight008.grp", bare)
        self.assertEqual(bare[prefix + "index.ka"], struct.pack("<hh", -4, 4) * 4)
        self.assertEqual(bare[prefix + "fightframe.txt"], b"1, 1\n")

        for target, base in self.player_archives():
            with ZipFile(target) as game:
                for name, content in bare.items():
                    if name.startswith(prefix):
                        self.assertEqual(game.read(base + name.removeprefix("/game/")), content)
                self.assertNotIn(base + "fight/fight008.grp", game.namelist())

    def test_stance_overlay_keeps_numbered_attacks_and_optional_contacts(self):
        group = self.numbered_fighter()
        prefix = "/game/" + group
        contacts = json.loads((self.game / group / "anchors.json").read_bytes())
        contacts["sprites"][0]["feet"] = [[1, 2]]
        self.put(group + "anchors.json", contacts)
        self.install("fighters", "battle", [dict(id=2553, image="art/poses/0.png")])
        self.put("fighters/art/poses/0.png", self.png("green"))
        _, poses = self.bundle()
        self.assertEqual(json.loads(poses[prefix + "anchors.json"]), contacts)
        self.assertIn("/game/fighters/art/poses/0.webp", poses)
        self.assertNotIn("/game/fight/fight008.idx", poses)
        self.assertNotIn("/game/fight/fight008.grp", poses)
        self.assertEqual(poses[prefix + "0.webp"], (self.game / group / "0.webp").read_bytes())
        self.put(group + "index.txt", b"0: 2, 5\n")
        self.assertNotIn(group + "index.txt", pack.runtime_art(self.game))
        Image.new("RGBA", (15, 12)).save(self.game / group / "2.webp")
        with self.assertRaisesRegex(ValueError, "fighter dimensions"):
            self.bundle()
        (self.game / group / "anchors.json").unlink()
        with self.assertRaises(FileNotFoundError):
            pack.runtime_art(self.game)

    def test_shared_terrain_only_omits_wmp_with_all_roster_poses(self):
        self.put("save/ranger.idx", struct.pack("<6I", 4, 186, 186, 186, 186, 186))
        self.put("save/ranger.grp", struct.pack("<6xh178x", 0))
        self.put("resource/pack.json", dict(version=2, logicalTile=[36, 18], banks={"scene": 1, "stances": 4}))
        self.put("resource/sdx", struct.pack("<I", 16))
        self.put("resource/smp", self.world_tile)
        self.put("resource/wdx", struct.pack("<I", 16))
        self.put("resource/wmp", self.world_tile)
        tile = dict(x=0, y=7, scale=4, width=16, height=12)
        self.put("resource/smap/0.png", self.png("blue"))
        self.put("resource/smap/index.ka", struct.pack("<hh", 4, 32))
        self.put("resource/smap/index.txt", b"0: 4, 32\n")
        self.put("resource/smap/index.json", dict(version=1, bank="scene", sprites=[
            dict(tile, id=0, image="smap/0.png", category="ground", source=42)]))
        poses = [dict(tile, id=i, image=f"fight/stances/{i}.png", category="fighters") for i in range(2553, 2557)]
        self.put("resource/fight/stances/index.json", dict(version=1, bank="stances", sprites=poses))
        for row in poses:
            self.put("resource/" + row["image"], self.png("orange"))
        _, packaged = self.bundle()
        self.assertIn("/game/resource/fight/stances/2553.webp", packaged)
        self.assertNotIn("/game/resource/wdx", packaged)
        self.assertNotIn("/game/resource/wmp", packaged)
        self.assertIn(b"KHD1", packaged["/game/resource/smp"])
        self.put("save/ranger.grp", struct.pack("<6xh178x", 1))
        _, partial = self.bundle()
        self.assertEqual(partial["/game/resource/wmp"], self.world_tile)
        self.put("save/ranger.grp", struct.pack("<6xh178x", 0))
        for target, base in self.player_archives():
            with ZipFile(target) as game:
                self.assertNotIn(base + "resource/wmp", game.namelist())
                self.assertEqual(game.read(base + "resource/fight/stances/2553.webp"),
                                 packaged["/game/resource/fight/stances/2553.webp"])

    def test_numbered_fighters_replace_whole_archives_only_after_validation(self):
        self.put("resource/pack.json", dict(version=2, logicalTile=[36, 18], banks={"fight/8": 4}))
        self.put("resource/fight/MISSING.md", b"fight101")
        group = "resource/fight/fight008/"
        frames = [dict(id=i, image=f"fight/fight008/{i}.png", x=0, y=0, scale=4, width=16, height=12,
                       category="fighters", feet=[]) for i in range(4)]
        index = dict(version=1, bank="fight/8", frames=[0, 1, 0, 0, 0], sprites=frames)
        self.put(group + "anchors.json", index)
        for i in range(4):
            self.put(group + f"{i}.png", self.png("red"))
        self.put(group + "index.txt", "".join(f"{i}: 4, 4\n" for i in range(4)).encode())
        self.put(group + "index.ka", struct.pack("<hh", 4, 4) * 4)
        self.put(group + "fightframe.txt", b"4, 4\n")
        self.put(group + "index.ka", b"stale")
        self.put(group + "fightframe.ka", b"stale")
        self.put("fight/fight008.idx", struct.pack("<I", 3))
        self.put("fight/fight008.grp", b"old")
        _, hd = self.bundle()
        _, classic = self.bundle(keep_classic=True)
        for file in ("fight/fight008.grp", "fight/fight008.idx"):
            self.assertNotIn("/game/" + file, hd)
            self.assertEqual(classic["/game/" + file], (self.game / file).read_bytes())
        self.assertEqual(hd["/game/resource/fight/MISSING.md"], b"fight101")
        self.assertEqual(hd["/game/" + group + "fightframe.txt"], b"1, 1\n")
        self.assertNotIn("/game/" + group + "fightframe.ka", hd)
        self.assertEqual(len([k for k in hd if k.startswith("/game/" + group) and k.endswith(".webp")]), 4)

        self.assertEqual(hd["/game/" + group + "index.ka"], struct.pack("<hh", 4, 4) * 4)
        self.put(group + "anchors.json", dict(index, frames=[1, 2]))
        with self.assertRaisesRegex(ValueError, "frame counts"):
            pack.runtime_art(self.game)
        self.put(group + "anchors.json", dict(index, frames=[0, 2, 0, 0, 0]))
        with self.assertRaisesRegex(ValueError, "four complete directions"):
            pack.runtime_art(self.game)
        self.put(group + "anchors.json", index)
        (self.game / group / "3.png").unlink()
        with self.assertRaisesRegex(ValueError, "Missing numbered fighter frame"):
            pack.runtime_art(self.game)
        Image.new("RGBA", (12, 16)).save(self.game / group / "3.png")
        with self.assertRaisesRegex(ValueError, "fighter dimensions"):
            self.bundle()

    def test_android_uses_web_hd_banks_without_classic_duplicates_or_saves(self):
        for name in package_android.REQUIRED:
            if not (self.game / name).exists():
                self.put(name, b"fixture")
        raw = self.world_tile
        self.put("hd/art/tree/new.png", self.png("green"))
        self.install("hd", "world", [dict(id=0, image="art/tree/new.png", x=0, y=7, scale=4,
                                           width=16, height=12, source=zlib.crc32(raw))])
        self.put("resource/mmap.idx", struct.pack("<2I", 16, 32))
        self.put("resource/mmap.grp", raw * 2)
        self.put("resource/cloud.idx", b"old")
        self.put("resource/cloud.grp", b"old")
        self.put("save/r1.grp", b"private")
        target = self.output / "game.zip"
        package_android.package_android(self.game, target, self.game.parent / "private", {})
        with ZipFile(target) as game:
            self.assertEqual(game.read("resource/mmap.grp"), struct.pack("<4x4sI", b"KHD1", zlib.crc32(raw)) + raw)
            self.assertEqual(struct.unpack("<2I", game.read("resource/mmap.idx")), (12, 28))
            self.assertEqual(json.loads(game.read("hd/world/index.json"))["sprites"][0]["world"],
                             dict(overviewIndex=0, coveredCells=[[0, 0]]))
            self.assertIn("hd/art/tree/new.webp", game.namelist())
            for name in ("resource/title.grp", "resource/cloud.idx", "resource/cloud.grp",
                         "save/r1.grp", "hd/art/tree/new.png"):
                self.assertNotIn(name, game.namelist())
        self.assertEqual((self.game / "resource/mmap.grp").read_bytes(), raw * 2)

    def test_verified_replacements_and_private_originals(self):
        raw = self.world_tile
        art = self.png((10, 100, 225, 210))
        self.put("hd/art/tree/new.png", art)
        self.install("hd", "world", [
            dict(id=i, image="art/tree/" + name, x=0, y=7, scale=4, width=16, height=12, source=crc)
            for i, (name, crc) in enumerate([("new.png", zlib.crc32(raw)), ("new.png", 1),
                                             ("missing.png", zlib.crc32(raw))])])
        self.put("resource/mmap.idx", struct.pack("<4I", 16, 32, 48, 48))
        self.put("resource/mmap.grp", raw * 3)
        archive = self.game.parent / "private"
        manifest, decoded = self.bundle(source_archive=archive)
        self.assertEqual(manifest["spriteFormat"], "KHD1")
        self.assertEqual(decoded["/game/resource/mmap.grp"], struct.pack("<4x4sI", b"KHD1", zlib.crc32(raw)) + raw * 2)
        self.assertEqual(struct.unpack("<4I", decoded["/game/resource/mmap.idx"]), (12, 28, 44, 44))
        records = json.loads(decoded["/game/hd/world/index.json"])["sprites"]
        self.assertEqual(records[0]["world"], dict(overviewIndex=0, coveredCells=[[0, 0]]))
        self.assertNotIn("world", records[1])
        self.assertNotIn("/game/resource/title.grp", decoded)
        snapshot = json.loads(next(archive.glob("*.json")).read_bytes())
        entry = snapshot["files"]["hd/art/tree/new.png"]
        self.assertEqual(entry["packaged"], "hd/art/tree/new.webp")
        self.assertEqual(entry["sha256"], hashlib.sha256(art).hexdigest())
        self.assertEqual((archive / entry["original"]).read_bytes(), art)
        self.assertNotIn(str(archive), json.dumps(manifest))
        self.assertEqual((self.game / "resource/mmap.grp").read_bytes(), raw * 3)
        self.put("hd/art/tree/new.png", self.png("red"))
        _, classic = self.bundle(source_archive=archive, keep_classic=True)
        self.assertEqual(classic["/game/resource/mmap.grp"], raw * 3)
        self.assertEqual((archive / entry["original"]).read_bytes(), art)
        self.assertEqual(len(list(archive.glob("*.json"))), 2)
        with self.assertRaisesRegex(ValueError, "Private source archive"):
            self.bundle(source_archive=self.output / "assets/sources")
        (self.engine / "kys-dragon.js").write_bytes(b"old engine")
        with self.assertRaisesRegex(ValueError, "Rebuild"):
            self.bundle()

    def test_legacy_clouds_are_archived_but_weather_field_ships(self):
        self.install("hd", "world", [])
        self.put("biomes/biome.json", dict(version=1))
        self.put("biomes/cloud.png", self.png((5, 7, 101, 0)))
        self.put("resource/cloud.idx", b"offsets")
        self.put("resource/cloud.grp", b"old clouds")
        archive = self.game.parent / "private"
        _, decoded = self.bundle(source_archive=archive)
        with Image.open(io.BytesIO(decoded["/game/biomes/cloud.webp"])) as image:
            self.assertEqual(image.getpixel((0, 0)), (5, 7, 101, 0))
        files = json.loads(next(archive.glob("*.json")).read_bytes())["files"]
        for name in ("resource/cloud.idx", "resource/cloud.grp"):
            self.assertNotIn("/game/" + name, decoded)
            self.assertIsNone(files[name]["packaged"])
            self.assertEqual((archive / files[name]["original"]).read_bytes(), (self.game / name).read_bytes())

    def test_world_keeps_sort_anchors_and_recropped_mod_registration(self):
        self.put("hd/art/tree/new.png", self.png("green"))
        self.install("hd", "world", [
            dict(id=0, image="art/tree/new.png", x=0, y=0, scale=4, width=16, height=12,
                 source=zlib.crc32(self.world_tile))])
        placeholder = struct.pack("<4h4B", 1, 1, 6, 15, 3, 0, 1, 1)
        self.put("resource/mmap.grp", self.world_tile + placeholder * 2)
        self.put("resource/mmap.idx", struct.pack("<3I", 16, 28, 40))
        self.put("resource/building.002", struct.pack("<h", 2))
        _, decoded = self.bundle()
        self.assertEqual(decoded["/game/resource/mmap.grp"], self.world_tile + placeholder[:8] + b"\0")
        self.assertEqual(struct.unpack("<3I", decoded["/game/resource/mmap.idx"]), (16, 25, 25))

    def test_only_unassigned_reviewed_battle_slots_are_emptied(self):
        self.put("kysmod.ini", b"BEGIN_BATTLE_ROLE_PIC=2553\nITEM_BEGIN_PIC=4131")
        self.put("save/ranger.idx", struct.pack("<6I", 4, 186, 186, 186, 186, 186))
        self.put("save/ranger.grp", struct.pack("<6xh178x", 111))
        self.put("hd/art/tree/new.png", self.png("green"))
        self.install("hd", "battle", [
            dict(id=0, image="art/tree/new.png", x=0, y=0, scale=4, width=16, height=12,
                 source=zlib.crc32(b"scene"))])
        frames = [b""] * 3002
        frames[0] = b"scene"
        frames[1] = struct.pack("<4h4B", 1, 1, 0, 0, 3, 0, 1, 1)
        frames[2673:2677] = [b"unused"] * 4  # H030
        frames[2997:3001] = [b"used"] * 4    # H111 added to this roster
        frames[3001] = b"next"
        end, offsets = 0, bytearray()
        for frame in frames:
            end += len(frame)
            offsets.extend(struct.pack("<I", end))
        raw = b"".join(frames)
        fixture = {name: b"fixture" for name in art_package.DRAGON_STANCE_INPUTS}
        fixture.update(wdx=bytes(offsets), wmp=raw)
        for name, data in fixture.items():
            self.put("resource/" + name, data)
        checks = {name: (zlib.crc32(data),) for name, data in fixture.items()}
        checks["warfld.grp"] += (zlib.crc32(b"cleared arena"),)
        with patch.dict(art_package.DRAGON_STANCE_INPUTS, checks):
            _, decoded = self.bundle()
            ends = struct.unpack("<3002I", decoded["/game/resource/wdx"])
            self.assertEqual(ends[:2], (12, 12))
            self.assertEqual(ends[2672:2677], (12,) * 5)
            self.assertEqual(ends[2997:], (16, 20, 24, 28, 32))
            self.assertEqual(decoded["/game/resource/wmp"][12:], b"used" * 4 + b"next")
            _, classic = self.bundle(keep_classic=True)
            self.assertEqual(classic["/game/resource/wmp"], raw)
            self.put("resource/warfld.grp", b"cleared arena")
            _, cleared = self.bundle()
            self.assertEqual(cleared["/game/resource/wmp"], decoded["/game/resource/wmp"])
            self.put("resource/warfld.grp", b"custom battle")
            _, custom = self.bundle()
            self.assertIn(b"unused" * 4, custom["/game/resource/wmp"])
            self.put("resource/warfld.grp", fixture["warfld.grp"])
            self.put("resource/kdef.grp", b"changed scripts")
            _, mod = self.bundle()
            self.assertIn(b"unused" * 4, mod["/game/resource/wmp"])

    def test_remove_only_replaced_loose_faces(self):
        self.install("hd", "world", [])
        raw = b"classic"
        self.put("resource/hdgrp.grp", raw * 2)
        self.put("resource/hdgrp.idx", struct.pack("<2I", 7, 14))
        self.install("portraits", "head", [
            dict(id=0, image="art/head/face.png", width=16, height=12, x=0, y=0, scale=4,
                 source=zlib.crc32(raw))])
        self.put("portraits/art/head/face.png", self.png("white"))
        self.put("head/0.png", self.png("orange"))
        self.put("head/1.png", self.png("red"))
        _, decoded = self.bundle()
        self.assertNotIn("/game/head/0.webp", decoded)
        self.assertIn("/game/head/1.webp", decoded)
        self.assertEqual(decoded["/game/resource/hdgrp.grp"][12:], raw)
        _, classic = self.bundle(keep_classic=True)
        self.assertIn("/game/head/0.webp", classic)
        self.assertEqual(classic["/game/resource/hdgrp.grp"], raw * 2)

    def test_classic_installation_and_versioned_modules(self):
        self.put("biomes/biome.json", dict(version=1))
        self.put("save/ranger.grp", b"fresh game")
        _, decoded = self.bundle()
        self.assertNotIn("/game/biomes/biome.json", decoded)
        self.assertEqual(decoded["/game/save/ranger.grp"], b"fresh game")
        html = (self.output / "index.html").read_text(encoding="utf-8")
        for stem in ("kys-dragon", "kys-dragon-mt"):
            wasm = (self.engine / (stem + ".wasm")).read_bytes()
            self.assertEqual(gzip.decompress((self.output / (stem + ".wasm.gz")).read_bytes()), wasm)
            for suffix in (".wasm.gz", ".js"):
                version = hashlib.sha256((self.output / (stem + suffix)).read_bytes()).hexdigest()[:16]
                self.assertIn(f"'{stem}{suffix}?v={version}'", html)

    def test_launcher_only_and_compressed_representations(self):
        import brotli
        self.bundle()
        site = self.output
        original = (site / "index.html").read_text(encoding="utf-8")
        version = json.loads((site / "dragon-version.json").read_bytes())
        self.assertIn("dragon-sw-" + version + ".js", original)
        (self.engine / "kys-dragon.js").write_bytes(b"changed glue")
        pack.write_launcher(site, self.engine)
        updated = (site / "index.html").read_text(encoding="utf-8")
        for path in ("kys-dragon.wasm.gz", "kys-dragon-mt.js", "assets/manifest.json"):
            self.assertIn(re.search(re.escape(path) + r"\?v=\w+", original)[0], updated)
        self.assertNotIn(version, updated)
        pack.write_launcher(site, self.engine, brotli=True)
        self.assertIn("'kys-dragon.wasm?v=", (site / "index.html").read_text(encoding="utf-8"))
        for path in ("index.html", "assets/manifest.json", "kys-dragon.js", "kys-dragon.wasm"):
            self.assertGreaterEqual((site / (path + ".br")).stat().st_mtime_ns, (site / path).stat().st_mtime_ns)
            self.assertEqual(brotli.decompress((site / (path + ".br")).read_bytes()), (site / path).read_bytes())
            self.assertEqual(gzip.decompress((site / (path + ".gz")).read_bytes()), (site / path).read_bytes())
        pack.write_launcher(site, self.engine, development=True)
        self.assertFalse((site / "kys-dragon.wasm").exists())
        self.assertFalse((site / "index.html.br").exists())

    def test_startup_reads_battle_layouts_without_the_sprite_bank(self):
        self.put("resource/war.sta", b"table")
        self.put("resource/warfld.grp", b"maps")
        self.put("resource/warfld.idx", b"index")
        self.put("resource/wmp", b"sprites")
        self.put("resource/talk.idx", b"dialogue index")
        self.put("resource/kdef.idx", b"event index")
        self.install("hd", "world", [])
        self.put("biomes/biome.json", dict(version=1))
        self.put("biomes/relief.png", self.png("red"))
        manifest, _ = self.bundle()
        def name(path):
            return manifest["files"]["/game/" + path][0]
        for path in ("resource/war.sta", "resource/warfld.grp", "resource/warfld.idx"):
            self.assertIn(name(path), manifest["startup"])
        self.assertNotIn(name("resource/wmp"), manifest["startup"] + manifest["preload"])
        self.assertEqual(set(manifest["preload"]), {name(path) for path in
            ("resource/kdef.idx", "resource/talk.idx", "hd/pack.json")})
        self.assertEqual(len(manifest["biomes"]), 2)
        self.assertTrue(set(manifest["biomes"]) <= set(manifest["play"]))
        self.assertFalse(set(manifest["biomes"]) & set(manifest["startup"] + manifest["preload"]))

    def test_zip_direct_reads_and_launcher_integrity(self):
        self.put("save/r1.grp", b"private")
        self.put("resource/warfld.grp", b"maps")
        target = self.game.parent / "KYS-Dragon-assets.zip"
        def digest(data):
            return b64encode(hashlib.sha256(data).digest()).decode("ascii")
        def build():
            pack.package(self.game, self.output, target, engine=self.engine)
            html = (self.output / "index.html").read_text(encoding="utf-8")
            worker = re.search(r"'(dragon-sw-[a-f0-9]{16}\.js)'", html)[1]
            source = (self.output / worker).read_text(encoding="utf-8")
            launcher = json.loads(re.search(r"const launcher = (.+);", source)[1])
            self.assertEqual(len(launcher), 6)
            for url, integrity in launcher.items():
                if url != "index.html":
                    self.assertIn(f"'{url}'", html)
                    self.assertIn("?v=", url)
                self.assertEqual(integrity, "sha256-" + digest((self.output / url.split("?")[0]).read_bytes()))
            return worker, target.read_bytes()

        worker, data = build()
        assets = self.output / "assets"
        manifest = self.read_manifest()
        names = sorted(manifest["bundles"])
        self.assertNotIn("/game/save/r1.grp", manifest["files"])
        self.assertEqual(data[-4:], b"KYS1")
        length = int(data[-12:-4])
        offsets = json.loads(data[-56-length:-56])
        self.assertEqual(len(names), len(offsets))
        self.assertEqual(digest("".join(manifest["hashes"][n] for n in names).encode()),
                         data[-56:-12].decode())
        with ZipFile(target) as archive:
            self.assertIsNone(archive.testzip())
            self.assertEqual(archive.namelist(), ["assets/" + n for n in names])
            for name, start, entry in zip(names, offsets, archive.infolist()):
                self.assertEqual(entry.compress_type, ZIP_STORED)
                blob = data[start:start + manifest["sizes"][name]]
                self.assertEqual(blob, (assets / name).read_bytes())
                self.assertEqual(manifest["hashes"][name], digest(blob))
        self.assertEqual(build(), (worker, data))
        (self.engine / "kys-dragon-mt.js").write_bytes(b"engine update")
        new_worker, same_zip = build()
        self.assertNotEqual(new_worker, worker)
        self.assertEqual(same_zip, data)
        self.put("resource/warfld.grp", b"changed")
        newer_worker, new_zip = build()
        self.assertNotEqual(newer_worker, new_worker)
        self.assertNotEqual(new_zip, same_zip)

    def test_invalid_paths_cannot_publish_unrelated_files(self):
        for bank, image in [("../save", "art/0/a.png"), ("world", "art/tree/../../secret.png")]:
            with self.subTest(bank=bank):
                self.install("hd", bank, [dict(id=1, image=image)])
                with self.assertRaises(ValueError):
                    pack.runtime_art(self.game)

    def test_rebuild_keeps_only_current_packs_and_worker(self):
        self.bundle()
        old = self.read_manifest()["files"]["/game/kysmod.ini"][0]
        self.put("kysmod.ini", b"updated")
        manifest, _ = self.bundle()
        site = self.output
        self.assertNotIn(old, manifest["bundles"])
        self.assertEqual({p.name for p in (site / "assets").glob("*.pack.gz")}, set(manifest["bundles"]))
        self.assertTrue((site / "kys-dragon.wasm.gz").exists())
        self.assertFalse((site / "kys-dragon.wasm").exists())
        (site / "dragon-sw-0123456789abcdef.js").write_text("old")
        (site / "assets/old-0123456789abcdef.pack.gz").write_bytes(b"old")
        pack.write_launcher(site, self.engine)
        revision = json.loads((site / "dragon-version.json").read_bytes())
        self.assertEqual([p.name for p in site.glob("dragon-sw-*.js")], [f"dragon-sw-{revision}.js"])
        self.assertEqual({p.name for p in (site / "assets").glob("*.pack.gz")}, set(manifest["bundles"]))

    def test_native_soundfont_is_on_demand_and_byte_identical(self):
        data = b"original instrument bank"
        self.put("music/mid.sf2", data)
        manifest, decoded = self.bundle()
        path = "/game/music/mid.sf2"
        self.assertEqual(decoded[path], data)
        name = manifest["files"][path][0]
        self.assertNotIn(name, manifest["startup"] + manifest["preload"] + manifest["play"])
        self.assertEqual(manifest["bundles"][name], [[path, 0, len(data)]])

    def test_soundfont_stream_ids_are_stable_and_decodable(self):
        original = soundfont.np.zeros(22050, dtype="int16")
        original[::64] = 256
        def encode():
            output = io.BytesIO()
            soundfont.sf.write(output, original, 22050, format="OGG", subtype="VORBIS")
            return output.getvalue()

        data = encode()
        stable = soundfont.stable_stream(data, 23)
        self.assertEqual(stable, soundfont.stable_stream(encode(), 23))
        self.assertNotEqual(stable, soundfont.stable_stream(data, 24))
        def decode(blob):
            return soundfont.sf.read(io.BytesIO(blob), dtype="int16")[0]
        self.assertEqual(len(decode(stable)), len(original))
        self.assertTrue(soundfont.np.array_equal(decode(stable), decode(data)))
        with self.assertRaises(ValueError):
            soundfont.stable_stream(data[:-1], 23)

    def test_combat_packs_packaged_by_default_and_override(self):
        self.install("hd", "world", [])
        self.install("fighters", "fight/8", [dict(id=1, image="art/fighters/f.png")])
        self.install("vfx", "eft", [dict(id=1, image="art/eft/e.png")])
        self.put("fighters/art/fighters/f.png", self.png("green"))
        self.put("vfx/art/eft/e.png", self.png("yellow"))
        manifest, decoded = self.bundle()
        self.assertEqual(decoded["/game/fighters/art/fighters/f.webp"], pack.webp(self.png("green"), compact=True)[0])
        self.assertEqual(decoded["/game/vfx/art/eft/e.webp"], pack.webp(self.png("yellow"), compact=True)[0])
        self.assertTrue(manifest["files"]["/game/fighters/art/fighters/f.webp"][0].startswith("fighters-fight-8-"))
        self.assertTrue(manifest["files"]["/game/fighters/fight/8/index.json"][0].startswith("fighters-index-"))
        self.assertTrue(manifest["files"]["/game/vfx/eft/index.json"][0].startswith("vfx-index-"))
        self.assertIn(manifest["files"]["/game/fighters/pack.json"][0], manifest["preload"])
        self.assertIn(manifest["files"]["/game/vfx/pack.json"][0], manifest["preload"])

        # Explicit overrides take precedence over installed packs.
        ext_f = self.game.parent / "ext-fighters"
        ext_v = self.game.parent / "ext-vfx"
        for root, bank, rel, payload in [
            (ext_f, "fight/8", "art/fighters/f.png", self.png("red")),
            (ext_v, "eft", "art/eft/e.png", self.png("blue")),
        ]:
            (root / bank).mkdir(parents=True, exist_ok=True)
            (root / rel).parent.mkdir(parents=True, exist_ok=True)
            (root / "pack.json").write_text(json.dumps(dict(version=1, logicalTile=[36, 18], banks={bank: 1})))
            (root / bank / "index.json").write_text(
                json.dumps(dict(version=1, bank=bank, sprites=[dict(id=1, image=rel)])))
            (root / rel).write_bytes(payload)
        pack.package(self.game, self.output, engine=self.engine, fighters=ext_f, vfx=ext_v)
        manifest2 = self.read_manifest()
        def read_entry(path):
            bname, _ = manifest2["files"][path]
            raw = gzip.decompress((self.output / "assets" / bname).read_bytes())
            for p, off, sz in manifest2["bundles"][bname]:
                if p == path:
                    return raw[off:off+sz]
        self.assertEqual(read_entry("/game/fighters/art/fighters/f.webp"), pack.webp(self.png("red"), compact=True)[0])
        self.assertEqual(read_entry("/game/vfx/art/eft/e.webp"), pack.webp(self.png("blue"), compact=True)[0])

        # Missing or wrong-bank explicit overrides must fail loudly.
        with self.assertRaises(ValueError):
            pack.runtime_art(self.game, {"fighters": self.game.parent / "missing-dir"})
        with self.assertRaises(ValueError):
            pack.runtime_art(self.game, {"fighters": ext_v})
        with self.assertRaises(ValueError):
            pack.runtime_art(self.game, {"vfx": ext_f})

        # Terrain-only battle bank, empty fight bank, and empty EFT bank must fail validation.
        terrain_only = self.game.parent / "terrain-only"
        (terrain_only / "battle").mkdir(parents=True, exist_ok=True)
        (terrain_only / "pack.json").write_text(json.dumps(dict(version=1, logicalTile=[36, 18], banks={"battle": 1})))
        (terrain_only / "battle/index.json").write_text(
            json.dumps(dict(version=1, bank="battle", sprites=[dict(id=1, image="art/b/t.png")])))
        with self.assertRaises(ValueError):
            pack.runtime_art(self.game, {"fighters": terrain_only})

        empty_fight = self.game.parent / "empty-fight"
        (empty_fight / "fight/8").mkdir(parents=True, exist_ok=True)
        (empty_fight / "pack.json").write_text(json.dumps(dict(version=1, logicalTile=[36, 18], banks={"fight/8": 0})))
        (empty_fight / "fight/8/index.json").write_text(json.dumps(dict(version=1, bank="fight/8", sprites=[])))
        with self.assertRaises(ValueError):
            pack.runtime_art(self.game, {"fighters": empty_fight})

        empty_vfx = self.game.parent / "empty-vfx"
        (empty_vfx / "eft").mkdir(parents=True, exist_ok=True)
        (empty_vfx / "pack.json").write_text(json.dumps(dict(version=1, logicalTile=[36, 18], banks={"eft": 0})))
        (empty_vfx / "eft/index.json").write_text(json.dumps(dict(version=1, bank="eft", sprites=[])))
        with self.assertRaises(ValueError):
            pack.runtime_art(self.game, {"vfx": empty_vfx})

        # Standing-pose range honors BEGIN_BATTLE_ROLE_PIC / ITEM_BEGIN_PIC from kysmod.ini.
        self.put("kysmod.ini", b"[constant]\nBEGIN_BATTLE_ROLE_PIC=2553\nITEM_BEGIN_PIC=4131\n")
        stance_ok = self.game.parent / "stance-3501"
        (stance_ok / "battle").mkdir(parents=True, exist_ok=True)
        (stance_ok / "art/fighters").mkdir(parents=True, exist_ok=True)
        (stance_ok / "pack.json").write_text(json.dumps(dict(version=1, logicalTile=[36, 18], banks={"battle": 1})))
        (stance_ok / "battle/index.json").write_text(
            json.dumps(dict(version=1, bank="battle", sprites=[dict(id=3501, image="art/fighters/s.png")])))
        (stance_ok / "art/fighters/s.png").write_bytes(b"stance-3501")
        art_map = pack.runtime_art(self.game, {"fighters": stance_ok})
        self.assertIn("fighters/art/fighters/s.png", art_map)

        stance_oob = self.game.parent / "stance-4131"
        (stance_oob / "battle").mkdir(parents=True, exist_ok=True)
        (stance_oob / "pack.json").write_text(json.dumps(dict(version=1, logicalTile=[36, 18], banks={"battle": 1})))
        (stance_oob / "battle/index.json").write_text(
            json.dumps(dict(version=1, bank="battle", sprites=[dict(id=4131, image="art/fighters/s.png")])))
        with self.assertRaises(ValueError):
            pack.runtime_art(self.game, {"fighters": stance_oob})
