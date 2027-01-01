"""Regression fixtures for the portable graphics pipeline. No game assets required."""
from __future__ import annotations

from io import BytesIO
import json
from pathlib import Path
import struct
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from zipfile import ZipFile
import zlib

try:
    import numpy as np
    from PIL import Image
except ImportError as exc:
    raise unittest.SkipTest("Install tools/hd/requirements.txt for art tests") from exc

from tools.hd.actions import innkeeper, reclining, waiter
from tools.hd.architecture import Elevations, WALL_TURNS, corner_planes, vault_ceiling
from tools.hd.assemble import Part, split_assembly
from tools.hd.characters import paint_group, scene_redraws
from tools.hd.collections import bake_collections, gate_image, gate_pieces, scene_cutout
from tools.hd.biome import HALL, structures, thin_walls
from tools.hd.biome_export import KINDS, biome_images, biome_indices
from tools.hd.delivery import webp
from tools.hd.environment_review import check_environment, identity
from tools.hd.legacy import GameData, HEADER, Sprite, decode, drawable, header
from tools.hd.numbered import archive_numbered, grouped_parts, numbered
from tools.hd.overworld import landmark
from tools.hd.pack import Pack, Writer, merge, write_json
from tools.hd.palette import INDICES, histogram, report
from tools.hd.standalone import Tiles
from tools.hd.surfaces import coordinates, slab_mask
from tools.hd.travelers import WalkReference, at_sea, on_foot, scene_walk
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


class WallKit:
    def sprite(self, kit, picture):
        if kit != "mountain-sect" or not 32 <= picture < 48:
            raise AssertionError("Only garden walls use whole kit sprites")
        return Sprite(Image.new("RGBA", (148, 264), (picture, 40, 30, 255)), 17, 62, 4)

    def face(self, kit, picture, size):
        assert size == (128, 200)
        assert (kit, picture) in {("palace-estate", 240), ("palace-estate", 241),
                                   ("mountain-sect", 406)}
        face = np.full((200, 128, 3), 70, np.float32)
        if picture == 240:
            face[:11, :, 2] = 255  # redundant built-in brown cap trim
        if picture == 241:
            face[:11, :, 2] = 255  # redundant built-in brown cap trim
            face[125:145, 49:78, 0] = 255  # pulls
            face[77:193, 62:66, 0] = 255  # joint
        if picture == 406:
            face[:12, :, 2] = 255  # orphaned roof-eave dentils
            face[52:84, 33:95, 0] = 255  # grille
        return face


