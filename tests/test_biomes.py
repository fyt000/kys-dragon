"""Exercise the optional art layer with generated test patterns and no game data."""
from __future__ import annotations

from collections import Counter
import json
from pathlib import Path
import tempfile
import unittest
from zipfile import ZipFile
import zlib

try:
    import numpy as np
    from PIL import Image, ImageDraw
except ImportError as exc:
    raise unittest.SkipTest("Install tools/hd/requirements.txt for art tests") from exc

from tools.hd.architecture import WALL_TURNS, corner_planes, vault_ceiling
from tools.hd.biome import Kits
from tools.hd.biome_kit import (KINDS, WINDOWS, MaskSheet, bake_kit, binding, classify_ground,
                                interior_binding, relief_field, rim_sheet, texture_fields)
from tools.hd.biome_surfaces import (PROPS, PROP_GROUPS, contact_profile, floor_surface,
                                     opening_area, paper_mask, surface_family)
from tools.hd.environment_review import check_environment, identity
from tools.hd.legacy import Sprite
from tools.hd.numbered import archive_numbered, numbered
from tools.hd.pack import Pack, Writer
from tools.hd.standalone import Tiles


class Sources:
    def raw(self, bank, sid):
        return f"{bank}/{sid}".encode("ascii")

    def crc(self, bank, sid):
        return zlib.crc32(self.raw(bank, sid))

    def sprite(self, bank, sid):
        image = Image.new("RGBA", (36, 18), (48, 116, 63, 255))
        if sid == 179:
            image.paste((42, 80, 136, 255), (0, 0, 36, 18))
        elif sid in (21, 22):
            image.paste((42, 80, 136, 255), (18, 0, 36, 18))
        return Sprite(image, 17, 16)


class Panels(Sources):
    def sprite(self, bank, sid):
        if sid not in (893, 894):
            return super().sprite(bank, sid)
        panel = Image.new("RGBA", (24, 64))
        for x in range(24):
            top = (x if sid == 893 else 23-x)//2
            panel.paste("white", (x, top, x+1, top+52))
        return Sprite(panel, 11, 66)


def normalized(code):
    # Independent oracle for the two-bit corner exclusions in the kit.
    for corner, sides in ((16, 5), (32, 9), (64, 6), (128, 10)):
        if code & sides:
            code &= ~corner
    return code


