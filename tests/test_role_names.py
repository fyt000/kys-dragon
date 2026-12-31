"""End-to-end display overrides with synthetic DOS records and no game assets."""
import json
import struct
import unittest

if __package__:
    from .native_game import BIN, EXE, NativeGameTest
else:
    from native_game import BIN, EXE, NativeGameTest

NAMES = {502: ("加藤段??", "加藤段蔵"), 506: ("柘植清??", "柘植清広"),
         515: ("??珍", "円珍"), 519: ("??本龍馬", "坂本龍馬")}
LOAD = dict(tool="checkpoint", arguments=dict(action="load", slot=1))


def search(**args):
    return dict(tool="search", arguments=dict(kind="role", **args))


@unittest.skipUnless((BIN / ("kys_cli" + EXE)).is_file(), "Build the native CLI first")
class RoleNameTests(NativeGameTest):
    def setUp(self):
        super().setUp()
        self.slots = self.root / "save"
        save, resource, lists = (self.root / d for d in ("save", "resource", "list"))
        for d in (save, resource, lists):
            d.mkdir()
        self.ini = self.root / "kysmod.ini"
        self.ini.write_bytes(b"[system]\nMODVersion=12\n")
        for name, size in (("leave", 200), ("levelup", 200), ("effect", 2), ("match", 42)):
            (lists / (name + ".bin")).write_bytes(bytes(size))
        for name in ("earth", "surface", "building", "buildx", "buildy"):
            (resource / (name + ".002")).write_bytes(bytes(480 * 480 * 2))
        (resource / "war.sta").write_bytes(bytes(186))
        # Show a role notice, then copy the same name through the DOS word
        # buffer. The former uses Unicode and the latter retains packed text.
        words = [34, 502, 1, 50, 27, 0, 0, 502, 100, 0, 0, 50, 33, 0, 100, 0, 0, 0, 0, 7]
        for name, data in (("kdef", struct.pack(f"<{len(words)}h", *words)),
                           ("talk", b"\xff"), ("warfld", bytes(16384))):
            (resource / (name + ".idx")).write_bytes(struct.pack("<i", len(data)))
            (resource / (name + ".grp")).write_bytes(data)

        end = 836 + 520 * 182
        (save / "ranger.idx").write_bytes(struct.pack("<6i", 836, end, end, *([end + 52] * 3)))
        packed = bytearray(end + 52)
        struct.pack_into("<6h", packed, 24, 0, *NAMES, -1)
        for i in (501, *NAMES):
            # Same ListNum and portrait. R501 even has R502's exact name.
            pos = 836 + 182 * i
            struct.pack_into("<hh", packed, pos, 290, 93)
            packed[pos+8:pos+18] = NAMES.get(i, NAMES[502])[0].encode("cp950").ljust(10, b"\0")
        for base, prefix, data in (("ranger", "r", packed), ("allsin", "s", bytes(49152)),
                                   ("alldef", "d", bytes(4400))):
            (save / (base + ".grp")).write_bytes(data)
            (save / (prefix + "1.grp")).write_bytes(data)

    def run_game(self, commands, *args, mcp=False, expected=0):
        rows, error = self.invoke(*args, commands=commands, mcp=mcp, expected=expected, mod=self.root, timeout=15)
        if expected:
            return error
        return [json.loads(row["result"]["content"][0]["text"]) for row in rows] if mcp else rows

    def test_four_displays_stored_aliases_and_packed_save(self):
        journal = self.root / "names.jsonl"
        commands = [LOAD, *(search(id=i) for i in NAMES), search(id=501), search(query="??"),
                    search(query="坂本龍馬"), dict(tool="checkpoint", arguments=dict(action="save", slot=2))]
        out = self.run_game(commands, "--record", journal)
        self.assertEqual([p["name"] for p in out[0]["state"]["party"][1:]], [v[1] for v in NAMES.values()])
        for i, row in zip(NAMES, out[1:5], strict=True):
            role, = row["results"]
            stored, display = NAMES[i]
            self.assertEqual((role["id"], role["stored_name"], role["name"]), (i, stored, display))
            self.assertEqual(struct.pack("<5h", *role["data"][4:9]), stored.encode("cp950").ljust(10, b"\0"))
        self.assertEqual(out[5]["results"][0]["name"], "加藤段??")
        self.assertNotIn("stored_name", out[5]["results"][0])
        self.assertEqual([r["id"] for r in out[6]["results"]], [501, *NAMES])
        self.assertEqual(out[7]["results"], [dict(id=519, name="坂本龍馬")])
        save = self.root / "save"
        self.assertEqual(sorted(p.name for p in save.glob("*2.*")), ["d2.grp", "r2.grp", "s2.grp"])
        self.assertEqual((save/"r1.grp").read_bytes()[836+182:], (save/"r2.grp").read_bytes()[836+182:])
        self.assertEqual(self.run_game([], "--verify", journal), [dict(verified=True, steps=len(commands))])

    def test_live_bytes_including_padding_and_script_memory(self):
        out = self.run_game([LOAD, dict(tool="debug", arguments=dict(scene=0, script=0)),
                             dict(tool="debug", arguments=dict(role=502, field=4, value=0x4241)),
                             dict(tool="debug", arguments=dict(role=515, field=8, value=1)),
                             dict(tool="checkpoint", arguments=dict(action="save", slot=2)),
                             LOAD, dict(tool="checkpoint", arguments=dict(action="load", slot=2)),
                             search(id=502), search(id=515)], "--debug")
        self.assertIn("加藤段蔵", out[1]["messages"][0]["text"])
        self.assertEqual(out[1]["messages"][1]["text"], "加藤段??")
        self.assertEqual(out[2]["changes"]["roles"][0]["name"], "AB藤段??")
        self.assertEqual(out[5]["state"]["party"][1]["name"], "加藤段蔵")
        self.assertEqual(out[6]["state"]["party"][1]["name"], "AB藤段??")
        self.assertEqual(out[7]["results"][0]["name"], "AB藤段??")
        self.assertEqual(out[8]["results"][0]["name"], "??珍")

    def test_failed_load_keeps_live_records_and_state(self):
        save = self.root / "save"
        for prefix in "rsd":
            data = (save / f"{prefix}1.grp").read_bytes()
            (save / f"{prefix}2.grp").write_bytes(data[:-1] if prefix == "d" else data)
        # A complete role file precedes the truncated event file. The live
        # name would revert if a load installed each section as it read it.
        edit = dict(tool="debug", arguments=dict(scene=0, role=502, field=4, value=0x4241))
        loads = [dict(tool="checkpoint", arguments=dict(action="load", slot=i)) for i in (2, 0)]
        _, changed, truncated, reserved, after = self.run_game(
            [LOAD, edit, *loads, search(id=502)], "--debug", mcp=True)
        self.assertTrue(changed["action_result"]["outcome"]["accepted"])
        for rejected in (truncated, reserved):
            with self.subTest(slot=rejected["slot"]):
                self.assertFalse(rejected["outcome"]["accepted"])
                for field in ("scene", "xy", "party", "inventory", "rng_state"):
                    self.assertEqual(rejected["state"][field], changed["state"][field], field)
        self.assertEqual(after["results"][0]["name"], "AB藤段??")

    def test_mcp_custom_spelling_opt_out_and_unknown_id(self):
        self.ini.write_text("[dragon_role_names]\nR502=カトウ\nR515=original\nR501=ignore\n", encoding="utf-8")
        out = self.run_game([LOAD, search(id=502), search(id=515), search(id=501), search(id=519)], mcp=True)
        self.assertEqual([r["results"][0]["name"] for r in out[1:]], ["カトウ", "??珍", "加藤段??", "坂本龍馬"])
        self.assertEqual(out[1]["results"][0]["stored_name"], "加藤段??")
        self.assertNotIn("stored_name", out[2]["results"][0])

    def test_reject_malformed_utf8(self):
        self.ini.write_bytes(b"[dragon_role_names]\nR502=a\xffb\n")
        self.assertIn("[dragon_role_names] R502", self.run_game([LOAD], expected=1))

    def test_portrait_config_is_presentation_only(self):
        self.ini.write_text("[dragon_role_portraits]\nR502=custom-face\nR515=original\nR93=ninja\n", encoding="utf-8")
        commands = [LOAD, search(id=502), dict(tool="checkpoint", arguments=dict(action="save", slot=2))]
        result = self.run_game(commands)
        row, = result[1]["results"]
        self.assertEqual((row["data"][1], row["name"], row["stored_name"]), (93, "加藤段蔵", "加藤段??"))
        save = self.root/"save"
        self.assertEqual((save/"r1.grp").read_bytes()[836:], (save/"r2.grp").read_bytes()[836:])
        for option in ("R502=../custom", "dialogue=maybe"):
            self.ini.write_text("[dragon_role_portraits]\n" + option + "\n", encoding="utf-8")
            self.assertIn("[dragon_role_portraits]", self.run_game([LOAD], expected=1))
