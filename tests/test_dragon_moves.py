"""Check move layouts with synthetic frame counts."""
import unittest

from tools import dragon_moves as moves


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

    def test_crocodile_and_toad_use_distinct_strips(self):
        old = (0, 0, 0, 0, 11, 0, 0, 0, 0, 7, 0, 0, 0, 0, 5)
        self.assertEqual(moves.change(214, old, {4}, 8), old[:4]+(9,)+old[5:])
        self.assertEqual(moves.change(216, old, {4}, 8), old)
