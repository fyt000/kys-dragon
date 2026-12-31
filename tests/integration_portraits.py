"""Audit the portrait assignments in a local Dragon installation."""
import unittest

if __package__:
    from .native_game import GAME
else:
    from native_game import GAME

try:
    from tools.hd.legacy import GameData, records
    from tools.hd.portraits import assignments, dialogue, read_roster, speakers
except ImportError as exc:
    raise unittest.SkipTest("Install tools/hd/requirements.txt to test portraits") from exc


@unittest.skipUnless((GAME / "kysmod.ini").is_file(), "Local Dragon data required")
class PortraitArchiveTests(unittest.TestCase):
    def test_installed_owners_and_speakers(self):
        data = GameData(GAME)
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
