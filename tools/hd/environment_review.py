"""Build a private, offline comparison from deterministic native SDL captures."""
from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from .legacy import GameData
from .pack import checked_path, write_changed, write_json

# Keep every view tied to one reproducible step of an ordinary command route.
TOUR = {
    "village": {14: "Lotus pond", 3: "Guest room", 12: "Inner court", 16: "Rose hedge", 18: "Garden gate"},
    "world": {33: "Forest camp", 50: "Palm coast", 65: "Snow pass", 75: "Dunes",
              57: "River bridge", 18: "Cliff road", 7: "Twin spires", 42: "Lakeside pagoda",
              24: "Pine valley", 6: "Village road"},
}
PRESETS = {
    "original": ("HD baseline", ""),
    "golden": ("Golden hour", "--light golden --weather clear"),
    "day": ("Day", "--light day --weather clear"),
    "local": ("Local weather", "--light golden --weather auto"),
    "night": ("Moonlight", "--light night --weather clear"),
    "rain": ("Rain", "--light day --weather rain"),
    "storm": ("Thunderstorm", "--light golden --weather storm"),
    "lanterns": ("Night rain", "--light night --weather rain"),
    "light-only": ("Golden · no details", "--light golden --weather clear --no-details"),
    "no-mirror": ("Night rain · no reflections", "--light night --weather rain --no-reflections"),
}
SWEEPS = {"original": ("base", 0), "local": ("auto", 2100), "lanterns": ("night", 1250)}
# (name, route, step, preset, frame count, native clock interval in ms)
CLIPS = (
    ("lanterns", "village", 14, "lanterns", 125, 40),
    ("camp", "world", 33, "night", 125, 40),
    ("storm", "world", 33, "storm", 125, 40),
    ("alpine", "world", 65, "local", 100, 40),
    ("shore", "world", 50, "golden", 100, 40),
    ("sands", "world", 75, "local", 100, 40),
    ("cycle", "village", 14, "cycle", 240, 3000),
)


def flags_for(preset):
    return ("--light cycle --weather clear" if preset == "cycle" else PRESETS[preset][1]).split()


def check_environment(row, preset, time):
    """A matching camera alone cannot detect ignored command-line options."""
    if preset == "original":
        if "environment" in row:
            raise ValueError("Unexpected effects on the HD baseline")
        return
    flags = flags_for(preset)
    weather = flags[flags.index("--weather")+1]
    allowed = ("clear", "mist", "dust", "snow") if weather == "auto" else (weather,)
    if weather == "auto" and time >= 240_000:
        allowed += ("rain", "storm")
    env = row.get("environment", {})
    if (env.get("timeMs") != time or env.get("weather") not in allowed or
            env.get("light") != flags[flags.index("--light")+1] or
            env.get("reflections") is not ("--no-reflections" not in flags) or
            env.get("details") is not ("--no-details" not in flags)):
        raise ValueError(f"Wrong environment for {preset} in {row.get('file')}")


def captures(cli, game, kit, work, movies):
    """Run each replay with its own new capture folder and disposable saves."""
    def run(name, route, steps, preset, time=2300, scenes=False, frames=1, interval=40):
        args = [cli.resolve(), "--mod", game, "--save-dir", work/"slots",
                "--run", Path("examples")/(route+".jsonl"), "--capture", work/name,
                "--steps", ",".join(map(str, steps)), "--size", "960x540" if scenes else "1600x900"]
        if preset != "original":
            args.extend(["--biomes", kit, "--at-ms", str(time), *flags_for(preset)])
        else:
            args.append("--no-biomes")
        if scenes:
            args.append("--scene-views")
        if frames > 1:
            args.extend(["--ambient-frames", str(frames), "--interval-ms", str(interval)])
        subprocess.run(args, check=True, stdout=subprocess.DEVNULL)

    for preset in PRESETS:
        for route, steps in TOUR.items():
            run(f"env-review-{preset}-{route}", route, sorted(steps), preset)
    for preset, (name, tick) in SWEEPS.items():
        run("env-scenes-"+name, "village", [3], preset, tick, scenes=True)
    if movies:
        for name, route, step, preset, count, interval in CLIPS:
            run("env-film-"+name, route, [step], preset, 0 if name=="cycle" else 2300,
                frames=count, interval=interval)


def rows(folder):
    return [json.loads(line) for line in (folder/"frames.jsonl").read_text("utf-8").splitlines()]


def identity(row):
    """Compare gameplay, camera, player, resolution and the complete scene depth digest."""
    return {key:value for key,value in row.items() if key not in ("file", "environment", "renderer", "render", "drawMs")}


