"""Public fixtures for guarded role and dialogue portraits."""
from __future__ import annotations

from hashlib import sha256
import json
import os
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from zipfile import ZipFile
import zlib

try:
    import numpy
    import yaml
    from PIL import Image
except ImportError as exc:
    raise unittest.SkipTest("Install tools/hd/requirements.txt to test portraits") from exc

from tools.hd.legacy import GameData, Sprite, records
from tools.hd.numbered import archive_numbered, numbered
from tools.hd.pack import Pack, Writer, merge, write_json
from tools.hd.portrait_review import native_checks
from tools.hd.portraits import (assignments, bake_cells, dialogue, guards, read_roster,
                                register, speakers)
from tools.hd.standalone import Tiles

BAKER = Path(os.getenv("KYS_BIN", "build/Release"))/("kys_fighter_baker.exe" if os.name == "nt" else "kys_fighter_baker")


class Source:
    def raw(self, bank, head):
        return pack("<h", head)

    def crc(self, bank, head):
        return zlib.crc32(self.raw(bank, head))


class PortraitTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.data = Source()
        self.writer = Writer(self.data, self.root/"source")
        base = Sprite(Image.new("RGBA", (16, 16), "red"), 0, 4, 4)
        for head in (93, 201, 208):
            self.writer.add("head", head, base, folder="portraits")
        self.blue = Image.new("RGBA", (16, 16), "blue")
        for head, key in ((93, "ninja"), (208, "soldier"), (201, "jinlong-coach"), (201, "jinlong-579")):
            self.writer.portrait(head, key, self.blue)
        self.writer.finish("faces")
        self.pack = Pack(self.writer.output)

    def test_guarded_rows_and_original_fallback(self):
        rows = list(guards())
        self.assertEqual(len(rows), 87)
        self.assertEqual([r["id"] for r in rows if r["portrait"] == "ninja"], list(range(497, 516)))
        dest = self.root/"full"
        numbered(self.pack, dest, dragon=True, ids=[93])
        heads = Tiles(dest, "hdgrp")
        self.assertEqual(len(heads.roles), 19)
        self.assertFalse(heads.speakers)
        original = heads.portrait(93)
        packed = "加藤段??".encode("cp950").ljust(10, b"\0")
        self.assertEqual(heads.portrait(93, 502, packed).tobytes(), self.blue.tobytes())
        for role, name in ((93, packed), (501, packed), (502, packed.rstrip(b"\0")),
                           (502, packed[:-1]+b"x"), (502, None)):
            self.assertIs(heads.portrait(93, role, name), original)
        self.assertEqual(original.getpixel((0, 0)), (255, 0, 0, 255))
        (dest/"hdgrp/portraits/93-ninja.png").unlink()
        self.assertEqual(Tiles(dest, "hdgrp").portrait(93, 502, packed).tobytes(), original.tobytes())

    def test_speaker_metadata_and_independent_guard_checks(self):
        dest = self.root/"speakers"
        numbered(self.pack, dest, dragon=True)
        heads = Tiles(dest, "hdgrp")
        self.assertIn((332, 1232, 201), heads.speakers)
        self.assertNotIn((333, 1233, 201), heads.speakers)
        self.assertNotIn((878, 3426, 201), heads.speakers)
        raw = b"packed talk\0"
        for row in heads.speakers.values():
            row["crc32"] = zlib.crc32(raw)
        roles = {i:(r["head"], bytes.fromhex(r["packed"])) for i,r in heads.roles.items()}
        for head, script, talk in ((201, 331, 1231), (201, 332, 1232), (208, 232, 572)):
            self.assertEqual(heads.speaker(head, script, talk, raw, roles).tobytes(), self.blue.tobytes())
            for sid, tid, text in ((-1, talk, raw), (script, -1, raw), (script, talk, raw+b"\0")):
                self.assertIs(heads.speaker(head, sid, tid, text, roles), heads.portrait(head))
        self.assertIs(heads.speaker(201, 332, 1232, raw), heads.portrait(201))
        self.assertEqual(heads.speaker(201, 331, 1231, raw).tobytes(), self.blue.tobytes())
        roles[446] = (201, roles[446][1])
        self.assertIs(heads.speaker(208, 232, 572, raw, roles), heads.portrait(208))
        del roles[446]
        self.assertIs(heads.speaker(208, 232, 572, raw, roles), heads.portrait(208))

    def test_portable_and_native_exports(self):
        base = self.root/"base"
        self.pack.baseline(base)
        base_pack = Pack(base)
        self.assertFalse(any("portraits" in e for e in base_pack.entries.values()))
        self.assertEqual(len(base_pack.entries), 3)
        self.assertEqual(len(base_pack.files), 3)  # two JSON files and a shared red page
        merged = self.root/"merged"
        merge([self.pack], merged, "test")
        self.assertEqual(Pack(merged).entries, self.pack.entries)
        write_json(self.pack.root/"portrait-audit.json", {"private": True})
        self.pack.export(self.root/"native.zip")
        with ZipFile(self.root/"native.zip") as z:
            self.assertEqual(set(z.namelist()), {"hd/"+f for f in self.pack.files})
            self.assertNotIn("hd/portrait-audit.json", z.namelist())
        for dragon in (False, True):
            dest = self.root/str(dragon)
            numbered(self.pack, dest, dragon=dragon)
            write_json(dest/"hdgrp/registration.json", {"private": True})
            archive_numbered(dest, dest.with_suffix(".zip"))
            with ZipFile(dest.with_suffix(".zip")) as z:
                index = json.loads(z.read("hdgrp/index.json"))
                self.assertEqual("roles" in index, dragon)
                self.assertEqual("speakers" in index, dragon)
                self.assertIn("hdgrp/93.png", z.namelist())
                self.assertEqual("hdgrp/portraits/93-ninja.png" in z.namelist(), dragon)
                self.assertNotIn("hdgrp/registration.json", z.namelist())

    def test_reject_bad_registration_and_archive_paths(self):
        for key in ("ninja", "original", "Bad", "../file", "", "a"*49):
            with self.assertRaises(ValueError):
                self.writer.portrait(93, key, self.blue)
        with self.assertRaises(ValueError):
            self.writer.portrait(94, "other", self.blue)
        with self.assertRaises(ValueError):
            self.writer.portrait(93, "other", Image.new("RGBA", (16, 12)))
        dest = self.root/"numbered"
        numbered(self.pack, dest, dragon=True)
        file = dest/"hdgrp/index.json"
        index = json.loads(file.read_text())
        index["sprites"][0]["portraits"]["ninja"] = "../private.png"
        write_json(file, index)
        with self.assertRaisesRegex(ValueError, "numbered portrait path"):
            archive_numbered(dest, self.root/"bad.zip")
        file = self.writer.output/"head/index.json"
        index = json.loads(file.read_text())
        for variants in ({"ninja": "art/test/../../game.png"}, {"original": "art/test/test.png"}, [], {}):
            index["sprites"][0]["portraits"] = variants
            write_json(file, index)
            with self.assertRaises(ValueError):
                Pack(self.writer.output)

    def test_inherited_size_and_record_crc(self):
        self.assertFalse(self.pack.check(self.data)["mismatches"])
        with patch.object(self.data, "crc", return_value=0):
            self.assertEqual(self.pack.check(self.data)["mismatches"], [["head", i] for i in (93,201,208)])
        path = self.pack.root/self.pack.entries["head",93]["portraits"]["ninja"]
        Image.new("RGBA", (20, 16), "blue").save(path)
        with self.assertRaisesRegex(ValueError, "Wrong portrait size"):
            Pack(self.pack.root).check(self.data)

    def test_native_lookup_checks_alpha_edges_and_incomplete_pages(self):
        rgba = Image.new("RGBA", (240, 240), (255, 100, 0, 128))
        pack = SimpleNamespace(image=lambda name: rgba)
        rows = {"speakers": [dict(image="face.webp", talk=572)]}
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            native_checks(pack, rows, self.root)
        page = Image.new("RGB", (3200, 1800))
        page.paste((128, 50, 0), (40, 8, 280, 248))
        path = self.root/"0006-speakers-000.png"
        page.save(path)
        self.assertEqual(native_checks(pack, rows, self.root), {"speakers": 1})
        page.putpixel((279, 247), (128, 50, 1))
        page.save(path)
        with self.assertRaisesRegex(ValueError, "speakers 572"):
            native_checks(pack, rows, self.root)

    def test_dialogue_bounds_and_authoring_guards(self):
        # Skip number pairs in operands, a truncated instruction and a sentinel.
        data = SimpleNamespace(scripts=[pack("<8h", 2, 1, 99, 1, 3, 93, 0, -1), pack("<2h", 1, 3)])
        lines = set(dialogue(data))
        self.assertEqual(lines, {(0, 3, 93)})
        row = dict(id=0, head=93, packed="ab"*10, portrait="ninja")
        cue = dict(script=0, talk=3, head=93, crc32=zlib.crc32(b"x"), first=0, last=0, portrait="")
        with patch("tools.hd.portraits.guards", return_value=[row]), patch("tools.hd.portraits.speakers", return_value=[cue]):
            self.assertEqual(assignments([row.copy()], lines, [b"x"]*4), {"ninja":93})
            with self.assertRaisesRegex(ValueError, "Role changed"):
                assignments([dict(row, head=94)], lines, [b"x"]*4)
            with self.assertRaisesRegex(ValueError, "Changed dialogue"):
                assignments([row.copy()], lines, [b"y"]*4)
            with self.assertRaisesRegex(ValueError, "Changed dialogue"):
                assignments([row.copy()], set(), [b"x"]*4)

    @unittest.skipUnless(BAKER.is_file(), "Build the native atlas baker")
    def test_checked_atlas_filters_only_the_registered_cell(self):
        path = self.root/"example.png"
        sheet = Image.new("RGBA", (512, 256), "red")
        sheet.paste((0, 0, 255, 255), (256, 0, 512, 256))
        sheet.paste((0, 0, 0, 0), (256, 0, 512, 24))
        sheet.save(path)
        cells = {"140":[256,0,256,256]}
        sheet_meta = {"sha256":sha256(path.read_bytes()).hexdigest(), "cells":cells}
        metadata = {"donors":{}, "sheets":{"example":sheet_meta}}
        with self.assertRaisesRegex(ValueError, "assignments changed"):
            register(self.root, metadata, self.root, {93:92})
        jobs = register(self.root, metadata, self.root, {})
        self.assertEqual(jobs["249"], jobs["140"])
        for key, image in bake_cells(BAKER, jobs):
            self.assertEqual(image.size, (240,240))
            self.assertEqual(image.getpixel((0, 120)), (0, 0, 255, 255))
        cells["140"][0] += 1
        with self.assertRaises(ValueError):
            register(self.root, metadata, self.root, {})
        cells["140"][0] -= 1
        sheet_meta["sha256"] = "0"*64
        with self.assertRaises(ValueError):
            register(self.root, metadata, self.root, {})

    @unittest.skipUnless(os.getenv("KYS_GAME"), "Set KYS_GAME to audit the original Dragon archives")
    def test_installed_owners_and_speakers(self):
        data = GameData(Path(os.environ["KYS_GAME"]))
        roster = read_roster(data)
        talks = records(data.resource/"talk.idx", data.resource/"talk.grp")
        faces = assignments(roster, set(dialogue(data)), talks)
        self.assertEqual((len(roster), len(faces), len(list(speakers()))), (589, 27, 52))
        self.assertEqual({r.get("portrait", r["head"]) for r in roster[497:578]}, {"ninja",217,218,219})
        self.assertEqual([r["id"] for r in roster[497:516] if not r["battles"]], [502,506,507,515])
        self.assertNotIn("portrait", roster[93])
        self.assertEqual(roster[111]["portrait"], "you-ju")
        self.assertEqual(roster[111]["head"], roster[140]["head"])
        self.assertNotIn("portrait", roster[140])