class ArtTests(unittest.TestCase):
    def assert_battle_copy(self, writer, entry):
        copy = writer.entries["battle"][entry["id"]].copy()
        for key in ("image", "grid", "occlusion"):
            if key in entry:
                self.assertEqual(copy[key], entry[key].replace("smap/", "battle/"))
                self.assertEqual((writer.output / copy[key]).read_bytes(), (writer.output / entry[key]).read_bytes())
                copy[key] = entry[key]
        self.assertEqual(copy, entry)

    def test_entrance_strips_reassemble_without_resampling_the_joins(self):
        # Each column has its own colour. A shifted or repeated column, a
        # height error or a second filtering pass changes the assembled image.
        for w,h,left,top,anchors in [
            (288,440,-18,-111,[(1804,0,0),(1805,36,-18)]),
            (288,440,-18,-93,[(2231,0,0),(2232,36,18)]),
            (540,440,-22,-64,[(889,0,0),(887,18,9),(885,72,36),(890,90,45)]),
        ]:
            with self.subTest(anchors=anchors):
                y,x = np.indices((h,w))
                mask = (y >= x//5) & ((y < 200) | (abs(x-w//2) > 60))
                src = Image.fromarray(np.dstack((x%256,y%256,x//256,mask*255)).astype("uint8"))
                assembled = Image.new("RGBA",src.size)
                parts = dict(gate_pieces(src,left,top,anchors))
                for sid,u,v in anchors:
                    sp = parts[sid]
                    self.assertEqual(sp.scale,4)
                    assembled.alpha_composite(sp.image,((u-left-sp.x)*4,(v-top-sp.y)*4))
                self.assertEqual(assembled.getchannel("A").tobytes(),src.getchannel("A").tobytes())
                np.testing.assert_array_equal(np.asarray(assembled)[mask],np.asarray(src)[mask])

    def test_gate_clears_faint_backdrop_including_passage(self):
        source = Image.new("RGBA",(40,48),(140,140,140,46))
        source.paste((80,70,60,252),(4,4,36,44))
        source.paste((120,120,120,70),(14,14,26,44))
        gate = gate_image(source,(32,40))
        self.assertEqual(gate.getpixel((16,4)),(80,70,60,255))
        self.assertEqual(gate.getpixel((16,20))[3],0)

    def test_optional_scene_redraws_and_opposite_facings(self):
        with tempfile.TemporaryDirectory() as tmp:
            masters = Path(tmp)
            self.assertEqual(scene_redraws(masters), {})
            sheets = [
                ("set-scene-abbess", 2, [2679, 2681, 2698, 3622]),
                ("set-scene-swordswomen", 2, [3509, 3583, 2857, None]),
                ("set-scene-emei-mei", 2, [2701, 3553]),
                ("scene-jinhua-2614", 1, [2644]),
                ("set-shi-potian", 1, [2576]),
            ]
            expected = {}
            for name, cols, ids in sheets:
                sheet = Image.new("RGBA", (cols * 12, len(ids) // cols * 12))
                for i, sid in enumerate(ids):
                    x, y = i % cols * 12, i // cols * 12
                    color = (i + 1, len(expected), 90, 255)
                    sheet.paste(color, (x+2, y+2, x+7, y+10))
                    sheet.putpixel((x+7, y+3), (255, 0, 0, 255))
                    if sid is not None:
                        expected[sid] = color
                sheet.save(masters / (name + ".png"))
            art = scene_redraws(masters)
            self.assertEqual(set(art), set(expected) | {2699, 3060, 3571, 3537})
            for sid, color in expected.items():
                self.assertEqual(art[sid].getpixel((1, 1)), color)
            for sid, opposite in [(2698, 2699), (3622, 3060), (3509, 3571), (2576, 3537)]:
                np.testing.assert_array_equal(np.asarray(art[sid])[:, ::-1], np.asarray(art[opposite]))

    def test_dingxian_seat_is_split_after_fitting(self):
        class Seat(Source):
            def sprite(self, bank, sid):
                return Sprite(Image.new("RGBA", (18, 21), "black"), 9, 18)

        art = Image.new("RGBA", (36, 30), "brown")
        art.paste("gold", (15, 10, 23, 18))
        parts = paint_group(Seat(), 2857, art)
        self.assertEqual(set(parts), {2857, 2858})
        assembled = Image.new("RGBA", (144, 120))
        for sid, dx, dy in [(2857, 0, 0), (2858, 18, 9)]:
            part = parts[sid]
            assembled.alpha_composite(part.image, (4*(dx+9-part.x), 4*(dy+18-part.y)))
        expected = art.resize(assembled.size, Image.Resampling.LANCZOS)
        np.testing.assert_array_equal(np.asarray(assembled), np.asarray(expected))

    def test_blocking_grass_keeps_its_silhouette_and_footing(self):
        # The two sides of the 金龙帮 entrance and the line on 钓鱼岛
        # need the same coverage as isolated flowering tufts in battle.
        original = Sprite(Image.new("RGBA", (33, 30)), 14, 32)
        art = Image.new("RGBA", (132, 120))
        art.paste("green", (12, 8, 120, 120))

        def silhouette(sprite):
            # Exclude the soft shadow and compare relative to the map anchor.
            pixels = np.argwhere(np.asarray(sprite.image.getchannel("A")) >= 155)
            return pixels - np.array([sprite.y, sprite.x]) * sprite.scale

        expected = silhouette(Sprite(art, original.x, original.y, 4))
        data = Source()
        with patch.object(data, "sprite", return_value=original):
            for sid in range(1143, 1164):
                with self.subTest(sid=sid):
                    np.testing.assert_array_equal(silhouette(scene_cutout(data, sid, art)[sid]), expected)

    def test_waiter_bows_with_his_collar_and_keeps_both_boots_planted(self):
        src = Sprite(Image.new("RGBA", (22, 56), "black"), 10, 57)
        frames = {}
        seq = SimpleNamespace(frames=[src, src], steps=range(2), alias=[2559, 2560],
                              emit=frames.__setitem__)
        poses = {}
        for sid, height, margin in [(2559, 216, 2), (2560, 204, 10)]:
            pose = Image.new("RGBA", (60 + 2*margin, height))
            pose.paste("red", (margin+15, 0, margin+45, 40))
            pose.paste("white", (0, 40, pose.width, height-36))
            for x in (margin, margin+46):
                pose.paste("black", (x, height-36, x+14, height))
            poses[sid] = pose
        waiter(seq, poses)
        a, b = (np.asarray(frames[j].image) for j in seq.steps)
        np.testing.assert_array_equal(a[-72:], b[-72:])
        for im, top in [(a, 0), (b, 12)]:
            self.assertEqual(np.nonzero(im[:, :, 3] > 180)[0].min(), top)
            self.assertEqual(im[top+39, 65, 1], 0)
            self.assertEqual(im[top+40, 65, 1], 255)

    def test_innkeeper_keeps_the_cabinet_fixed_while_writing(self):
        src = Sprite(Image.new("RGBA", (32, 61), "black"), 13, 61)
        frames = {}
        seq = SimpleNamespace(first=2553, frames=[src, src], steps=range(2),
                              alias=[2553, 2554], emit=frames.__setitem__)
        cabinet = Sprite(Image.new("RGBA", (144, 140), "brown"), 18, 35, 4)
        poses = {2553: Image.new("RGBA", (128, 244), "white"),
                 2554: Image.new("RGBA", (128, 244), "blue")}
        innkeeper(seq, poses, cabinet)
        still, stroke = (np.asarray(frames[j].image) for j in seq.steps)
        changed = np.any(still != stroke, axis=2)
        self.assertTrue(changed.any())
        self.assertFalse(changed[(frames[0].y-30)*4:].any())
        left = (frames[0].x - cabinet.x) * cabinet.scale
        np.testing.assert_array_equal(still[-60:, left:left+cabinet.image.width],
                                      np.asarray(cabinet.image)[-60:])

    def test_reclining_pose_clears_the_floor_and_reuses_identical_frames(self):
        frames = {}
        seq = SimpleNamespace(steps=range(6), alias=[2577, 2578, 2579, 2580, 2581, 2577],
                              emit=frames.__setitem__)
        reclining(seq, {sid: Image.new("RGBA", (100, 90), "white")
                        for sid in (2577, 2579, 2581)})
        for j, sp in frames.items():
            ys, xs = np.nonzero(np.asarray(sp.image)[:, :, 3] > 180)
            self.assertLess(ys.max(), sp.y * sp.scale)
            if j == 1:  # The right curtain starts at x=20.
                self.assertLess(xs.max(), (sp.x + 20) * sp.scale)
        np.testing.assert_array_equal(np.asarray(frames[0].image), np.asarray(frames[5].image))

    def test_courtyard_keeps_straight_eaves_across_an_uneven_legacy_skyline(self):
        old = Image.new("RGBA",(36,24))
        old.paste("black",(0,5,36,24))
        old.paste("black",(14,0,22,5))
        painted = Image.new("RGBA",(144,96),(150,78,36,255))
        painted.paste((235,133,28,255),(0,24,144,27))
        building = landmark(Sprite(old,17,22),1400,painted)
        np.testing.assert_array_equal(np.asarray(building),np.asarray(painted))
        summit = landmark(Sprite(old,17,22),1407,painted)
        np.testing.assert_array_equal(np.asarray(summit)[:34],np.asarray(painted)[:34])

    def test_hall_chair_mirrors_before_registration(self):
        class Chairs(Source):
            def sprite(self, bank, sid):
                if sid == 3529:
                    return Sprite(Image.new("RGBA", (40, 40), "black"), 0, 0)
                w, x, y = {1250: (32, 14, 37), 1252: (31, 16, 38)}[sid]
                return Sprite(Image.new("RGBA", (w, 36)), x, y)

        data = Chairs()
        art = Image.new("RGBA", (31, 36))
        art.paste((160, 73, 34, 255), (2, 0, 12, 36))
        with tempfile.TemporaryDirectory() as tmp, \
                patch("tools.hd.collections.SHEETS", {"hall": [1252]}), \
                patch("tools.hd.collections.split_grid", return_value=[art]):
            out = Writer(data, Path(tmp))
            bake_collections(data, out, Path(tmp))
            for sid, painting in [(1250, art.transpose(Image.Transpose.FLIP_LEFT_RIGHT)), (1252, art)]:
                expected = scene_cutout(data, sid, painting)[sid]
                entry = out.entries["scene"][sid]
                self.assert_battle_copy(out, entry)
                self.assertEqual((entry["x"], entry["y"]), (expected.x, expected.y))
                with Image.open(out.output / entry["image"]) as im:
                    alpha = np.array(im.getchannel("A"))
                np.testing.assert_array_equal(alpha, np.asarray(expected.image.getchannel("A")))
                with Image.open(out.output / entry["occlusion"]) as im:
                    mask = np.array(im.convert("L"))
                np.testing.assert_array_equal(mask, (alpha >= 155) * 255)
                self.assertTrue(alpha[144:].any())
                self.assertFalse(mask[144:].any())

    def test_walk_stride_keeps_standing_scale_and_head_center(self):
        standing = np.ones((12, 6), dtype=bool)
        ref = WalkReference(Sprite(None, 3, 12, 1), standing, Image.new("RGBA", (30, 60)))
        art = Image.new("RGBA", (50, 55), "brown")
        pose, pivot = ref.pose(art)
        self.assertEqual(pose.size, (40, 44))
        self.assertEqual(pivot, pose.width // 2)
        self.assertEqual([ref.anchor(i) for i in range(7)], [48, 49, 47, 48, 49, 47, 48])

    def test_world_walk_leaves_ground_transparent(self):
        data = Source()
        body = bytes([6, 0, 4, 73, 73, 73, 73])
        shadow = bytes([6, 0, 4, 114, 114, 114, 114])
        data.record = HEADER.pack(4, 12, 3, 13) + body * 10 + shadow * 2
        art = Image.new("RGBA", (16, 40), "red")
        tile = on_foot(data, 2529, art).image
        self.assertEqual(tile.size, (16, 48))
        self.assertEqual(tile.getbbox(), (0, 0, 16, 40))
        src = data.sprite("world", 2501)
        ref = WalkReference(src, np.ones((10, 4), dtype=bool), art)
        walk = on_foot(data, 2501, art, ref)
        self.assertEqual(walk.image.size, art.size)
        self.assertEqual((walk.x, walk.y), (src.x, src.y))

    def test_boat_wake_stays_below_actor_threshold(self):
        data = Source()
        hull = bytes([6, 0, 4, 73, 73, 73, 73])
        foam = bytes([6, 0, 4, 62, 62, 62, 62])
        data.record = HEADER.pack(4, 6, 2, 6) + hull * 4 + foam * 2
        tile = at_sea(data, 3715, Image.new("RGBA", (16, 16), "brown"))
        alpha = np.asarray(tile)[:, :, 3]
        self.assertTrue((alpha[:16] == 255).all())
        self.assertGreater(alpha[16:].max(), 0)
        self.assertLess(alpha[16:].max(), 128)

    def test_scene_walk_preserves_head_and_foot_line(self):
        # The same palette index marks the hair and the ground shadow.
        data = Source()
        hair = bytes([4, 1, 2, 114, 114])
        body = bytes([6, 0, 4, 73, 73, 73, 73])
        data.record = HEADER.pack(4, 12, 3, 13) + hair * 2 + body * 8 + hair * 2
        # A wide stride extends to the right of the painted head.
        art = Image.new("RGBA", (24, 40))
        art.paste("red", (4, 0, 12, 8))
        art.paste("brown", (0, 8, 24, 40))
        sprite = scene_walk(data, 2501, art)
        alpha = np.asarray(sprite.image)[:, :, 3]
        self.assertEqual(sprite.image.size, art.size)
        ys, xs = np.nonzero(alpha > 180)
        self.assertEqual(sprite.scale, 4)
        self.assertEqual((xs.max() + 1 - xs.min(), ys.max() + 1 - ys.min()), (24, 40))
        self.assertEqual(ys.max() + 1 - sprite.y * 4, -8)
        self.assertEqual(np.median(xs[ys < 8]) + .5, sprite.x * 4)

    def test_lacquer_columns_ignore_wall_returns(self):
        painter = Elevations.__new__(Elevations)
        strip = np.full((1000, 200, 3), [155, 30, 18], np.float32)
        strip[:150] = [255, 255, 0]  # capital must never appear
        strip[855:] = [224, 160, 40]
        painter.crags = [None, None, None, strip]
        painter.stone = np.full((32, 32, 3), 120, np.float32)
        with tempfile.TemporaryDirectory() as tmp:
            out = Writer(Source(), Path(tmp))
            for sid in sorted(set(range(974, 990)) - {987}):
                with self.subTest(sid=sid):
                    w = 24 if sid in (974, 975, 978, 979, 980, 982) else 25
                    h = 62 if sid in (974, 988, 989) else 64
                    raw = Image.new("RGBA", (w, h))
                    raw.paste("red", (2, h-62, 23, h))
                    raw.paste("brown", (0, 0, 6, h-3))
                    sp = Sprite(raw, 11, h+1)
                    sprite = painter.building(sid, sp)
                    image = sprite.image
                    out.add("scene", sid, sprite, folder="building", match_battle=True)
                    entry = out.entries["scene"][sid]
                    self.assert_battle_copy(out, entry)
                    self.assertEqual((entry["x"], entry["y"]), (11, 68))
                    self.assertEqual(sprite.bounds[3], sp.bounds[3])
                    self.assertEqual(image.size, (w*4, 67*4))
                    r,g,b,a = np.asarray(image).transpose(2,0,1)
                    np.testing.assert_array_equal(a[:, :96], a[:, :96][:, ::-1])
                    self.assertFalse(a[:, 96:].any())
                    h = image.height // sprite.scale
                    x,y = coordinates(w, h, 4)
                    top = y < h-61
                    ellipse = np.hypot(x-12, 2*(y-h+61)) < 11.5
                    np.testing.assert_array_equal(a[top] >= 128, ellipse[top])
                    # Both rear rail ends enter the crown at -66, six units off axis.
                    for col in (24, 71):
                        self.assertEqual(a[(sprite.y-66)*4, col], 255)
                    self.assertGreater(r[24, 48], 112)
                    self.assertGreater(g[24, 48], 24)
                    upper = (y < h-16) & (a > 0)
                    self.assertTrue(np.all(r[upper] > g[upper]))
                    gold = (g > 100) & (b < 60) & (a > 128)
                    np.testing.assert_array_equal(gold[:, :96], gold[:, :96][:, ::-1])
                    self.assertGreater(gold[:, 48].argmax(), gold[:, 10].argmax()+7)
                    foot = (y > h-6) & (a >= 128)
                    np.testing.assert_array_equal(foot, (y > h-6) & (np.hypot(x-12, 2*(y-h+6)) < 12))
                    self.assertTrue(np.all(b[-8:, 48] > 40))

    def test_slab_fascia(self):
        for w,h in ((36,19),(37,22)):
            inset = np.array([9,8,8,7,7,6,6,5,5,4,4,3,3,2,2,1,1,0])
            inset = np.r_[inset,inset[::-1],9][:w]
            row = np.arange(h)[:,None]
            solid = (row>=inset)&(row<h-inset)
            x,y = coordinates(w,h,4)
            mask = slab_mask(solid,x-18,y-9,4)
            bottom = h*4-np.argmax(mask[::-1,:144]>0,axis=0)
            np.testing.assert_array_equal(np.diff(bottom[:72:2]),1)
            np.testing.assert_array_equal(bottom,bottom[::-1])
            self.assertTrue(np.all(((mask>0)&(mask<1)).sum(axis=0)<=2))
            solid[:,18:] = False
            self.assertIsNone(slab_mask(solid,x-18,y-9,4))

    def test_structure_masks_banks_and_garden(self):
        with tempfile.TemporaryDirectory() as temp:
            writer = Writer(Source(), Path(temp))
            structures(writer.data, writer, WallKit())
            records = writer.entries["scene"]
            self.assertEqual(records.keys(), writer.entries["battle"].keys())
            garden = {872: 37, 873: 37, 874: 42, 875: 42, 877: 38, 879: 35,
                      880: 44, 881: 38, 882: 35, 883: 44, 884: 41}
            self.assertEqual(set(records), (set(range(851, 872)) - {863}) | set(garden))
            for i, entry in records.items():
                self.assert_battle_copy(writer, entry)
                with Image.open(writer.output/entry["image"]) as image:
                    pixels = np.array(image.convert("RGBA"))
                if i in garden:
                    self.assertEqual(tuple(pixels[0, 0]), (garden[i], 40, 30, 255))
                    self.assertEqual((entry["x"], entry["y"]), (17, 62))
                    continue
                if i < 857:
                    other = records[851 if i < 854 else 854]["image"]
                    self.assertEqual((writer.output/entry["image"]).read_bytes(), (writer.output/other).read_bytes())
                # Neither the source grille nor the door pulls belong on solid walls.
                self.assertFalse((pixels[:, :, 0] > 150).any(), i)
                self.assertFalse((pixels[:, :, 2] > 150).any(), i)
                with Image.open(writer.output/entry["occlusion"]) as mask:
                    np.testing.assert_array_equal(np.array(mask.convert("L")), (pixels[:, :, 3] >= 155)*255)

    def test_turns_preserve_the_two_straight_runs_and_their_common_fold(self):
        x = np.arange(-12,13,.25)[None,:]
        for sid,turn in WALL_TURNS.items():
            top,foot,normal = corner_planes(sid,x,66)
            for edge in (x<-7.5,x>8.5):
                for plane in (top,foot):
                    np.testing.assert_allclose(np.diff(plane[edge]),normal[edge][1:]*.125,atol=1e-5)
            if turn in ("inside","outside"):
                mid = (x[0]>=0)&(x[0]<=1)
                self.assertEqual(len(np.unique(normal)),2)
                for line in (top,foot):
                    self.assertLess(np.max(np.abs(np.diff(line[0,mid]))),.16)
        top,foot,side = corner_planes(934,x,66)
        for a in (-10.,10.):
            p = np.where(x[0]==a)[0][0]
            direction = 1 if a<0 else -1
            self.assertEqual(side[0,p],direction)
            self.assertAlmostEqual(top[0,p],66.5+direction*a*.5-63.25)
            self.assertAlmostEqual(foot[0,p],66.5+direction*a*.5-(6.25 if a<0 else 5.25))

    def test_ceiling_ends_at_the_first_exposed_stone_in_each_column(self):
        blank,cap,wall = (0,0,0,0),(40,12,0,255),(148,83,36,255)
        pixels = np.uint8([[blank,cap],[cap,cap],[cap,wall],[wall,cap],[cap,wall]])
        np.testing.assert_array_equal(vault_ceiling(pixels),[[0,1],[1,1],[1,0],[0,0],[0,0]])

    def test_wall_registration_and_straight_shadow_contacts(self):
        for sid, wall in thin_walls(WallKit()):
            width = 18 if sid in (867, 868) else 24
            height = 61 if sid in (866, 869) else 64
            x = 5 if sid == 867 else 11
            y = 63 if sid == 866 else 66
            self.assertEqual((wall.x, wall.y, wall.scale), (x, y, 4), sid)
            self.assertEqual(wall.image.size, (4*width, 4*height), sid)
            if 861 <= sid <= 869:
                continue
            # Grid::prepare samples at K=2 and needs an uninterrupted 18x9 edge.
            solid = np.array(wall.image)[1::2, 1::2, 3] >= 127
            foot = len(solid)-1-solid[::-1].argmax(axis=0)
            slope = -1 if sid in (851, 852, 853, 857, 858, 871) else 1
            start = len(foot)-36 if slope < 0 else 0
            run = foot[start:start+36]
            self.assertTrue(np.all(run >= len(solid)*2//3), sid)
            self.assertLessEqual(abs(2*(run-run[0])-slope*np.arange(36)).max(), 3, sid)
            self.assertGreaterEqual(solid[:, start+18].sum(), len(solid)*2//3)

    def test_wood_lattice_and_stone_share_rail_and_footing(self):
        walls = dict(thin_walls(WallKit()))
        for bay, stone in ((851, 857), (854, 859), (870, 859), (871, 857)):
            np.testing.assert_array_equal(walls[bay].image.getchannel("A"),
                                          walls[stone].image.getchannel("A"))

    def test_connected_wall_caps_have_no_translucent_seam(self):
        walls = dict(thin_walls(WallKit()))
        for first, second, dx, dy in ((859, 870, 18, 9), (862, 871, -18, 9), (857, 851, -18, 9)):
            canvas = Image.new("RGBA", (256, 360))
            for sid, ox, oy in ((first, 0, 0), (second, dx, dy)):
                wall = walls[sid]
                canvas.alpha_composite(wall.image, (4*(32+ox-wall.x), 4*(78+oy-wall.y)))
            alpha = np.array(canvas.getchannel("A"))
            # Check the interior cap band across the tile join is completely opaque.
            cx = 4*(32 + dx//2)
            cy = 4*(78 + dy//2 - 60)
            self.assertEqual(alpha[cy-2:cy+3, cx-4:cx+5].min(), 255, (first, second))

    def test_hall_sockets_cover_the_same_join_as_straight_bays(self):
        walls = dict(thin_walls(WallKit()))

        def mask(sid, dx=0, dy=0):
            wall = walls[sid]
            canvas = Image.new("L", (256, 360))
            canvas.paste(wall.image.getchannel("A"), (4*(32+dx-wall.x), 4*(78+dy-wall.y)))
            return np.array(canvas)

        for sid, ports in HALL.items():
            for bit, dx, dy, straight in ((1, -18, -9, 859), (2, -18, 9, 857),
                                          (4, 18, 9, 859), (8, 18, -9, 857)):
                if ports & bit:
                    adjacent = mask(straight, dx, dy)
                    overlap = adjacent.any(axis=0) & mask(straight).any(axis=0)
                    joined = np.maximum(mask(sid), adjacent)
                    expected = np.maximum(mask(straight), adjacent)
                    self.assertTrue(np.all(joined[:, overlap] >= expected[:, overlap]), (sid, bit))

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

    def test_hands_cover_an_instrument_drawn_by_the_last_cell(self):
        original = Sprite(Image.new("RGBA", (4, 4), "white"), 2, 3)
        parts = [Part(2892, 0, 0, original), Part(2905, 4, 0, original)]
        painting = Image.new("RGBA", (32, 16), "brown")
        painting.paste("red", (4, 4, 20, 12))
        pieces = split_assembly(parts, painting, 4, foreground=(-1, -2, 3, 0))
        canvas = Image.new("RGBA", painting.size)
        for part in parts:
            if part.sid == 2905:
                self.assertIsNone(canvas.crop((4, 4, 20, 12)).getbbox())
                canvas.paste("black", (4, 4, 20, 12))
            sp = pieces[part.sid]
            canvas.alpha_composite(sp.image, ((part.dx+2-sp.x)*4, (part.dy+3-sp.y)*4))
        self.assertEqual(canvas.tobytes(), painting.tobytes())

    def test_gate_sequences_keep_the_stationary_post(self):
        layouts = grouped_parts(set(range(4006, 4103)))
        gates = [row for row in layouts if (4026, -2, 0) in row]
        self.assertEqual(len(gates), 10 + 38)
        self.assertIn([(4006, 0, 0), (4016, -1, 0), (4026, -2, 0)], gates)
        self.assertIn([(4064, 0, 0), (4102, -1, 0), (4026, -2, 0)], gates)

    def test_review_rejects_ignored_controls_and_mismatched_depth(self):
        base = dict(step=3, rng=79, sceneView=dict(id=13,x=15,y=21,depthCrc=22))
        env = dict(weather="rain", light="night", reflections=False, details=True, timeMs=1250)
        frame = dict(base, file="sample.png", environment=env, renderer="direct3d11", render={"path":"page"}, drawMs=1.5)
        check_environment(base, "original", 0)
        check_environment(frame, "no-mirror", 1250)
        self.assertEqual(identity(frame), identity(base))
        moved = dict(frame,sceneView=dict(base["sceneView"],depthCrc=24))
        self.assertNotEqual(identity(frame), identity(moved))
        for preset in ("original","lanterns","light-only","local","cycle"):
            with self.assertRaises(ValueError):
                check_environment(frame, preset, 1250)
        with self.assertRaises(ValueError):
            check_environment(base, "golden", 0)
        with self.assertRaises(ValueError):
            check_environment(frame, "no-mirror", 2300)

    def test_lossless_channels_and_no_lossy_recompression(self):
        rgba = Image.new("RGBA", (3, 1))
        rgba.putdata([(127, 255, 36, 0), (90, 12, 154, 1), (4, 27, 63, 255)])
        stream = BytesIO()
        rgba.save(stream, "PNG")
        exact, size = webp(stream.getvalue(), compact=True, exact=True)
        self.assertEqual(size, rgba.size)
        with Image.open(BytesIO(exact)) as decoded:
            self.assertEqual(decoded.tobytes(), rgba.tobytes())
        self.assertEqual(webp(exact, exact=True)[0], exact)
        lossy, _ = webp(exact, compact=True)
        self.assertEqual(webp(lossy, compact=True)[0], lossy)
        self.assertEqual(webp(lossy)[0], lossy)
        with self.assertRaisesRegex(ValueError, "lossless"):
            webp(lossy, exact=True)

    def test_numbered_biomes_follow_the_exported_bank_and_id(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            data = Source()
            writer = Writer(data, root / "source")
            tile = Sprite(Image.new("RGBA", (4, 4), "white"), 0, 0, 4)
            writer.add("scene", 7, tile, match_battle=True)
            writer.add("scene", 8, tile)
            writer.finish("demo")
            pack = Pack(writer.output)
            kit = root / "kit"
            pond = dict(id=7)
            wall = dict(id=8, source=data.crc("scene", 8))
            lighting = {"wood": 0, "partition": 51}
            write_json(kit / "biome.json", dict(version=1, tile=[36, 18], materials=KINDS, world=[], scene=[
                dict(pond, kind=KINDS.index("water"), pond=True), dict(wall, kind=KINDS.index("wall"), window=True)]))
            write_json(kit / "interiors.json", dict(version=1, roomLighting=lighting,
                       scene=[dict(wall, finish="paper", slope=1)]))
            write_json(kit / "surfaces.json", dict(version=1, density=2, world=[], scene=[
                dict(pond, family="water"), dict(wall, family="brick", opening=83, size=[2, 2], sole=1,
                                                contact=[1, 1], pane=[0, 0, 2, 2])]))
            for name in biome_images(biome_indices(kit)):
                tile.image.save(kit / name)
            (kit / "private.002").write_bytes(b"private")

            pack.export(root / "release.zip", biomes=kit)
            with ZipFile(root / "release.zip") as z:
                self.assertIn("biomes/AGENTS.md", z.namelist())
                self.assertNotIn("biomes/private.002", z.namelist())
                self.assertIn("resource/smap/7.webp", z.namelist())
                self.assertFalse(any(path.endswith(".png") for path in z.namelist()))
                with Image.open(BytesIO(z.read("biomes/masks.webp"))) as mask:
                    self.assertEqual(mask.convert("RGBA").tobytes(), tile.image.tobytes())
                self.assertEqual([r["id"] for r in json.loads(z.read("biomes/biome.json"))["scene"]], [7, 8])

            subset = root / "subset"
            numbered(pack, subset, biomes=kit, banks=["scene"], ids=[7])
            self.assertEqual(Tiles(subset).environment(7)["material"], "water")
            self.assertFalse((subset / "biomes/private.002").exists())
            archive_numbered(subset, root / "tiles.zip")
            with ZipFile(root / "tiles.zip") as z:
                self.assertNotIn("biomes/panes.png", z.namelist())
                self.assertIn("biomes/PORTING.md", z.namelist())
                self.assertIn("biomes/AGENTS.md", z.namelist())
                self.assertEqual(json.loads(z.read("biomes/interiors.json"))["roomLighting"], lighting)
                self.assertEqual(json.loads(z.read("biomes/surfaces.json"))["scene"], [dict(pond, family="water")])

            # Replacements keep the same metadata even when the original record changes.
            pack.entries["scene", 7]["source"] ^= 1
            both = root / "both"
            numbered(pack, both, biomes=kit)
            self.assertTrue(Tiles(both).environment(7)["pond"])
            self.assertTrue(Tiles(both, "wmp").environment(7)["pond"])
            self.assertEqual(Tiles(both).environment(8)["finish"], "paper")
            self.assertTrue((both / "biomes/panes.png").is_file())
            del pack.entries["battle", 7]["source"]
            numbered(pack, root / "fight-only", biomes=kit, banks=["battle"])
            self.assertTrue(Tiles(root / "fight-only", "wmp").environment(7)["pond"])
            Image.new("RGBA", (8, 4)).save(both / "smp/8.png")
            self.assertIsNone(Tiles(both).environment(8))

    def test_world_samples_follow_numbered_terrain_into_standalone_exports(self):
        data = Source()
        data.record = HEADER.pack(4, 3, 1, 8) + bytes([5, 1, 3, 0, 3, 4, 0, 0])
        expected = dict(overviewIndex=0, coveredCells=[[0, 0]])
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            writer = Writer(data, root / "pack")
            tile = Image.new("RGBA", (16, 12), "white")
            writer.add("world", 0, Sprite(tile, 0, 7, 4))
            del writer.entries["world"][0]["source"]
            writer.add("world", 2, Sprite(tile, 1, 7, 4))  # recropped
            writer.finish("world")
            path = writer.output / "mmap/index.json"
            original = json.loads(path.read_bytes())
            self.assertEqual(original["sprites"][0].pop("world"), expected)
            self.assertNotIn("world", original["sprites"][1])
            write_json(path, original)  # an older numbered pack
            Pack(writer.output).export(root / "hd.zip", data=data)
            with ZipFile(root / "hd.zip") as z:
                rows = json.loads(z.read("resource/mmap/index.json"))["sprites"]
                self.assertEqual(rows[0]["world"], expected)
                self.assertNotIn("world", rows[1])
                self.assertEqual(z.read("resource/mmap/index.txt"), b"0: 4, 32\n2: 8, 32\n")
            self.assertEqual(json.loads(path.read_bytes()), original)

    def test_numbered_tile_source_is_optional_but_other_banks_still_check_it(self):
        with tempfile.TemporaryDirectory() as temp:
            data = Source()
            writer = Writer(data, Path(temp))
            tile = Sprite(Image.new("RGBA", (4, 4), "white"), 0, 0, 4)
            for bank in ("world", "battle", "scene", "head"):
                writer.add(bank, 7, tile)
                writer.entries[bank][7]["source"] = 42
            del writer.entries["scene"][7]["source"]
            writer.finish("test")
            pack = Pack(writer.output)
            self.assertEqual(pack.check(data)["mismatches"], [["head", 7]])
            for bank in ("scene", "world", "battle"):
                self.assertEqual(pack.sprite(data, bank, 7).scale, 4)
            self.assertEqual(pack.sprite(data, "head", 7).scale, 1)

    def test_animated_tile_keeps_one_id_pivot_and_static_override(self):
        with tempfile.TemporaryDirectory() as temp:
            root, data = Path(temp), Source()
            writer = Writer(data, root / "src")
            writer.add("scene", 7, Sprite(Image.new("RGBA", (4, 4), "orange"), -3, 1, 4))
            writer.finish("test")
            strips = root / "strips/smap"
            strips.mkdir(parents=True)
            for i in range(8):
                Image.new("RGB", (4, 4), (20*i, 50, 90)).save(strips / f"7_{i}.png")
            Pack(writer.output).export(root / "animated.zip", animations=strips.parent)
            with ZipFile(root / "animated.zip") as z:
                self.assertNotIn("resource/smap/7.webp", z.namelist())
                self.assertEqual(z.read("resource/smap/index.txt"), b"7: -8, 8\n")
                z.extractall(root / "game")
            kit = root / "game/resource"
            animated = Pack(kit)
            self.assertEqual(animated.entries["scene", 7]["image"], "smap/7_0.webp")
            self.assertEqual(animated.check(data)["mismatches"], [])
            merge([animated], root / "merged", "test")
            self.assertEqual(len(Pack(root / "merged").sequences["smap/7_0.webp"]), 8)
            Image.new("RGB", (4, 4), "green").save(kit / "smap/7.webp", lossless=True)
            Pack(kit).export(root / "static.zip")
            with ZipFile(root / "static.zip") as z:
                self.assertEqual(json.loads(z.read("resource/smap/index.json"))["sprites"][0]["image"], "smap/7.webp")
                self.assertEqual([n for n in z.namelist() if n.endswith(".webp")], ["resource/smap/7.webp"])

    def test_battlefields_share_scene_ids_and_keep_standing_actors_separate(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            data = Source()
            data.battles = np.array([[[[14]], [[16]]]], dtype="<i2")
            writer = Writer(data, root / "src")
            for sid in (0, 7, 8):
                tile = Sprite(Image.new("RGBA", (4, 4), "green"), 0, 1, 4)
                writer.add("scene", sid, tile, match_battle=True, occlusion=tile.image)
            writer.add("battle", 2553, tile, folder="fighters")
            writer.entries["battle"][2553]["feet"] = [[1, 2]]
            writer.finish("test")
            # The modder replaced the scene image only. Neither the old WMP
            # drawing nor a stale source field should override that choice.
            updated = writer.output / "smap/7.webp"
            Image.new("RGBA", (4, 4), "orange").save(updated, lossless=True)
            pack = Pack(writer.output)
            pack.export(root / "shared.zip", data=data)
            with ZipFile(root / "shared.zip") as z:
                self.assertFalse(any(n.startswith("resource/battle/") for n in z.namelist()))
                self.assertEqual(z.read("resource/smap/7.webp"), updated.read_bytes())
                self.assertEqual(json.loads(z.read("resource/pack.json"))["banks"], {"scene": 3, "stances": 1})
                self.assertEqual({n for n in z.namelist() if "/stances/" in n},
                                 {"resource/fight/stances/2553.webp", "resource/fight/stances/index.json"})
                z.extractall(root / "game")
            published = Pack(root / "game/resource")
            self.assertEqual(published.check(data)["mismatches"], [])
            self.assertEqual(published.entries["stances", 2553]["feet"], [[1, 2]])
            self.assertNotIn("source", published.entries["stances", 2553])
            self.assertIn("source", pack.entries["battle", 2553])

            # A different game uses a building ID that has no SMAP drawing.
            writer.add("battle", 9, tile)
            writer.finish("other")
            data.battles[0, 1, 0, 0] = 18
            Pack(writer.output).export(root / "split.zip", data=data)
            with ZipFile(root / "split.zip") as z:
                self.assertIn("resource/battle/9.webp", z.namelist())

    def test_shared_head_keeps_numbered_timing_and_lists_only_missing_role_slots(self):
        class Cast(Source):
            def fighter_layouts(self):
                return [(93, 93, "李沅芷", [0, 0, 10, 0, 0]), (93, 497, "忍者", [0, 10, 0, 0, 0]),
                        (101, 101, "朱丹臣", [0, 0, 0, 0, 10])]

        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            data = Cast()
            writer = Writer(data, root / "src")
            writer.frames["fight/93"] = (0, 1, 0, 0, 0)
            for i in range(4):
                writer.add("fight/93", i, Sprite(Image.new("RGBA", (4, 4), "green"), -3, 1, 4),
                           folder="fighters")
                del writer.entries["fight/93"][i]["source"]
            writer.finish("test")
            merge([Pack(writer.output)], root / "merged", "test", data)
            pack = Pack(root / "merged")
            self.assertEqual(pack.check(data)["mismatches"], [])
            pack.export(root / "kit.zip", data=data)
            with ZipFile(root / "kit.zip") as z:
                report = z.read("fighters/fight/MISSING.md").decode()
                self.assertIn("李沅芷 | R93 | fight093 | 2", report)
                self.assertIn("朱丹臣 | R101 | fight101 | 4", report)
                self.assertNotIn("R497", report)
                prefix = "fighters/fight/fight093/"
                self.assertNotIn(prefix + "fightframe.ka", z.namelist())
                self.assertEqual(json.loads(z.read(prefix + "anchors.json"))["frames"], [0, 1, 0, 0, 0])
                self.assertEqual(z.read(prefix + "fightframe.txt"), b"1, 1\n")
                self.assertNotIn(prefix + "index.txt", z.namelist())
                self.assertEqual(z.read(prefix + "index.ka"), struct.pack("<hh", -8, 8) * 4)
                self.assertEqual(len([p for p in z.namelist() if p.endswith(".webp")]), 4)

    def test_migration_materializes_each_id_and_keeps_signed_offsets(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            old, new = root / "old", root / "resource"
            data = Source()
            image = "art/trees/ab32f805c193296e.webp"
            (old / image).parent.mkdir(parents=True)
            Image.new("RGBA", (4, 4), "green").save(old / image, lossless=True)
            write_json(old / "pack.json", dict(version=1, logicalTile=[36,18], banks={"scene": 2}))
            rows = [dict(id=i, source=data.crc("scene", i), image=image, width=4, height=4, scale=4, x=-3, y=1)
                    for i in (0, 3)]
            write_json(old / "scene/index.json", dict(version=1, bank="scene", sprites=rows))
            original = Pack(old)
            merge([original], new, "test")
            pack = Pack(new)
            self.assertEqual(pack.entries["scene", 3]["category"], "trees")
            self.assertEqual((new / "smap/index.txt").read_bytes(), b"0: -8, 8\n3: -8, 8\n")
            self.assertEqual((new / "smap/index.ka").read_bytes(), struct.pack("<8h", -8, 8, 0, 0, 0, 0, -8, 8))
            self.assertEqual(pack.check(data)["mismatches"], [])
            merge([pack, pack], root / "duplicate", "test")
            Image.new("RGBA", (4, 4), "red").save(new / "smap/3.webp", lossless=True)
            with self.assertRaisesRegex(ValueError, "Conflicting sprite"):
                merge([Pack(root / "duplicate"), pack], root / "conflict", "test")
            self.assertFalse((root / "conflict").exists())
            self.assertEqual((new / "smap/0.webp").read_bytes(), (old / image).read_bytes())
            self.assertNotEqual((new / "smap/3.webp").read_bytes(), (new / "smap/0.webp").read_bytes())
            (new / "smap/index.ka").write_bytes(b"wrong")
            with self.assertRaisesRegex(ValueError, "offsets"):
                pack.check(data)
            original.export(root / "legacy.zip")
            with ZipFile(root / "legacy.zip") as z:
                self.assertIn("resource/smap/3.webp", z.namelist())
                self.assertFalse(any("/art/" in p for p in z.namelist()))

    def test_numbered_groups_reject_wrong_ids_and_mixed_image_types(self):
        with tempfile.TemporaryDirectory() as temp:
            writer = Writer(Source(), Path(temp))
            tile = Sprite(Image.new("RGBA", (4, 4)), 0, 0, 4)
            for i in (0, 1):
                writer.add("scene", i, tile)
            for path in ("smap/3.webp", "mmap/1.webp", "smap/1.png", "art/tiles/hash.webp", "smap/../1.webp"):
                with self.subTest(path=path), self.assertRaises(ValueError):
                    writer.entries["scene"][1]["image"] = path
                    writer.finish("invalid")

    def test_local_item_and_effect_ids_survive_a_merge_without_game_data(self):
        class MiniGame(GameData):
            def __init__(self):
                self.item_start = 13
                self.offsets = (0, 0, 380, 380, 380, 380)
                self.lengths = [2, 0, 1]
                self.bank = {"world": [b"map"] * 15, "eft": [b"fx"] * 4}

        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            data = MiniGame()
            writer = Writer(data, root / "first")
            sprite = Sprite(Image.new("RGBA", (4, 4), "white"), -1, -1, 4)
            writer.add("world", 14, sprite, folder="inventory")
            for i in range(4):
                writer.add("eft", i, sprite, folder="eft")
            writer.clips = [dict(id=0, start=0, count=2), dict(id=2, start=2, count=1)]
            writer.finish("test")
            merge([Pack(writer.output)], root / "merged", "test")
            art = Pack(root / "merged")
            self.assertEqual(art.check(data)["mismatches"], [])
            self.assertIn("item/1.webp", art.files)
            self.assertNotIn("item/index.txt", art.files)
            self.assertEqual([art.entries["eft", i]["image"] for i in range(4)],
                             ["eft/eft000/0.webp", "eft/eft000/1.webp", "eft/eft002/0.webp", "eft/unassigned/3.webp"])
            art.export(root / "kit.zip")
            with ZipFile(root / "kit.zip") as z:
                self.assertFalse(any("unassigned" in n for n in z.namelist()))
                self.assertEqual(json.loads(z.read("resource/pack.json"))["banks"]["eft"], 3)
                self.assertEqual(len(json.loads(z.read("resource/eft/index.json"))["sprites"]), 3)
                self.assertIn("resource/eft/eft002/0.webp", z.namelist())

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
                self.assertEqual(set(z.namelist()), {"resource/"+p for p in pack.files} | {"KYS-Dragon-HD.md"})
                self.assertEqual(z.read("resource/mmap/index.txt"), b"0: 8, 16\n")
                self.assertIn("resource/mmap/0.webp", z.namelist())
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
        # The world renderer creates an SDL surface for a 1脳1 record.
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