class BiomeTests(unittest.TestCase):
    def test_review_rejects_ignored_controls_and_mismatched_depth(self):
        base = dict(step=3, rng=79, sceneView=dict(id=13,x=15,y=21,depthCrc=22))
        env = dict(weather="rain", light="night", reflections=False, details=True, timeMs=1250)
        frame = dict(base, file="sample.png", environment=env)
        check_environment(base, "original", 0)
        check_environment(frame, "no-mirror", 1250)
        self.assertEqual(identity(frame), identity(base))
        moved = dict(frame,sceneView=dict(base["sceneView"],depthCrc=24))
        self.assertNotEqual(identity(frame), identity(moved))
        for preset in ("original","lanterns","light-only","local","cycle"):
            with self.assertRaises(ValueError):
                check_environment(frame, preset, 1250)
        with self.assertRaises(ValueError):
            check_environment(base, "golden", 0)
        with self.assertRaises(ValueError):
            check_environment(frame, "no-mirror", 2300)

    def test_every_neighborhood_resolves_to_one_rim(self):
        codes, image = rim_sheet(np.full((60, 60, 3), 110, np.float32))
        self.assertEqual(len(codes), 47)
        self.assertEqual(set(codes), {normalized(bits) for bits in range(256)})
        self.assertEqual(codes[0], 0)
        self.assertEqual(image.size, (1152, 432))
        shapes = set()
        for i, code in enumerate(codes):
            x, y = (i % 8) * 144, (i // 8) * 72
            alpha = image.crop((x, y, x+144, y+72)).getchannel("A")
            self.assertEqual(bool(alpha.getbbox()), bool(code))
            self.assertEqual(alpha.getpixel((72, 36)), 0)
            shapes.add(alpha.tobytes())
        self.assertEqual(len(shapes), 47)

    def test_mask_packing_and_decoder_strip(self):
        sheet = MaskSheet()
        a = np.array([[4, 5], [7, 0]], dtype=np.uint8)
        self.assertEqual(sheet.place(a), [0, 0, 2, 2])
        self.assertEqual(sheet.place(a.copy()), [0, 0, 2, 2])
        self.assertEqual(sheet.place(a.reshape(1, 4)), [2, 0, 4, 1])
        self.assertEqual(sheet.place(np.ones((1, 2048), np.uint8)), [0, 2, 2048, 1])
        result = sheet.image()
        self.assertEqual(result.mode, "RGB")
        self.assertEqual(result.getpixel((1, 0)), (5, 5, 5))
        for code in range(len(KINDS)):
            self.assertEqual(result.getpixel((code, result.height - 1)), (code,) * 3)
        for invalid in (a.astype(float), a+16, np.ones((1, 2049), np.uint8),
                        np.ones((8192, 1), np.uint8)):
            with self.assertRaises(ValueError):
                sheet.place(invalid)

    def test_source_and_bank_specific_bindings(self):
        data = Sources()
        for bank, sid, directory, kind in (
                ("scene", 306, "paving", "floor"), ("world", 306, "ground", "grass"),
                ("scene", 571, "ground", "floor"), ("scene", 675, "paving", "cave"),
                ("world", 851, "surface", "road"), ("scene", 1284, "village", "object"),
                ("world", 2501, "travel", "person"), ("scene", 179, "ground", "water")):
            entry = dict(source=data.crc(bank, sid), image=f"art/{directory}/tile.png", width=144, height=72)
            if directory == "ground" and sid != 571:
                codes = classify_ground(data, bank, sid, (144, 72))
                self.assertEqual(np.unique(codes).tolist(), [KINDS.index(kind)])
            else:
                item, mask = binding(data, None, bank, sid, entry)
                self.assertIsNone(mask)
                self.assertEqual(KINDS[item["kind"]], kind)
                if sid == 1284:
                    self.assertEqual(item["lantern"], 2)
            entry["source"] ^= 1
            with self.assertRaisesRegex(ValueError, "Stale"):
                binding(data, None, bank, sid, entry)

    def test_marsh_banks_follow_the_painted_edge(self):
        class Marsh(Sources):
            def sprite(self, bank, sid):
                im = Image.new("RGBA", (36,18), (112,84,76,255))
                if sid in (636,637):
                    im.paste((96,104,56,255), (0,0,15,18))
                return Sprite(im,17,16)

        data = Marsh()
        with tempfile.TemporaryDirectory() as tmp:
            out = Writer(data,Path(tmp))
            for sid in (497,636,637,662):
                out.add("scene",sid,Sprite(Image.new("RGBA",(144,72),"white"),17,16,4),folder="paving")
            stone = Image.new("RGBA",(144,76),(102,76,52,255))
            stone.paste((60,58,53,255),(32,12,112,55))
            out.add("scene",495,Sprite(stone,17,17,4),folder="props")
            river = Image.new("RGBA",(144,76),(38,89,89,255))
            river.paste((60,58,53,255),(32,12,112,55))
            out.add("scene",494,Sprite(river,17,17,4),folder="props")
            out.finish("Marsh banks")
            pack = Pack(out.output)
            _,mask = binding(data,pack,"scene",495,pack.entries["scene",495])
            self.assertEqual(KINDS[mask[30,72]],"rock")
            self.assertEqual(KINDS[mask[60,72]],"soil")
            _,water = binding(data,pack,"scene",494,pack.entries["scene",494])
            self.assertEqual(KINDS[water[30,72]],"rock")
            self.assertEqual(KINDS[water[60,72]],"water")
            for sid in (497,636,637,662):
                record,mask = binding(data,pack,"scene",sid,pack.entries["scene",sid])
                self.assertEqual(KINDS[record["kind"]],"soil")
                if sid == 637:
                    self.assertTrue(np.all(mask[:,:60] == KINDS.index("grass")))
                    self.assertTrue(np.all(mask[:,60:] == KINDS.index("soil")))
                else:
                    self.assertIsNone(mask, "Keep both mud tiles and the puzzle marker intact")

    def test_indoor_materials_match_the_registered_kind(self):
        data = Sources()
        for sid,kind,finish in ((587,"floor","hearth"),(694,"floor","hearth"),(579,"floor","carpet"),
                                (572,"floor","carpet"),(575,"floor","carpet"),(576,"floor","wood"),
                                (578,"floor","stone"),(591,"floor","stone"),(675,"cave","ochre"),
                                (686,"cave","slate"),(2114,"cave","ochreFace"),(1867,"cave","slateFace"),
                                (531,"cave",None),(587,"object",None),(1702,"none",None)):
            record = dict(id=sid,kind=KINDS.index(kind),source=data.crc("scene",sid))
            item = interior_binding(data,record)
            self.assertEqual(item and item["finish"],finish)
            if item:
                self.assertEqual((item["id"],item["source"]),(sid,record["source"]))

        for sid,slope in ((893,1),(894,-1)):
            b = dict(id=sid,kind=KINDS.index("wall"),source=4,window=True)
            self.assertEqual(interior_binding(Panels(),b),
                             dict(id=sid,source=4,finish="paper",slope=slope))
            self.assertIsNone(interior_binding(data,b))
            image = Panels().sprite("scene",sid).image.resize((96,256), Image.Resampling.NEAREST)
            image.paste("black",(44,0,52,256))
            mask = paper_mask(Panels(),sid,image,4,slope)
            self.assertEqual(mask.shape,(128,48))
            self.assertFalse(mask[70:].any(), "The sill and lower plaster are opaque")
            self.assertFalse(mask[:,22:26].any(), "A dark mullion is opaque")
            self.assertGreater(opening_area(image,4,mask),opening_area(image,4))

    def test_floor_reflectance_and_wall_labels(self):
        self.assertEqual(len(PROPS), sum(map(len,PROP_GROUPS.values())))
        self.assertEqual({PROPS[sid] for sid in (1235,1236,1237)},{"bed"})
        self.assertEqual((PROPS[4026],PROPS[2448]),("gate","sconce"))
        self.assertEqual((PROPS[1402],PROPS[2291]),("autumn","blossoms"))
        for sid in range(572,576):
            self.assertEqual(floor_surface(sid,"carpet"),("mat",0))
        self.assertEqual(floor_surface(587,"hearth")[1],0)
        self.assertGreater(floor_surface(571,"stone")[1],floor_surface(576,"wood")[1])
        self.assertGreater(floor_surface(578,"stone")[1],floor_surface(569,"stone")[1])
        self.assertEqual(surface_family("scene",885,"building","wall",None),"gate")
        self.assertEqual(surface_family("scene",495,"props","rock",None),"marshGround")
        self.assertEqual(surface_family("world",3830,"props","object",None),"bed")
        self.assertEqual(surface_family("world",4800,"props","object",None),"props")
        for sid in (767,769,772,784,787):
            data = Sources()
            entry = dict(image="art/bamboo/post.png",source=data.crc("scene",sid))
            item,_ = binding(data,None,"scene",sid,entry)
            self.assertNotIn("window",item)
            if sid in (767,769,784):
                self.assertGreater(item["radius"],0)

    def test_contact_profiles_and_cutouts(self):
        for sign in (-1,1):
            wall = Image.new("RGBA",(40,110))
            for x in range(36):
                top = 2+(x if sign==1 else 35-x)//2
                wall.paste("white",(2+x,top,3+x,top+90))
            profile = contact_profile(wall,2,"wall",False)
            self.assertEqual(profile["face"],[2,89])
            self.assertEqual(profile["contact"][:2],[-1,-1])
            self.assertEqual(profile["sole"],108)
            self.assertEqual(opening_area(wall,2),0)
            self.assertEqual(contact_profile(wall.resize((80,220),Image.Resampling.NEAREST),4,"wall",False),
                             profile)
            wall.paste((0,0,0,0),(6,31,34,41))
            self.assertGreater(opening_area(wall,2),0)
            self.assertNotIn("face",contact_profile(wall,2,"wall",False))
        image = Image.new("RGBA",(20,32),"white")
        self.assertEqual(contact_profile(image,2,"tree",True),{"sole":31})
        relief = np.zeros((32,20,3),np.uint8)
        relief[20:,:,1] = 112
        relief[:,8,1] = 255
        self.assertEqual(contact_profile(image,2,"object",True,relief)["contact"],[19]*8+[-1]+[19]*11)
        empty = Image.new("RGBA",(8,12))
        self.assertEqual(contact_profile(empty,2,"wall",False),dict(sole=0,contact=[-1]*8))

    def test_turns_preserve_the_two_straight_runs_and_their_common_fold(self):
        x = np.arange(-12,13,.25)[None,:]
        for sid,turn in WALL_TURNS.items():
            top,foot,normal = corner_planes(sid,x,66)
            for edge in (x<-7.5,x>8.5):
                for plane in (top,foot):
                    np.testing.assert_allclose(np.diff(plane[edge]),normal[edge][1:]*.125,atol=1e-5)
            if turn in ("inside","outside"):
                mid = (x[0]>=0)&(x[0]<=1)
                self.assertEqual(len(np.unique(normal)),2)
                for line in (top,foot):
                    self.assertLess(np.max(np.abs(np.diff(line[0,mid]))),.16)
        top,foot,side = corner_planes(934,x,66)
        for a in (-10.,10.):
            p = np.where(x[0]==a)[0][0]
            direction = 1 if a<0 else -1
            self.assertEqual(side[0,p],direction)
            self.assertAlmostEqual(top[0,p],66.5+direction*a*.5-63.25)
            self.assertAlmostEqual(foot[0,p],66.5+direction*a*.5-(6.25 if a<0 else 5.25))

    def test_ceiling_ends_at_the_first_exposed_stone_in_each_column(self):
        blank,cap,wall = (0,0,0,0),(40,12,0,255),(148,83,36,255)
        pixels = np.uint8([[blank,cap],[cap,cap],[cap,wall],[wall,cap],[cap,wall]])
        np.testing.assert_array_equal(vault_ceiling(pixels),[[0,1],[1,1],[1,0],[0,0],[0,0]])

    def test_settlement_light_registration(self):
        data = Sources()
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            canvas = Image.new("RGBA", (400, 400), (99, 55, 16, 255))
            writer = Writer(data, root/"originals")
            for sid in WINDOWS:
                writer.add("world", sid, Sprite(canvas, 48, 74, 4), folder="overworld")
            writer.finish("windows")
            pack = Pack(writer.output)
            for sid, points in WINDOWS.items():
                entry = pack.entries["world", sid]
                item, mask = binding(data, pack, "world", sid, entry)
                self.assertTrue(item["settlement"])
                self.assertEqual(item["lights"], [[x-48, y-74] for x, y in points])
                self.assertIsNone(mask)
            entry = pack.entries["world", 1422]
            canvas.putpixel((32*4, 48*4), (0, 0, 0, 0))
            canvas.save(pack.root/entry["image"], lossless=True)
            with self.assertRaisesRegex(ValueError, "Unregistered light on MMAP 1422"):
                binding(data, pack, "world", 1422, entry)

    def test_world_surface_bindings(self):
        data = Sources()
        for ids, material, flag in (
                (range(701,732), "sand", None), ((732,733,908,909), "snow", None),
                (range(839,846), "object", "flat"), (range(851,873), "road", "bridge")):
            for sid in ids:
                entry = dict(source=data.crc("world", sid), image="art/surface/overlay.webp")
                item, mask = binding(data, None, "world", sid, entry)
                self.assertIsNone(mask)
                self.assertEqual(KINDS[item["kind"]], material)
                if flag:
                    self.assertTrue(item[flag])

    def test_snow_and_sand_contacts_leave_the_raised_rock_visible(self):
        for sid, color in ((1204, (231,235,249)), (1209, (217,159,95))):
            canvas = Image.new("RGBA", (240,160), color)
            draw = ImageDraw.Draw(canvas)
            draw.rectangle((90,20,150,144), fill=(65,49,34))
            field = relief_field(canvas,4,sid)
            self.assertEqual(field[20,15,1], 0, "Skyline must keep the painting")
            self.assertEqual(field[68,60,1], 0, "A dark rock face must stay solid")
            self.assertGreater(field[78,15,1], 220, "Blend the painted margin at the base")
            self.assertFalse(field[:,:,2].any(), "No water sparkle on the rocks")

    def test_courtyard_trees_do_not_blend_into_the_lawn(self):
        lawn = (101,122,61,255)
        canvas = Image.new("RGBA",(240,128))
        draw = ImageDraw.Draw(canvas)
        draw.polygon([(0,75),(120,26),(239,75),(120,127)],fill=lawn)
        draw.ellipse((8,18,44,65),fill=lawn)
        field = relief_field(canvas,4,1392)
        self.assertEqual(field[20,13,1],0, "Preserve the green crown outside the courtyard")
        self.assertGreater(field[60,60,1],180, "Blend the green edge of the ground")

    def test_dune_relief_covers_the_material_sample_at_both_densities(self):
        canvas = Image.new("RGBA",(120,80))
        for x in range(10,100,2):
            # Only the material pass's nearest tap crosses the alpha
            # threshold. Filtering it alone would drop these contacts.
            canvas.putpixel((x+1,41),(206,155,86,190))
        field = relief_field(canvas,4,1179)
        self.assertTrue((field[20,5:50,1]==255).all())
        self.assertTrue((field[19,:,1]==0).all())

    def test_relief_channels_follow_opaque_footprints(self):
        canvas = Image.new("RGBA", (240, 128), (255, 100, 12, 0))
        draw = ImageDraw.Draw(canvas)
        draw.polygon([(0, 67), (120, 7), (239, 67), (120, 127)], fill=(110, 123, 44, 255))
        draw.rectangle((80, 33, 160, 90), fill=(42, 143, 170, 255))
        field = relief_field(canvas, 4, 1397)
        self.assertEqual(field.shape, (64, 120, 3))
        self.assertEqual(field.dtype, np.uint8)
        self.assertEqual(field[0, 0].tolist(), [0, 0, 0])
        self.assertEqual(field[32, 60].tolist(), [0, 0, 255])
        self.assertGreater(int(field[60, 60, 1]), 192)
        tree = relief_field(canvas, 4, 1008, tree=True)
        self.assertGreater(int(tree[:, :, 0].max()), 12)
        self.assertFalse(tree[:, :, 1:].any())
        atlas = MaskSheet(relief=True)
        self.assertEqual(atlas.place(field), [0, 0, 120, 64])
        self.assertEqual(atlas.place(field.copy()), [0, 0, 120, 64])
        self.assertEqual(atlas.place(tree), [120, 0, 120, 64])
        np.testing.assert_array_equal(np.asarray(atlas.image())[:, :120, :], field)
        with self.assertRaises(ValueError):
            atlas.place(tree[:, :, 0])

    def test_meadow_can_be_replaced_without_changing_other_fields(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for name in ("fields", "light", "weather-details", "cavern-fields"):
                Image.new("RGB", (144, 144), (92, 127, 136)).save(root / f"guide-{name}.png")
            before = dict(texture_fields(root))
            grass = Image.new("RGB", (144, 144), (80, 110, 48))
            ImageDraw.Draw(grass).rectangle((18, 37, 105, 72), fill=(110, 152, 57))
            grass.save(root / "guide-meadow.png")
            after = dict(texture_fields(root))
            self.assertEqual(before.keys(), after.keys())
            self.assertEqual([k for k in before if before[k].tobytes() != after[k].tobytes()], ["meadow.png"])
            field = after["meadow.png"]
            self.assertEqual(field.size, (512, 512))
            self.assertEqual(field.mode, "RGB")
            self.assertGreater(np.asarray(field)[:, :, 1].std(), 5)

    def test_reusable_zip_has_no_private_inputs(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for name in ("guide-fields", "guide-light", "guide-weather-details", "guide-cavern-fields",
                         "dragon-materials"):
                Image.new("RGB", (144, 144), (92, 127, 136)).save(root / (name+".png"))
            sheet = Image.new("RGBA", (1254, 1254))
            draw = ImageDraw.Draw(sheet)
            for y in (215, 560, 800, 1100):
                for x in (160, 470, 780, 1100):
                    draw.rectangle((x-26, y-16, x+26, y+16), fill="gold")
            sheet.save(root/"guide-accents.png")
            data = Panels()
            writer = Writer(data, root/"local")
            for bank, sid, art in (("scene", 179, "ground"), ("scene", 1177, "hedge"),
                                   ("world", 21, "ground"), ("world", 22, "ground"),
                                   ("world", 1008, "forest"),
                                   ("world", 4131, "inventory"), ("battle", 179, "ground")):
                sprite = Sprite(data.sprite(bank, sid).image.resize((144, 72)), 17, 16, 4)
                writer.add(bank, sid, sprite, folder=art)
            panel = data.sprite("scene",893).image.resize((96,256),Image.Resampling.NEAREST)
            writer.add("scene",893,Sprite(panel,11,66,4),folder="building")
            writer.add("scene",2475,Sprite(Image.new("RGBA",(44,132),"white"),4,45,4),folder="props")
            writer.finish("demo")
            target = root/"kit"
            target.mkdir()
            (target/"private.002").write_bytes(b"private")
            pack = Pack(writer.output)
            result = bake_kit(data, pack, root, target, archive=True)
            self.assertEqual((result["world"],result["scene"],result["masks"],result["relief"],result["panes"]),
                             (3,4,1,1,1))
            expected = {"biomes/"+name+".png" for name in
                        ("accents canopy cloud dunes glints lotus masks meadow mist powder rims waves "
                         "ridges frost foam puddles relief crag slate ochre embers panes").split()}
            expected.update(("biomes/BIOMES.md", "biomes/PORTING.md", "biomes/biome.json",
                             "biomes/interiors.json", "biomes/surfaces.json"))
            with ZipFile(root/"kit.zip") as z:
                self.assertEqual(Counter(z.namelist()), Counter(expected))
                for name in z.namelist():
                    self.assertEqual(z.read(name), (target / Path(name).name).read_bytes())
                index = json.loads(z.read("biomes/biome.json"))
                self.assertEqual(json.loads(z.read("biomes/interiors.json"))["scene"],
                                 [dict(id=893,source=data.crc("scene",893),finish="paper",slope=1)])
                surfaces = json.loads(z.read("biomes/surfaces.json"))
                self.assertEqual(surfaces["density"],2)
                self.assertEqual([s["id"] for s in surfaces["world"]],[21,22,1008])
                self.assertEqual(surfaces["world"][-1]["size"],[72,36])
                self.assertEqual(surfaces["scene"][1]["pane"],[0,0,48,128])
                self.assertEqual(surfaces["scene"][-1]["mount"],dict(limit=7,on=[[859,-14,11],[860,-14,11]]))
            self.assertEqual(index["world"][0]["mask"], index["world"][1]["mask"])
            self.assertEqual(index["world"][2]["relief"], [0, 0, 72, 36])
            self.assertTrue(index["scene"][0]["pond"])
            self.assertTrue(index["scene"][2]["aquatic"])
            self.assertNotIn("battle", index)
            self.assertEqual(index["tile"], [36, 18])
            self.assertEqual(index["materials"], list(KINDS))
            before = (root/"kit.zip").read_bytes()
            bake_kit(data, pack, root, target, archive=True)
            self.assertEqual(before, (root/"kit.zip").read_bytes())
            # Hand-edited settings survive even when the selected tiles have no interior rows.
            interiors = target / "interiors.json"
            settings = {"wood": 0, "partition": 51}
            interiors.write_text(json.dumps({**json.loads(interiors.read_bytes()), "roomLighting": settings}))
            partial = root/"subset"
            catalog = numbered(pack,partial,biomes=target,banks=["scene"],ids=[179])
            self.assertEqual(catalog["biomes"],{"scene":1})
            self.assertEqual(Tiles(partial).environment(179)["material"],"water")
            self.assertTrue(Tiles(partial).environment(179)["pond"])
            self.assertIsNone(Tiles(partial).environment(1177))
            self.assertFalse((partial/"biomes/relief.png").exists())
            self.assertFalse((partial/"biomes/panes.png").exists())
            self.assertFalse((partial/"biomes/private.002").exists())
            (partial/"biomes/private.002").write_bytes(b"private")
            archive_numbered(partial,root/"numbered.zip")
            with ZipFile(root/"numbered.zip") as z:
                self.assertFalse(any("private" in name for name in z.namelist()))
                self.assertIn("biomes/PORTING.md",z.namelist())
                self.assertEqual(json.loads(z.read("biomes/interiors.json"))["roomLighting"], settings)
                surface = json.loads(z.read("biomes/surfaces.json"))
                self.assertEqual([r["id"] for r in surface["scene"]],[179])
                self.assertFalse(surface["world"])
            # The synthetic WMP has different source bytes despite sharing an ID.
            with self.assertRaisesRegex(ValueError,"source CRC"):
                numbered(pack,root/"mismatch",biomes=target,banks=["battle"])
            pack.entries["battle",179]["source"] = data.crc("scene",179)
            matched = numbered(pack,root/"combat",biomes=target,banks=["battle"])
            self.assertEqual(matched["biomes"],{"battle":1})
            self.assertTrue(Tiles(root/"combat","wmp").environment(179)["pond"])
            # Replacing just the SMP art cannot remove a matching WMP binding.
            pack.entries["scene",179]["source"] ^= 1
            both = numbered(pack,root/"both",biomes=target,banks=["scene","battle"])
            self.assertEqual(both["biomes"],{"scene":3,"battle":1})
            self.assertTrue(Tiles(root/"both","wmp").environment(179)["pond"])
            self.assertIsNone(Tiles(root/"both").environment(179))
            self.assertEqual(Tiles(root/"both").environment(893)["finish"],"paper")
            self.assertTrue((root/"both/biomes/panes.png").is_file())
            pack.entries["scene",179]["source"] ^= 1
            # The optional donor is a flat four-bay surface. A premade
            # isometric block or a partial outline would change coverage.
            folder = root/"assets/resource"
            folder.mkdir(parents=True)
            with ZipFile(folder/"kit-mountain-cave.zip","w") as z:
                z.writestr("kit_schema.txt","biome-kit-v5")
                z.writestr("index.txt","50:0,0")
                with z.open("50.webp","w") as f:
                    Image.new("RGB",(512,208),"sienna").save(f,"WEBP",lossless=True)
            with self.assertRaises(ValueError):
                Kits(root).face("mountain-cave",50,(128,208))
            bake_kit(data,pack,root,target,archive=True,kits=root)
            with ZipFile(root/"kit.zip") as z:
                self.assertEqual(set(z.namelist()),expected|{"biomes/basalt.png"})
                self.assertTrue(json.loads(z.read("biomes/interiors.json"))["basalt"])
