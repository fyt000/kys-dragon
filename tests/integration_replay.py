"""Opt-in checks for the real CLI and stdio server with a local Dragon installation."""
from __future__ import annotations

from enum import IntEnum
import gzip
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import unittest
from unittest.mock import patch

if __package__:
    from .native_game import BIN, EXE, GAME, ROOT, NativeGameTest, lines
else:
    from native_game import BIN, EXE, GAME, ROOT, NativeGameTest, lines


class Location(IntEnum):
    WORLD = 0
    SCENE = 1
    BATTLE = 2
    TITLE = 3


TERRAIN_ROOT = GAME / ("resource" if (GAME / "resource/pack.json").is_file() else "hd")
INSTALLED = (json.loads((TERRAIN_ROOT / "pack.json").read_bytes())["banks"]
             if (TERRAIN_ROOT / "pack.json").is_file() else {})


def local_pack(name, manifest="pack.json"):
    output = ROOT / "output" / name
    default = output if (output / manifest).is_file() else GAME / name
    if ((name == "fighters" and any(b.startswith("fight/") for b in INSTALLED))
            or (name == "vfx" and "eft" in INSTALLED)):
        default = TERRAIN_ROOT
    return Path(os.getenv(f"KYS_{name.upper()}", default)).resolve()


BIOMES = local_pack("biomes", "biome.json")
FIGHTERS = local_pack("fighters")
VFX = local_pack("vfx")
RENDERER = (BIN / ("kys-dragon" + EXE)).is_file()
TERRAIN = RENDERER and bool(INSTALLED)
COMBAT = RENDERER and (FIGHTERS / "pack.json").is_file() and (VFX / "pack.json").is_file()
needs_renderer = unittest.skipUnless(RENDERER, "Desktop rendering required")
needs_biomes = unittest.skipUnless(TERRAIN and (BIOMES / "biome.json").is_file(), "Local HD terrain and biomes required")
needs_installed_biomes = unittest.skipUnless(
    TERRAIN and (GAME / "biomes/biome.json").is_file(), "Install Dragon terrain and biomes")


def example(name):
    return [json.loads(line) for line in (ROOT / "examples" / f"{name}.jsonl").read_bytes().splitlines()]


def first_step(actions, tool, **arguments):
    """Capture and journal steps are one-based, even when a tool repeats."""
    for step, action in enumerate(actions, start=1):
        if action["tool"] == tool and arguments.items() <= action["arguments"].items():
            return step
    raise AssertionError(f"Missing example command {tool} {arguments}")


def steps(*numbers):
    return ",".join(map(str, numbers))


def capture_frames(folder):
    return [json.loads(line) for line in (folder / "frames.jsonl").read_bytes().splitlines()]


@unittest.skipUnless((GAME / "save/allsin.grp").is_file() and (BIN / ("kys_cli" + EXE)).is_file(),
                     "Set KYS_BIN and KYS_GAME for native Dragon integration tests")
