"""Opt-in maintenance checks for the one-time Dragon DOS 1.2 repair."""

from hashlib import sha256
from itertools import accumulate
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.fix_dragon_events import (CHECKED, CORRECTED, ORIGINAL, UnknownScripts, check_map,
                                     patched_events, patched_mingxia, patched_rescue, repair, signature)
from tools.fix_shaolin import patched_scripts

GAME = Path(os.getenv("KYS_GAME") or ROOT / "game-data").resolve()
AVAILABLE = (GAME / "kysmod.ini").is_file()


def records(index, data):
    ends = [0, *(n for (n,) in struct.iter_unpack("<I", index))]
    return [data[a:b] for a, b in zip(ends, ends[1:])]


def original_events(index, group):
    # Exercise installation and rollback even when the installed copy is fixed.
    # Reconstruct only known DOS 1.2 edits in memory and verify the original
    # fingerprint before using the result in the temporary game.
    scripts = records(index, group)
    if signature(scripts) != CORRECTED:
        return index, group
    for k, pc in ((219, 112), (285, 0), (393, 15), (518, 13), (589, 138),
                  (691, 551), (890, 576), (911, 591)):
        words = 9 if k == 285 else 14
        scripts[k] = scripts[k][:2 * pc] + scripts[k][2 * (pc + words):]
    # Original branch distances, Zhiguang's item action and Huo Du's old spot.
    for k, pc, value in ((393, 7, 81), (518, 12, 90), (589, 5, 264), (589, 124, 125),
                         (589, 129, 99), (584, 11, 303), (590, 97, 70),
                         (590, 103, 7040), (590, 104, 7040), (590, 105, 7040)):
        scripts[k] = scripts[k][:2 * pc] + struct.pack("<h", value) + scripts[k][2 * (pc + 1):]
    if signature(scripts) != ORIGINAL:
        raise AssertionError("Could not reconstruct the original DOS 1.2 events")
    ends = b"".join(struct.pack("<I", end) for end in accumulate(map(len, scripts)))
    return ends, b"".join(scripts)


