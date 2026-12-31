"""Play the DOS 1.2 campaign via normal CLI actions and publish three sets of desktop QA saves."""
from __future__ import annotations

import argparse
from datetime import datetime
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SEED = 9173
EXE = ".exe" if os.name == "nt" else ""


class Run:
    def __init__(self, process, log):
        self.process = process
        self.log = log
        self.steps = self.battles = 0
        self.state = {}
        self.slots = []

    def require(self, ok, reason):
        if not ok:
            s = self.state
            raise RuntimeError(f"Step {self.steps} at {s.get('scene_name')} {s.get('xy')}: {reason}")

    def call(self, tool, **args):
        command = json.dumps(dict(tool=tool, arguments=args))
        self.steps += 1
        print(command, file=self.log)
        print(command, file=self.process.stdin, flush=True)
        line = self.process.stdout.readline()
        self.require(line, f"CLI stopped on {command}")
        response = json.loads(line)
        if tool in ("inspect_scene", "inspect_battle"):
            return response
        self.messages = response.get("messages", [])
        self.state = response.get("state", self.state)
        result = response.get("action_result", response.get("outcome", {}))
        outcome = result.get("outcome", result)
        self.require(outcome.get("accepted") and self.state["where"] != 4, f"{command} -> {outcome}")
        self.require(not self.state["debug_enabled"], "debug mode")
        return result

    def count(self, item):
        return next((v["quantity"] for v in self.state["inventory"] if v["id"] == item), 0)

    def check_books(self, *expected):
        books = {i for i in range(144, 158) if self.count(i)}
        self.require(books == set(expected), f"unexpected books {books}")

    def save(self, slot):
        before = self.state
        self.call("checkpoint", slot=slot, action="save")
        self.call("checkpoint", slot=slot, action="load")
        for key in ("where", "xy", "face", "world_xy", "party", "inventory"):
            self.require(before[key] == self.state[key], f"{key} changed on reload")
        self.require(self.state["rng_state"] == SEED, "load seed changed")

    def stage(self, scene, x, y, instruction, direction=0):
        self.call("navigate", x=x, y=y)
        self.call("face", direction=direction)
        slot = len(self.slots) + 1
        self.save(slot)
        s = self.state
        location = s["scene"] if s["where"] == 1 else -1
        self.require(location == scene and s["xy"] == [x, y], f"wrong position in slot {slot}")
        self.slots.append(f"{slot:2}. {s['scene_name'] if scene >= 0 else '大地圖'}  {instruction}")

    def start_fight(self, battle, roster=None):
        if roster is not None:
            self.call("choose", index=roster)
        actual = self.state.get("battle", {}).get("id")
        self.require(actual == battle, f"expected battle {battle}, got {actual}")
        self.battles += 1

    def fight(self, battle, roster=None, turns=()):
        """Choose the roster bitmask, then play specified turns before handing off to native AI."""
        self.start_fight(battle, roster)
        for turn in turns:
            if turn == 0:  # One AI turn. Positive IDs consume an item instead.
                self.call("choose", index=0)
            else:
                self.call("battle_action", action="consume", item=turn)
        self.call("choose", index=2)


