"""Opt-in checks for the Shaolin repair and staging tools, using synthetic records."""

import struct
import tempfile
import unittest
from pathlib import Path

from tools.fix_shaolin import UnknownScripts, patched_scripts, repair
from tools.stage_game import BASELINE, stage


def sample_data():
    # Only the five event writes are needed. No distributed game files.
    scripts = bytearray()
    index = bytearray()
    starts = {}
    writes = {
        301: (907, -2, 12, -2, 0, -2, 303, 0),
        303: (44, -2, -2, -2, -2, -2, 0, 0),
        702: (35, -2, -2, 1, 0, 886, 0, 0),
        884: (150, 28, 12, 1, 0, 885, -2, 0),
        885: (271, -2, 12, 1, 0, 886, 0, 0),
    }
    for number in range(886):
        if number in writes:
            pc, *args = writes[number]
            scripts.extend(bytes(pc * 2))
            starts[number] = len(scripts)
            scripts.extend(struct.pack("<14h", 3, *args, *([-2] * 6)))
        scripts.extend(b"\xff\xff")
        index.extend(struct.pack("<I", len(scripts)))
    return bytes(index), bytes(scripts), starts


class ShaolinTests(unittest.TestCase):
    def setUp(self):
        self.index, self.original, self.starts = sample_data()
        expected = bytearray(self.original)
        for number in (702, 885):
            struct.pack_into("<h", expected, self.starts[number] + 12, -2)
        self.expected = bytes(expected)
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.game = self.root / "game"
        self.path = self.game / "resource/kdef.grp"
        self.slot = self.game / "save/d1.grp"
        self.backup = self.root / "before.grp"
        for name in ("resource", "save", "list"):
            (self.game / name).mkdir(parents=True)
        for name in BASELINE:
            (self.game / "save" / name).write_bytes(b"baseline")
        (self.game / "kysmod.ini").write_bytes(b"ini")
        (self.game / "list/effect.bin").write_bytes(b"effects")
        self.slot.write_bytes(b"player slot")
        self.path.write_bytes(self.original)
        self.path.with_suffix(".idx").write_bytes(self.index)

    def test_exact_changes_and_partial_install(self):
        self.assertEqual(patched_scripts(self.index, self.original), self.expected)
        self.assertEqual(patched_scripts(self.index, self.expected), self.expected)
        for number in (702, 885):
            partial = bytearray(self.original)
            struct.pack_into("<h", partial, self.starts[number] + 12, -2)
            self.assertEqual(patched_scripts(self.index, bytes(partial)), self.expected)

    def test_unknown_instructions_or_bad_offsets_rejected(self):
        for number, offset in self.starts.items():
            altered = bytearray(self.original)
            altered[offset + 12] ^= 1
            with self.subTest(script=number), self.assertRaises(UnknownScripts):
                patched_scripts(self.index, bytes(altered))
        for index, data in ((self.index[:-4], self.original), (self.index, self.original[:-12]),
                            (self.index[:-4] + b"\xff" * 4, self.original)):
            with self.assertRaises(UnknownScripts):
                patched_scripts(index, data)

    def test_check_backup_and_repeated_application(self):
        self.assertTrue(repair(self.game))
        self.assertEqual(self.path.read_bytes(), self.original)
        self.assertTrue(repair(self.game, self.backup))
        self.assertFalse(repair(self.game, self.backup))
        self.assertEqual(self.backup.read_bytes(), self.original)
        self.assertEqual(self.path.read_bytes(), self.expected)
        self.assertEqual(self.path.with_suffix(".idx").read_bytes(), self.index)
        self.assertEqual(self.slot.read_bytes(), b"player slot")

    def test_refuse_unsafe_backups_and_unrecognized_data(self):
        with self.assertRaises(ValueError):
            repair(self.game, self.game / "backup.grp")
        self.backup.write_bytes(b"other backup")
        with self.assertRaises(FileExistsError):
            repair(self.game, self.backup)
        self.assertEqual(self.backup.read_bytes(), b"other backup")
        self.assertEqual(self.path.read_bytes(), self.original)
        self.path.write_bytes(b"unknown")
        with self.assertRaises(UnknownScripts):
            repair(self.game, self.root / "unused.grp")
        self.assertFalse((self.root / "unused.grp").exists())
        self.assertEqual(self.path.read_bytes(), b"unknown")

    def test_only_new_recognized_copies_are_changed(self):
        for i, (source, expected) in enumerate(((self.original, self.expected),
                                               (self.expected, self.expected),
                                               (b"another version", b"another version"))):
            self.path.write_bytes(source)
            destination = self.root / str(i)
            stage(self.game, destination)
            self.assertEqual((destination / "resource/kdef.grp").read_bytes(), expected)
            self.assertEqual(self.path.read_bytes(), source)
            self.assertFalse((destination / "save/d1.grp").exists())
            self.assertEqual(self.slot.read_bytes(), b"player slot")
            with self.assertRaises(ValueError):
                stage(self.game, destination)
