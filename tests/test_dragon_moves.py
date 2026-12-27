"""Exercise the repair on real Dragon data when present, with isolated writes."""
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from tools import dragon_moves as moves

ROOT = Path(os.getenv("KYS_GAME", "work/game"))


class MoveLayoutTests(unittest.TestCase):
    def test_separate_special_and_keep_existing_cues(self):
        before = (0, 14, 14, 0, 0, 0, 8, 12, 0, 0, 0, 6, 6, 0, 0)
        self.assertEqual(moves.change(53, before, {2, 4}, 8),
                         (0, 14, 14, 0, 17, 0, 8, 12, 0, 12, 0, 6, 6, 0, 0))

    def test_layout_follows_skill_type_and_final_frame_cue(self):
        before = (0, 8, 0, 0, 0, 0, 6, 0, 0, 0, 0, 5, 0, 0, 0)
        self.assertEqual(moves.change(124, before, {2}, 8),
                         (0, 0, 11, 0, 0, 0, 0, 6, 0, 0, 0, 0, 5, 0, 0))
        with self.assertRaises(ValueError):
            moves.change(124, before, {1, 2}, 8)
        before = (0, 0, 11, 0, 0)*3
        self.assertEqual(moves.change(128, before, {2}, 8), (0, 0, 9, 0, 0)*3)

    def test_different_supplied_banks_and_split_sequences(self):
        before = (0, 0, 0, 0, 16, 0, 0, 0, 0, 13, 0, 0, 0, 0, 5)
        for poses in (8, 11):
            self.assertEqual(moves.change(192, before, {2}, poses)[:5], (0, 0, poses, 0, 0))
        old = (0, 15, 0, 0, 0, 0, 10, 0, 0, 0, 0, 5, 0, 0, 0)
        self.assertEqual(moves.change(129, old, {1}, 8)[:5], (0, 15, 9, 0, 0))
        self.assertEqual(moves.change(118, old, {1}, 8)[:5], (10, 7, 0, 0, 0))

    @unittest.skipUnless((ROOT / "save/ranger.grp").is_file(), "Local Dragon data required")
    def test_verified_edition_and_reversible_writes(self):
        banks = moves.read_banks(ROOT)
        raw = (ROOT/"save/ranger.grp").read_bytes()
        corrected, edition, changes = moves.plan(ROOT, raw)
        self.assertIn(edition, ("dos12", "clzr"))
        if not changes:
            # A patched developer install can still exercise the forward pass
            # by pointing this test at its preserved original.
            backup = Path(os.getenv("KYS_R_BACKUP", "work/reviews/ranger-before-moves.grp"))
            if backup.is_file():
                raw = backup.read_bytes()
                self.assertEqual(moves.plan(ROOT, raw)[0], corrected)
        self.assertEqual(moves.plan(ROOT, corrected)[2], [])
        for pos in range(moves.LAYOUT[0], moves.LAYOUT[1], moves.ROLE.size):
            record = moves.ROLE.unpack_from(corrected, pos)
            if record[1] in moves.HEADS:
                counts = record[25:30]
                self.assertLessEqual(4*sum(counts), len(banks[record[1]][0])//4)
                for magic in record[63:73]:
                    if magic:
                        mode = corrected[moves.LAYOUT[3]+magic*136+24]
                        self.assertGreater(counts[mode], 0)
                self.assertTrue(all(0 <= s <= n for s,n in zip(record[35:40], counts) if n))
        wrong = bytearray(raw)
        wrong[moves.LAYOUT[0]+53*moves.ROLE.size+50] ^= 1
        with self.assertRaises(ValueError):
            moves.plan(ROOT, wrong)
        with patch.object(moves, "read_banks", return_value={**banks, 53: banks[39]}):
            with self.assertRaises(ValueError):
                moves.plan(ROOT, raw)
        if raw == corrected:
            return
        # An unrelated stat edit on an affected owner must survive the patch.
        edited = bytearray(raw)
        stat = moves.LAYOUT[0] + 53*moves.ROLE.size + 88
        edited[stat] ^= 1
        expected = bytearray(corrected)
        expected[stat] ^= 1
        self.assertEqual(moves.plan(ROOT, bytes(edited))[0], bytes(expected))
        with TemporaryDirectory() as tmp, patch.object(moves, "read_banks", return_value=banks):
            d = Path(tmp)
            (d/"save").mkdir()
            (d/"save/ranger.idx").write_bytes(moves.INDEX.pack(*moves.LAYOUT))
            (d/"save/r1.grp").write_bytes(b"player")
            path = d/"save/ranger.grp"
            path.write_bytes(raw)
            backup = d/"before.grp"
            report = d/"changes.json"
            summary = moves.process(d, apply=backup, report=report)
            self.assertEqual(summary["roles"], 129 if edition == "clzr" else 128)
            self.assertEqual(summary["heads"], 50)
            self.assertEqual(path.read_bytes(), corrected)
            self.assertEqual(backup.read_bytes(), raw)
            self.assertEqual(moves.process(d, apply=backup)["roles"], 0)
            self.assertEqual(backup.read_bytes(), raw)
            allowed = {moves.LAYOUT[0]+r["role"]*182+byte
                       for r in json.loads(report.read_text("utf8"))["changes"] for byte in range(50,80)}
            self.assertTrue(all(i in allowed or a == b for i,(a,b) in enumerate(zip(raw,corrected,strict=True))))
            path.write_bytes(corrected[:-1]+bytes([corrected[-1]^1]))
            with self.assertRaises(ValueError):
                moves.process(d, restore=backup)
            path.write_bytes(corrected)
            moves.process(d, restore=backup)
            self.assertEqual(path.read_bytes(), raw)
            self.assertEqual((d/"save/r1.grp").read_bytes(), b"player")
            with self.assertRaises(FileExistsError):
                moves.process(d, apply=backup)
            self.assertEqual(path.read_bytes(), raw)
