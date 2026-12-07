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
SIZE = (480, 180)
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


# Beside the panel, larger than it and five cells away from it: a hand or a shadow moving slowly through the film.
# Changed pixels within two cells of each other join one block, so nearer than that it would be measured with it.
DRIFT = (300, 0, 479, 179)


def write_film(folder, rest_frames=10, frames=40, seed=1, drift=False):
    rng = random.Random(seed)
    entries = []
    for k in range(frames):
        t_ms = round((k - rest_frames) * PERIOD_MS, 1)
        image = Image.new("L", SIZE, 90)  # the bezel and the desk, which never change
        if drift:
            ImageDraw.Draw(image).rectangle(DRIFT, fill=40 + 60 * k // frames)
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
        args = argparse.Namespace(name="turn", box=None, threshold=None, reduce=1, sheet_max=48)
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
        # The thresholds come from the frames at rest before the command, and have floors.
        self.assertGreaterEqual(summary["progress_threshold"], 0.05)
        self.assertGreaterEqual(summary["residual_threshold"], 1.0)
        self.assertIn("BTN_OK", text)
        self.assertTrue((self.folder / "sheet.png").exists())

    def test_slow_change_beside_the_panel_is_left_out(self):
        # The X4 Pro's first film measured a person beside the stand instead of the page (2026-12-07): that block
        # was larger, but its change was spread over the film, and the page's came at once.
        write_film(self.folder, drift=True)
        summary, text = self.run_report()
        x0, y0, x1, y1 = summary["region"]
        # The panel's block, on the grid of 16-pixel cells, and not the drift's.
        self.assertLessEqual(x0, PANEL[0])
        self.assertGreaterEqual(x1, PANEL[2])
        self.assertLess(x1, DRIFT[0])
        self.assertAlmostEqual(summary["start_ms"], 333.0, delta=0.1)
        self.assertAlmostEqual(summary["settled_ms"], 732.6, delta=0.1)
        self.assertIn("left out", text)

    def test_progress_times_a_crossfade(self):
        # A page turn without a flash: the panel moves from 120 to 170 in equal steps between 300 and 600 ms.
        def crossfade(t_ms):
            return 120 if t_ms < 300 else 170 if t_ms >= 600 else 120 + round(50 * (t_ms - 300) / 300)

        global panel_level
        saved, panel_level = panel_level, crossfade
        try:
            write_film(self.folder)
        finally:
            panel_level = saved
        summary, _ = self.run_report()
        marks = summary["progress_ms"]
        # Frames every 33.3 ms sample a ramp from 300 to 600 ms: 10 % near 330, 50 % near 450, 90 % near 570.
        self.assertAlmostEqual(marks["10%"], 330, delta=20)
        self.assertAlmostEqual(marks["50%"], 450, delta=20)
        self.assertAlmostEqual(marks["90%"], 570, delta=20)
        self.assertLess(summary["flash_dark"], 2)
        self.assertLess(summary["flash_light"], 2)

    def test_box_measures_a_region_that_did_not_change(self):
        write_film(self.folder)
        summary, _ = self.run_report(box="0,0,320,180")
        self.assertAlmostEqual(summary["changed_area"], 320 / SIZE[0], delta=0.001)  # the whole box counts
        self.assertEqual(summary["region"], [0, 0, 320, 180])
        self.assertAlmostEqual(summary["start_ms"], 333.0, delta=0.1)

    def test_still_film_is_refused(self):
        write_film(self.folder)
        for entry in json.loads((self.folder / "film.json").read_text())["frames"]:
            Image.new("L", SIZE, 90).save(self.folder / entry["file"])
        with self.assertRaises(SystemExit):
            with contextlib.redirect_stdout(io.StringIO()):
                film.report(argparse.Namespace(name="turn", box=None, threshold=None, reduce=1, sheet_max=48))


if __name__ == "__main__":
    unittest.main()
