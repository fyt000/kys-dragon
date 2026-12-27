import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from tools.battle_video import encode, timeline


class BattleVideoTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def write(self, delays):
        t, rows = 0, []
        for i, delay in enumerate(delays):
            name = f"frame{len(delays)-i}.png"
            (self.root/name).touch()
            rows.append(dict(file=name, width=1280, height=720, timeMs=t, durationMs=delay))
            t += delay
        self.update(rows)
        return rows

    def update(self, rows):
        (self.root/"frames.jsonl").write_text("".join(json.dumps(row)+"\n" for row in rows))

    def test_keeps_index_order_and_rounds_cumulative_durations(self):
        self.write([450,500,20,20,10,10,10])
        frames = list(timeline(self.root,50,1))
        self.assertEqual([p.name for p,n in frames][:2], ["frame7.png","frame6.png"])
        self.assertEqual(sum(n for _,n in frames),51)
        self.assertEqual(sum(n for _,n in timeline(self.root,50,4)),204)

    def test_rejects_missing_timing_unsafe_paths_and_missing_frames(self):
        for key,value in [("timeMs",1),("durationMs",0),("durationMs",None),("width",352),
                          ("height",719),("file","../x.png"),("file","missing.png")]:
            rows = self.write([20,20])
            rows[1][key] = value
            self.update(rows)
            with self.assertRaises(ValueError):
                list(timeline(self.root,50,1))

    def test_uncompressed_frames_and_mixed_formats(self):
        rows = self.write([20, 20])
        for i, row in enumerate(rows):
            row["file"] = f"{i}.bmp"
            (self.root / row["file"]).touch()
            self.update(rows)
            if i == 0:
                with self.assertRaises(ValueError):
                    list(timeline(self.root, 50, 1))
        self.assertEqual(list(timeline(self.root, 50, 1)),
                         [(self.root / "0.bmp", 1), (self.root / "1.bmp", 1)])

    @unittest.skipUnless(shutil.which("ffmpeg") and shutil.which("ffprobe"), "FFmpeg tools required")
    def test_encode_silent_movie_with_holds_and_no_overwrite(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow required for test frames")
        encoders = subprocess.check_output(["ffmpeg", "-v", "error", "-encoders"])
        if b"libx264 " not in encoders:
            self.skipTest("FFmpeg needs libx264")
        for fmt in ("png", "bmp"):
            rows = self.write([20, 30, 10])
            for i, row in enumerate(rows):
                row.update(file=f"{i}.{fmt}", width=32, height=18)
                Image.new("RGBA", (32, 18), (90*i, 40, 90, 255)).save(self.root / row["file"])
            self.update(rows)
            destination = self.root / "output" / f"{fmt}.mp4"
            self.assertEqual(encode(self.root, destination, slow=4), 12)
            streams = json.loads(subprocess.check_output([
                "ffprobe", "-v", "error", "-count_frames", "-show_streams", "-of", "json", destination
            ]))["streams"]
            self.assertEqual([s["codec_name"] for s in streams], ["h264"])
            self.assertEqual(streams[0]["nb_read_frames"], "12")
            with self.assertRaises(FileExistsError):
                encode(self.root, destination)
