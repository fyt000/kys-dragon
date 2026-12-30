"""Regression fixtures for the portable graphics pipeline. No game assets required."""
from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest
from zipfile import ZipFile
import zlib

try:
    import numpy as np
    from PIL import Image
except ImportError as exc:
    raise unittest.SkipTest("Install tools/hd/requirements.txt for art tests") from exc

from tools.hd.assemble import Part, split_assembly
from tools.hd.biome import structures
from tools.hd.legacy import HEADER, Sprite, decode, drawable, header
from tools.hd.numbered import archive_numbered, grouped_parts, numbered
from tools.hd.pack import Pack, Writer
from tools.hd.palette import INDICES, histogram, report
from tools.hd.verify_world import ground_coverage, potential_offsets, touching
from tools.hd.world_atlas import candidates, neighborhood
from tools.hd.world_map import SIDE, World, depth_offset, placements, sort_buildings
from tools.hd.world_review import captured, compare_native


class Source:
    """One synthetic indexed row with two gaps and a real zero-valued pixel."""

    record = HEADER.pack(6, 1, 2, 4) + bytes([7, 1, 2, 0, 59, 1, 1, 59])
    palette = INDICES.copy()
    palette[59] = [0, 40, 0, 255]

    def raw(self, bank, sid):
        return self.record

    def crc(self, bank, sid):
        return zlib.crc32(self.raw(bank, sid))

    def sprite(self, bank, sid):
        return decode(self.raw(bank, sid), self.palette)


