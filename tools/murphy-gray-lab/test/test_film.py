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


# The reference card's ramp below the panel: ten steps 20 levels apart, 220 down to 40, so a level maps to the card's
# lightness as L = 100 - (220 - level) / 20 * 100 / 9 under the light it was made for.
CARD = (0, 150, 90, 175)


def card_lightness(level):
    return 100 - (220 - level) / 20 * 100 / 9


def write_film(folder, rest_frames=10, frames=40, seed=1, drift=False, light=1.0, size=None):
    """`light` scales every level in the frame, as a brighter or darker room would. With `size`, film.json records
    the frame size, as `record` does, so a calibration made at that size applies."""
    rng = random.Random(seed)
    entries = []
    for k in range(frames):
        t_ms = round((k - rest_frames) * PERIOD_MS, 1)
        image = Image.new("L", SIZE, 90)  # the bezel and the desk, which never change
        draw = ImageDraw.Draw(image)
        if drift:
            draw.rectangle(DRIFT, fill=40 + 60 * k // frames)
        draw.rectangle(PANEL, fill=panel_level(t_ms))
        step = (CARD[2] - CARD[0]) / 10
        for j in range(10):
            draw.rectangle((round(CARD[0] + j * step), CARD[1], round(CARD[0] + (j + 1) * step) - 1, CARD[3]),
                           fill=220 - 20 * j)  # fmt: skip
        # Sensor noise of up to 2 levels, as a still scene shows between frames.
        image = image.point(lambda value: max(0, min(255, round(value * light) + rng.randint(-2, 2))))
        name = f"{k:05d}.jpg"
        image.save(folder / name, quality=95)
        entries.append({"file": name, "t_ms": t_ms, "sequence": k})
    film_json = {"frames": entries, "fps_measured": 30.0, "command": "BTN:RIGHT", "lines": [[12, "BTN_OK"]]}
    if size:
        film_json["size"] = list(size)
    (folder / "film.json").write_text(json.dumps(film_json))


class Report(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        film.FILMS = Path(self.tmp.name)
        self.folder = film.FILMS / "turn"
        self.folder.mkdir()

    def run_report(self, **overrides):
        args = argparse.Namespace(name="turn", box=None, threshold=None, reduce=1, sheet_max=48, no_calibration=False,
                                  turn=0)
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
                film.report(argparse.Namespace(name="turn", box=None, threshold=None, reduce=1, sheet_max=48,
                                               no_calibration=False, turn=0))


def panel_picture(marks, level=200, mark_level=20):
    """The panel in its own pixels: white, with cam's calibration marks if `marks`."""
    image = Image.new("L", (film.cam.PANEL_W, film.cam.PANEL_H), level)
    if marks:
        draw = ImageDraw.Draw(image)
        for x, y in (*film.cam.CALIB_MARKS, film.cam.CALIB_ORIENT):
            draw.rectangle((x, y, x + film.cam.CALIB_SIZE - 1, y + film.cam.CALIB_SIZE - 1), fill=mark_level)
    return image


def camera_frame(panel, turn, offset=(50, 20), scale=0.5, background=40):
    """The panel seen by a camera: shrunk, turned by `turn` (a Pillow transpose, or None) and placed on a scene."""
    picture = panel.resize((round(panel.width * scale), round(panel.height * scale)), Image.Resampling.BOX)
    if turn is not None:
        picture = picture.transpose(turn)
    frame = Image.new("L", (400, 300), background)
    frame.paste(picture, offset)
    return frame


class Calibration(unittest.TestCase):
    def find(self, turn, level=200, mark_level=20):
        white = camera_frame(panel_picture(False, level), turn)
        marks = camera_frame(panel_picture(True, level, mark_level), turn)
        fit = film.find_panel(white, marks)
        return fit, film.orientation(fit["coefficients"]), film.panel_corners(fit["coefficients"])

    def test_marks_find_a_panel_turned_upside_down(self):
        # The X4 Pro sat on the stand like this (2026-12-07): its (0,0) corner at the frame's bottom right.
        fit, (x_way, y_way, mirrored), corners = self.find(Image.Transpose.ROTATE_180)
        w, h = film.cam.PANEL_W * 0.5, film.cam.PANEL_H * 0.5
        self.assertEqual((x_way, y_way, mirrored), ("left", "up", False))
        for (x, y), expected in zip(corners, ((50 + w, 20 + h), (50, 20 + h), (50, 20), (50 + w, 20))):
            self.assertAlmostEqual(x, expected[0], delta=1.5)
            self.assertAlmostEqual(y, expected[1], delta=1.5)
        self.assertLess(fit["miss_px"], 1.5)

    def test_marks_tell_a_quarter_turn_and_a_mirror(self):
        _, way, _ = self.find(Image.Transpose.ROTATE_90)  # Pillow turns counterclockwise
        self.assertEqual(way, ("up", "right", False))
        _, way, _ = self.find(Image.Transpose.FLIP_LEFT_RIGHT)
        self.assertEqual(way, ("left", "down", True))

    def test_marks_found_in_a_dim_film_frame(self):
        # A film frame is about a quarter as bright as a still: the X4 Pro's panel read 14-60 at 27.5 fps, so the
        # marks differ from white by far less than cam's fixed threshold of 40 for stills.
        _, way, _ = self.find(None, level=30, mark_level=8)
        self.assertEqual(way, ("right", "down", False))

    def test_something_else_moving_is_refused(self):
        white = camera_frame(panel_picture(False), None)
        marks = camera_frame(panel_picture(True), None)
        ImageDraw.Draw(marks).rectangle((0, 0, 45, 290), fill=200)  # a hand at the frame's edge, larger than a mark
        with self.assertRaises(SystemExit):
            film.find_panel(white, marks)

    def test_card_steps_and_lightness(self):
        # The X4 Pro's ramp in a 27.5 fps frame (2026-12-07): steps 8 and 9 sit in the camera's floor together.
        ramp = [46.6, 27.6, 22.0, 16.6, 11.8, 8.0, 5.5, 2.3, 2.1, 1.0]
        used = film.usable_steps(ramp, noise=0.23)
        self.assertEqual(used, list(range(8)))
        for k in used:
            self.assertAlmostEqual(film.lightness(ramp[k], ramp, used), film.CARD_LIGHTNESS[k])
        self.assertAlmostEqual(film.lightness((ramp[1] + ramp[2]) / 2, ramp, used), 100 - 1.5 * 100 / 9)
        self.assertGreater(film.lightness(50, ramp, used), 100)  # past the lightest step, carried on its segment


class CalibratedReport(Report):
    """A calibration that puts the panel on PANEL, with the card's ramp on CARD."""

    def setUp(self):
        super().setUp()
        w, h = film.cam.PANEL_W, film.cam.PANEL_H
        sx, sy = (PANEL[2] + 1 - PANEL[0]) / w, (PANEL[3] + 1 - PANEL[1]) / h
        calibration = {"size": list(SIZE), "made": "test", "coefficients": [sx, 0, PANEL[0], 0, sy, PANEL[1], 0, 0],
                       "card": {"box": list(CARD), "boxes": film.card_boxes(CARD), "used": list(range(9))}}  # fmt: skip
        film.calibration_path(SIZE).write_text(json.dumps(calibration))

    def test_the_card_cancels_the_light(self):
        # The same refresh under two lights: the panel's camera levels differ by half, its lightness does not.
        found = []
        for light in (0.8, 1.2):
            write_film(self.folder, size=SIZE, light=light)
            summary, text = self.run_report()
            self.assertIn("the panel from", text)
            found.append(summary)
        dim, bright = found
        self.assertGreater(bright["mean_before"] - dim["mean_before"], 40)
        for summary in found:
            light = summary["lightness"]
            self.assertAlmostEqual(light["before"], card_lightness(120), delta=1.5)
            self.assertAlmostEqual(light["after"], card_lightness(170), delta=1.5)
            self.assertAlmostEqual(light["darkest"], card_lightness(30), delta=2)
            self.assertAlmostEqual(summary["start_ms"], 333.0, delta=0.1)
        with Image.open(self.folder / "sheet.png") as sheet:
            self.assertEqual(sheet.width, 8 * 204)

    def test_the_calibration_is_the_region(self):
        # The drift beside the panel never enters: the calibration says where the panel is.
        write_film(self.folder, size=SIZE, drift=True)
        summary, text = self.run_report()
        x0, y0, x1, y1 = summary["region"]
        self.assertGreaterEqual(x0, PANEL[0])
        self.assertLessEqual(x1, PANEL[2] + 1)
        self.assertNotIn("left out", text)

    def test_no_calibration_finds_the_panel_by_its_change(self):
        write_film(self.folder, size=SIZE)
        summary, text = self.run_report(no_calibration=True)
        self.assertNotIn("the panel from", text)
        self.assertNotIn("lightness", summary)

    def test_a_moved_device_is_named(self):
        # The calibration says the panel sits 20 px further right than it does: its left side has panel on both sides
        # of the edge, its right side bezel on both.
        write_film(self.folder, size=SIZE)
        path = film.calibration_path(SIZE)
        calibration = json.loads(path.read_text())
        with Image.open(self.folder / "00000.jpg") as frame:
            calibration["edges"] = film.edge_contrast(frame.convert("L"), calibration["coefficients"])
        self.assertTrue(all(side > 15 for side in calibration["edges"]))
        path.write_text(json.dumps(calibration))
        _, text = self.run_report()
        self.assertNotIn("has the device moved", text)
        calibration["coefficients"][2] += 20
        path.write_text(json.dumps(calibration))
        _, text = self.run_report()
        self.assertIn("has the device moved", text)

    # The uncalibrated tests run again here: their films record no size, so this calibration does not apply.


if __name__ == "__main__":
    unittest.main()
