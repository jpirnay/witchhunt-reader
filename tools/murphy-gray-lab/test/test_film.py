#!/usr/bin/env python3
"""film.py's report on a made-up film, whose change starts, flashes and settles at known times. The capture itself
needs the camera, so it is not here."""
import argparse
import contextlib
import io
import json
import random
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

import film  # noqa: E402

PERIOD_MS = 33.3
SIZE = (320, 180)
PANEL = (100, 40, 220, 140)  # the part of the frame that refreshes


def panel_level(t_ms):
    """Old page at 120, a dark flash 300-450 ms, a light one 450-600 ms, then the new page settling at 170."""
    if t_ms < 300:
        return 120
    if t_ms < 450:
        return 30
    if t_ms < 600:
        return 230
    if t_ms < 700:
        return 185
    return 170


def write_film(folder, rest_frames=10, frames=40, seed=1):
    rng = random.Random(seed)
    entries = []
    for k in range(frames):
        t_ms = round((k - rest_frames) * PERIOD_MS, 1)
        image = Image.new("L", SIZE, 90)  # the bezel and the desk, which never change
        ImageDraw.Draw(image).rectangle(PANEL, fill=panel_level(t_ms))
        # Sensor noise of up to 2 levels, as a still scene shows between frames.
        image = image.point(lambda value: max(0, min(255, value + rng.randint(-2, 2))))
        name = f"{k:05d}.jpg"
        image.save(folder / name, quality=95)
        entries.append({"file": name, "t_ms": t_ms, "sequence": k})
    (folder / "film.json").write_text(json.dumps({"frames": entries, "fps_measured": 30.0, "command": "BTN:RIGHT",
                                                  "lines": [[12, "BTN_OK"]]}))  # fmt: skip


class Report(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        film.FILMS = Path(self.tmp.name)
        self.folder = film.FILMS / "turn"
        self.folder.mkdir()

    def run_report(self, **overrides):
        args = argparse.Namespace(name="turn", box=None, threshold=None, mask_threshold=24, reduce=1, sheet_max=48)
        for key, value in overrides.items():
            setattr(args, key, value)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(film.report(args), 0)
        return json.loads((self.folder / "report.json").read_text())["summary"], out.getvalue()

    def test_change_window_and_flash(self):
        write_film(self.folder)
        summary, text = self.run_report()
        # Frames fall at 299.7 and 333.0 ms: the change shows first on the frame at 333.0. The last frame still off
        # the new page is at 699.3, so the panel reads settled from the next one, at 732.6.
        self.assertAlmostEqual(summary["start_ms"], 333.0, delta=0.1)
        self.assertAlmostEqual(summary["settled_ms"], 732.6, delta=0.1)
        self.assertGreater(summary["flash_dark"], 80)  # 30 against ends of 120 and 170
        self.assertGreater(summary["flash_light"], 50)  # 230 against 170
        self.assertAlmostEqual(summary["darkest"]["mean"], 30, delta=3)
        # Only the panel changed: about a fifth of this frame.
        self.assertAlmostEqual(summary["changed_area"], (121 * 101) / (SIZE[0] * SIZE[1]), delta=0.02)
        # The noise floor comes from the frames before the command, and the threshold sits above it.
        self.assertIsNotNone(summary["noise"])
        self.assertLess(summary["noise"], summary["threshold"])
        self.assertIn("BTN_OK", text)
        self.assertTrue((self.folder / "sheet.png").exists())

    def test_box_measures_a_region_that_did_not_change(self):
        write_film(self.folder)
        summary, _ = self.run_report(box="0,0,320,180")
        self.assertEqual(summary["changed_area"], 1.0)
        self.assertAlmostEqual(summary["start_ms"], 333.0, delta=0.1)

    def test_still_film_is_refused(self):
        write_film(self.folder)
        for entry in json.loads((self.folder / "film.json").read_text())["frames"]:
            Image.new("L", SIZE, 90).save(self.folder / entry["file"])
        with self.assertRaises(SystemExit):
            with contextlib.redirect_stdout(io.StringIO()):
                film.report(argparse.Namespace(name="turn", box=None, threshold=None, mask_threshold=24, reduce=1,
                                               sheet_max=48))  # fmt: skip


if __name__ == "__main__":
    unittest.main()