def play(run, publish):
    call, stage, fight, start_fight = run.call, run.stage, run.fight, run.start_fight

    def choose(index):
        call("choose", index=index)

    def walk(x, y):
        call("navigate", x=x, y=y)

    def step(direction):
        call("step", direction=direction)

    def travel(scene):
        call("travel", scene=scene)
        run.require(run.state["scene"] == scene and run.state["where"] != 0, f"expected scene {scene}")

    def leave():
        # A step event may interrupt the path just inside the exit.
        for _ in range(5):
            walk(*call("inspect_scene")["exits"][0])
            if run.state["where"] == 0:
                return
        run.require(False, "failed to exit")

    def talk(slot=None, item=None):
        args = {}
        if slot is not None:
            args["slot"] = slot
        if item is not None:
            args["item"] = item
        run.require(call("interact", **args)["interacted"], f"missed interaction {args}")

    def use(item, role=0):
        call("use_item", item=item, recipient=role, replace_existing=True)

    def heal(action="medicine"):
        call("party_action", action=action, actor=2, recipient=0)

    def rest():
        travel(70)
        talk(2)
        choose(1)
        leave()

    def quanzhen(times):
        travel(19)
        walk(49, 32)
        for _ in range(times):
            talk(5)
            choose(1)
            fight(220)
        leave()

    def practice():
        talk(13)
        choose(1)
        fight(224, 1)

    call("new_game")
    rules = run.state["active_rules"]
    run.require(rules["combat"] == rules["progression"] == "dragon_dos12" and rules["growth_mode"] == "original",
                f"campaign expects Dragon DOS 1.2 and original growth, got {rules}")
    choose(0)
    choose(1)
    talk(2)
    choose(1)
    leave()
    travel(36)
    talk(4, 234)
    use(134)
    talk(0)
    choose(1)
    start_fight(219)
    for y in (25, 25, 26, 25, 26):
        call("battle_action", action="poison", x=23, y=y)
    for _ in range(15):
        talk(0)
        choose(1)
        fight(219)
    leave()
    quanzhen(20)
    travel(61)
    talk(13)
    choose(1)
    use(133)
    leave()
    rest()
    quanzhen(18)
    travel(46)
    talk(1)
    talk(0)
    use(40)
    stage(46, 41, 28, "Enter  何紅藥，帶溫青青出戰", 3)
    talk()
    fight(157, 3)
    leave()

    # Recruit Hu Fei and Cheng Lingsu, cure Miao, rescue the condor and Lin.
    quanzhen(34)
    travel(0)
    walk(50, 26)
    talk(4)
    choose(1)
    for slot in (1, 2, 3, 5):
        talk(slot)
    leave()
    travel(3)
    talk(17)
    choose(0)
    leave()
    travel(24)
    fight(3, 7)
    leave()
    travel(49)
    talk(2)
    leave()
    travel(50)
    walk(21, 23)
    fight(1, 7)
    fight(2, 7)
    leave()
    travel(49)
    talk(2, 207)
    talk(2)
    leave()
    rest()
    travel(24)
    talk(8, 204)
    leave()
    travel(7)
    fight(66, 7)
    talk(13)
    talk(12)
    talk(6)
    leave()
    use(10)
    rest()
    travel(1)
    walk(26, 22)
    fight(203)
    leave()
    travel(56)
    talk(0)
    leave()
    travel(61)
    fight(48, 7)
    use(127)
    leave()
    travel(59)
    practice()
    use(116)
    leave()
    rest()
    # The 3-4-3 formation awards training XP even on a loss. Treat injuries
    # before sleeping. The village only restores members at 33 injury or less.
    for _ in range(9):
        travel(59)
        for _ in range(4):
            practice()
        leave()
        for _ in range(4):
            if run.state["party"][0]["injury"] <= 33:
                break
            heal()
        rest()
    # Slot 11 is scratch only. The desktop autosave is never published.
    run.save(11)
    travel(62)
    walk(25, 44)
    fight(92, 1)
    choose(0)
    leave()
    rest()
    travel(87)
    fight(91, 1)
    talk(1)
    walk(21, 19)
    stage(89, 15, 34, "Enter  開石門，取《白馬嘯西風》", 2)
    talk()
    for slot in (1, 6, 0, 5):
        talk(slot)
    run.check_books(149)
    walk(15, 49)
    leave()

    use(17)
    travel(95)
    walk(52, 32)
    talk(15)
    use(17)
    leave()
    travel(38)
    talk(8)
    use(15)
    use(36)
    leave()
    travel(17)
    walk(39, 24)
    choose(1)
    fight(141, 1)
    talk(0)
    choose(1)
    use(132)
    leave()
    rest()
    travel(8)
    talk(16)
    talk(0)
    choose(1)
    fight(141, 1)
    stage(8, 29, 23, "Enter  救文泰來，四人出戰", 2)
    talk()
    fight(142, 15)
    for slot in (21, 11, 12):
        talk(slot)
    leave()
    travel(38)
    walk(36, 50)
    fight(143)
    leave()
    rest()
    travel(24)
    stage(24, 23, 18, "Enter  選戰鬥，單挑苗人鳳", 2)
    talk()
    choose(1)
    fight(4)
    talk(12)
    run.check_books(144, 149, 152)
    leave()
    rest()
    travel(85)
    walk(37, 28)
    fight(5, 17)
    talk(7)
    use(16)
    use(25)
    use(10)
    use(10, 1)
    use(1, 1)
    leave()
    rest()
    travel(85)
    walk(17, 33)
    fight(6, 1, turns=(0, 0, 0, 0, 4, 4, 0, 0, 4))
    stage(85, 22, 20, "使用闖王軍刀開門，軍刀保留")
    talk(item=202)
    run.require(run.count(202) == 1, "sabre consumed")
    for slot in (9, 10, 11, 12):
        talk(slot)
    use(60)
    use(10)
    heal()
    leave()
    rest()

    travel(65)
    talk(1)
    choose(1)
    talk(0)
    use(59, 1)
    leave()
    travel(2)
    choose(0)
    fight(7, 63)
    talk(6, 206)
    leave()
    rest()
    stage(-1, 237, 330, "↑  進天寧寺，六人出戰，檢查站位")
    step(0)
    fight(93, 63)
    talk(20, 174)
    talk(20, 174)
    talk(18)
    run.require(run.count(71) == 1, "missing 神照經")
    leave()
    rest()
    travel(95)
    talk(4)
    choose(1)
    talk(5)
    talk(4, 232)
    leave()
    travel(59)
    stage(59, 44, 25, "↑  金龍幫連戰，前兩場單挑，第三場選隊友")
    step(0)
    fight(158)
    fight(159)
    fight(160, 31)
    talk(14)
    leave()
    travel(95)
    talk(10)
    walk(48, 12)
    walk(47, 47)
    for slot in (40, 42, 45, 47):
        talk(slot)
    walk(49, 47)
    leave()
    rest()
    travel(44)
    talk(0)
    fight(156, 31)
    talk(4)
    talk(5)
    leave()
    travel(70)
    talk(2)
    choose(1)
    talk(31)
    choose(1)
    leave()
    travel(96)
    walk(26, 42)
    fight(162, 63)
    use(10)
    leave()
    rest()
    travel(80)
    stage(80, 36, 50, "←  挑玉真子，胡青牛在隊，救溫青青", 2)
    step(2)
    fight(161)
    run.check_books(144, 145, 146, 149, 152, 156)
    leave()

    # Wei Xiaobao, both halves of the sutra and the treasure at Luding.
    call("dismiss", role=16)
    travel(70)
    talk(18)
    choose(1)
    talk(2)
    choose(1)
    leave()
    travel(69)
    talk(11)
    choose(1)
    leave()
    travel(71)
    talk(7)
    fight(94, 63)
    walk(21, 30)
    fight(95, 63)
    heal("detox")
    use(1, 54)
    use(121)
    leave()
    rest()
    travel(76)
    walk(43, 29)
    fight(136, 63)
    leave()
    travel(70)
    talk(2)
    choose(1)
    walk(23, 8)
    run.save(11)
    step(2)
    talk(item=229)
    leave()
    travel(90)
    walk(24, 27)
    fight(6, 63)
    talk(2)
    heal("detox")
    leave()
    rest()

    travel(60)
    talk(19)
    talk(22)
    fight(166, 63)
    talk(21)
    talk(19, 203)
    leave()
    travel(94)
    talk(9, 203)
    fight(167, 63)
    choose(0)
    use(16)
    leave()
    travel(97)
    walk(36, 47)
    fight(168, 63)
    talk(1)
    leave()
    travel(94)
    walk(27, 23)
    talk(16)
    leave()
    rest()
    travel(39)
    talk(1)
    choose(1)
    fight(58, 63)
    walk(24, 28)
    fight(59)
    talk(15)
    leave()
    call("dismiss", role=74)
    travel(94)
    talk(16)
    choose(1)
    leave()
    rest()
    travel(74)
    talk(0, 198)
    talk(2)
    walk(24, 32)
    talk(7)
    talk(8)
    walk(24, 32)
    walk(27, 21)
    talk(9)
    talk(10)
    walk(27, 21)
    stage(74, 43, 12, "Enter  取《俠客行》和太玄經，石破天習武")
    talk()
    shi = next(v for v in run.state["party"] if v["id"] == 38)
    run.require(run.count(80) == 1 and any(m["id"] == 102 for m in shi["magic"]), "missing island reward")
    leave()

    travel(92)
    talk(0)
    walk(56, 14)
    walk(42, 34)
    choose(1)
    talk(3)
    fight(145, 63)
    leave()
    travel(68)
    talk(3)
    leave()
    travel(11)
    walk(27, 29)
    talk(105)
    walk(12, 13)
    talk(0)
    talk(3)
    leave()
    rest()
    travel(11)
    for battle in (9, 11, 12):
        fight(battle, 63)
    fight(149, turns=(6,))
    fight(150, turns=(6,))
    leave()
    call("dismiss", role=37)
    rest()
    travel(72)
    talk(4)
    walk(21, 13)
    fight(151, 31)
    leave()
    travel(11)
    talk(92, 231)
    talk(109, 211)
    leave()
    call("dismiss", role=1)
    rest()
    travel(73)
    fight(14, 31)
    leave()
    travel(11)
    talk(109)
    leave()
    rest()
    travel(9)
    walk(24, 28)
    fight(13, 63)
    leave()
    travel(11)
    stage(11, 16, 29, "對謝遜先用銀兩，再用一顆頭顱，取《倚天屠龍記》")
    silver = run.count(174)
    talk(item=174)
    run.require(run.count(174) == silver and run.count(219) == 1 and not run.count(155), "incorrect payment")
    talk(item=219)
    run.require(not run.count(219) and run.count(155) == 1, "incorrect handoff")
    run.check_books(144, 145, 146, 149, 150, 152, 154, 155, 156)

    publish("opening")

    def accept(*slots):
        for slot in slots:
            talk(slot)
            choose(1)

    def treat(*roles, detox=0):
        for role in roles:
            call("party_action", action="medicine", actor=16, recipient=role)
            for _ in range(detox):
                call("party_action", action="detox", actor=2, recipient=role)

    def pond():
        travel(21)
        for slot in (8, 1, 6, 3, 7, 4, 9, 2):
            talk(slot)

    def strike(slot, x, y, move=None):
        if move:
            call("battle_action", action="move", x=move[0], y=move[1])
        call("battle_action", action="attack", magic_slot=slot, x=x, y=y)

    def consume(item):
        call("battle_action", action="consume", item=item)

    def turns(count):
        for _ in range(count):
            choose(0)

    # Peach Island marriage, spider cave, then both blades.
    leave()
    heal("detox")
    heal("detox")
    use(21)
    use(74)
    for role in (66, 54):
        call("dismiss", role=role)
    rest()
    travel(22)
    for slot in (0, 3, 4):
        talk(slot)
    leave()
    travel(7)
    talk(6, 201)
    leave()
    travel(1)
    accept(19)
    leave()
    travel(6)
    accept(7)
    leave()
    travel(61)
    talk(14)
    choose(1)
    fight(69, 63)
    leave()
    travel(23)
    leave()
    rest()
    travel(75)
    walk(53, 28)
    fight(77)
    fight(76)
    leave()
    rest()
    travel(10)
    for battle, x, y in ((61, 32, 43), (62, 27, 28), (63, 26, 20)):
        walk(x, y)
        fight(battle, 31)
    walk(26, 20)
    walk(40, 15)
    fight(64, 31)
    talk(1, 208)
    walk(17, 31)
    fight(65, 31)
    talk(2)
    use(17)
    leave()
    heal("detox")
    rest()
    travel(79)
    talk(0, 217)
    stage(79, 40, 22, "使用鴦刀，再開箱取《鴛鴦刀》")
    talk(item=218)
    for slot in (7, 2, 3):
        talk(slot)
    run.require(run.count(157) == 1, "missing paired blades book")
    use(14)
    use(14)
    leave()
    call("dismiss", role=77)

    # Teach the children for the secret passage. Prepare the smith's seven sales.
    travel(70)
    talk(4)
    talk(4, 174)
    talk(3)
    accept(2, 5, 18)
    leave()
    travel(105)
    talk(4, 195)
    choose(1)
    choose(0)
    leave()
    pond()
    talk(10)
    leave()
    travel(20)
    talk(4)
    leave()
    pond()
    talk(11)
    leave()
    travel(20)
    talk(4)
    talk(13)
    leave()
    travel(45)
    fight(52, 1)
    talk(5)
    leave()
    travel(70)
    for _ in range(7):
        talk(45, 174)
    accept(2)
    leave()
    heal("detox")
    call("party_action", action="detox", actor=2, recipient=9)
    use(59)
    use(60, 9)
    rest()
    call("dismiss", role=54)
    travel(70)
    accept(31)
    treat(38, 1)
    for role in (38, 38, 38, 38, 1):
        call("party_action", action="detox", actor=2, recipient=role)
    accept(2)
    leave()
    use(62, 38)
    travel(19)
    stage(19, 50, 32, "↑  拒絕搶書，連戰金輪法王與全真七子")
    step(0)
    choose(0)
    fight(74, 63)
    fight(73, 63)
    leave()
    travel(18)
    talk(2)
    run.require(run.count(153) == 1, "missing tomb book")
    accept(0)
    leave()
    treat(0, 2, 38, 9, 1, 16)
    for role in (38, 1):
        call("dismiss", role=role)
    travel(70)
    accept(2, 19, 20)
    leave()
    use(70)
    travel(98)
    walk(32, 21)
    fight(171, 63)
    talk(9)
    leave()
    heal("detox")
    heal("detox")
    rest()
    travel(32)
    walk(20, 34)
    fight(178, 63)
    for battle in (172, 173, 174):
        fight(battle)
    leave()
    treat(0, detox=4)
    rest()
    travel(48)
    walk(45, 28)
    fight(72, 63)
    talk(12)
    talk(19)
    leave()
    travel(47)
    talk(2)
    choose(1)
    fight(179, 63)
    talk(3)
    talk(4)
    talk(5)
    choose(1)
    fight(182, 63)
    stage(47, 34, 23, "←  保護一燈，迎戰西毒", 2)
    step(2)
    fight(175, 63)
    leave()
    treat(0, 2, 9, 16, 58, 59, detox=3)
    rest()
    travel(23)
    talk(0)
    leave()
    travel(19)
    talk(0)
    fight(176, 63)
    leave()
    for _ in range(4):
        heal("detox")
    treat(0)
    rest()
    travel(75)
    walk(53, 28)
    for slot in (14, 14, 15, 16, 18, 21, 14, 16):
        talk(slot)
    walk(30, 34)
    talk(41)
    leave()
    for role in (59, 58):
        call("dismiss", role=role)
    travel(70)
    accept(13, 14)
    leave()
    use(58)
    travel(19)
    stage(19, 21, 40, "Enter  單挑王重陽，勝後取《射鵰英雄傳》", 2)
    talk()
    choose(1)
    start_fight(177)
    # Golden Snake Sword costs half as much MP as the AI's preferred attack.
    # Each row is (target x, y, optional move before attacking) or a medicine ID.
    for turn in (
        (27, 22), (26, 19, (27, 19)), (29, 20, (29, 19)), (33, 21, (34, 21)), (28, 21), 2,
        (30, 19, (31, 19)), (32, 20, (32, 19)), (32, 24), (30, 20, (30, 19)), 2,
        (28, 22, (29, 22)), 7, (31, 19, (32, 19)), (31, 16, (32, 16)), (31, 16), 7,
        (28, 22, (29, 22)), (28, 22), 7, (28, 25, (29, 25)), (27, 24, (27, 25)),
        (26, 25), (28, 25), (27, 26), (28, 25),
    ):
        if isinstance(turn, int):
            consume(turn)
        else:
            strike(5, *turn)
    talk(0)
    talk(0)
    run.require(run.count(148) and run.count(84), "missing Wang Chongyang rewards")
    leave()
    treat(0)
    rest()
    use(84)

    # Wuliang cave and the Murong alliance.
    travel(99)
    walk(36, 49)
    fight(190, 63)
    choose(1)
    walk(36, 14)
    talk(11)
    walk(29, 52)
    fight(78, 63)
    walk(29, 52)
    walk(38, 34)
    fight(191, 63)
    leave()
    use(26)
    rest()
    travel(16)
    walk(44, 30)
    fight(100, 63)
    talk(25)
    leave()
    travel(52)
    walk(21, 48)
    talk(9)
    talk(6)
    talk(1)
    talk(1, 196)
    stage(52, 16, 16, "對慕容復使用大燕皇帝世襲圖表，選擇是否合作")
    talk(item=197)
    choose(1)
    talk(12)
    talk(7)
    leave()
    rest()
    travel(51)
    talk(0)
    choose(1)
    fight(82, 63)
    walk(30, 39)
    fight(84, 63)
    run.check_books(*[i for i in range(144, 158) if i != 151])
    leave()
    treat(0)
    rest()
    call("dismiss", role=56)
    travel(57)
    talk(5)
    walk(29, 8)
    stage(81, 36, 49, "←  見風清揚，向令狐沖連續挑戰四次", 2)
    step(2)
    for _ in range(4):
        talk(3)
        choose(1)
        fight(204)
    walk(36, 54)
    walk(29, 26)
    fight(205)
    walk(29, 8)
    walk(36, 48)
    fight(206, 31)
    walk(36, 54)
    talk(15)
    leave()
    travel(32)
    talk(14)
    leave()
    pond()
    talk(12)
    leave()
    rest()
    travel(103)
    walk(46, 28)
    fight(207, 63)
    talk(10, 195)
    leave()
    travel(40)
    walk(25, 22)
    talk(43)
    leave()
    travel(40)
    talk(43)
    talk(54)
    leave()
    travel(30)
    for slot in range(5):
        talk(slot)
    leave()
    travel(37)
    talk(5)
    leave()
    treat(2, 9)
    for role in (2, 9):
        call("party_action", action="detox", actor=2, recipient=role)
    rest()
    travel(93)
    walk(35, 49)
    leave()
    travel(93)
    talk(3)
    fight(210, 31)
    talk(24)
    leave()
    rest()
    travel(55)
    stage(55, 40, 14, "用溪山行旅圖挑戰丹青生，依次挑戰四位莊主", 2)
    for slot, item, battle in ((None, 215, 43), (6, 214, 44), (9, 213, 45), (13, 212, 46)):
        talk(slot, item)
        fight(battle)
    leave()
    rest()
    travel(55)
    talk(9)
    talk(19)
    walk(22, 13)
    talk(1)
    fight(211)
    walk(26, 49)
    fight(47, 63)
    leave()
    rest()
    travel(56)
    stage(56, 28, 19, "←  選擇是否相信令狐沖", 2)
    step(2)
    choose(0)
    leave()
    travel(93)
    walk(35, 49)
    leave()
    call("dismiss", role=55)
    travel(52)
    walk(21, 48)
    talk(18)
    talk(6)
    accept(1, 2)
    talk(12)
    talk(7)
    leave()

    # Train Nine Yin at Shaolin and Hengshan. Losing the last bronze trial is allowed.
    for slot, first in ((24, 212), (25, 215)):
        travel(93)
        walk(30, 12)
        walk(19, 54)
        walk(19, 53)
        talk(slot)
        choose(1)
        for battle in range(first, first + 3):
            fight(battle)
        if first == 212:
            talk(22)
        for _ in range(3):
            walk(19, 57)
        leave()
        if first == 215:
            treat(0)
        rest()
    travel(58)
    talk(0)
    choose(1)
    fight(27, 1)
    talk(10)
    fight(28, 1)
    leave()
    treat(0)
    rest()
    for scene, slot in ((50, 4), (16, 16), (49, 3), (54, 1), (43, 14)):
        travel(scene)
        if scene == 43:
            walk(27, 46)
        talk(slot)
        leave()
    travel(26)
    stage(26, 28, 29, "←  迎戰東方不敗，六人出戰", 2)
    step(2)
    start_fight(54, 63)
    for count, item in ((6, 8), (3, 8), (1, 8), (3, 2), (2, 7), (1, 7), (1, 7),
                        (0, 2), (1, 7), (1, 7), (1, 6), (0, 2)):
        turns(count)
        consume(item)
    turns(3)
    leave()
    treat(0, 2, 9, 16, 51, 76)
    rest()
    travel(57)
    talk(1)
    leave()
    travel(27)
    talk(1)
    choose(1)
    fight(29, 63)
    walk(29, 47)
    for battle in range(30, 34):
        fight(battle)
    leave()
    treat(0)
    rest()
    travel(57)
    stage(57, 28, 21, "Enter  迎戰岳不群，勝後集齊十四部天書", 2)
    publish("books")

    talk()
    fight(56, 63)
    run.check_books(*range(144, 158))
    leave()
    treat(0)
    rest()
    travel(70)
    stage(70, 41, 8, "Enter  十四書齊，向南賢報告，開啟武道大會", 2)
    talk()
    leave()
    travel(95)
    walk(48, 12)
    walk(13, 12)
    run.require(run.state["party"][0]["magic"][0]["id"] == 110, "missing secret sword art")
    walk(49, 47)
    leave()
    travel(70)
    talk(45)
    talk(45, 174)
    use(55)
    leave()
    travel(34)
    talk(1)
    choose(1)
    start_fight(222, 1)
    # Practice the new sword art out of melee range. Movement and rest use normal turns.
    for _ in range(1800):
        if run.state["party"][0]["magic"][0]["level"] == 10:
            break
        hero, *enemies = run.state["battle"]["actors"]
        x, y = hero["xy"]

        def distance(x, y):
            return min(abs(x - e["xy"][0]) + abs(y - e["xy"][1]) for e in enemies if e["hp"])

        if distance(x, y) < 10:
            tiles = call("inspect_battle", radius=0)["reachable"]
            u, v, _ = max(tiles, key=lambda tile: distance(*tile[:2]))
            if (u, v) != (x, y):
                call("battle_action", action="move", x=u, y=v)
                x, y = u, v
        if hero["stamina"] < 50 or hero["mp"] < 100:
            choose(1)
        else:
            strike(0, x + 1, y)
    else:
        run.require(False, "sword training did not finish")
    choose(2)
    leave()
    travel(98)
    talk(11)
    leave()
    for item in (19, 19, 19, 20, 20, 14, 14, 59):
        use(item, 76)
    rest()
    travel(25)
    stage(25, 26, 34, "←  武道大會，十八場單挑後選六人出戰", 2)
    step(2)
    for battle in (*range(102, 113), 119, *range(113, 119)):
        fight(battle)
    fight(133, 63, (0,) * 8 + (2,))
    run.check_books(*range(144, 158))
    stage(25, 43, 11, "面向第一個書架，使用《飛狐外傳》", 2)
    for item in range(144, 157):
        talk(None if item == 144 else item - 65, item)
        run.check_books(*range(item + 1, 158))
    stage(25, 25, 11, "使用最後一本《鴛鴦刀》，通道開啟", 1)
    talk(item=157)
    run.check_books()
    talk(74)
    run.require(run.count(205) == 1, "staff missing")
    stage(25, 19, 14, "→  持神杖出門，確認同伴離隊", 1)
    treat(0, 76, 9, 16, 51, 2)
    step(1)
    run.require(len(run.state["party"]) == 1, "party did not split")
    leave()
    travel(104)
    talk(88)
    for _ in range(4):
        talk(89, 174)
    stage(104, 35, 32, "釣魚島布陣前，可自由選隊員")

    def formation(number, slots):
        accept(*slots)
        if number == 4:
            for role in (9, 58, 59, 76):
                use(10, role)
            call("party_action", action="medicine", actor=0, recipient=58)
            use(1, 59)
            call("party_action", action="medicine", actor=0, recipient=59)
        talk(88)
        instruction = ("Enter  決戰，選全員參戰後取消楊過，開始戰鬥，選自動並確認全攻，可看結局"
                       if number == 4 else f"Enter  第{number}戰，選戰鬥，六人出戰")
        stage(104, 35, 32, instruction)
        run.require(len(run.state["party"]) == 6, "incomplete formation")
        talk()
        choose(1)
        start_fight(127 + number, 63)

    formation(1, (41, 44, 49, 52, 53))
    choose(2)
    accept(72)
    treat(0)
    formation(2, (80, 43, 40, 64))
    choose(2)
    use(8)
    talk(88)
    formation(3, (69, 61, 81, 83, 67))
    strike(8, 33, 30, (33, 35))
    turns(1)
    strike(8, 26, 32, (26, 37))
    strike(8, 28, 33, (28, 38))
    strike(8, 27, 36, (27, 41))
    call("battle_action", action="move", x=28, y=49)
    consume(8)
    strike(8, 31, 43, (34, 45))
    strike(8, 29, 43, (34, 43))
    strike(8, 31, 46, (35, 47))
    use(1)
    formation(4, (45, 46, 68, 76, 51))
    strike(8, 34, 25, (33, 29))
    turns(5)
    strike(8, 32, 27, (37, 27))
    turns(5)
    call("battle_action", action="move", x=45, y=29)
    consume(8)
    turns(3)
    strike(8, 35, 31, (40, 31))
    turns(2)
    strike(8, 41, 32, (46, 32))
    turns(2)
    choose(2)
    run.require(run.state["where"] == 3 and run.state["xy"] == [19, 21], "ending did not run")
    run.require(any("谢谢大家" in m["text"] for m in run.messages), "missing credits")
    publish("ending")