@unittest.skipUnless(AVAILABLE, "Provide Dragon data with KYS_GAME")
class DragonEventTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        # Compare the same canonical destinations as repair(), including Windows short paths.
        self.root = Path(tmp.name).resolve()
        self.game = self.root / "game"
        for directory in ("resource", "save"):
            (self.game / directory).mkdir(parents=True)
        for name in ("save/allsin.grp", "save/alldef.grp"):
            shutil.copyfile(GAME / name, self.game / name)
        self.paths = [self.game / "resource" / name for name in ("kdef.idx", "kdef.grp")]
        self.installed = tuple((GAME / "resource" / p.name).read_bytes() for p in self.paths)
        self.original = original_events(*self.installed)
        for path, data in zip(self.paths, self.original):
            path.write_bytes(data)
        self.backup = self.root / "original"

    def test_cli_dry_run_never_installs_or_creates_a_backup(self):
        command = [sys.executable, "-B", ROOT / "tools/fix_dragon_events.py", self.game]
        for options, status in (([], 0), (["--dry-run"], 0), (["--dry-run", "--backup", self.backup], 2)):
            with self.subTest(options=options):
                result = subprocess.run([*command, *options], capture_output=True, text=True, timeout=10)
                self.assertEqual(result.returncode, status, result.stderr)
                if not status:
                    self.assertIn("needs correction", result.stdout)
                self.assertFalse(self.backup.exists())
                self.assertEqual(tuple(path.read_bytes() for path in self.paths), self.original)

    def test_record_offsets_and_installation(self):
        updated = patched_events(*self.original)
        self.assertEqual(updated, patched_events(*self.installed))
        self.assertEqual(patched_events(*updated), updated)
        before, after = records(*self.original), records(*updated)
        self.assertEqual(len(before), len(after))
        changed = {k for k in range(len(before)) if before[k] != after[k]}
        self.assertEqual(changed, {219, 285, 393, 518, 584, 589, 590, 691, 890, 911})
        for k in changed:
            self.assertEqual(len(after[k]) - len(before[k]), {285: 18, 584: 0, 590: 0}.get(k, 28))
        self.assertTrue(repair(self.game))
        self.assertEqual(tuple(p.read_bytes() for p in self.paths), self.original)
        with self.assertRaises(ValueError):
            repair(self.game, self.game / "backup")
        with self.assertRaises(FileExistsError):
            repair(self.game, self.root)
        self.assertTrue(repair(self.game, self.backup))
        self.assertFalse(repair(self.game, self.backup))
        self.assertEqual(tuple(p.read_bytes() for p in self.paths), updated)
        self.assertEqual(tuple((self.backup / p.name).read_bytes() for p in self.paths), self.original)
        self.assertFalse(repair(self.game, self.root / "unused"))
        self.assertFalse((self.root / "unused").exists())

    def test_shaolin_and_event_repairs_in_either_order(self):
        index, group = self.original
        raw = bytearray(group)
        for k, pc in ((702, 35), (885, 271)):
            start, = struct.unpack_from("<I", index, 4 * (k - 1))
            item = start + 2 * (pc + 6)
            self.assertIn(struct.unpack_from("<h", raw, item)[0], (0, -2))
            struct.pack_into("<h", raw, item, 0)
        raw = bytes(raw)
        shaolin = patched_scripts(index, raw)
        self.assertNotEqual(shaolin, raw)
        first = patched_events(index, shaolin)
        shifted, events = patched_events(index, raw)
        self.assertNotEqual(shifted, index)
        both = patched_scripts(shifted, events)
        self.assertNotEqual(both, events)
        self.assertEqual(first, (shifted, both))
        self.assertEqual(patched_scripts(*first), both)
        self.assertEqual(patched_events(*first), first)

    def test_mingxia_only_changes_the_object_layer_of_field_26(self):
        index = (GAME / "resource/warfld.idx").read_bytes()
        original = (GAME / "resource/warfld.grp").read_bytes()
        start, end = struct.unpack_from("<II", index, 25 * 4)
        fixed = patched_mingxia(index, original)
        self.assertEqual(fixed[:start + 8192], original[:start + 8192])
        self.assertEqual(fixed[end:], original[end:])
        self.assertEqual(patched_mingxia(index, fixed), fixed)
        cells = struct.unpack_from("<4096h", fixed, start + 8192)
        self.assertEqual(cells[16 * 64 + 25:16 * 64 + 28], (0, 0, 0))
        self.assertEqual(cells[38 * 64 + 24:38 * 64 + 26], (0, 1487 * 2))
        # Reinstate the one blank object to reconstruct KYS-CPP's game-dragon field.
        stock = bytearray(fixed)
        struct.pack_into("<h", stock, start + 8192 + 2 * (38 * 64 + 24), 2373 * 2)
        self.assertEqual(sha256(stock[start:end]).hexdigest(),
                         "26ca3690d167b5bed77f1470a8464f5655449f6bcf17bc836b2caa2a47e931d5")
        resource = self.game / "resource"
        (resource / "warfld.idx").write_bytes(index)
        (resource / "warfld.grp").write_bytes(stock)
        self.assertTrue(repair(self.game, self.backup))
        self.assertEqual((self.backup / "warfld.grp").read_bytes(), stock)
        self.assertEqual((resource / "warfld.grp").read_bytes(), fixed)
        self.assertFalse(repair(self.game))
        stock[start + 8192] ^= 2
        self.assertEqual(patched_mingxia(index, bytes(stock)), stock)

    def test_reject_unknown_maps_scripts_and_offsets(self):
        idx, grp = self.original
        for bad in (idx[:-1], idx[:-4], b"\xff" * 4 + idx[4:]):
            with self.assertRaises(UnknownScripts):
                patched_events(bad, grp)
        for k in CHECKED:
            edited = bytearray(grp)
            edited[struct.unpack_from("<I", idx, 4 * (k - 1))[0]] ^= 1
            with self.subTest(script=k), self.assertRaises(UnknownScripts):
                patched_events(idx, bytes(edited))
        check_map(self.game)
        with (self.game / "save/alldef.grp").open("r+b") as data:
            data.seek(22 * (104 * 200 + 86))
            data.write(b"\x01")
        with self.assertRaises(UnknownScripts):
            repair(self.game, self.backup)
        self.assertFalse(self.backup.exists())
        self.assertEqual(tuple(p.read_bytes() for p in self.paths), self.original)

    def test_index_failure_restores_group(self):
        self.assertTrue(repair(self.game))
        replace = Path.replace

        def fail_index(path, dest):
            if dest == self.paths[0]:
                raise PermissionError("locked index")
            return replace(path, dest)

        with patch.object(Path, "replace", fail_index), self.assertRaises(PermissionError):
            repair(self.game, self.backup)
        self.assertEqual(tuple(p.read_bytes() for p in self.paths), self.original)

    def test_rescue_and_rollback_of_all_files(self):
        for name in ("ranger.grp", "ranger.idx"):
            shutil.copyfile(GAME / "save" / name, self.game / "save" / name)
        slot = self.game / "save/d1.grp"
        slot.write_bytes(b"player")
        war = self.game / "resource/war.sta"
        offset = 210 * 186 + 2 * (33 + 3)
        original = bytearray((GAME / "resource/war.sta").read_bytes())
        struct.pack_into("<h", original, offset, 236)
        war.write_bytes(original)
        after = patched_rescue(self.game, bytes(original))
        self.assertEqual(after, original[:offset] + struct.pack("<h", 237) + original[offset+2:])
        self.assertEqual(after, patched_rescue(self.game, after))
        replace = Path.replace

        def fail_war(path, dest):
            if dest == war:
                raise PermissionError("locked battle data")
            return replace(path, dest)

        with patch.object(Path, "replace", fail_war), self.assertRaises(PermissionError):
            repair(self.game, self.backup)
        self.assertEqual(tuple(p.read_bytes() for p in self.paths), self.original)
        self.assertEqual(war.read_bytes(), original)
        self.assertEqual((self.backup / war.name).read_bytes(), original)
        self.assertTrue(repair(self.game, self.root / "second"))
        self.assertFalse(repair(self.game))
        self.assertEqual(war.read_bytes(), after)
        self.assertEqual(slot.read_bytes(), b"player")
        original[offset] = 238
        with self.assertRaises(UnknownScripts):
            patched_rescue(self.game, bytes(original))
        (self.game / "save/ranger.grp").write_bytes(b"invalid")
        with self.assertRaises(UnknownScripts):
            patched_rescue(self.game, (self.backup / war.name).read_bytes())


if __name__ == "__main__":
    unittest.main()
