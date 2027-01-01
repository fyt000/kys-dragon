"""Synthetic combat art and layout fixtures. No private art inputs required."""
from __future__ import annotations

import csv
from io import BytesIO
import json
import os
from pathlib import Path
from struct import pack, pack_into
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from zipfile import ZipFile

try:
    import numpy as np
    import yaml
    from PIL import Image
except ImportError as exc:
    raise unittest.SkipTest("Install tools/hd/requirements.txt for art tests") from exc

from tools.hd.battle_review import coverage, encounters
from tools.hd.effects import annotate, references
from tools.hd.fighter_issues import issues, publish, register, starting_skills
from tools.hd.fighter_import import (calibration, contact_frames, frame_map, plan_moves, prepare,
                                     repeated_strip, shared_move, source_match, source_pose,
                                     register as bake_head)
from tools.hd.fighter_review import STYLE, check_strips
from tools.hd.fighters import Role, match_names, pivots
from tools.hd.legacy import GameData, HEADER, Sprite
from tools.hd.numbered import archive_numbered, numbered
from tools.hd.pack import Pack, Writer, validate_combat

BAKER = Path(os.getenv("KYS_BIN","build/Release")).resolve()/("kys_fighter_baker.exe" if os.name=="nt" else "kys_fighter_baker")


def role(name, number=30):
    return Role(number,name,(0,3,0,0,0))


def catalog(name, head=8, number=30):
    return {"角色ID":number,"名稱":name,"頭像ID":head}


def picture(fmt="PNG"):
    buf = BytesIO()
    Image.new("RGBA",(12,8),(75,50,10,200)).save(buf,fmt)
    return buf.getvalue()


