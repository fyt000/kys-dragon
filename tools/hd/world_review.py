"""Side-by-side original-ID world views and optional, exact native comparisons."""
from __future__ import annotations

from html import escape
import json
from pathlib import Path

from PIL import Image, ImageChops

from .pack import checked_path, write_changed
from .render import render

# Starting points from examples/world.jsonl. Labels describe visible features.
ROUTES = {
    (235,358): "Village",
    (215,43): "Twin spires",
    (333,225): "Cliff path",
    (228,32): "Pines",
    (267,220): "Forest",
    (394,99): "Pagoda",
    (244,383): "Shore",
    (278,48): "Bridge",
    (60,58): "Snow pass",
    (330,83): "Dunes",
}


def captured(directory):
    """Read only world frames emitted by the desktop CLI."""
    frames = []
    label = ""
    for line in (directory/"frames.jsonl").read_text("utf-8").splitlines():
        row = json.loads(line)
        if row["location"]!=0:
            continue
        # Captures made before world zoom always used the full grid.
        size = tuple(row.get("worldView", (800,450)))
        if size not in ((800,450), (640,360), (512,288)) or "world" not in row:
            raise ValueError("Expected a desktop world capture with a known viewport")
        width, height = (n*4 for n in size)
        if (row["width"],row["height"])!=(width,height) or "environment" in row:
            raise ValueError(f"Use --no-biomes --size {width}x{height} for a 4× comparison at this zoom")
        info = row["world"]
        step = row["step"]
        if type(step)!=int or step<1 or row["file"]!=f"{step:04}.png":
            raise ValueError("Unexpected world frame name")
        at = info["x"],info["y"]
        if not label or row["tool"]=="navigate":
            label = ROUTES.get(at,f"Map {at[0]}, {at[1]}")
        frames.append((step,label,at,info["player"],checked_path(directory,row["file"]),size))
    if not frames:
        raise ValueError("No world frames in the capture index")
    return frames


def checkpoints():
    # A short local tour when no native CLI recording is available.
    for i,(at,label) in enumerate(ROUTES.items(),1):
        yield i,label,at,2508,None,(800,450)


def compare_native(rgb,path):
    with Image.open(path) as native:
        if native.size!=rgb.size:
            raise ValueError(f"Native frame has the wrong dimensions {path}")
        diff = ImageChops.difference(rgb,native.convert("RGB")).getbbox()
        if diff:
            raise ValueError(f"Native MMAP mismatch in {path.name} at {diff}")


def review(data,world,destination,native,audit_only):
    if native is None and audit_only:
        return {}
    frames = captured(native) if native else list(checkpoints())
    cards = []
    for step,label,at,actor,path,size in frames:
        full = world.render(at,size=size,density=4,player=actor).convert("RGB")
        if path:
            compare_native(full,path)
        if audit_only:
            continue
        tag = f"{step:04}"
        hd = full.resize((1600,900),Image.Resampling.LANCZOS)
        hd.save(destination/f"{tag}-hd.png",compress_level=3)
        old = render(data,"world",at=at,size=size,scale=1,player=actor)
        old.convert("RGB").save(destination/f"{tag}-dos.png",compress_level=3)
        cards.append(f'<figure hidden data-name="{escape(label)}" data-id="{actor}" data-step="{step}" '
                     f'data-x="{at[0]}" data-y="{at[1]}">'
                     f'<img loading="lazy" class="hd" src="{tag}-hd.png" alt="HD picture IDs">'
                     f'<img loading="lazy" class="dos" src="{tag}-dos.png" alt="DOS picture IDs"></figure>')
    if cards:
        template = Path(__file__).with_name("world_review.html").read_text("utf-8")
        subtitle = (f"{len(frames)} native frames verified at 4× their recorded viewport"
                    if native else "Standalone PNGs on the original grid")
        html = template.replace("{{frames}}","\n".join(cards)).replace("{{subtitle}}",subtitle)
        write_changed(destination/"index.html",html.encode("utf-8"))
    return dict(nativeMatched=len(frames) if native else 0,previews=len(cards))
