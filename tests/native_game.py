"""Run native game commands with an isolated directory for every test."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BIN = Path(os.getenv("KYS_BIN", ROOT / "build/Release")).resolve()
GAME = Path(os.getenv("KYS_GAME", ROOT / "game-data")).resolve()
EXE = ".exe" if os.name == "nt" else ""


def lines(values):
    return "".join(json.dumps(item, ensure_ascii=False) + "\n" for item in values)


def rpc_calls(commands):
    for i, command in enumerate(commands):
        yield {"jsonrpc": "2.0", "id": i, "method": "tools/call",
               "params": {"name": command["tool"], "arguments": command["arguments"]}}


class NativeGameTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.slots = self.root / "slots"

    def invoke(self, *args, commands=(), mcp=False, expected=0, mod=GAME, timeout=45):
        exe = BIN / (("kys_mcp" if mcp else "kys_cli") + EXE)
        result = subprocess.run([exe, "--mod", mod, "--save-dir", self.slots, *map(str, args)],
                                input=lines(rpc_calls(commands) if mcp else commands),
                                text=True, encoding="utf-8", capture_output=True, timeout=timeout)
        self.assertEqual(result.returncode, expected, result.stderr or result.stdout[-600:])
        return [json.loads(line) for line in result.stdout.splitlines()], result.stderr
