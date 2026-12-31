"""Tiny synthetic fixtures for private sheet registration and historical motion proofs."""
from __future__ import annotations

from copy import deepcopy
from dataclasses import replace
from hashlib import sha256
from io import BytesIO
import json
import os
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from zipfile import ZipFile

try:
    from PIL import Image
    import numpy
except ImportError as exc:
    raise unittest.SkipTest("Install tools/hd/requirements.txt for art tests") from exc

from tools.hd.combat_review import classic_pivot, classic_pivots, roster
from tools.hd.fighter_evidence import source_match
from tools.hd.fighter_import import register
from tools.hd.fighter_issues import issues
from tools.hd.fighter_redraw import read_sheets, register_sheet, sheet_ranges, source_key
from tools.hd.legacy import HEADER, Sprite
from tools.hd.pack import Pack, Writer

BAKER = Path(os.getenv("KYS_BIN","build/Release")).resolve()/("kys_fighter_baker.exe" if os.name=="nt" else "kys_fighter_baker")


def square(color=(220,20,40,255), y=3):
    im = Image.new("RGBA",(12,12))
    im.paste(color,(3,2,7,9))
    return Sprite(im,4,y)


def archive(path, rows):
    with ZipFile(path,"w") as z:
        z.writestr("index.ka",b"".join(pack("<hh",s.x+1,s.y+1) for s in rows))
        for i,s in enumerate(rows):
            buf = BytesIO()
            s.image.save(buf,"PNG")
            z.writestr(f"{i}.png",buf.getvalue())


