"""Encode a silent H.264 MP4 from the desktop CLI's --battle-playback capture."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import subprocess


def timeline(directory: Path, fps: int, slow: int):
    """Quantize endpoints, so short holds never accumulate timing error."""
    if not (1 <= fps <= 120 and 1 <= slow <= 20):
        raise ValueError("Use 1–120 fps and a slowdown between 1 and 20")
    elapsed = output = 0
    size = extension = None
    with (directory / "frames.jsonl").open(encoding="utf8") as stream:
        for line in stream:
            row = json.loads(line)
            duration = row.get("durationMs")
            if type(duration) is not int or duration <= 0 or row.get("timeMs") != elapsed:
                raise ValueError("Expected a continuous --battle-playback index")
            current = row["width"], row["height"]
            if any(type(x) is not int or x < 2 or x % 2 for x in current) or size not in (None, current):
                raise ValueError("Expected constant even frame dimensions")
            size = current
            name = row["file"]
            suffix = Path(name).suffix
            if (Path(name).name != name or suffix not in (".png", ".bmp")
                    or extension not in (None, suffix) or not (directory / name).is_file()):
                raise ValueError(f"Missing or invalid capture frame {name!r}")
            extension = suffix
            elapsed += duration
            end = (elapsed * slow * fps + 500) // 1000
            if end > output:
                yield directory / name, end - output
                output = end
    if not output:
        raise ValueError("No frames at this frame rate")


def encode(directory: Path, destination: Path, *, fps=50, slow=1, ffmpeg="ffmpeg"):
    frames = list(timeline(directory, fps, slow))
    if destination.suffix.lower() != ".mp4":
        raise ValueError("Use a new .mp4 file")
    if destination.exists():
        raise FileExistsError(destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    codec = frames[0][0].suffix[1:]
    cmd = [ffmpeg, "-v", "error", "-nostdin", "-n", "-framerate", str(fps),
           "-f", "image2pipe", "-c:v", codec, "-i", "pipe:0", "-an", "-vf",
           "scale=out_color_matrix=bt709,format=yuv420p", "-colorspace", "bt709",
           "-color_primaries", "bt709", "-color_trc", "bt709", "-c:v", "libx264",
           "-crf", "15", "-preset", "fast", "-movflags", "+faststart", str(destination)]
    with subprocess.Popen(cmd, stdin=subprocess.PIPE) as encoder:
        for path, repeats in frames:
            data = path.read_bytes()
            for _ in range(repeats):
                encoder.stdin.write(data)
        encoder.stdin.close()
        encoder.wait()
        if encoder.returncode:
            raise subprocess.CalledProcessError(encoder.returncode, cmd)
    return sum(count for _, count in frames)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--fps", type=int, default=50)
    parser.add_argument("--slow", type=int, default=1, help="Play each captured interval this many times longer")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args()
    count = encode(args.capture, args.destination, fps=args.fps, slow=args.slow, ffmpeg=args.ffmpeg)
    print(f"{args.destination} ({count} frames, {count / args.fps:.3f} s)")
