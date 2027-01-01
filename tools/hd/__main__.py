"""Inspect original maps, prepare reusable artwork, and test Dragon additions."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory

from .layout import folder, install_folder
from .legacy import GameData
from .numbered import archive_numbered, numbered, village_sample
from .pack import Pack, Writer, checked_path, merge, write_changed, write_json
from .usage import neighbors, usage


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--game", default=Path(os.getenv("KYS_GAME", "game-data")), type=Path)
    commands = p.add_subparsers(dest="command", required=True)
    audit = commands.add_parser("audit", help="measure static picture reuse across all scenes")
    audit.add_argument("destination", type=Path)
    audit.add_argument("--pack", type=Path)
    audit.add_argument("--reference", type=int, default=70)
    verify = commands.add_parser("verify-scenes", help="rebuild every original map using baseline PNGs only")
    verify.add_argument("numbered",type=Path)
    verify.add_argument("destination",type=Path)
    verify.add_argument("--density",type=int,choices=(1,2,4),default=1)
    verify.add_argument("--audit-only",action="store_true",help="validate all pictures and placements without rendering")
    world = commands.add_parser("verify-world",help="check MMAP geometry, road joins and player occlusion")
    world.add_argument("numbered",type=Path)
    world.add_argument("destination",type=Path)
    world.add_argument("--native",type=Path,help="compare desktop world frames at 4× the recorded viewport")
    world.add_argument("--audit-only",action="store_true",help="write the report without neighborhood previews")
    atlas = commands.add_parser("world-atlas",help="inspect every used MMAP picture in its surroundings")
    atlas.add_argument("numbered",type=Path)
    atlas.add_argument("destination",type=Path)
    context = commands.add_parser("context", help="find all uses and neighbors of an old picture")
    context.add_argument("bank", choices=["scene","battle","world"])
    context.add_argument("id", type=int)
    for name in ("check","baseline","numbered","sample","export","stage"):
        cmd = commands.add_parser(name)
        cmd.add_argument("pack", type=Path)
        if name not in ("check","stage"):
            cmd.add_argument("destination", type=Path)
        if name in ("numbered","sample"):
            cmd.add_argument("--dragon", action="store_true", help="also include optional Dragon art")
        if name in ("numbered", "export"):
            cmd.add_argument("--biomes", type=Path, help="include matching biome metadata and textures")
        if name == "export":
            cmd.add_argument("--animations", type=Path, help="include eight-frame map sequences from kys_tile_baker")
        if name == "numbered":
            cmd.add_argument("--bank", action="append", default=[])
            cmd.add_argument("--ids", type=int, nargs="+")
            mode = cmd.add_mutually_exclusive_group()
            mode.add_argument("--fill-local", action="store_true", help="private local extraction of missing originals")
            mode.add_argument("--zip", action="store_true", help="also produce an art-only archive")
    palette = commands.add_parser("palette",help="count DOS palette indices in original RLE pictures")
    palette.add_argument("bank")
    palette.add_argument("first",type=int)
    palette.add_argument("last",type=int,nargs="?",help="inclusive end ID")
    palette.add_argument("--indices",nargs=2,type=int,metavar=("LOW","HIGH"))
    palette.add_argument("--save",type=Path,help="write counts, palette and record CRCs to JSON")
    items = commands.add_parser("original-items",help="verify the DOS inventory against a supplied local ZIP")
    items.add_argument("archive",type=Path)
    items.add_argument("destination",type=Path)
    guide = commands.add_parser("compare-items",help="compare the HD pack to the R records and DOS artwork")
    guide.add_argument("pack",type=Path)
    guide.add_argument("destination",type=Path)
    guide.add_argument("--original-kys",type=Path,help="optional local original KYS DOS folder including RANGER and MMAP")
    guide.add_argument("--native",type=Path,help="verify 3200x1800 --item-sheets HD captures")
    guide.add_argument("--classic",type=Path,help="verify 3200x1800 --item-sheets classic captures")
    review = commands.add_parser("review-fighters",help="compare fighter collections without installing replacements")
    review.add_argument("destination",type=Path)
    review.add_argument("--kits",type=Path,required=True)
    fighters = commands.add_parser("fighters",help="import published, name-matched Dragon battle poses")
    fighters.add_argument("destination",type=Path)
    fighters.add_argument("--kits",type=Path,required=True,help="local Reimagined checkout")
    fighters.add_argument("--pixel-kits",type=Path,help="optional pre-HD ZIPs to verify renamed attack strips")
    fighters.add_argument("--redraws",type=Path,help="local registered PNG sheets and their NNN.json timelines")
    fighters.add_argument("--baker",type=Path,default=Path("build/Release/kys_fighter_baker.exe"))
    fighters.add_argument("--zip",action="store_true")
    portraits = commands.add_parser("portraits", help="bake named and guarded Dragon portraits")
    portraits.add_argument("destination", type=Path)
    portraits.add_argument("--kits", type=Path, required=True, help="local Reimagined checkout")
    portraits.add_argument("--masters", type=Path, default=Path("assets/masters/dragon-portraits"))
    portraits.add_argument("--baker", type=Path, default=Path("build/Release/kys_fighter_baker.exe"))
    portraits.add_argument("--zip", action="store_true")
    for command in (fighters, portraits):
        command.add_argument("--feng-qingyang", type=Path, help="separate Reimagined H740/F740 kit at 2a6821c4")
    faces = commands.add_parser("review-portraits", help="audit and compare numbered, role and dialogue portraits")
    faces.add_argument("pack", type=Path)
    faces.add_argument("destination", type=Path)
    faces.add_argument("--fighters", type=Path, help="include the checked WMP stance for each head")
    faces.add_argument("--native", type=Path, help="verify desktop --portrait-sheets at 3200x1800")
    effects = commands.add_parser("effects",help="render Dragon EFT frames and optional impact metadata")
    effects.add_argument("destination",type=Path)
    effects.add_argument("--masters",type=Path,default=Path("assets/masters"))
    effects.add_argument("--baker",type=Path,default=Path("build/Release/kys_effect_baker.exe"))
    effects.add_argument("--zip",action="store_true")
    gallery = commands.add_parser("review-combat",help="inspect named poses, motion and optional native replays")
    gallery.add_argument("fighters",type=Path)
    gallery.add_argument("destination",type=Path)
    gallery.add_argument("--vfx",type=Path)
    gallery.add_argument("--captures",nargs=4,type=Path,metavar=("ORIGINAL","FIGHTERS","VFX","EXTRAS"))
    gallery.add_argument("--flags",type=Path,help="private list of additional fighter art checks")
    gallery.add_argument("--kits",type=Path,help="show published poses for review, including rejected matches")
    # Used once for the original Dragon kit. No longer part of the build or export workflow.
    kit = commands.add_parser("biomes")
    kit.add_argument("pack",type=Path)
    kit.add_argument("destination",type=Path)
    kit.add_argument("--masters",type=Path,default=Path("assets/masters"))
    kit.add_argument("--kits",type=Path,help="use the published Reimagined basalt elevation for hot cave walls")
    kit.add_argument("--zip",action="store_true")
    tour = commands.add_parser("review-biomes",help="compare native lighting, weather and scene depth offline")
    tour.add_argument("kit", type=Path)
    tour.add_argument("destination", type=Path)
    tour.add_argument("--cli", type=Path, help="desktop kys_cli executable")
    tour.add_argument("--movies", action="store_true", help="encode timed SDL sequences with FFmpeg")
    maps = commands.add_parser("review-battles",help="compare WMP layouts with the desktop renderer")
    maps.add_argument("pack",type=Path)
    maps.add_argument("kit",type=Path)
    maps.add_argument("destination",type=Path)
    maps.add_argument("--cli",type=Path,default=Path("build/Release/kys_cli.exe"))
    maps.add_argument("--existing",type=Path,help="read a previously captured preset directory prefix")
    builder = commands.add_parser("bake", help="build from local art inputs")
    builder.add_argument("destination",type=Path)
    builder.add_argument("--kits",type=Path,required=True,help="path to a local Reimagined checkout")
    builder.add_argument("--masters",type=Path,default=Path("assets/masters"))
    builder.add_argument("--font", type=Path, required=True, help="path to a CJK brush font")
    builder.add_argument("--dragon",action="store_true",help="include connected scenery and painted lighting")
    combine = commands.add_parser("merge")
    combine.add_argument("destination", type=Path)
    combine.add_argument("sources", nargs="+", type=Path)
    commands.metavar = "{" + ",".join(name for name in commands.choices if name != "biomes") + "}"
    return p


def bake(data, opts):
    from .actions import bake_actions
    from .architecture import bake_walls
    from .bamboo import bamboo
    from .biome import Kits, structures
    from .collections import bake_collections, bake_entrances, reuse
    from .characters import bake_cast, scene_redraws
    from .inventory import bake_inventory
    from .overworld import bake_overworld, register_shared_frames
    from .standards import bake_standards
    from .travelers import bake_travelers
    from .world_surface import bake_world_surface
    from .surfaces import bake_ground
    from .terrain import bake_terrain
    from .village import village

    target = opts.destination
    with TemporaryDirectory() as scratch:
        out = Writer(data, target if opts.dragon else Path(scratch))
        kits = Kits(opts.kits)
        bake_terrain(data,out,opts.masters,kits)
        structures(data,out,kits)
        bake_ground(data,out,opts.masters)
        redraws = scene_redraws(opts.masters)
        bake_collections(data,out,opts.masters,redraws=redraws)
        bake_entrances(out,opts.masters)
        bamboo(data,out,opts.masters)
        village(data,out,opts.masters,kits)
        bake_overworld(data,out,opts.masters)
        bake_world_surface(data,out,opts.masters)
        bake_travelers(data,out,opts.masters)
        bake_walls(data,out,opts.masters,kits)
        bake_inventory(data,out,opts.masters,opts.font)
        bake_cast(data,out,opts.masters,redraws=redraws)
        bake_standards(data,out,opts.masters,opts.font)
        bake_actions(data,out,opts.masters,opts.font)
        reuse(data,out,"scene","scene",range(len(data.bank["scene"])))
        # Fighter directions and timing require a separately reviewed mapping.
        reuse(data,out,"scene","battle",[*range(2501),*range(3501,len(data.bank["battle"]))])
        reuse(data,out,"scene","world",range(3501,len(data.bank["world"])))
        register_shared_frames(data,out)
        if opts.dragon:
            from .landscape import landscape
            landscape(out,opts.masters)
        out.finish("KYS Dragon")
        if not opts.dragon:
            Pack(out.output).baseline(target, data)
    return Pack(target).check(data)


def run(opts):
    cmd = opts.command
    if cmd == "review-biomes":
        from .environment_review import review
        return review(opts.game,opts.kit,opts.destination,opts.cli,opts.movies)
    if cmd == "world-atlas":
        from .world_atlas import atlas
        return atlas(opts.game/"resource",opts.numbered,opts.destination)
    if cmd == "verify-world":
        from .verify_world import verify_world
        return verify_world(GameData(opts.game),opts.numbered,opts.destination,opts.audit_only,opts.native)
    if cmd == "verify-scenes":
        from .verify import scenes
        return scenes(GameData(opts.game),opts.numbered,opts.destination,opts.density,opts.audit_only)
    if cmd == "palette":
        from .palette import report
        last = opts.last if opts.last is not None else opts.first
        if not 0 <= opts.first <= last or (opts.indices and not 0 <= opts.indices[0] <= opts.indices[1] <= 255):
            raise ValueError("Invalid picture or palette range")
        span = range(opts.indices[0],opts.indices[1]+1) if opts.indices else None
        result = report(GameData(opts.game),opts.bank,range(opts.first,last+1),span)
        if opts.save:
            write_json(opts.save,result)
        return {k:v for k,v in result.items() if k!="frames"}
    if cmd == "original-items":
        from .originals import originals
        return originals(GameData(opts.game),opts.archive,opts.destination)
    if cmd == "review-fighters":
        from .fighter_review import review
        return review(GameData(opts.game),opts.kits,opts.destination)
    if cmd == "fighters":
        from .fighter_import import bake_fighters
        return bake_fighters(GameData(opts.game),opts.kits,opts.destination,opts.baker,opts.zip,opts.pixel_kits,
                             opts.redraws,opts.feng_qingyang)
    if cmd == "portraits":
        from .portraits import bake_portraits
        return bake_portraits(GameData(opts.game),opts.kits,opts.destination,opts.masters,opts.baker,opts.zip,
                              opts.feng_qingyang)
    if cmd == "effects":
        from .effects import bake_effects
        return bake_effects(GameData(opts.game),opts.destination,opts.masters,opts.baker,opts.zip)
    if cmd == "review-combat":
        from .combat_review import review
        paths = dict(zip(("Original","Fighters","Fighters + VFX","All layers"),opts.captures)) if opts.captures else None
        return review(GameData(opts.game),opts.fighters,opts.destination,opts.vfx,paths,opts.flags,opts.kits)
    if cmd == "audit":
        report = usage(GameData(opts.game),Pack(opts.pack) if opts.pack else None,opts.reference)
        write_json(opts.destination,report)
        return report["summary"]
    if cmd == "context":
        return neighbors(GameData(opts.game),opts.bank,opts.id)
    if cmd == "merge":
        packs = [Pack(path) for path in opts.sources]
        data = GameData(opts.game) if any(p.manifest["version"] == 1 for p in packs) else None
        return merge(packs, opts.destination, "KYS Dragon", data)
    if cmd == "bake":
        return bake(GameData(opts.game),opts)
    pack = Pack(opts.pack)
    if cmd == "review-portraits":
        from .portrait_review import review
        return review(GameData(opts.game), pack, opts.destination,
                      fighters=Pack(opts.fighters) if opts.fighters else None, native=opts.native)
    if cmd == "review-battles":
        from .battle_review import review
        return review(GameData(opts.game),opts.kit,pack,opts.destination,opts.cli,opts.existing)
    if cmd == "biomes":
        from .biome_kit import bake_kit
        return bake_kit(GameData(opts.game),pack,opts.masters,opts.destination,opts.zip,kits=opts.kits)
    if cmd == "compare-items":
        from .inventory import comparison
        return comparison(GameData(opts.game),pack,opts.destination,historical=opts.original_kys,
                          native=opts.native,classic=opts.classic)
    if cmd == "baseline":
        data = GameData(opts.game) if pack.manifest["version"] == 1 else None
        return pack.baseline(opts.destination, data)
    if cmd == "numbered":
        data = GameData(opts.game) if opts.fill_local else None
        if (pack.manifest["version"] == 1 and (opts.game / "kysmod.ini").is_file()
                and any(b.startswith("fight/") for b in pack.manifest["banks"])):
            pack.frames = (data or GameData(opts.game)).fight_frames()
        result = numbered(pack,opts.destination,banks=opts.bank,ids=opts.ids,dragon=opts.dragon,biomes=opts.biomes,
                          fill=data)
        if opts.zip:
            archive_numbered(opts.destination,opts.destination.with_name(opts.destination.name+".zip"))
        return result
    if cmd == "sample":
        return village_sample(pack,GameData(opts.game),opts.destination,dragon=opts.dragon)
    data = GameData(opts.game)
    report = pack.check(data)
    if report["mismatches"]:
        raise ValueError(f"Changed source pictures: {report['mismatches'][:10]}")
    if cmd == "stage":
        banks = set(pack.manifest["banks"])
        output = opts.game / install_folder(banks)
        groups = {folder(b) for b in banks}
        if {"scene", "battle"} <= banks:
            groups.add("fight/stances")
        if "world" in banks:
            groups.add("item")
        if output.exists() and (output.name != "resource" or (output/"pack.json").exists()
                                or any((output / group).exists() for group in groups)):
            raise ValueError(f"Existing directory {output}. Select another pack at launch.")
        with TemporaryDirectory() as temp:
            scratch = Path(temp)
            if pack.manifest["version"] == 1:
                merge([pack], scratch / "converted", pack.manifest.get("label", "KYS Dragon"), data)
                pack = Pack(scratch / "converted")
            for name, source in pack.release_files(data, scratch).items():
                write_changed(checked_path(output, name), source.read_bytes())
    if cmd == "export":
        pack.export(opts.destination, biomes=opts.biomes, data=data, animations=opts.animations)
    return report


def main():
    args = parser()
    try:
        print(json.dumps(run(args.parse_args()),ensure_ascii=True,indent=2))
    except (OSError,ValueError,KeyError) as exc:
        args.error(str(exc))


if __name__ == "__main__":
    main()