class ProofTests(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def samples(self, head, name, count, source, target, costume, originals):
        archive(self.root/f"fight{head:03}.zip",costume)
        frames = [count if i==target else 0 for i in range(5)]
        row = dict(head=head,names=[name],appearance=head,slots=count*4,roles=[dict(frames=frames)])
        self.standing = [deepcopy(costume[i*count]) for i in range(4)]
        def sprite(bank, i):
            return self.standing[i-2500-4*head] if bank=="battle" else originals[i]
        data = SimpleNamespace(battle_start=2500,sprite=sprite)
        return row,lambda:source_match(data,row,{source:(0,count)},0,count,self.root)

    def test_utility_exception_is_specific_and_requires_every_pivot(self):
        originals = [square() for _ in range(40)]
        row,match = self.samples(76,"王語嫣",10,0,1,originals,originals)
        self.assertIn(0,match())
        row["names"] = ["Other"]
        self.assertFalse(match())
        row["names"] = ["王語嫣"]
        originals[-1] = replace(originals[-1],x=5)
        self.assertFalse(match())

    def test_shared_throw_checks_generic_strip_stance_and_colored_trails(self):
        originals = [square() for _ in range(32)]
        costume = [square((40,170,60,255)) for _ in originals]
        for i in range(32):
            if 0<i%8<7:
                c = (235,80+i,10,255)
                originals[i].image.putpixel((9,3),c)
                costume[i].image.putpixel((9,4),c)
        archive(self.root/"fight206.zip",originals)
        _,match = self.samples(143,"桃根仙",8,1,4,costume,originals)
        self.assertIn(1,match())
        self.standing[3] = replace(self.standing[3],y=4)
        self.assertFalse(match())
        self.standing[3] = replace(self.standing[3],y=3)
        costume[30].image.putpixel((9,4),(235,111,10,255))
        archive(self.root/"fight143.zip",costume)
        self.assertFalse(match())

    def test_palette_variant_checks_the_whole_timeline_and_visible_sweep(self):
        originals = [square() for _ in range(40)]
        reference = [square((200,130,10,255)) for _ in originals]
        costume = [square((230,180,180,255)) for _ in originals]
        for i in range(40):
            if 4<=i%10<9:
                for sprites in (originals,reference,costume):
                    sprites[i].image.putpixel((9,3),(120,30+i,217,255))
        archive(self.root/"fight076.zip",reference)
        _,match = self.samples(66,"小昭",10,4,1,costume,originals)
        self.assertIn(4,match())
        originals[21].image.putpixel((4,5),(180,10,1,255))
        self.assertFalse(match())
        originals[21] = square()
        self.assertTrue(match())
        costume[38].image.putpixel((9,3),(1,2,3,255))
        archive(self.root/"fight066.zip",costume)
        self.assertFalse(match())

    def test_snake_has_one_fixed_offset_and_two_known_layouts(self):
        originals = [square() for _ in range(32)]
        row,match = self.samples(212,"毒蛇",8,1,4,[square(y=8) for _ in originals],originals)
        self.assertFalse(match())
        row["names"].append("大蟒蛇")
        row["roles"].append(dict(frames=[0,8,0,0,0]))
        self.assertIn(1,match())
        originals[31] = replace(originals[31],y=2)
        self.assertFalse(match())


class SheetTests(unittest.TestCase):
    def image_bytes(self, entry):
        return (self.writer.output / entry["image"]).read_bytes()

    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.data = SimpleNamespace(raw=lambda b,n:HEADER.pack(4,5,1,2),crc=lambda b,n:n,
                                    battle_start=2500)
        self.row = dict(head=1,slots=8,bank=True,pictures=8,names=["Fighter"],moves=[],donor=None,
                        otherNames=[],appearance=None,roles=[dict(id=1,name="Fighter",frames=[0,2,0,0,0])])
        self.writer = Writer(self.data,self.root/"pack")
        sheet = Image.new("RGBA",(24,12))
        sheet.paste(square().image,(0,0))
        sheet.paste(square((1,200,2,255)).image,(12,0))
        self.sheet = self.root/"001.png"
        sheet.save(self.sheet)
        (self.root/"001").mkdir()
        square((20,40,230,128)).image.save(self.root/"001/7.png")
        self.doc = dict(version=1,head=1,name="Fighter",source=source_key(self.data,self.row),
                        sha256=sha256(self.sheet.read_bytes()).hexdigest(),scale=1,mirror=True,
                        cells=[dict(rect=[0,0,12,12],root=[4,8],feet=[[5,8]]),
                               dict(rect=[12,0,12,12],root=[16,8],feet=[[17,8]])],
                        stance=[0,1],moves={"1":dict(cells=[0,0,1,1],fx={"1":[7,2,8,1]})})

    def bake(self, terrain=None):
        register_sheet(self.data,self.writer,self.row,BAKER,terrain or set(),self.root,self.doc)

    def second_owner(self, frames):
        self.row["names"].append("Second")
        self.row["roles"].append(dict(id=2,name="Second",frames=frames))
        del self.doc["name"]
        self.doc.update(names=["Fighter","Second"],source=source_key(self.data,self.row))

    def test_shared_names_are_explicit_even_when_the_layout_is_identical(self):
        self.second_owner([0,2,0,0,0])
        self.assertEqual(sheet_ranges(self.data,self.row,self.doc),{"1":(0,2)})
        for edit in (dict(names=["Fighter"]),dict(names=["Second","Fighter"]),
                     dict(name="Fighter"),dict(source="stale")):
            with self.subTest(edit=edit),self.assertRaisesRegex(ValueError,"owners"):
                sheet_ranges(self.data,self.row,dict(self.doc,**edit))
        self.row["roles"][1]["id"] = 3
        with self.assertRaisesRegex(ValueError,"owners"):
            self.bake()

    def test_shared_drawing_requires_one_whole_nonutility_strip_for_each_role(self):
        self.second_owner([0,0,2,0,0])
        self.assertEqual(sheet_ranges(self.data,self.row,self.doc),{"shared":(0,2)})
        with self.assertRaisesRegex(ValueError,"Invalid style"):
            self.bake()
        for options in (dict(slots=7),dict(slots=12),dict(appearance=7),dict(repeat="double")):
            row = dict(self.row,**options)
            doc = dict(self.doc,source=source_key(self.data,row))
            with self.subTest(options=options),self.assertRaisesRegex(ValueError,"Incompatible"):
                sheet_ranges(self.data,row,doc)
        for frames in ([2,0,0,0,0],[0,0,0,0,0],[0,0,1,1,0],[0,0,1,0,0],[0,0,3,0,0]):
            self.row["roles"][1]["frames"] = frames
            self.doc["source"] = source_key(self.data,self.row)
            with self.subTest(frames=frames),self.assertRaisesRegex(ValueError,"Incompatible"):
                self.bake()
        self.assertFalse(self.writer.entries)

    @unittest.skipUnless(BAKER.is_file(),"Native fighter baker required")
    def test_shared_redraw_exports_once_and_links_both_review_timelines(self):
        self.second_owner([0,0,0,0,2])
        self.doc["moves"] = {"shared":self.doc["moves"]["1"]}
        roles = deepcopy(self.row["roles"])
        self.bake()
        self.assertEqual(self.row["roles"],roles)
        self.assertEqual(self.row["moves"],[])
        self.assertEqual(self.row["physical"]["count"],2)
        self.assertEqual(self.row["imported"],8)
        self.writer.finish("shared")
        art = Pack(self.writer.output)
        self.assertEqual(art.check(self.data)["sprites"],12)
        for face in range(4):
            pose = art.entries["fight/1",face*2]
            standing = art.entries["battle",2504+face]
            self.assertEqual(self.image_bytes(pose), self.image_bytes(standing))
            self.assertEqual(pose["feet"], standing["feet"])
        doc = dict(rows=[self.row],styles=list("01234"))
        (self.writer.output/"matches.json").write_text(json.dumps(doc),encoding="utf8")
        self.data.sprite = lambda bank,sid:square()
        self.data.offsets = (0,182*3,182*3,182*3,182*3)
        self.data.catalog = bytes(182*3)
        findings = []
        fighter, = roster(self.data,art,self.root/"gallery",findings,{},None,{})
        self.assertEqual([m["key"] for m in fighter["moves"]],["idle","shared","raw"])
        shared = fighter["moves"][1]
        self.assertTrue(shared["redraw"])
        self.assertEqual(shared["cells"],[0,0,1,1])
        self.assertEqual(shared["trails"],{"1":7})
        self.assertEqual([(i["key"],i["group"],i["last"]) for i in findings],
                         [("001-redraw-shared","check",7),("001-layout-raw","check",7)])

    def test_binding_includes_owners_layout_wmp_and_original_fight_records(self):
        key = self.doc["source"]
        for bank,idx in [("battle",2507),("fight/1",7)]:
            data = SimpleNamespace(battle_start=2500,crc=lambda b,i:i+int((b,i)==(bank,idx)))
            self.assertNotEqual(key,source_key(data,self.row))
        for field,value in [("id",3),("frames",[0,0,2,0,0]),("name","Other")]:
            row = deepcopy(self.row)
            row["roles"][0][field] = value
            self.assertNotEqual(key,source_key(self.data,row))
        self.row["names"] = ["Other"]
        with self.assertRaisesRegex(ValueError,"owners"):
            self.bake()

    def test_reject_unregistered_images_changed_sheets_and_unusable_r_slots(self):
        with self.assertRaisesRegex(ValueError,"No registration"):
            read_sheets(self.root,[self.row])
        (self.root/"001.json").write_text(json.dumps(self.doc))
        self.assertEqual(read_sheets(self.root,[self.row]),{1:self.doc})
        base = self.doc
        for bad in (dict(stance=None),dict(stance=[0]),dict(stance=[0,2]),dict(source="outdated"),dict(scale=float("nan")),
                    dict(moves={"1":dict(cells=[0]*4,outline={"2":[5,20,30,256]})}),
                    dict(moves={"1":dict(cells=[0,0,1])}),dict(sha256="old"),dict(mirror=1),
                    dict(moves={"1":dict(cells=[0]*4,fx={"4":[7,2,8,1]})})):
            self.doc = dict(base,**bad)
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                self.bake()
        self.doc = base
        with self.assertRaisesRegex(ValueError,"Unsafe stance"):
            self.bake({2506})
        self.doc["cells"][0]["feet"] = [[12,9]]
        with self.assertRaisesRegex(ValueError,"ground contact"):
            self.bake()
        self.assertFalse(self.writer.entries)

    @unittest.skipUnless(BAKER.is_file(),"Native fighter baker required")
    def test_held_pose_independent_trail_mirror_and_review(self):
        self.bake()
        self.writer.finish("fixture")
        art = Pack(self.writer.output)
        self.assertEqual(art.check(self.data)["sprites"],12)
        left,hit,right = (art.entries["fight/1",i] for i in (0,1,5))
        self.assertEqual(self.image_bytes(left), self.image_bytes(art.entries["battle",2504]))
        self.assertNotEqual(self.image_bytes(left), self.image_bytes(hit))
        self.assertEqual(hit["feet"],[[.25,0]])
        self.assertEqual(right["feet"],[[-.25,0]])
        self.assertEqual((hit["x"]+right["x"])*4,hit["width"])
        with Image.open(self.writer.output/hit["image"]) as a, Image.open(self.writer.output/right["image"]) as b:
            self.assertEqual(a.transpose(Image.Transpose.FLIP_LEFT_RIGHT).tobytes(),b.tobytes())
            # A two-pixel rightward offset leaves one part of the body
            # visible, blends the overlap, then extends beyond the edge.
            u,v = 4*hit["x"],4*hit["y"]-2
            self.assertEqual(a.getpixel((u,v)),(220,20,40,255))
            self.assertEqual(a.getpixel((u+1,v)),(120,30,135,255))
            self.assertEqual(a.getpixel((u+3,v)),(20,40,230,128))
        finding, = issues(self.row,["0","1","2","3","4"])
        self.assertEqual((finding["key"],finding["group"]),("001-redraw-1","check"))

    @unittest.skipUnless(BAKER.is_file(),"Native fighter baker required")
    def test_preserve_imported_stance_and_other_move_when_replacing_one_strip(self):
        self.row.update(slots=12,pictures=12,appearance=7)
        self.row["roles"][0]["frames"] = [1,2,0,0,0]
        self.data.fight = lambda h: [self.data.raw("fight/1",i) for i in range(12)]
        del self.doc["stance"]
        self.doc["source"] = source_key(self.data,self.row)
        sources = self.root/"assets/resource/fight"
        sources.mkdir(parents=True)
        meta = self.root/"assets/fighter-calibration"
        meta.mkdir(parents=True)
        (meta/"catalog.json").write_text('{"aliases":{}}')
        pose = dict(frames=[0,1],root=[0,0],feet=[[1,0]])
        (meta/"fight007.json").write_text(json.dumps(dict(scale=1,poses=[pose])))
        frame = BytesIO()
        square((70,50,220,255)).image.save(frame,"WEBP",lossless=True)
        with ZipFile(sources/"fight007.zip","w") as z:
            z.writestr("sprites@2x","")
            z.writestr("mirror-x","")
            z.writestr("fightframe.txt","0,1")
            z.writestr("index.txt","0:2,4\n1:3,4")
            for i in range(2):
                z.writestr(f"{i}.webp",frame.getvalue())
        register(self.data,self.writer,self.root,self.row,BAKER,set(),sheet=self.doc)
        self.assertEqual(self.row["moves"][1]["fallback"],"no matching action")
        before = deepcopy(self.writer.entries)
        self.bake()
        self.assertEqual(self.row["stance"],0)
        self.assertEqual(self.row["moves"][0]["donor"],0)
        self.assertEqual(self.row["moves"][1]["start"],4)
        self.assertEqual(self.row["imported"],12)
        self.assertEqual(before["battle"],self.writer.entries["battle"])
        frames = self.writer.entries["fight/1"]
        self.assertEqual(before["fight/1"],{i:frames[i] for i in range(4)})
        self.assertEqual(frames[4]["feet"],[[.25,0]])
        self.assertEqual(frames[8]["feet"],[[-.25,0]])
        self.writer.finish("mixed")
        self.assertEqual(Pack(self.writer.output).check(self.data)["sprites"],16)

    @unittest.skipUnless(BAKER.is_file(),"Native fighter baker required")
    def test_four_authored_facings_keep_their_own_contacts_and_trail(self):
        self.doc.update(mirror=False,stance=[0,1,1,0])
        self.doc["moves"]["1"].update(cells=[0,0,1,1,1,0,0,1],fx={"5":[7,2,8,1]})
        self.bake()
        battle = self.writer.entries["battle"]
        frames = self.writer.entries["fight/1"]
        for face in range(4):
            self.assertEqual(self.image_bytes(frames[face*2]), self.image_bytes(battle[2504+face]))
            self.assertEqual(frames[face*2]["feet"],[[.25,0]])
        self.assertEqual(self.image_bytes(frames[0]), self.image_bytes(frames[1]))
        self.assertEqual(self.image_bytes(frames[4]), self.image_bytes(frames[2]))
        self.assertNotEqual(self.image_bytes(frames[5]), self.image_bytes(frames[1]))
        self.assertEqual(frames[5]["feet"],[[.25,0]])

    @unittest.skipUnless(BAKER.is_file(),"Native fighter baker required")
    def test_duplicate_ids_and_only_replacing_one_style(self):
        self.row.update(repeat="same drawings per facing",slots=16,pictures=16,stance=2)
        del self.doc["stance"]
        self.doc["source"] = source_key(self.data,self.row)
        self.bake()
        self.assertNotIn("battle",self.writer.entries)
        self.assertEqual(self.row["stance"],2)
        frames = self.writer.entries["fight/1"]
        self.assertEqual(len(frames),16)
        for i in range(8):
            self.assertEqual(self.image_bytes(frames[i]), self.image_bytes(frames[i+8]))
            self.assertNotEqual(frames[i]["image"], frames[i+8]["image"])
            self.assertEqual(frames[i]["feet"],frames[i+8]["feet"])
        finding = issues(self.row,["0","1","2","3","4"])[0]
        self.assertEqual(finding["key"],"001-redraw-1")

    @unittest.skipUnless(BAKER.is_file(),"Native fighter baker required")
    def test_white_flash_stays_on_body_and_grip_masks_layer(self):
        self.doc["moves"]["1"].update(behind=[1],flash={"1":255})
        self.doc["cells"][1]["scale"] = .5
        self.bake()
        hit = self.writer.entries["fight/1"][1]
        with Image.open(self.writer.output/hit["image"]) as im:
            u,v = 4*hit["x"],4*hit["y"]-2
            self.assertEqual(im.getpixel((u+1,v)),(255,255,255,255))
            self.assertEqual(im.getpixel((u+3,v)),(20,40,230,128))
        self.assertEqual(self.writer.entries["fight/1"][2]["feet"],[[.125,0]])

    @unittest.skipUnless(BAKER.is_file(),"Native fighter baker required")
    def test_aura_tracks_the_new_pose_and_does_not_outline_the_trail(self):
        self.doc["moves"]["1"]["outline"] = {"1":[42,80,255,210]}
        self.bake()
        hit = self.writer.entries["fight/1"][1]
        with Image.open(self.writer.output/hit["image"]) as im:
            u,v = 4*hit["x"],4*hit["y"]-2
            self.assertEqual(im.getpixel((u,v)),(220,20,40,255))
            a = im.getpixel((u-2,v))
            self.assertGreater(a[2],a[0])
            self.assertGreater(a[3],im.getpixel((u-5,v))[3])
            self.assertEqual(im.getpixel((u-5,v)),im.getpixel((u+6,v)))
            self.assertEqual(im.getpixel((u-11,v))[3],0)

    @unittest.skipUnless(BAKER.is_file(),"Native fighter baker required")
    def test_reject_clipped_blade(self):
        self.doc["cells"][0]["rect"] = [0,0,7,12]
        with self.assertRaisesRegex(ValueError,"boundary"):
            self.bake()


class ClassicPivotTests(unittest.TestCase):
    def test_registration_is_bound_to_frame_crc_facing_and_wmp_range(self):
        table = classic_pivots()
        self.assertEqual({h:len(p) for h,p in table.items()},{93:40,217:40,218:20,219:40})
        data = SimpleNamespace(battle_start=2500,item_start=3501,fight=lambda h:table[h])
        for head,poses in table.items():
            for i,(crc,x,y) in enumerate(poses):
                bank = f"fight/{head}"
                self.assertEqual(classic_pivot(data,bank,i,crc),[x,y])
                self.assertIsNone(classic_pivot(data,bank,i,crc^1))
                face,offset = divmod(i,len(poses)//4)
                if not offset:
                    sid = data.battle_start+head*4+face
                    self.assertEqual(classic_pivot(data,"battle",sid,crc),[x,y])
                    self.assertIsNone(classic_pivot(data,"battle",sid,crc^1))
        data.item_start = data.battle_start+4*217+3
        data.fight = lambda h: table[h][1:]
        self.assertIsNone(classic_pivot(data,"battle",2500+4*217,0x6f59a0e3))
        self.assertIsNone(classic_pivot(data,"fight/217",0,0x6f59a0e3))
        self.assertIsNone(classic_pivot(data,"fight/140",0,0x6f59a0e3))
