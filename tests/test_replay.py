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