class ReplayTests(NativeGameTest):
    def setUp(self):
        super().setUp()
        self.record = self.root / "test.replay.jsonl"
        self.actions = example("qingcheng")
        # Capture the last frame before each transition into a new activity.
        self.home_step = first_step(self.actions, "interact") - 1
        self.world_step = first_step(self.actions, "travel") - 1
        self.battle_step = first_step(self.actions, "battle_action") - 1
        self.opening = self.actions[:self.home_step]
        self.map_steps = steps(self.home_step, self.world_step, self.battle_step)
        self.combat_steps = steps(self.battle_step, len(self.actions))

    def verify(self, count):
        out, _ = self.invoke("--verify", self.record)
        self.assertEqual(out, [{"verified": True, "steps": count}])

    def world_tour(self, folder, *options, mod=GAME):
        # Depart the village, then sample inland, coastal and overlapping landmarks.
        departure = self.world_step
        tour = self.actions[:departure] + [
            {"tool": "navigate", "arguments": {"x": x, "y": y}}
            for x, y in [(267, 220), (333, 225), (60, 58), (330, 83)]
        ]
        selected = list(range(departure, len(tour) + 1))
        self.invoke("--capture", folder, "--steps", steps(*selected), *options, commands=tour, mod=mod)
        frames = capture_frames(folder)
        self.assertEqual([frame["step"] for frame in frames], selected)
        self.assertTrue(all(frame["location"] == Location.WORLD for frame in frames))
        return {frame["step"]: folder / frame["file"] for frame in frames}

    def test_play_and_verify_training_and_tamper(self):
        out, _ = self.invoke("--record", self.record, "--run", ROOT / "examples/qingcheng.jsonl")
        self.assertEqual(len(out), len(self.actions))
        home = out[self.home_step - 1]["state"]
        self.assertEqual(home["xy"], [31, 9])
        self.assertEqual(home["scene"], 70)
        travel = first_step(self.actions, "travel", scene=36)
        self.assertTrue(out[travel - 1]["action_result"]["reached"])
        self.assertEqual(out[self.battle_step - 1]["state"]["pending"]["kind"], "battle_turn")
        self.assertEqual(out[-1]["state"]["where"], Location.SCENE)
        self.assertEqual(out[-1]["state"]["scene"], 36)
        self.assertEqual(out[-1]["state"]["rng_state"], 1243480149)
        self.assertEqual(out[-1]["state"]["party"][0]["book_exp"], 4)
        self.verify(len(self.actions))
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
                choose = first_step(self.actions, "choose", index=1)
                altered[choose]["arguments"]["index"] = 0
            elif mutation == "clock":
                altered[self.home_step]["samples"]["ticks"].append(12)
            elif mutation == "data":
                altered[0]["data"] = "different"
            else:
                altered[travel][mutation] = 0
            self.record.write_text(lines(altered), encoding="utf-8")
            _, error = self.invoke("--verify", self.record, expected=1)
            self.assertTrue(error.strip(), mutation)

    def test_mcp_and_cli_replay_the_same_unseeded_session(self):
        before_walk = first_step(self.actions, "navigate") - 1
        commands = [{"tool": "new_game", "arguments": {}}, *self.actions[1:before_walk]]
        out, _ = self.invoke("--record", self.record, mcp=True, commands=commands)
        self.assertTrue(all(not v["result"]["isError"] for v in out))
        self.assertLess(len(out[0]["result"]["content"][0]["text"]), 20000)
        self.verify(len(commands))

    def test_seed_override_and_recorded_loads(self):
        save = {"tool": "checkpoint", "arguments": {"action": "save", "slot": 1}}
        load = {"tool": "checkpoint", "arguments": {"action": "load", "slot": 1}}
        commands = [*self.opening, save, load, load]
        out, _ = self.invoke("--seed", 0, "--record", self.record, commands=commands)
        self.verify(len(commands))
        self.assertEqual([x["state"]["rng_state"] for x in out[-2:]], [0, 0])
        expected, _ = self.invoke(commands=[{"tool": "new_game", "arguments": {"seed": 0}}])
        self.assertEqual(out[0], expected[0])
        replies, _ = self.invoke("--seed", 0, commands=commands, mcp=True)
        self.assertEqual([json.loads(v["result"]["content"][0]["text"]) for v in replies], out)
        maximum, _ = self.invoke("--seed", 2**32 - 1, commands=[load])
        self.assertEqual(maximum[0]["state"]["rng_state"], 2**32 - 1)
        for bad in ("", "-1", "1x", "4294967296"):
            self.invoke("--seed", bad, expected=1)
        self.invoke("--seed", 1, "--seed", 2, expected=1)
        self.invoke("--seed", 1, "--verify", self.record, expected=1)

    def test_playthrough_artwork(self):
        from tools.playthrough import desktop_args, write_launcher
        game = self.root / "custom game"
        effects = self.root / "external effects"
        effects.mkdir()
        (effects / "pack.json").write_text("{}")
        with patch.dict(os.environ, KYS_VFX=str(effects)):
            args = desktop_args(game, BIN)
            self.assertNotIn("--hd", args)
            self.assertEqual(args[-2:], ["--vfx", effects.resolve()])
            write_launcher(self.root, game, BIN)
            launcher = (self.root / "play.cmd").read_text(encoding="utf-8")
            self.assertIn(f'--vfx "{effects.resolve()}"', launcher)
            self.assertIn('--save-dir "%~dp0save"', launcher)
            (game / "resource").mkdir(parents=True)
            base = game / "resource/pack.json"
            base.write_text('{"version":2,"banks":{"eft":1}}')
            self.assertNotIn("--vfx", desktop_args(game, BIN))
            base.write_text('{"version":2,"banks":{"world":1}}')
            self.assertIn("--vfx", desktop_args(game, BIN))
            (game / "vfx").mkdir(parents=True)
            (game / "vfx/pack.json").write_text("{}")
            self.assertNotIn("--vfx", desktop_args(game, BIN))

    def test_release_playthrough(self):
        from tools.playthrough import generate
        first, second = self.root / "first", self.root / "second"
        run = generate(GAME, BIN, first)
        self.assertEqual(run.state["where"], Location.TITLE)
        generate(GAME, BIN, second)
        self.assertEqual((first / "commands.jsonl").read_bytes(), (second / "commands.jsonl").read_bytes())
        names = {f"{prefix}{i}.grp" for prefix in "rsd" for i in range(1, 11)}
        ui = BIN / ("kys_ui_tests" + EXE)
        for group in ("save", "books/save", "ending/save"):
            for directory in (first, second):
                self.assertEqual({p.name for p in (directory / group).iterdir()}, names)
            for name in names:
                self.assertTrue((first / group / name).read_bytes() == (second / group / name).read_bytes(), name)
            if ui.is_file():
                subprocess.run([ui, "--playthrough", GAME, first / group], check=True, timeout=30)
        shutil.copytree(first / "ending/save", self.slots)
        out, _ = self.invoke("--seed", 9173, "--run", first / "ending/finish.jsonl")
        self.assertEqual(out[-1]["state"]["where"], Location.TITLE)
        self.assertTrue(any("谢谢大家" in m["text"] for m in out[-1]["messages"]))

    def test_main_map_walk_and_sail(self):
        commands = example("world")
        out, _ = self.invoke("--record", self.record, "--run", ROOT / "examples/world.jsonl")
        self.assertEqual(len(out), len(commands))
        # Keep independent terrain expectations at the original landmarks,
        # including the adjacent shore and water tiles where the ship changes.
        landmarks = {(215, 45): 0, (337, 224): 0, (228, 33): 0, (244, 386): 0,
                     (244, 387): 1, (278, 51): 0, (333, 88): 0}
        visited = set()
        offsets = [(-1, 0), (0, 1), (0, -1), (1, 0)]
        departure = first_step(commands, "navigate", x=215, y=43)
        for step, (command, row) in enumerate(zip(commands, out, strict=True), start=1):
            if step < departure:
                continue
            action, state, args = row["action_result"], row["state"], command["arguments"]
            with self.subTest(step=step, command=command):
                self.assertEqual(action["outcome"]["status"], "completed")
                self.assertEqual(state["where"], Location.WORLD)
                self.assertFalse(state["debug_enabled"])
                if command["tool"] == "navigate":
                    self.assertTrue(action["reached"])
                    x, y = args["x"], args["y"]
                elif command["tool"] == "step":
                    self.assertEqual(action["moved"], 1)
                    dx, dy = offsets[args["direction"]]
                    x, y = x + dx, y + dy
                self.assertEqual(state["world_xy"], [x, y])
                if (x, y) in landmarks:
                    visited.add((x, y))
                    self.assertEqual(state["in_ship"], landmarks[x, y])
        self.assertEqual(visited, set(landmarks))
        self.assertEqual(out[-1]["state"]["world_xy"], [333, 88])
        self.verify(len(out))

    def test_heilongtan_reveals_six_stepping_stones_and_resets_on_exit(self):
        crossing = [{"tool": "inspect_scene", "arguments": {"scene": 21, "x": 25, "y": y}}
                    for y in range(41, 47)]
        commands = [
            *self.opening,
            {"tool": "debug", "arguments": {"scene": 21, "x": 25, "y": 55}},
            {"tool": "interact", "arguments": {"slot": 1}},  # K440
            {"tool": "navigate", "arguments": {"x": 25, "y": 48}},
            *crossing,
            *({"tool": "interact", "arguments": {"slot": slot}}
              for slot in (8, 1, 6, 3, 7, 4, 9, 2)),  # K448 raises the stones
            *crossing,
            {"tool": "step", "arguments": {"direction": 2, "count": 4}},
            {"tool": "step", "arguments": {"direction": 2, "count": 4}},
            {"tool": "navigate", "arguments": {"x": 25, "y": 57}},
            *crossing,
        ]
        out, _ = self.invoke("--debug", commands=commands)
        tiles = [row["tile"] for row in out if "tile" in row]
        self.assertEqual([(t["layers"][0] // 2, t["keyboard_passable"]) for t in tiles],
                         [(662, False)] * 6 + [(495, True)] * 6 + [(662, False)] * 6)
        actions = [row for row in out if "action_result" in row]
        self.assertEqual([row["state"]["xy"] for row in actions[-3:-1]], [[25, 44], [25, 40]])
        self.assertEqual(actions[-1]["state"]["where"], Location.WORLD)

    @needs_renderer
    def test_timed_battle_presentation(self):
        folder = self.root / "playback"
        opts = ["--steps",self.combat_steps,"--size","320x180","--battle-playback"]
        self.invoke("--record", self.record, commands=self.actions)
        self.invoke("--verify", self.record, "--capture", folder, *opts)
        frames = capture_frames(folder)
        self.assertEqual({f["step"] for f in frames},{self.battle_step, len(self.actions)})
        self.assertEqual({f["effect"] for f in frames if "effect" in f},{24,30})
        self.assertTrue({"ready","caption","fight","eft","numbers","fade"} <= {f["kind"] for f in frames})
        self.assertEqual(frames[-1]["kind"],"fade")
        self.assertEqual(frames[-1]["location"], Location.SCENE)  # already left the battle in the simulation
        self.assertEqual(len({f["file"] for f in frames}),len(frames))
        t = 0
        for frame in frames:
            self.assertEqual(frame["timeMs"],t)
            self.assertGreater(frame["durationMs"],0)
            self.assertTrue((folder/frame["file"]).is_file())
            t += frame["durationMs"]
        attack = [f for f in frames if f["step"] == self.battle_step and f["kind"]=="fight"]
        self.assertEqual([f["picture"] for f in attack],list(range(11,22)))
        self.assertEqual([f["frame"] for f in attack if "attackSound" in f],[4])
        self.invoke("--capture", self.root/"empty-playback","--battle-playback",
                    "--steps",str(self.home_step),commands=self.opening,expected=1)
        self.invoke("--capture", self.root/"mixed-modes","--battle-playback","--motion",expected=1)
        self.invoke("--capture", self.root/"not-playback","--bmp",expected=1)
        fast = self.root/"bmp"
        self.invoke("--verify", self.record, "--capture", fast, *opts, "--bmp")
        for a, bmp in zip(frames, capture_frames(fast), strict=True):
            self.assertEqual(bmp, dict(a, file=a["file"].replace(".png", ".bmp")))
            with (fast/bmp["file"]).open("rb") as stream:
                self.assertEqual(stream.read(2), b"BM")

    @needs_renderer
    def test_dragon_shared_and_crossover_attacks(self):
        base, = struct.unpack_from("<i", (GAME/"save/ranger.idx").read_bytes())
        catalog = (GAME/"save/ranger.grp").read_bytes()
        # Start each real script with the hero acting first. Let the enemies
        # make their own choices. The in-battle actor index is not the R ID.
        cases = [
            # battle, scene, script, choices, rests, head, poses per facing, effect
            (128,104,997,2,1,93,10,30),
            (129,104,998,2,1,217,10,47),
            (130,104,999,2,1,219,10,45),
            (131,104,1000,2,1,218,5,8),
            (151,72,288,1,2,216,11,18),
        ]
        if struct.unpack_from("<5h",catalog,base+111*182+50)==(0,0,0,0,10):
            cases.append((192,54,566,0,2,140,10,29))
        if struct.unpack_from("<h",catalog,base+311*182+2)[0]==214:
            cases.extend([(89,77,1055,1,1,214,9,35),(90,77,1061,1,1,214,9,35)])
        for battle,scene,script,choices,rests,head,count,effect in cases:
            with self.subTest(battle=battle):
                journal = self.root/f"battle-{battle}.jsonl"
                folder = self.root/f"captures-{battle}"
                commands = [*self.opening,
                            dict(tool="debug",arguments=dict(scene=scene,script=script,field=44,value=950)),
                            *[dict(tool="choose",arguments=dict(index=1))]*choices,
                            *[dict(tool="battle_action",arguments=dict(action="rest"))]*rests]
                result,_ = self.invoke("--debug","--record",journal,commands=commands)
                start = result[-1-rests]["state"]["battle"]
                self.assertEqual(start["id"],battle)
                verified,_ = self.invoke("--debug","--verify",journal,"--classic","--capture",folder,
                                         "--battle-playback","--bmp","--steps",str(len(commands)),"--size","320x180")
                self.assertEqual(verified,[{"verified":True,"steps":len(commands)}])
                frames = capture_frames(folder)
                attack = [f for f in frames if f.get("head")==head and f["kind"]=="fight"]
                self.assertTrue(attack)
                first = attack[0]
                actor = start["actors"][first["actor"]]
                self.assertEqual(actor["team"],1)
                self.assertEqual(struct.unpack_from("<h",catalog,base+182*actor["role"]+2)[0],head)
                offset = first["facing"]*count
                self.assertEqual([f["picture"] for f in attack],list(range(offset,offset+count)))
                self.assertTrue(any(f.get("effect")==effect and f.get("actor")==first["actor"]
                                    and f["event"]==first["event"]+1 for f in frames))
                if head in (93, 140) and f"fight/{head}" in INSTALLED:
                    hd = self.root/f"numbered-{battle}"
                    self.invoke("--debug", "--verify", journal, "--capture", hd, "--battle-playback",
                                "--bmp", "--steps", str(len(commands)), "--size", "320x180")
                    poses = [f["picture"] for f in capture_frames(hd) if f.get("head")==head and f["kind"]=="fight"]
                    # The polearm follows four facings of the sword. The ninja starts at zero.
                    first_pose = offset + (40 if head == 140 else 0)
                    self.assertEqual(poses, list(range(first_pose, first_pose + count)))

    @needs_renderer
    def test_repaired_beiming_replay(self):
        base, = struct.unpack_from("<i", (GAME/"save/ranger.idx").read_bytes())
        role = base+53*182
        if struct.unpack_from("<5h", (GAME/"save/ranger.grp").read_bytes(),role+50) != (0,14,14,0,17):
            self.skipTest("Install the Dragon move repair for this optional encounter")
        result, _ = self.invoke("--debug", "--run", ROOT/"examples/beiming.jsonl", "--record", self.record)
        affected = result[-1]["effects"][0]["affected"]
        self.assertEqual(affected[0]["after"]["name"],"段譽")
        self.assertGreater(affected[0]["after"]["mp"][0],affected[0]["before"]["mp"][0])
        actions = example("beiming")
        attack = steps(first_step(actions, "battle_action", action="move"),
                       first_step(actions, "battle_action", action="attack"))
        cases = [("classic", ["--classic"], 112)]
        if "fight/53" in INSTALLED:
            # Restoring three sword frames in each direction moves slot 4 by twelve.
            cases.append(("numbered", [], 124))
        for name, flags, first in cases:
            with self.subTest(art=name):
                folder = self.root/name
                seen, _ = self.invoke("--debug", "--verify", self.record, *flags, "--capture", folder,
                                      "--battle-playback", "--steps", attack, "--size", "320x180")
                self.assertEqual(seen, [{"verified": True, "steps": len(actions)}])
                mine = [f for f in capture_frames(folder) if f.get("head")==53]
                self.assertEqual(mine[0]["kind"],"move")
                self.assertEqual([f["picture"] for f in mine if f["kind"]=="fight"],list(range(first,first+17)))
                self.assertEqual([f["effect"] for f in mine if f["kind"]=="eft"],[6]*17)
                self.assertEqual([frame["kind"] for frame in mine], ["move"] + ["fight"] * 17 + ["eft"] * 17)
                self.assertFalse(any("attackSound" in f for f in mine))

    @needs_renderer
    def test_native_capture_matches_replay(self):
        first, second = self.root / "recorded", self.root / "verified"
        opts = ["--steps", self.map_steps, "--size", "640x360", "--motion"]
        self.invoke("--record", self.record, "--capture", first, *opts, commands=self.actions)
        result, _ = self.invoke("--verify", self.record, "--capture", second, *opts)
        self.assertEqual(result, [{"verified": True, "steps": len(self.actions)}])
        frames = capture_frames(first)
        self.assertEqual([f["location"] for f in frames if "kind" not in f], [Location.SCENE, Location.WORLD, Location.BATTLE])
        world = next(f for f in frames if f["location"] == Location.WORLD)
        self.assertEqual(world["world"], {"x": 235, "y": 358, "player": 2508})
        self.assertTrue(all("world" not in f for f in frames if f["location"] != Location.WORLD))
        self.assertTrue(any(f.get("kind") == "eft" and f["effect"] == 24 for f in frames))
        self.assertTrue(any(f.get("kind") == "fight" and f["picture"] >= 0 for f in frames))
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
        self.invoke("--capture", self.root / "unreached", "--steps", str(self.home_step + 1), commands=self.opening, expected=1)

    @needs_biomes
    def test_environment_is_replayable_and_visual_only(self):
        route = ROOT/"examples/village.jsonl"
        folder = self.root/"native"
        verify = self.root/"verified"
        pond = first_step(example("village"), "navigate", x=25, y=26)
        common = ["--steps", str(pond), "--size", "1280x720", "--biomes", BIOMES,
                  "--weather", "rain", "--light", "night", "--at-ms", "1200",
                  "--ambient-frames", "3", "--interval-ms", "80"]
        plain, _ = self.invoke("--run", route)
        native, _ = self.invoke("--run", route, "--record", self.record, "--capture", folder, *common)
        self.assertEqual(plain, native)
        result, _ = self.invoke("--verify", self.record, "--capture", verify, *common)
        self.assertEqual(result, [{"verified": True, "steps": len(plain)}])
        for path in folder.iterdir():
            self.assertEqual(path.read_bytes(), (verify / path.name).read_bytes())
        frames = capture_frames(folder)
        self.assertEqual([f["environment"]["timeMs"] for f in frames], [1200, 1280, 1360])
        self.assertEqual({f["step"] for f in frames}, {pond})
        for frame in frames:
            self.assertEqual(frame["rng"], plain[frame["step"] - 1]["state"]["rng_state"])
        self.assertEqual(len({(folder/f["file"]).read_bytes() for f in frames}), 3)
        self.assertTrue(all(f["environment"]["weather"] == "rain" for f in frames))
        for flag in ("--no-reflections", "--no-details"):
            altered = self.root/flag[2:]
            self.invoke("--verify", self.record, "--capture", altered, *common, flag)
            first = capture_frames(altered)[0]
            self.assertEqual(first["step"], frames[0]["step"])
            self.assertNotEqual((folder / frames[0]["file"]).read_bytes(), (altered / first["file"]).read_bytes(), flag)

    @needs_biomes
    def test_world_backdrop_and_battle_isolation(self):
        with_kit, plain = self.root/"weather", self.root/"plain"
        opts = ["--steps", steps(self.world_step, self.battle_step), "--size", "1600x900"]
        baseline, _ = self.invoke("--capture", plain, *opts, "--no-biomes", "--at-ms", "333", commands=self.actions)
        weather, _ = self.invoke("--capture", with_kit, *opts, "--biomes", BIOMES, "--no-battle-biomes",
                                 "--ambient-frames", "2", "--interval-ms", "86400000",
                                 "--at-ms", "333", "--light", "cycle", commands=self.actions)
        self.assertEqual(baseline, weather)
        reference = capture_frames(plain)
        frames = capture_frames(with_kit)
        self.assertEqual([f["location"] for f in reference], [Location.WORLD, Location.BATTLE])
        self.assertEqual([f["location"] for f in frames], [Location.WORLD, Location.WORLD, Location.BATTLE, Location.BATTLE])
        world, battle = [(plain / frame["file"]).read_bytes() for frame in reference]
        lit, next_day, combat, next_battle = [(with_kit / frame["file"]).read_bytes() for frame in frames]
        self.assertNotEqual(world, lit)
        self.assertEqual(lit, next_day)
        self.assertEqual(battle, combat)
        self.assertEqual(combat, next_battle)
        self.assertNotIn("environment", frames[-1])
        for i,args in enumerate((["--classic", "--biomes", BIOMES], ["--no-biomes", "--light", "night"],
                                 ["--no-biomes", "--light", "cycle"], ["--classic", "--light", "cycle"],
                                 ["--weather", "sun"], ["--no-biomes", "--ambient-frames", "601"],
                                 ["--biomes", BIOMES, "--at-ms", "-1"])):
            self.invoke("--capture",self.root/f"bad-{i}",*args,commands=self.opening,expected=1)

    @needs_installed_biomes
    def test_world_zoom_keeps_simulation_and_non_world_frames(self):
        opts = ["--steps",self.map_steps,"--size","640x360","--at-ms","2300"]
        self.invoke("--record",self.record,commands=self.actions)
        frames = {}
        for label, size in [("auto",[640,360]), ("wide",[800,450]), ("standard",[640,360]), ("close",[512,288])]:
            folder = self.root/label
            flags = [] if label == "auto" else ["--world-view",label]
            result, _ = self.invoke("--verify",self.record,"--capture",folder,*opts,*flags)
            self.assertEqual(result,[{"verified":True,"steps":len(self.actions)}])
            rows = capture_frames(folder)
            self.assertEqual([r.get("worldView") for r in rows],[None,size,None])
            frames[label] = [(folder/r["file"]).read_bytes() for r in rows]
            self.assertEqual(frames[label][::2],frames["auto"][::2])
        self.assertEqual(frames["standard"],frames["auto"])
        self.assertEqual(len({f[1] for f in frames.values()}),3)
        self.invoke("--capture",self.root/"bad","--world-view","invalid",commands=self.opening,expected=1)

    @needs_installed_biomes
    def test_world_zoom_preserves_lit_terrain_at_equal_density(self):
        # Compare every terrain pixel without a screen-space horizon. Mist
        # and dust add a veil even in daylight, so fix the weather as well.
        self.compare_world_zoom("daylight", "--light", "day", "--weather", "clear")
        # Repeat the same tour with the normal light and regional weather.
        self.compare_world_zoom("horizon")

    @needs_renderer
    def test_packaged_world_matches_original_map_bank(self):
        # Compare the actual shipped WebP art on both sides. Switching only
        # the MMAP bank exposes lost placements that two compact replays miss.
        assets = ROOT / "web/dist/assets"
        if not (assets / "manifest.json").is_file():
            self.skipTest("Build the web release and native renderer first")
        manifest = json.loads((assets / "manifest.json").read_bytes())
        if manifest.get("spriteFormat") != "KHD1":
            self.skipTest("Requires a compact HD release")
        game = self.root / "packed"
        for name, entries in manifest["bundles"].items():
            self.assertEqual(Path(name).name, name)
            # A world-only tour needs no combat, portrait, or audio payloads.
            files = [(path, start, size) for path, start, size in entries
                     if path.startswith(("/game/kysmod.ini", "/game/resource/", "/game/save/",
                                         "/game/list/", "/game/hd/", "/game/biomes/", "/game/cc/"))
                     and not path.startswith(("/game/resource/fight/", "/game/resource/eft/",
                                             "/game/resource/battle/", "/game/resource/head/"))]
            if not files:
                continue
            raw = gzip.decompress((assets / name).read_bytes())
            for path, start, size in files:
                dest = (game / path.removeprefix("/game/")).resolve()
                self.assertTrue(dest.is_relative_to(game.resolve()))
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(raw[start:start+size])
        self.assertIn(b"KHD1", (game / "resource/mmap.grp").read_bytes())
        def render(label, *options):
            folder = self.root / label
            images = self.world_tour(folder, "--world-view", "wide", "--size", "1280x720", *options, mod=game)
            return {step: path.read_bytes() for step, path in images.items()}

        modes = {"plain": ("--no-biomes",)}
        if (game / "biomes/biome.json").exists():
            modes["lit"] = ("--at-ms", "1250", "--weather", "clear", "--light", "day")
        compact = {mode: render(mode, *opts) for mode, opts in modes.items()}
        for name in ("mmap.idx", "mmap.grp"):
            shutil.copyfile(GAME / "resource" / name, game / "resource" / name)
        root = game / ("resource" if (game / "resource/pack.json").is_file() else "hd")
        index = root / ("mmap" if (root / "mmap/index.json").is_file() else "world") / "index.json"
        data = json.loads(index.read_bytes())
        for row in data["sprites"]:
            row.pop("world", None)
        index.write_text(json.dumps(data), encoding="utf-8")
        for mode, opts in modes.items():
            for step, frame in render(mode + "-original", *opts).items():
                self.assertTrue(compact[mode][step] == frame, f"World placement changed at step {step} ({mode})")

    def compare_world_zoom(self, mode, *lighting):
        try:
            from PIL import Image, ImageChops
        except ImportError:
            self.skipTest("Install Pillow to compare native world pixels")
        # The same two samples per logical pixel make lighting, depth ties,
        # edge filters and weather comparable without resampling the image.
        for zoom,size in [("wide","1600x900"),("standard","1280x720"),("close","1024x576")]:
            folder=self.root/mode/zoom
            images = self.world_tour(folder, "--world-view", zoom, "--size", size, "--at-ms", "2300",
                                     "--benchmark-route", *lighting)
            if zoom == "wide":
                reference = images
                continue
            for step, path in images.items():
                with Image.open(reference[step]) as wide, Image.open(path) as frame:
                    x=(wide.width-frame.width)//2
                    y=(wide.height-frame.height)//2
                    center=wide.crop((x,y,x+frame.width,y+frame.height)).convert("RGB")
                    bounds=ImageChops.difference(center,frame.convert("RGB")).getbbox()
                    if mode == "daylight":
                        self.assertIsNone(bounds,(step,zoom))
                    else:
                        # Environment::paintHorizon follows the upper 31% of
                        # each viewport. The remaining map must match exactly.
                        self.assertIsNotNone(bounds,(step,zoom))
                        self.assertEqual(bounds[1],0,(step,zoom))
                        self.assertLessEqual(bounds[3],int(frame.height*.31),(step,zoom))

    @needs_installed_biomes
    def test_village_weather_survives_movement_and_forecast_boundaries(self):
        folder = self.root / "village"
        actions = example("village")
        home = first_step(actions, "navigate") - 1
        path, pond, exit_path = (first_step(actions, "navigate", x=x, y=y)
                                 for x, y in ((31, 15), (25, 26), (31, 39)))
        self.invoke("--run", ROOT / "examples/village.jsonl", "--capture", folder,
                    "--steps", steps(home, path, pond, exit_path), "--size", "640x360", "--at-ms", "239950",
                    "--ambient-frames", "3", "--interval-ms", "240000")
        rows = capture_frames(folder)
        self.assertEqual([r["environment"]["timeMs"] for r in rows], [239950, 479950, 719950] * 4)
        self.assertEqual({r["location"] for r in rows}, {Location.SCENE})
        self.assertEqual(len({r["environment"]["weather"] for r in rows}), 1)
        morning, later, _ = [folder / row["file"] for row in rows if row["step"] == pond]
        self.assertNotEqual(morning.read_bytes(), later.read_bytes())

    @needs_installed_biomes
    def test_installed_kit_covers_all_maps_and_defaults_to_the_replay_clock(self):
        opts = ["--steps",self.map_steps,"--size","640x360"]
        for tag,flags in (("auto",[]),("explicit",["--biomes",GAME/"biomes","--battle-biomes","--light","cycle","--at-ms","0"]),
                          ("plain",["--no-biomes"]),("classic",["--classic"])):
            folder = self.root/tag
            self.invoke("--capture",folder,*opts,*flags,commands=self.actions)
            rows = capture_frames(folder)
            self.assertEqual([r["location"] for r in rows],[Location.SCENE, Location.WORLD, Location.BATTLE])
            self.assertEqual(rows[1]["worldView"],[800,450] if tag=="classic" else [640,360])
            for r in rows:
                if tag in ("plain","classic"):
                    self.assertNotIn("environment",r)
                else:
                    self.assertEqual(r["environment"]["timeMs"],0)
                    self.assertEqual(r["environment"]["light"],"cycle")
                if tag=="explicit" or tag=="plain":
                    same = (folder/r["file"]).read_bytes()==(self.root/"auto"/r["file"]).read_bytes()
                    self.assertEqual(same,tag=="explicit",r["file"])
        self.assertEqual((self.root/"auto/frames.jsonl").read_bytes(),(self.root/"explicit/frames.jsonl").read_bytes())
        self.invoke("--capture",self.root/"night",*opts,"--light","night","--ambient-frames","2",
                    "--interval-ms","70",commands=self.actions)
        frames = capture_frames(self.root / "night")
        self.assertEqual([r["environment"]["timeMs"] for r in frames],[0,70]*3)
        self.assertTrue(all(r["environment"]["light"]=="night" for r in frames))

    @needs_renderer
    def test_filtered_map_cameras_are_read_only(self):
        expected,_ = self.invoke(commands=self.actions[:self.world_step])
        opts = ["--steps",steps(self.home_step, self.world_step),"--size","640x360","--scene-views=65,16,16","--battle-views=28,0"]
        opts.extend(["--scene-at","14,36"])
        for tag,flags in (("auto",[]),("plain",["--no-biomes"])):
            folder = self.root/tag
            result,_ = self.invoke("--capture",folder,*opts,*flags,commands=self.actions[:self.world_step])
            self.assertEqual(result,expected)
            frames = capture_frames(folder)
            self.assertEqual([r["step"] for r in frames], [self.home_step] * 5 + [self.world_step])
            self.assertEqual(len({r["file"] for r in frames}), len(frames))
            self.assertTrue(all((folder / r["file"]).is_file() for r in frames))
            self.assertEqual({r["rng"] for r in frames[:-1]}, {expected[self.home_step - 1]["state"]["rng_state"]})
            cameras = [r.get("sceneView",r.get("battleView")) for r in frames[1:-1]]
            self.assertEqual([c["id"] for c in cameras],[16,65,0,28])
            self.assertEqual([(c["x"],c["y"]) for c in cameras[:2]],[(14,36)]*2)
            if tag=="auto":
                baseline = cameras
            else:
                self.assertEqual(cameras,baseline)
                self.assertTrue(all("environment" not in r for r in frames))
        for i,option in enumerate(("--scene-views=","--scene-views=16,","--battle-views=-1",
                                   "--battle-views=0,a","--scene-views=106","--battle-views=33")):
            with self.subTest(option=option):
                self.invoke("--capture",self.root/f"bad-{i}","--steps",str(self.home_step),"--size","640x360",
                            option,commands=self.opening,expected=1)
        for i,flags in enumerate((["--scene-at","14,36"], ["--scene-views=57","--scene-at","64,0"],
                                  ["--scene-views=57","--scene-at","7,-1"], ["--scene-views=57","--scene-at","36"])):
            self.invoke("--capture",self.root/f"bad-camera-{i}",*flags,commands=self.opening,expected=1)

    @unittest.skipUnless(TERRAIN and (GAME / "biomes/interiors.json").is_file(), "Install Dragon terrain and interiors")
    def test_cave_cutaways_use_black_in_plain_hd_and_dark_rock_with_biomes(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Install Pillow to check native cave pixels")
        for tag,flags in (("plain",["--no-biomes"]),("lit",[]),("lighting",["--no-details"])):
            folder=self.root/tag
            self.invoke("--capture",folder,"--steps",str(self.home_step),"--size","960x540","--scene-views=13",
                        "--battle-views=28",*flags,commands=self.opening)
            frames = capture_frames(folder)
            for camera, corner in (("sceneView", (0, 0, 135, 76)), ("battleView", (0, 440, 180, 540))):
                image, = [folder / row["file"] for row in frames if camera in row]
                with Image.open(image) as frame:
                    rgb=frame.convert("RGB")
                    cutaway = rgb.crop(corner)
                    if tag == "plain":
                        self.assertIsNone(cutaway.getbbox(), (camera, tag))
                    else:
                        # Enclosed voids use the crag texture even with details off.
                        # Reject flat fills, light leaks and terrain drawn over the cutaway.
                        colors = cutaway.getcolors()
                        self.assertIsNotNone(colors, (camera, tag))
                        self.assertGreater(len(colors), 1, (camera, tag))
                        for _, (r, g, b) in colors:
                            self.assertTrue(16 <= g <= 35 and (r, b) == (g - 2, g + 3),
                                            (camera, tag, r, g, b))
                    self.assertIsNotNone(rgb.crop((340,185,620,350)).getbbox(),(camera,tag))

    @needs_renderer
    def test_incompatible_capture_options(self):
        for i,args in enumerate((["--classic","--fighters","missing"],["--vfx","--motion"],
                                 ["--fighters","a","--fighters","b"],["--no-biomes","--biomes","folder"],
                                 ["--no-fighters","--fighters","a"],["--no-vfx","--vfx","a"],
                                 ["--battle-biomes","--no-battle-biomes"],["--biomes","--light","cycle"],
                                 ["--benchmark-route","--motion"],["--benchmark-route","--battle-views"],
                                 ["--vfx-extras","--no-vfx-extras"],["--no-vfx-extras","--vfx-extras"],
                                 ["--classic","--no-vfx-extras"],["--no-vfx","--vfx-extras"],
                                 ["--classic","--vfx-extras"],["--classic","--no-fighters"])):
            self.invoke("--capture",self.root/str(i),*args,commands=self.actions[:1],expected=1)

    @needs_biomes
    @unittest.skipUnless(COMBAT, "Local combat packs required")
    def test_combat_layers_preserve_replay(self):
        # Select terrain explicitly to isolate the baseline from any installed fighters.
        common = ["--steps",self.combat_steps,"--size","640x360","--motion","--hd",TERRAIN_ROOT,"--biomes",BIOMES,
                  "--battle-biomes","--weather","clear","--at-ms","1250"]
        baseline,_ = self.invoke("--record",self.record,commands=self.actions)
        keys = ["stock","fighters","eft","default","explicit"]
        layers = [["--no-fighters","--no-vfx"],
                  ["--fighters",FIGHTERS,"--no-vfx"],
                  ["--fighters",FIGHTERS,"--vfx",VFX,"--no-vfx-extras"],
                  ["--fighters",FIGHTERS,"--vfx",VFX],
                  ["--fighters",FIGHTERS,"--vfx",VFX,"--vfx-extras"]]
        logs = []
        for tag,layer in zip(keys,layers):
            out,_ = self.invoke("--verify",self.record,"--capture",self.root/tag,*common,*layer)
            self.assertEqual(out,[dict(verified=True,steps=len(baseline))])
            logs.append((self.root/tag/"frames.jsonl").read_bytes())
        self.assertEqual(len(set(logs)),1)
        frames = list(map(json.loads,logs[0].splitlines()))
        # Effects queued before victory must still use the battle's depth and lighting.
        self.assertEqual({r["location"] for r in frames if r.get("kind") == "eft"}, {Location.SCENE, Location.BATTLE})
        self.assertTrue(any(r.get("kind") == "fight" for r in frames))
        for r in frames:
            self.assertEqual(r["rng"],baseline[r["step"]-1]["state"]["rng_state"])
            self.assertEqual(r["environment"]["timeMs"],1250)
            stock,actors,eft,default,explicit = [(self.root/k/r["file"]).read_bytes() for k in keys]
            effect = r.get("kind") == "eft"
            self.assertEqual(stock != actors, r["location"] == Location.BATTLE or r.get("kind") == "fight" or effect)
            self.assertEqual(default, explicit)
            self.assertEqual(actors != eft, effect)
            self.assertEqual(eft != default, effect)

    @needs_biomes
    def test_map_cameras_and_benchmark_route(self):
        route = self.root/"route"
        walking = [i for i, command in enumerate(example("world"), start=1) if command["tool"] == "step"][:3]
        self.assertEqual(len(walking), 3)
        self.invoke("--steps", steps(*walking), "--benchmark-route", "--size", "640x360", "--capture", route,
                    "--run", ROOT / "examples/world.jsonl")
        timed = capture_frames(route)
        self.assertEqual([r["step"] for r in timed], walking)
        self.assertTrue(all(r["drawMs"]>=0 for r in timed))
        sweeps = []
        for name,opts in (("base",["--no-biomes"]),("biomes",["--biomes",BIOMES,"--light","night"])):
            root = self.root/name
            self.invoke("--steps",str(self.battle_step),"--size","640x360","--capture",root,"--battle-views",*opts,commands=self.actions)
            rows = capture_frames(root)
            self.assertEqual(len(rows),34)
            self.assertTrue(all(("environment" in r)==(name=="biomes") for r in rows))
            views = [r["battleView"] for r in rows[1:]]
            self.assertEqual([v["id"] for v in views],list(range(33)))
            sweeps.append(views)
        self.assertEqual(*sweeps)

    @unittest.skipUnless(COMBAT, "Local combat overlays required")
    def test_standalone_combat_packs_leave_classic_maps_intact(self):
        # No default terrain pack. A fighter-only install must retain the
        # original map projection, palette and block-coordinate system.
        mod = self.root/"classic"
        def classic_files(directory, names):
            if Path(directory) == GAME / "resource":
                return [n for n in names if n == "pack.json" or (Path(directory) / n).is_dir()]
            return shutil.ignore_patterns("hd","fighters","vfx","*.kys-save")(directory, names)
        shutil.copytree(GAME, mod, ignore=classic_files)
        captures = []
        for tag,flags in (("original",[]),("cast",["--fighters",FIGHTERS]),("fx",["--vfx",VFX])):
            dest = self.root/tag
            self.invoke("--steps", self.map_steps, "--motion", "--capture", dest, "--size", "640x360",
                        "--run", ROOT / "examples/qingcheng.jsonl", *flags, mod=mod)
            captures.append((dest/"frames.jsonl").read_bytes())
        self.assertEqual(len(set(captures)),1)
        for row in map(json.loads,captures[0].splitlines()):
            name = row["file"]
            orig,cast,fx = [(self.root/tag/name).read_bytes() for tag in ("original","cast","fx")]
            self.assertEqual(orig != cast, row["location"] == Location.BATTLE, name)
            self.assertEqual(orig != fx, row.get("kind") == "eft", name)

    def test_checkpoint_rng_and_isolated_writes(self):
        commands = [*self.opening,
                    {"tool": "checkpoint", "arguments": {"action": "save", "slot": 2}},
                    {"tool": "face", "arguments": {"direction": 1}},
                    {"tool": "checkpoint", "arguments": {"action": "load", "slot": 2}}]
        self.invoke("--record", self.record, commands=commands)
        paths = list(self.slots.glob("*2.grp"))
        self.assertEqual(len(paths), 3)
        for path in paths:
            path.write_bytes(b"player data must survive")
        self.verify(len(commands))
        self.assertTrue(all(p.read_bytes() == b"player data must survive" for p in paths))

    def test_api_validation_and_debug_opt_in(self):
        self.invoke(commands=[{"tool": "state", "arguments": {"unexpected": 1}}], expected=1)
        self.invoke(commands=[*self.opening, {"tool": "debug", "arguments": {"script": 0}}], expected=2)
        self.invoke(commands=[*self.opening, {"tool": "use_item",
                    "arguments": {"item": 134, "recipient": 0, "replace_existing": False}}], expected=2)


if __name__ == "__main__":
    unittest.main()
