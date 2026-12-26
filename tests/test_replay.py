"""Exercise the real CLI and stdio server against a supplied Dragon data directory."""
from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BIN = Path(os.getenv("KYS_BIN", ROOT / "build/Release")).resolve()
GAME = Path(os.getenv("KYS_GAME", ROOT / "work/game")).resolve()
EXE = ".exe" if os.name == "nt" else ""


def lines(values):
    return "".join(json.dumps(item, ensure_ascii=False) + "\n" for item in values)


@unittest.skipUnless((GAME / "save/allsin.grp").is_file() and (BIN / ("kys_cli" + EXE)).is_file(),
                     "Set KYS_BIN and KYS_GAME for native Dragon integration tests")
class ReplayTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.record = self.root / "test.replay.jsonl"
        self.actions = [json.loads(line) for line in (ROOT / "examples/qingcheng.jsonl").read_text().splitlines()]

    def invoke(self, *args, commands=(), mcp=False, expected=0):
        exe = BIN / (("kys_mcp" if mcp else "kys_cli") + EXE)
        result = subprocess.run([str(exe), "--mod", str(GAME), "--save-dir", str(self.root / "slots"),
                                 *map(str, args)], input=lines(commands), text=True, encoding="utf-8",
                                capture_output=True, timeout=45)
        self.assertEqual(result.returncode, expected, result.stderr or result.stdout[-600:])
        return [json.loads(line) for line in result.stdout.splitlines()], result.stderr

    def verify(self, count):
        out, _ = self.invoke("--verify", self.record)
        self.assertEqual(out, [{"verified": True, "steps": count}])

    def test_play_and_verify_training_and_tamper(self):
        out, _ = self.invoke("--record", self.record, "--run", ROOT / "examples/qingcheng.jsonl")
        self.assertEqual(len(out), 16)
        self.assertEqual(out[2]["state"]["xy"], [31, 9])
        self.assertEqual(out[2]["state"]["scene"], 70)
        self.assertTrue(out[6]["action_result"]["reached"])
        self.assertEqual(out[10]["state"]["pending"]["kind"], "battle_turn")
        self.assertEqual(out[-1]["state"]["where"], 1)
        self.assertEqual(out[-1]["state"]["scene"], 36)
        self.assertEqual(out[-1]["state"]["rng_state"], 1243480149)
        self.assertEqual(out[-1]["state"]["party"][0]["book_exp"], 4)
        self.verify(16)
        original = self.record.read_bytes()
        self.invoke("--record", self.record, expected=1)
        self.assertEqual(original, self.record.read_bytes())
        records = [json.loads(s) for s in original.splitlines()]
        for mutation in ("truncated", "data", "action", "extra", "rng", "clock", "state"):
            altered = json.loads(json.dumps(records))
            if mutation == "truncated":
                altered.pop()
            elif mutation == "extra":
                altered.append({})
            elif mutation == "action":
                altered[3]["arguments"]["index"] = 0
            elif mutation == "clock":
                altered[2]["samples"]["ticks"].append(12)
            elif mutation == "data":
                altered[0]["data"] = "different"
            else:
                altered[7][mutation] = 0
            self.record.write_text(lines(altered), encoding="utf-8")
            _, error = self.invoke("--verify", self.record, expected=1)
            self.assertTrue(error.strip(), mutation)

    def test_mcp_and_cli_replay_the_same_unseeded_session(self):
        commands = [{"tool": "new_game", "arguments": {}}, *self.actions[1:5]]
        rpc = [{"jsonrpc": "2.0", "id": i, "method": "tools/call",
                "params": {"name": step["tool"], "arguments": step["arguments"]}}
               for i, step in enumerate(commands)]
        out, _ = self.invoke("--record", self.record, mcp=True, commands=rpc)
        self.assertTrue(all(not v["result"]["isError"] for v in out))
        self.assertLess(len(out[0]["result"]["content"][0]["text"]), 20000)
        self.verify(len(rpc))

    def test_main_map_walk_and_sail(self):
        out, _ = self.invoke("--record", self.record, "--run", ROOT / "examples/world.jsonl")
        self.assertEqual(len(out), 80)
        for step in out[6:]:
            action = step["action_result"]
            self.assertEqual(action["outcome"]["status"], "completed")
            self.assertEqual(step["state"]["where"], 0)
            self.assertFalse(step["state"]["debug_enabled"])
            self.assertTrue(action.get("reached", action.get("moved") == 1))
        for step, xy, ship in ((9, [215, 45], 0), (19, [337, 224], 0), (24, [228, 33], 0),
                               (50, [244, 386], 0), (51, [244, 387], 1), (57, [278, 51], 0),
                               (80, [333, 88], 0)):
            state = out[step - 1]["state"]
            self.assertEqual(state["world_xy"], xy)
            self.assertEqual(state["in_ship"], ship)
        self.verify(len(out))

    def test_native_capture_matches_replay(self):
        if not (BIN / ("kys-dragon" + EXE)).is_file():
            self.skipTest("The headless CLI has no renderer")
        first, second = self.root / "recorded", self.root / "verified"
        opts = ["--steps", "3,6,11", "--size", "640x360", "--motion"]
        self.invoke("--record", self.record, "--capture", first, *opts, commands=self.actions)
        result, _ = self.invoke("--verify", self.record, "--capture", second, *opts)
        self.assertEqual(result, [{"verified": True, "steps": len(self.actions)}])
        frames = [json.loads(line) for line in (first / "frames.jsonl").read_text().splitlines()]
        self.assertEqual([f["location"] for f in frames if "-" not in f["file"]], [1, 0, 2])
        world = next(f for f in frames if f["location"] == 0)
        self.assertEqual(world["world"], {"x": 235, "y": 358, "player": 2508})
        self.assertTrue(all("world" not in f for f in frames if f["location"] != 0))
        self.assertTrue(any("-eft24-" in f["file"] for f in frames))
        self.assertTrue(any("-fight-" in f["file"] for f in frames))
        self.assertEqual({p.name for p in first.iterdir()}, {p.name for p in second.iterdir()})
        for file in first.iterdir():
            raw = file.read_bytes()
            self.assertEqual(raw, (second / file.name).read_bytes(), file.name)
            if file.suffix == ".png":
                self.assertEqual(raw[:8], b"\x89PNG\r\n\x1a\n")
                self.assertEqual(int.from_bytes(raw[16:20], "big"), 640)
                self.assertEqual(int.from_bytes(raw[20:24], "big"), 360)
        self.invoke("--capture", first, expected=1)
        self.invoke("--capture", self.root / "bad", "--size", "0x720", expected=1)
        self.invoke("--capture", self.root / "unreached", "--steps", "4", commands=self.actions[:3], expected=1)

    def test_checkpoint_rng_and_isolated_writes(self):
        commands = [*self.actions[:3],
                    {"tool": "checkpoint", "arguments": {"action": "save", "slot": 2}},
                    {"tool": "face", "arguments": {"direction": 1}},
                    {"tool": "checkpoint", "arguments": {"action": "load", "slot": 2}}]
        self.invoke("--record", self.record, commands=commands)
        paths = list((self.root / "slots").glob("*2.grp"))
        self.assertEqual(len(paths), 3)
        for path in paths:
            path.write_bytes(b"player data must survive")
        self.verify(len(commands))
        self.assertTrue(all(p.read_bytes() == b"player data must survive" for p in paths))

    def test_api_validation_and_debug_opt_in(self):
        self.invoke(commands=[{"tool": "state", "arguments": {"unexpected": 1}}], expected=1)
        self.invoke(commands=[*self.actions[:3], {"tool": "debug", "arguments": {"script": 0}}], expected=2)
        self.invoke(commands=[*self.actions[:3], {"tool": "use_item",
                    "arguments": {"item": 134, "recipient": 0, "replace_existing": False}}], expected=2)


if __name__ == "__main__":
    unittest.main()
