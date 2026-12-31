"""Exercise the repair on real Dragon data when present, with isolated writes."""
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from tools import dragon_moves as moves

ROOT = Path(os.getenv("KYS_GAME", Path(__file__).resolve().parents[1] / "game-data")).resolve()


@unittest.skipUnless((ROOT / "save/ranger.grp").is_file(), "Local Dragon data required")
class MoveRepairTests(unittest.TestCase):
    def test_upgrading_the_moves_only_edition_only_touches_crocodiles(self):
        corrected = moves.plan(ROOT, (ROOT/"save/ranger.grp").read_bytes())[0]
        previous = bytearray(corrected)
        for i in moves.CROCODILES:
            off = moves.LAYOUT[0]+moves.ROLE.size*i
            fields = moves.ROLE.unpack_from(corrected, off)
            self.assertEqual((fields[1], fields[25:30], fields[63]), (214, (0,0,0,0,9), 75))
            moves.HEAD.pack_into(previous, off+2, 216)
            moves.HEAD.pack_into(previous, off+58, 11)
        restored, _, changes = moves.plan(ROOT, bytes(previous))
        self.assertEqual(restored, corrected)
        self.assertEqual([r["role"] for r in changes], list(range(311,320)))
        for r in changes:
            self.assertEqual((r["previousHead"],r["head"],r["pictures"]), (216,214,36))
        toad = moves.ROLE.unpack_from(corrected,moves.LAYOUT[0]+440*moves.ROLE.size)
        self.assertEqual((toad[1], toad[25:30]), (216,(0,0,0,0,11)))
        # A partially migrated copy and a swapped-in bank must both fail closed.
        wrong = bytearray(previous)
        moves.HEAD.pack_into(wrong, moves.LAYOUT[0]+311*moves.ROLE.size+2, 214)
        with self.assertRaises(ValueError):
            moves.plan(ROOT,wrong)
        banks = moves.read_banks(ROOT)
        with patch.object(moves,"read_banks",return_value={**banks,214:banks[216]}):
            with self.assertRaises(ValueError):
                moves.plan(ROOT,previous)

    def test_verified_edition_and_reversible_writes(self):
        banks = moves.read_banks(ROOT)
        raw = (ROOT/"save/ranger.grp").read_bytes()
        corrected, edition, changes = moves.plan(ROOT, raw)
        self.assertIn(edition, ("dos12", "clzr"))
        if moves.profile(raw) != moves.SOURCE_SHA:
            # A patched developer install can still exercise the forward pass
            # by pointing this test at its preserved original.
            backup = os.getenv("KYS_R_BACKUP")
            if backup and Path(backup).is_file():
                backup = Path(backup)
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
            upgrade = moves.profile(raw) != moves.SOURCE_SHA
            self.assertEqual(summary["roles"], 9 if upgrade else (129 if edition == "clzr" else 128))
            self.assertEqual(summary["heads"], 1 if upgrade else 50)
            self.assertEqual(path.read_bytes(), corrected)
            self.assertEqual(backup.read_bytes(), raw)
            self.assertEqual(moves.process(d, apply=backup)["roles"], 0)
            self.assertEqual(backup.read_bytes(), raw)
            allowed = {moves.LAYOUT[0]+r["role"]*182+byte
                       for r in json.loads(report.read_text("utf8"))["changes"] for byte in range(50,80)}
            allowed.update(moves.LAYOUT[0]+i*182+2 for i in range(311,320))
            for i in range(311,320):
                offset = moves.LAYOUT[0]+i*182
                self.assertEqual((raw[offset+2],corrected[offset+2]),(216,214))
                self.assertEqual(corrected[offset+58],9)
                self.assertEqual(raw[offset+4:offset+58],corrected[offset+4:offset+58])
                self.assertEqual(raw[offset+59:offset+182],corrected[offset+59:offset+182])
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