def desktop_args(game, binaries):
    game = game.resolve()
    args = [(binaries / ("kys-dragon" + EXE)).resolve(), "--mod", game, "--seed", str(SEED)]
    # Keep the game's automatic HD discovery. The effect baker also produces
    # a standalone pack that may not have been staged under game-data/vfx.
    base = game / "resource/pack.json"
    has_effects = base.is_file() and "eft" in json.loads(base.read_bytes()).get("banks", {})
    if not has_effects and not (game / "vfx/pack.json").is_file():
        vfx = os.getenv("KYS_VFX")
        if not vfx and game == (ROOT / "game-data").resolve():
            vfx = ROOT / "output/vfx"
        if vfx and (Path(vfx) / "pack.json").is_file():
            args.extend(["--vfx", Path(vfx).resolve()])
    return args


def write_launcher(folder, game, binaries):
    args = desktop_args(game, binaries)
    command = " ".join(f'"{str(arg).replace("%", "%%")}"' if isinstance(arg, Path) else arg for arg in args)
    (folder / "play.cmd").write_text(
        f'@echo off\nsetlocal DisableDelayedExpansion\n{command} --save-dir "%~dp0save"\n'
        'if errorlevel 1 pause\n', encoding="utf-8")


def generate(game, binaries, destination):
    destination.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(dir=destination) as scratch:
        def publish(name):
            run.require(len(run.slots) == 10, f"incomplete save set {name}")
            folder = destination if name == "opening" else destination / name
            slots = folder / "save"
            slots.mkdir(parents=True)
            for number in range(1, 11):
                for prefix in "rsd":
                    filename = f"{prefix}{number}.grp"
                    shutil.copyfile(Path(scratch) / filename, slots / filename)
            (folder / "checks.txt").write_text("\n".join(run.slots) + "\n", encoding="utf-8")
            if os.name == "nt":
                write_launcher(folder, game, binaries)
            run.slots.clear()

        args = [binaries / ("kys_cli" + EXE), "--mod", game, "--seed", str(SEED), "--save-dir", scratch]
        with (destination / "commands.jsonl").open("w", encoding="utf-8") as log, \
                subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8") as process:
            run = Run(process, log)
            play(run, publish)
            process.stdin.close()
            run.require(process.wait(timeout=10) == 0, "CLI failed")
    # A short standalone CLI replay for the last battle, starting at the desktop save.
    commands = (destination / "commands.jsonl").read_text(encoding="utf-8").splitlines()
    last_load = max(i for i, line in enumerate(commands) if json.loads(line)["tool"] == "checkpoint")
    (destination / "ending/finish.jsonl").write_text("\n".join(commands[last_load:]) + "\n", encoding="utf-8")
    return run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mod", type=Path, default=os.getenv("KYS_GAME", ROOT / "game-data"))
    parser.add_argument("--bin", type=Path, default=os.getenv("KYS_BIN", ROOT / "build/Release"))
    parser.add_argument("--output", type=Path, help="New directory, defaults to a unique folder under output/")
    parser.add_argument("--launch", action="store_true", help="Open the desktop game with the generated slots")
    args = parser.parse_args()
    if args.output is None:
        args.output = ROOT / "output" / datetime.now().strftime("playthrough-%Y%m%d-%H%M%S-%f")
    run = generate(args.mod, args.bin, args.output)
    print(f"{run.steps} commands, {run.battles} battles, 14 books and credits. Saves in {args.output / 'save'}")
    print(f"Also see {args.output / 'books'} and {args.output / 'ending'} for later saves and checks.")
    if args.launch:
        subprocess.run([*desktop_args(args.mod, args.bin),
                        "--save-dir", args.output / "ending/save"], check=True)


if __name__ == "__main__":
    main()