class FighterTests(unittest.TestCase):
    def test_standard_fighter_tables_are_independent_of_foot_contacts(self):
        data = SimpleNamespace(raw=lambda bank, n: b"x", crc=lambda bank, n: 51)
        counts = (1, 0, 1, 0, 0)
        data.fighter_layouts = lambda: [(8, 1, "short", (1, 0, 0, 0, 0)), (8, 2, "base", counts),
                                        (8, 3, "alternate", (0, 2, 0, 0, 0))]
        with TemporaryDirectory() as temp:
            root = Path(temp)
            writer = Writer(data, root / "fighters")
            writer.frames = GameData.fight_frames(data)
            for i in range(8):
                writer.add_png("fight/8", i, picture(), -2, 3, 4, "fighters")
                writer.entries["fight/8"][i]["feet"] = [[0.5, 2]] if i == 0 else []
            writer.finish("test")
            art = Pack(writer.output)
            self.assertFalse(art.check(data)["mismatches"])
            group = writer.output / "fight/fight008"
            self.assertEqual((group / "index.ka").read_bytes(), pack("<hh", -4, 16) * 8)
            self.assertEqual((group / "fightframe.txt").read_bytes(), b"0, 1\n2, 1\n")
            self.assertFalse((group / "fightframe.ka").exists())
            anchors = json.loads((group / "anchors.json").read_bytes())
            self.assertEqual(anchors["frames"], list(counts))
            self.assertEqual(anchors["sprites"][0]["feet"], [[0.5, 2]])
            self.assertEqual(anchors["sprites"][1]["feet"], [])
            self.assertEqual(anchors["sprites"][7]["image"], "fight/fight008/7.png")
            dest = root / "png"
            numbered(art, dest)
            archive_numbered(dest, root / "png.zip")
            with ZipFile(root / "png.zip") as archive:
                for name in ("index.ka", "fightframe.txt"):
                    self.assertEqual(archive.read("fight/fight008/" + name), (group / name).read_bytes())
                self.assertNotIn("fight/fight008/index.txt", archive.namelist())
            numbered(art, root / "partial", ids=[0, 2])
            self.assertFalse((root / "partial/fight/fight008/fightframe.txt").exists())
            (group / "fightframe.txt").write_bytes(b"0, 3\n")
            (group / "index.ka").unlink()
            art = Pack(writer.output)
            self.assertEqual(art.frames["fight/8"], counts)
            self.assertFalse(art.check(data)["mismatches"])
            art.export(root / "kit.zip")
            with ZipFile(root / "kit.zip") as archive:
                self.assertEqual(archive.read("fighters/fight/fight008/fightframe.txt"), b"0, 1\n2, 1\n")
                self.assertEqual(archive.read("fighters/fight/fight008/index.ka"), pack("<hh", -4, 16) * 8)

    def test_fighter_variant_keeps_its_own_registration(self):
        data = SimpleNamespace(raw=lambda bank,n:b"x",crc=lambda bank,n:51)
        with TemporaryDirectory() as temp:
            dest = Path(temp)
            writer = Writer(data,dest/"pack")
            writer.add_png("fight/140",7,picture(),-4,12,4,"fighters")
            image = writer.put("fight/fight140/variants/7-feng-qingyang", Image.new("RGBA",(8,16),(1,2,3,255)))
            pose = dict(x=2,y=3,width=8,height=16,scale=4,feet=[[0,1]],image=image)
            writer.entries["fight/140"][7]["fighters"] = {"feng-qingyang":pose}
            writer.finish("test")
            art = Pack(writer.output)
            self.assertEqual(art.check(data)["mismatches"],[])
            # An isolated legacy variant is usable for art review only.
            with self.assertRaisesRegex(ValueError, "fighter frame counts"):
                art.export(dest/"pack.zip")
            self.assertFalse((dest/"pack.zip").exists())
            for dragon in (True,False):
                folder = dest/str(dragon)
                numbered(art, folder, dragon=dragon)
                record = json.loads((folder/"fight/fight140/index.json").read_bytes())["sprites"][0]
                self.assertEqual("fighters" in record,dragon)
                self.assertEqual(record["x"],-4)
                if dragon:
                    self.assertEqual(record["fighters"]["feng-qingyang"]["x"],2)
                    archive_numbered(folder,dest/"numbered.zip")
                    with ZipFile(dest/"numbered.zip") as archive:
                        self.assertIn("fight/fight140/fighters/7-feng-qingyang.png",archive.namelist())
            for change in (dict(width=12),dict(x=10000),dict(feet=[[0,100]]),dict(image="../bad.png")):
                writer.entries["fight/140"][7]["fighters"]["feng-qingyang"] = dict(pose,**change)
                with self.assertRaises(ValueError):
                    writer.finish("test")
                    Pack(writer.output).check(data)

    def test_name_authority_aliases_and_shared_costumes(self):
        # A numeric collision is not an identity. A different role AND head
        # with an exact name should work.
        roles = [catalog("胡斐",144,72),catalog("桃干仙",144,1),catalog("胡斐",1,74)]
        self.assertEqual(match_names([role("胡斐",1)],roles,{144}),144)
        self.assertIsNone(match_names([role("桃干仙",1)],roles,{144}))
        self.assertIsNone(match_names([role("胡斐",1)],roles,{1,144}))
        self.assertIsNone(match_names([role("胡斐"),role("桃干仙")],roles,{144}))
        self.assertIsNone(match_names([role("??")],[catalog("??")],{8}))
        self.assertEqual(match_names([role("張三豐")],[catalog("張三丰")],{8}),8)
        self.assertEqual(match_names([role("資",0)],[catalog("小蝦米",0)],{0}),0)
        self.assertIsNone(match_names([role("Other",0)],[catalog("小蝦米",0)],{0}))

    def test_mirror_is_per_style_and_independent_facings_are_retained(self):
        actions = {1:(0,3),2:(12,2)}
        self.assertEqual([source_pose(actions,True,2,f,1) for f in range(4)],
                         [(13,False),(15,False),(13,True),(15,True)])
        self.assertEqual([source_pose(actions,False,2,f,1) for f in range(4)],
                         [(13,False),(15,False),(17,False),(19,False)])
        with self.assertRaises(ValueError):
            source_pose(actions,True,1,0,3)
        with ZipFile(BytesIO(),"w") as z:
            z.writestr("sprites@2x","")
            z.writestr("mirror-x","")
            z.writestr("fightframe.txt","1,3\n2,2\n")
            poses = [*range(6),12,13,14,15]
            z.writestr("index.txt","".join(f"{n}: 2,3\n" for n in poses))
            for n in poses:
                z.writestr(f"{n}.webp",picture("WEBP"))
            self.assertEqual(check_strips(z)["logical"],20)
            z.writestr("melee-contact.txt","2,2\n")
            with self.assertRaises(ValueError):
                contact_frames(z,actions)
            z.writestr("7.webp",picture("WEBP"))
            with self.assertRaises(ValueError):
                check_strips(z)

    def test_bad_fighter_index_and_encoding(self):
        for invalid in ("0:2,3\n0:2,3", "2:1,2,3", "3:no", "4:1,99999", "0 3,4"):
            with self.subTest(invalid=invalid), ZipFile(BytesIO(),"w") as z:
                z.writestr("index.txt",invalid)
                with self.assertRaises(ValueError):
                    pivots(z)
        with ZipFile(BytesIO(),"w") as z:
            z.writestr("sprites@2x","")
            z.writestr("mirror-x","")
            z.writestr("fightframe.txt","1,1")
            z.writestr("index.txt","0:2,3\n1:2,3")
            z.writestr("0.webp",picture("WEBP"))
            z.writestr("1.webp",picture())
            with self.assertRaises(ValueError):
                check_strips(z)

    def test_calibration_covers_real_poses_once(self):
        with TemporaryDirectory() as root:
            root = Path(root)
            (root/"catalog.json").write_text('{"aliases":{"10":1}}')
            doc = dict(scale=1.2,repeatAfter=8,poses=[dict(frames=[0,3],root=[1,-4],feet=[[8,-1]])])
            path = root/"fight001.json"
            path.write_text(json.dumps(doc))
            stored = {0,1,2,3,8,9,10,11}
            scale,poses = calibration(root,10,stored)
            self.assertEqual(scale,1.2)
            self.assertEqual(poses[11],(1,-4,[[8,-1]]))
            with self.assertRaises(ValueError):
                calibration(root,10,stored-{3})
            doc["poses"] *= 2
            path.write_text(json.dumps(doc))
            with self.assertRaises(ValueError):
                calibration(root,10,stored)

    @unittest.skipUnless(BAKER.is_file(),"Native fighter baker required")
    def test_bake_mapped_head_without_other_checkout(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            sources = root/"assets/resource/fight"
            sources.mkdir(parents=True)
            meta = root/"assets/fighter-calibration"
            meta.mkdir(parents=True)
            (meta/"catalog.json").write_text('{"aliases":{}}')
            pose = dict(frames=[0,1],root=[1,-1],feet=[[4,0]])
            (meta/"fight144.json").write_text(json.dumps(dict(scale=1,poses=[pose])))
            with ZipFile(sources/"fight144.zip","w") as z:
                z.writestr("sprites@2x","")
                z.writestr("mirror-x","")
                z.writestr("fightframe.txt","3,1")
                z.writestr("index.txt","0:3,4\n1:4,5")
                for i in range(2):
                    z.writestr(f"{i}.webp",picture("WEBP"))
            raw = HEADER.pack(3,4,1,1)
            data = SimpleNamespace(raw=lambda b,n:raw,crc=lambda b,n:n,battle_start=2500,fight=lambda h:[raw]*4)
            dest = root/"combat"
            writer = Writer(data,dest)
            entry = dict(head=1,appearance=144,roles=[dict(frames=[0,0,0,1,0])],bank=True)
            bake_head(data,writer,root,entry,BAKER,set())
            writer.finish("test")
            art = Pack(dest)
            self.assertEqual(art.check(data)["sprites"],8)
            left,right = (art.entries["fight/1",i] for i in [0,2])
            self.assertEqual(left["feet"],[[1.5,.5]])
            self.assertEqual(right["feet"],[[-1.5,.5]])
            self.assertEqual(4*(left["x"]+right["x"]),left["width"])
            self.assertEqual(left["image"], "fight/fight001/0.png")
            self.assertEqual((dest / left["image"]).read_bytes(), (dest / "battle/stances/2504.png").read_bytes())
            self.assertNotIn(("fight/144",0),art.entries)

    def test_retime_preserves_slots_endpoints_and_contact(self):
        self.assertEqual(frame_map(4,4),[0,1,2,3])
        self.assertEqual(frame_map(1,12),[0])
        for count in range(3,18):
            for available in range(1,23):
                for contact in range(available):
                    v = frame_map(count,available,contact)
                    self.assertEqual(len(v),count)
                    self.assertEqual((v[0],v[-1]),(0,available-1))
                    self.assertEqual(sorted(v),v)
                    self.assertIn(contact,v)

    def test_reused_motion_requires_exact_evidence(self):
        raw = [HEADER.pack(2,3,n,4) for n in range(12)]
        doubled = raw+raw
        self.assertTrue(shared_move(doubled,0,12,3))
        exchanged = [raw[1],raw[0],*raw[2:],*raw]
        self.assertTrue(shared_move(exchanged,0,12,3))
        exchanged[4],exchanged[5] = exchanged[5],exchanged[4]
        self.assertFalse(shared_move(exchanged,0,12,3))
        double_first = [raw[0],*raw,*raw[1:]]
        self.assertTrue(shared_move(double_first,0,12,3))
        double_first[-1] = HEADER.pack(2,3,99,4)
        self.assertFalse(shared_move(double_first,0,12,3))
        plans = plan_moves(doubled,(0,3,3,0,0),{2:(0,2)},{2:1})
        self.assertEqual([p["donor"] for p in plans],[2,2])
        self.assertEqual([p["start"] for p in plans],[0,12])
        doubled[16] = HEADER.pack(2,3,9,3)
        self.assertEqual(plan_moves(doubled,(0,3,3,0,0),{2:(0,3)},{})[0]["fallback"],"no matching action")
        self.assertIn("fallback",plan_moves(raw[:-1],(0,3,0,0,0),{1:(0,3)},{})[0])

    def test_transparent_portable_pack_and_optional_metadata(self):
        data = SimpleNamespace(raw=lambda bank,n:b"x",crc=lambda bank,n:51)
        with TemporaryDirectory() as temp:
            dest = Path(temp)
            writer = Writer(data,dest/"pack")
            writer.add_png("fight/58",7,picture(),-4,12,4,"fighters")
            writer.entries["fight/58"][7]["feet"] = [[1.5,0]]
            writer.finish("test")
            art = Pack(writer.output)
            self.assertEqual(art.check(data)["mismatches"],[])
            for option in (False,True):
                out = dest/str(option)
                numbered(art,out,dragon=option)
                folder = out/"fight/fight058"
                self.assertEqual((folder/"7.png").read_bytes(),picture())
                self.assertFalse((folder/"index.txt").exists())
                self.assertEqual((folder/"index.ka").read_bytes(), bytes(28) + b"\xf4\xff\x34\x00")
                self.assertEqual("feet" in json.loads((folder/"index.json").read_text())["sprites"][0],option)
            with self.assertRaises(ValueError):
                writer.add_png("fight/58",7,picture(),1,2,4,"fighters")


class ArchivedPoseTests(unittest.TestCase):
    def test_verify_every_pre_hd_pivot_and_pixel_before_reuse(self):
        with TemporaryDirectory() as tmp:
            directory = Path(tmp)
            donors = {4:(0,2)}
            row = dict(head=71, appearance=55)
            image = Image.open(BytesIO(picture())).convert("RGBA")
            sprites = [SimpleNamespace(x=i,y=-1,image=image.copy()) for i in range(8)]
            data = SimpleNamespace(sprite=lambda bank,i:sprites[i])
            with ZipFile(directory/"fight055.zip","w") as z:
                z.writestr("index.ka",b"".join(pack("<hh",i+1,0) for i in range(8)))
                for i in range(8):
                    z.writestr(f"{i}.png",picture())
            match = lambda pos,n:source_match(data,row,donors,pos,n,directory)
            raw = [HEADER.pack(4,4,1,1)]*8
            move, = plan_moves(raw,[0,0,0,2,0],donors,{},match)
            self.assertEqual(move["donor"],4)
            self.assertIn("pivots",move["reuse"])
            self.assertFalse(source_match(data,row,{0:(0,2)},0,2,directory))
            self.assertIn("fallback",plan_moves(raw,[2,0,0,0,0],donors,{},match)[0])
            sprites[-1].x += 1
            self.assertFalse(match(0,2))
            sprites[-1].x -= 1
            sprites[-1].image.putpixel((11,7),(255,255,255,255))
            self.assertFalse(match(0,2))

    def test_repeated_art_preserves_both_sets_of_ids_and_one_action(self):
        original = [HEADER.pack(4,4,i,1) for i in range(8)]
        counts = (0,0,2,0,0)
        self.assertIsNone(repeated_strip(original*2,(0,2,2,0,0)))
        self.assertIsNone(repeated_strip(original*2,(0,0,3,0,0)))
        self.assertIsNone(repeated_strip(original+original[:-1]+[original[0]],counts))
        for raw in [original*2, original[:1]+original+original[1:]]:
            data = SimpleNamespace(fight=lambda h:raw, battle_start=2500, raw=lambda b,n:original[0])
            row = dict(head=92, roles=[dict(id=92,frames=counts)], bank=True, repeat=repeated_strip(raw,counts),
                       names=["李沅芷"],appearance=92,otherNames=[],slots=16,pictures=16,imported=16,donor=dict(actions=counts))
            poses = list(prepare(data,row,{2:(0,2)},{},set()))
            self.assertEqual(len(row["moves"]),1)
            ids = {i:args for bank,i,*args in poses if bank=="fight/92"}
            self.assertEqual(set(ids),set(range(16)))
            self.assertTrue(all(ids[i]==ids[i+8] for i in range(8)))
            finding, = issues(row, STYLE)
            self.assertEqual(finding["kind"],"repeat")
            self.assertEqual(finding["key"],"092-tail-raw")

    def test_shared_skills_require_exact_poses_and_every_owner_to_fit(self):
        raw = [HEADER.pack(4,4,i,1) for i in range(8)]
        raw = raw[:1]+raw+raw[1:]
        image = Image.open(BytesIO(picture())).convert("RGBA")
        data = SimpleNamespace(fight=lambda h:raw,battle_start=2500,raw=lambda b,n:raw[0],
                               sprite=lambda bank,i:SimpleNamespace(x=i-1,y=0,image=image))
        owners = [dict(id=1,frames=(0,2,0,0,0)),dict(id=2,frames=(0,0,0,0,2)),
                  dict(id=3,frames=(0,2,0,0,2))]
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            with ZipFile(folder/"fight055.zip","w") as z:
                z.writestr("index.ka",b"".join(pack("<hh",i+1,1) for i in range(8)))
                for i in range(8):
                    z.writestr(f"{i}.png",picture())

            def check(roles, path):
                row = dict(head=55,roles=roles,bank=True,appearance=55)
                poses = list(prepare(data,row,{4:(0,2)},{},set(),path))
                return row,len(poses)
            row,total = check(owners,folder)
            self.assertEqual(total,20)
            self.assertEqual(row["physical"]["count"],2)
            self.assertEqual(check(owners,None)[1],4)
            for invalid in ((0,3,0,0,0),(0,2,2,2,0),(2,0,0,0,0),(0,0,0,0,0)):
                self.assertEqual(check([*owners,dict(id=4,frames=invalid)],folder)[1],4)
            raw[-1] = raw[1]
            self.assertEqual(check(owners,folder)[1],4)


class ReviewTests(unittest.TestCase):
    def test_missing_hd_move_has_real_pictures_and_starting_skill_names(self):
        catalog = bytearray(182*2+136*4)
        pack_into("<3h",catalog,182+126,3,3,99)
        pack_into("<h",catalog,364+136*3+24,1)
        data = SimpleNamespace(catalog=catalog, offsets=[0,364,364,364,len(catalog)],
                               name=lambda pos: "五毒神掌" if pos==364+136*3+2 else "wrong")
        owners = [dict(id=1,frames=[0,10,0,0,0])]
        names = starting_skills(data,owners)
        self.assertEqual(names,{1:"003 五毒神掌"})
        entry = dict(head=2,appearance=141,roles=owners,names=["程靈素"],otherNames=[],
                     slots=40,pictures=40,bank=True,donor=dict(actions=[16,0,16,0,0]),
                     moves=[dict(style=1,count=10,start=0,fallback="no matching action",
                                 startingSkills=names[1])])
        issue, = issues(entry,STYLE)
        self.assertEqual(issue["key"],"002-style-1")
        self.assertIn("40 original frames",issue["detail"])
        self.assertIn("五毒神掌",issue["detail"])
        self.assertIn("御劍 × 16",issue["detail"])
        entry["moves"][0]["startingSkills"] = ""
        self.assertIn("No starting R skill",issues(entry,STYLE)[0]["detail"])

    def test_issue_priority_ranges_stable_links_and_private_notes(self):
        entry = dict(head=36,appearance=36,roles=[dict(id=41,frames=[0,2,2,0,0])],names=["林平之"],
                     slots=20,pictures=20,bank=True,otherNames=[],donor=dict(actions=[0,0,3,0,0]),
                     moves=[dict(style=1,count=2,start=0,fallback="no matching action"),
                            dict(style=2,count=2,start=8,available=3,donor=2)])
        flags = [dict(name="林平之",style=2,title="Color",note="Check contrast")]
        rows = issues(entry,STYLE,flags)
        fighter = dict(id=36,moves=[dict(kind="fight036",key=key,frames=[[8,None,["file.png"]],[15,None,None]])
                                    for key in ("1","2","raw")])
        for q in rows:
            register(q,fighter)
        with TemporaryDirectory() as temp:
            dest = Path(temp)
            notes = dest/"fighter-notes.json"
            notes.write_text("user notes")
            report = publish(dest,rows)
            self.assertEqual(report["groups"],dict(gap=1,timing=1,inventory=1,check=1))
            self.assertEqual(rows[0]["link"],"index.html#review/036-style-1")
            self.assertEqual((rows[-1]["first"],rows[-1]["last"]),(16,19))
            with (dest/"fighter-issues.csv").open(encoding="utf-8-sig") as file:
                self.assertEqual(len(list(csv.DictReader(file))),4)
            self.assertEqual(notes.read_text(),"user notes")
            # A different PNG must reopen the previous decision, without
            # moving the stable link or deleting the reviewer's annotation.
            before = rows[0]
            after = next(q for q in issues(entry,STYLE) if q["key"]==before["key"])
            fighter["moves"][0]["frames"][0][2][0] = "revised.png"
            register(after,fighter)
            self.assertNotEqual(before["revision"],after["revision"])
            self.assertEqual(before["link"],after["link"])
            with self.assertRaises(ValueError):
                issues(entry,STYLE,[dict(flags[0],name="someone else")])
        entry.update(slots=12,pictures=12)
        short = next(q for q in issues(entry,STYLE) if q["kind"]=="short")
        self.assertEqual((short["first"],short["last"]),(12,15))


class CombatDataTests(unittest.TestCase):
    def test_invalid_combat_metadata(self):
        for bad in ([[1,2,3]],[[1,float("nan")]],[[0,65]],[[False,0]],[[0,0]]*3):
            with self.assertRaises(ValueError):
                validate_combat(dict(id=0,feet=bad),"battle")
        accent = dict(x=0,y=8,radius=45,strength=110,motes=8,color=0x12defe,seed=3,age=1,duration=2)
        validate_combat(dict(id=0,accent=accent),"eft")
        for change in (dict(age=2),dict(motes=33),dict(color=-1),dict(seed=True),dict(radius=0)):
            with self.assertRaises(ValueError):
                validate_combat(dict(id=0,accent=accent|change),"eft")
        with self.assertRaises(ValueError):
            validate_combat(dict(id=0,accent=accent),"battle")

    def test_ami_num_and_throwable_offsets(self):
        buffer = bytearray(190*2+136)
        for pos,kind in ((0,4),(190,1)):
            buffer[pos+2:pos+6] = b"Dart"
            pack_into("<h",buffer,pos+74,30)
            pack_into("<h",buffer,pos+82,kind)
        buffer[382:387] = b"Sword"
        pack_into("<h",buffer,380+26,24)
        data = SimpleNamespace(offsets=[0,0,380,380,516,516],catalog=buffer,
                               name=lambda p,n:bytes(buffer[p:p+n]).split(b"\0")[0].decode())
        r = references(data)
        self.assertEqual(r[24],[dict(kind="magic",id=0,name="Sword")])
        self.assertEqual(r[30],[dict(kind="action",name="用毒"),dict(kind="item",id=0,name="Dart")])
        self.assertEqual(r[36][0]["name"],"解毒")

    def test_no_extra_frame_or_particles_on_hold(self):
        stats = {50:(25,0,3,0xff9900),51:None,52:(81,4,3,0xffffff),53:(81,3,4,0xff0000)}
        frames = {i:{} for i in stats}
        clip = annotate(7,range(50,53),frames,stats,[dict(name="spark")])
        self.assertEqual((clip["start"],clip["count"],clip["peak"]),(50,3,2))
        self.assertEqual(frames[50]["accent"]["age"],0)
        self.assertEqual(frames[52]["accent"]["age"],2)
        self.assertEqual((frames[51],frames[53]),({},{}))
        with self.assertRaises(ValueError):
            annotate(7,range(51,52),frames,stats,[])

    def test_layout_binding_uses_wmp_ids_and_an_optional_separate_battle_table(self):
        cells = np.array([[[[4,4]],[[0,-1]]]],dtype=np.int16)
        raw = {"battle":HEADER.pack(2,2,1,1),"scene":HEADER.pack(2,2,1,1)}
        data = SimpleNamespace(battles=cells,raw=lambda bank,n:raw[bank],crc=lambda bank,n:83)
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        writer = Writer(data, Path(temp.name))
        writer.add("battle", 2, Sprite(Image.new("RGBA", (4, 4)), 0, 0, 4))
        writer.finish("battle")
        art = Pack(writer.output)
        table = {"scene":[{"id":2,"source":83}]}
        self.assertEqual(coverage(data,art,table),([[2]],1))
        raw["scene"] += b"x"
        table["scene"][0]["source"] = 82
        self.assertEqual(coverage(data,art,table),([[2]],1))
        table["battle"] = [{"id":2}]
        self.assertEqual(coverage(data,art,table),([[2]],1))
        table["battle"][0]["id"] = 3
        with self.assertRaises(ValueError):
            coverage(data,art,table)

    def test_war_records_validate_indices(self):
        with TemporaryDirectory() as temp:
            data = SimpleNamespace(battles=[0,1],resource=Path(temp))
            raw = bytearray(186)
            raw[2:6] = b"Test"
            pack_into("<h",raw,12,1)
            path = data.resource/"war.sta"
            path.write_bytes(raw)
            self.assertEqual(encounters(data),[[],[dict(slot=0,name="Test")]])
            pack_into("<h",raw,12,2)
            path.write_bytes(raw)
            with self.assertRaises(ValueError):
                encounters(data)
            path.write_bytes(raw[:-1])
            with self.assertRaises(ValueError):
                encounters(data)