def copy_frame(folder, row, destination, records, key):
    actual = identity(row)
    if records.setdefault(key, actual) != actual:
        raise ValueError(f"Native state or depth changed at {key} in {folder}")
    source = checked_path(folder, row["file"])
    if source.suffix != ".png":
        raise ValueError(f"Expected PNG capture in {folder}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, destination)


def encode(folder, target, first, count, interval, preset):
    sequence = rows(folder)
    if len(sequence)!=count:
        raise ValueError(f"Wrong frame count in {folder}")
    start = 0 if preset=="cycle" else 2300
    for i,row in enumerate(sequence):
        check_environment(row, preset, (start+i*interval)%86400000)
        if identity(row)!=first:
            raise ValueError(f"Gameplay changed in {folder} at frame {i}")
    # SDL provides every frame. No interpolation, synthetic motion or audio.
    cmd = ["ffmpeg", "-v", "error", "-nostdin", "-f", "image2pipe", "-framerate", "25",
           "-c:v", "png", "-i", "pipe:0", "-an", "-c:v", "libx264", "-threads", "6",
           "-pix_fmt", "yuv420p", "-crf", "16", "-movflags", "+faststart", "-n", target]
    with subprocess.Popen(cmd, stdin=subprocess.PIPE) as proc:
        for row in sequence:
            proc.stdin.write(checked_path(folder, row["file"]).read_bytes())
        proc.stdin.close()
        if proc.wait():
            raise ValueError(f"Video encoding failed for {folder}")
    return [row["environment"]["timeMs"] for row in sequence]


def assemble(data, work, destination, movies=False):
    """Validate matching viewpoints before publishing the private local page."""
    destination.mkdir(parents=True, exist_ok=False)
    records, tours, scenes, clips = {}, {}, {}, []
    for preset in PRESETS:
        for route, expected in TOUR.items():
            folder = work/f"env-review-{preset}-{route}"
            frames = rows(folder)
            if [r["step"] for r in frames]!=sorted(expected):
                raise ValueError(f"Unexpected steps in {folder}")
            for row in frames:
                check_environment(row, preset, 2300)
                step = row["step"]
                key = f"{route}-{step}"
                path = f"views/{key}/{preset}.png"
                copy_frame(folder, row, destination/path, records, key)
                view = tours.setdefault(key, dict(id=key, label=expected[step], route=route, step=step, frames={}))
                view["frames"][preset] = dict(image=path, **row.get("environment", {}))
    for preset,(name,tick) in SWEEPS.items():
        folder = work/("env-scenes-"+name)
        frames = [r for r in rows(folder) if "sceneView" in r]
        if [r["sceneView"]["id"] for r in frames]!=list(range(len(data.scenes))):
            raise ValueError(f"Missing or repeated subscene in {folder}")
        for row in frames:
            check_environment(row, preset, tick)
            if not isinstance(row["sceneView"].get("depthCrc"),int):
                raise ValueError(f"Missing subscene depth checksum in {folder}")
            sid = row["sceneView"]["id"]
            key = f"scene-{sid:03}"
            path = f"scenes/{key}/{preset}.png"
            copy_frame(folder, row, destination/path, records, key)
            scene = scenes.setdefault(key, dict(id=key, label=data.names[sid], frames={}))
            scene["frames"][preset] = dict(image=path, **row.get("environment", {}))
    if movies:
        for name, route, step, preset, count, interval in CLIPS:
            key = f"{route}-{step}"
            folder = work/("env-film-"+name)
            path = name+".mp4"
            times = encode(folder, destination/path, records[key], count, interval, preset)
            if preset!="cycle":
                still = destination/tours[key]["frames"][preset]["image"]
                if (folder/f"{step:04}.png").read_bytes()!=still.read_bytes():
                    raise ValueError(f"Clip does not start at its still in {folder}")
            clips.append(dict(id=key, preset=preset, file=path, times=times, interval=interval, fps=25))
    ordered = [tours[f"{route}-{step}"] for route in TOUR for step in TOUR[route]]
    gallery = dict(tour=ordered, scenes=list(scenes.values()), clips=clips, records=records,
                   choices={k:v[0] for k,v in PRESETS.items()})
    write_json(destination/"review.json", gallery)
    template = Path(__file__).with_name("environment_review.html").read_text("utf-8")
    page = template.replace("{{review}}", json.dumps(gallery, ensure_ascii=False).replace("<", r"\u003c"))
    write_changed(destination/"index.html", page.encode("utf-8"))
    return dict(tour=len(tours), scenes=len(scenes), presets=len(PRESETS), clips=len(clips),
                comparedDepths=len(scenes)*(len(SWEEPS)-1), nativeFrames=sum(len(m["times"]) for m in clips))


def review(game, kit, destination, cli=None, movies=False):
    if destination.exists():
        raise ValueError("Use a new directory for your environment review")
    if movies and not shutil.which("ffmpeg"):
        raise ValueError("Install FFmpeg for --movies or omit this flag for still comparisons")
    cli = cli or Path("build/Release")/("kys_cli.exe" if os.name=="nt" else "kys_cli")
    data = GameData(game)
    with TemporaryDirectory() as scratch:
        work = Path(scratch)
        captures(cli, game, kit, work, movies)
        return assemble(data, work, destination, movies)