class ArtTests(unittest.TestCase):
    def test_palace_panels_share_carvings_by_facing_and_keep_bay_masks(self):
        class Kit:
            def sprite(self, kit, picture):
                if picture == 199:
                    raise AssertionError("Wall bays must not use the freestanding pillar")
                wood = (60, 40, 30, 255) if picture == 177 else (90, 60, 45, 255)
                image = Image.new("RGBA", (148, 264), wood)
                image.putpixel((0, 0), (0, 0, 0, 154))
                if picture in (176, 177):
                    left = 54 if picture == 177 else 20
                    # Mark both ring pulls and the central door joint.
                    for u in (31, 35, 36, 41):
                        image.putpixel((left+u, 166), (255, 215, 0, 255))
                return Sprite(image, 17, 62, 4)

        with tempfile.TemporaryDirectory() as temp:
            writer = Writer(Source(), Path(temp))
            structures(writer.data, writer, Kit())
            records = writer.entries["scene"]
            self.assertNotEqual(records[851]["image"], records[854]["image"])
            for i in range(851, 857):
                entry = records[i]
                self.assertEqual(entry["image"], records[851 if i < 854 else 854]["image"])
                self.assertEqual(entry, writer.entries["battle"][i])
                self.assertEqual((entry["x"], entry["y"], entry["scale"]), (17, 62, 4))
                with Image.open(writer.output/entry["image"]) as image:
                    self.assertEqual(image.size, (148, 264))
                    pixels = np.array(image)
                self.assertFalse(np.any(np.all(pixels[:, :, :3] == [255, 215, 0], axis=2)))
                with Image.open(writer.output/entry["occlusion"]) as mask:
                    expected = np.full((264, 148), 255, np.uint8)
                    expected[0, 0] = 0
                    np.testing.assert_array_equal(np.array(mask.convert("L")), expected)

    def test_count_indices_and_skip_transparency(self):
        data = Source()
        self.assertEqual(header(data.record), (6, 1, 1, 3))
        self.assertEqual(histogram(data.record), {0: 1, 59: 2})
        palette = report(data, "scene", [2931], [59])
        self.assertEqual(palette["colors"], [dict(index=59, dos=[0, 10, 0], rgb=[0, 40, 0],
                                                 hex="#002800", pixels=2)])
        self.assertFalse(drawable(HEADER.pack(1, 1, 6, 15)))
        with self.assertRaises(ValueError):
            decode(data.record[:-1], data.palette)

    def test_shared_assembly_preserves_seams_and_alpha(self):
        original = Sprite(Image.new("RGBA", (3, 3), "white"), 0, 0)
        parts = [Part(15, 0, 0, original), Part(16, 2, 1, original)]
        rgba = Image.new("RGBA", (20, 16), (143, 79, 35, 128))
        pieces = split_assembly(parts, rgba, 4)
        assembled = Image.new("RGBA", rgba.size)
        for part in parts:
            sprite = pieces[part.sid]
            assembled.alpha_composite(sprite.image, ((part.dx-sprite.x)*4, (part.dy-sprite.y)*4))
        self.assertEqual(assembled.tobytes(), rgba.tobytes())

    def test_gate_sequences_keep_the_stationary_post(self):
        layouts = grouped_parts(set(range(4006, 4103)))
        gates = [row for row in layouts if (4026, -2, 0) in row]
        self.assertEqual(len(gates), 10 + 38)
        self.assertIn([(4006, 0, 0), (4016, -1, 0), (4026, -2, 0)], gates)
        self.assertIn([(4064, 0, 0), (4102, -1, 0), (4026, -2, 0)], gates)

    def test_native_and_numbered_exports_only_include_referenced_art(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            data = Source()
            writer = Writer(data, root/"source")
            art = Image.new("RGBA", (24, 4), "green")
            writer.add("world", 0, Sprite(art, 1, 3, 4))
            writer.finish("sample")
            (writer.output/"private.txt").write_text("private")
            pack = Pack(writer.output)
            self.assertFalse(pack.check(data)["mismatches"])
            pack.export(root/"native.zip")
            with ZipFile(root/"native.zip") as z:
                self.assertEqual(set(z.namelist()), {"hd/"+p for p in pack.files})
            dest = root/"portable"
            numbered(pack, dest)
            (dest/"private.002").write_bytes(b"private")
            archive_numbered(dest, root/"portable.zip")
            with ZipFile(root/"portable.zip") as z:
                self.assertNotIn("private.002", z.namelist())
                self.assertIn("mmap/0.png", z.namelist())
                self.assertIn("world_map.py", z.namelist())
                self.assertEqual(json.loads(z.read("mmap/index.json"))["sortOnly"]["2500"], -2)
            catalog = json.loads((dest/"catalog.json").read_text())
            catalog["localOriginals"] = True
            (dest/"catalog.json").write_text(json.dumps(catalog))
            with self.assertRaises(ValueError):
                archive_numbered(dest, root/"forbidden.zip")


class WorldTests(unittest.TestCase):
    def test_viewport_capture_density_and_legacy_index(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            index = root / "frames.jsonl"
            row = dict(step=6, file="0006.png", tool="navigate", location=0,
                       world=dict(x=235, y=358, player=2508), width=3200, height=1800)
            (root/row["file"]).touch()
            index.write_text(json.dumps(row))
            self.assertEqual(captured(root)[0][-1], (800,450))
            for w,h in [(640,360), (512,288)]:
                row["worldView"] = [w,h]
                index.write_text(json.dumps(row))
                with self.assertRaisesRegex(ValueError, f"--size {4*w}x{4*h}"):
                    captured(root)
                row.update(width=4*w, height=4*h)
                index.write_text(json.dumps(row))
                self.assertEqual(captured(root)[0][-1], (w,h))

    def test_zoom_keeps_offscreen_sort_keys_without_drawing_them(self):
        raw = np.zeros((3, SIDE, SIDE), dtype="<i2")
        raw[2,88,88], raw[2,101,100], raw[2,102,100] = 2, 4, 6
        def objects(size):
            return [n for n,_,_,z in placements(raw, (100,100), size, lambda sid: -sid, 2501) if z>=2]
        self.assertEqual(objects((800,450)), [1,2,3,2501])
        self.assertEqual(objects((640,360)), [2,3,2501])
        self.assertEqual(objects((512,288)), [2,3,2501])

    def test_ground_gap_and_blank_overlay(self):
        class Sample:
            empty = {478}
            records = {0, 876}

            def image(self, sid, density):
                tile = Image.new("RGBA", (144,72), "white")
                if sid==0:
                    tile.putpixel((72,36), (0,0,0,0))
                return tile,17,16

        raw = np.array([[[0,956],[0,0]], [[0,1752],[0,0]]])
        stats = ground_coverage(raw,Sample())
        self.assertEqual(stats["contacts"],4)
        self.assertEqual(stats["changed"],[dict(id=0,placements=3,holes=1)])
        self.assertEqual(stats["blankOverlays"],[dict(blank=478,id=876,placements=1)])
        raw[1,0,1] = 0
        self.assertEqual(ground_coverage(raw,Sample())["changed"][-1]["holes"],5184)

    def test_atlas_keeps_layer_aliases_and_excludes_hidden_pixels(self):
        raw = np.zeros((3,SIDE,SIDE),dtype=np.int16)
        raw[0,51,57] = raw[2,51,57] = 70
        raw[1,51,57] = 956
        from tools.hd.legacy import layer_ids
        layers = [layer_ids(plane,i==0) for i,plane in enumerate(raw)]
        ids = [(z,sid) for z,sid,_ in candidates(layers,{478})]
        self.assertEqual(ids,[(0,0),(0,35),(2,35)])

        class Sample:
            empty = {478}
            records = {n:dict(x=1,y=1,width=8,height=8) for n in (0,35)}

            def image(self, sid, density):
                return Image.new("RGBA",(8,8),"white"),1,1

            def offset(self,sid):
                return 0

        world = Sample()
        world.raw = raw.tolist()
        self.assertEqual(neighborhood(world,0,35,(51,57))[0],0)
        self.assertEqual(neighborhood(world,2,35,(51,57))[0],1)

    def test_depth_uses_logical_width_and_cpp_truncation(self):
        self.assertEqual(depth_offset(32, 28, 27), -1)
        self.assertEqual(depth_offset(30, 20, 27), -2)
        self.assertEqual(depth_offset(36, 36, 33), -1)
        self.assertEqual(depth_offset(37, 36, 25), -1)

    def test_invisible_marker_changes_equal_depth_order(self):
        # The world renderer creates an SDL surface for a 1×1 record.
        # It enters the sort, then the blitter skips it.
        items = [(1, 2500), (3, 1100), (2, 1008), (2, 1013)]
        without = items[1:]
        sort_buildings(items)
        sort_buildings(without)
        self.assertEqual([sid for key, sid in items if key == 2], [1008, 1013])
        self.assertEqual([sid for key, sid in without if key == 2], [1013, 1008])

    def test_player_replaces_own_anchor_between_buildings(self):
        raw = np.zeros((3, SIDE, SIDE), dtype="<i2")
        raw[2, 100, 100] = 2000
        raw[2, 99, 100] = 2002
        raw[2, 101, 101] = 2004
        raw[1, 100, 100] = 1470
        draws = list(placements(raw, (100,100), (72,36), lambda sid: -1, 2501))
        self.assertEqual([(n,z) for n,_,_,z in draws if z>=2], [(1001,2),(2501,3),(1002,2)])
        i = draws.index((735,100,100,1))
        self.assertEqual(draws[i-1], (0,100,100,0))
        self.assertEqual(draws[i+1][-1], 0)
        self.assertNotIn((1000,100,100,2), draws)

    def test_projected_candidates_use_full_original_bounds(self):
        fg = dict(width=125*4, height=150*4, x=61, y=149)
        offsets = set(potential_offsets(fg, (-11,-43,11,-4)))
        self.assertIn((6,6), offsets)
        self.assertNotIn((0,0), offsets)
        self.assertNotIn((7,1), offsets)

    def test_nearby_surface_can_be_hidden_by_later_ground(self):
        def tile(width, x, y):
            return Image.new("RGBA", (width, 3), "white"), x, y
        first, second = tile(18, 0, 0), tile(4, 0, 9)
        self.assertTrue(touching(first, second, None, 18, 1))
        self.assertFalse(touching(first, second, tile(4, 2, 9), 18, 1))
        self.assertFalse(touching(first, second, None, -18, 1))

    def test_assemble_full_density_before_filtering(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for name in ("earth", "surface", "building"):
                (root/f"{name}.002").write_bytes(bytes(2*SIDE*SIDE))
            y,x = np.indices((72,144))
            diamond = np.abs(x-71.5)*.5 + np.abs(y-35.5) <= 37.8
            art = Image.new("RGBA", (144,72), (216,222,230))
            art.putalpha(Image.fromarray(np.uint8(diamond)*255))
            art.save(root/"0.png")
            index = dict(bank="world", sprites=[dict(id=0, image="0.png", scale=4, x=17, y=16)],
                         noPixels=[2500], sortOnly={"2500": -2})
            (root/"index.json").write_text(json.dumps(index))
            reader = World(root, root)
            self.assertEqual(reader.offset(2500), -2)
            full = reader.render((82,91), size=(108,54), density=4)
            half = reader.render((82,91), size=(108,54), density=2)
            self.assertEqual(full.getcolors(), [(432*216, (216,222,230,255))])
            self.assertEqual(half.tobytes(), full.resize(half.size, Image.Resampling.LANCZOS).tobytes())
            half.save(root/"native.png")
            compare_native(half.convert("RGB"), root/"native.png")
            half.putpixel((2,3), (0,0,0,255))
            with self.assertRaises(ValueError):
                compare_native(half.convert("RGB"), root/"native.png")
            with self.assertRaises(ValueError):
                reader.render((82,91), player=9999)
