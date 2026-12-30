"""Check staged DOS 1.2 event data without distributing it or writing to player slots."""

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

from tools.fix_dragon_events import CHECKED, UnknownScripts, check_map, patched_events, patched_rescue, repair
from tools.stage_game import stage

GAME = Path(os.getenv("KYS_GAME", ROOT / "work/game")).resolve()
AVAILABLE = (GAME / "kysmod.ini").is_file()


def records(index, data):
    ends = [0, *(n for (n,) in struct.iter_unpack("<I", index))]
    return [data[a:b] for a, b in zip(ends, ends[1:])]


@unittest.skipUnless(AVAILABLE, "Provide Dragon data with KYS_GAME")
class DragonEventTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.game = self.root / "game"
        for name in ("resource/kdef.idx", "resource/kdef.grp", "save/allsin.grp", "save/alldef.grp"):
            dest = self.game / name
            dest.parent.mkdir(exist_ok=True, parents=True)
            shutil.copyfile(GAME / name, dest)
        self.paths = [self.game / "resource" / name for name in ("kdef.idx", "kdef.grp")]
        self.original = tuple(p.read_bytes() for p in self.paths)
        self.backup = self.root / "original"

    def test_record_offsets_and_installation(self):
        updated = patched_events(*self.original)
        self.assertEqual(patched_events(*updated), updated)
        before, after = records(*self.original), records(*updated)
        self.assertEqual(len(before), len(after))
        changed = {k for k in range(len(before)) if before[k] != after[k]}
        if not changed:
            self.assertFalse(repair(self.game, self.backup))
            self.assertFalse(self.backup.exists())
            return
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
        if not repair(self.game):
            self.skipTest("Already corrected data")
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
    if len(sys.argv) == 1:
        unittest.main()
    if not AVAILABLE:
        sys.exit(77)
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
        staged = Path(tmp) / "game"
        stage(GAME, staged)
        if repair(staged):
            raise RuntimeError("Staged scripts still need correction")
        sys.exit(subprocess.run([sys.argv[1], str(staged)], cwd=tmp).returncode)
