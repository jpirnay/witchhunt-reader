"""aim.py's measures, on made-up pictures. No camera involved."""
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import aim  # noqa: E402


def text_like(size=(300, 200)):
    image = Image.new("L", size, 230)
    draw = ImageDraw.Draw(image)
    for y in range(10, size[1] - 10, 14):
        for x in range(10, size[0] - 20, 22):
            draw.rectangle((x, y, x + 12, y + 7), fill=30)
    return image


class AimTest(unittest.TestCase):
    def test_a_sharper_picture_scores_higher(self):
        sharp = text_like()
        soft = sharp.filter(ImageFilter.GaussianBlur(2))
        softer = sharp.filter(ImageFilter.GaussianBlur(4))
        scores = [aim.sharpness(image.filter(aim.LAPLACIAN)) for image in (sharp, soft, softer)]
        self.assertGreater(scores[0], scores[1])
        self.assertGreater(scores[1], scores[2])

    def test_the_ninths_tile_the_frame(self):
        cells = aim.ninths((1600, 1201))
        self.assertEqual(len(cells), 9)
        self.assertEqual(sum((x1 - x0) * (y1 - y0) for x0, y0, x1, y1 in cells), 1600 * 1201)
        self.assertEqual(cells[0][:2], (0, 0))
        self.assertEqual(cells[8][2:], (1600, 1201))

    def test_clipped_share_counts_the_top_levels(self):
        image = Image.new("L", (10, 10), 120)
        image.paste(255, (0, 0, 10, 2))
        self.assertAlmostEqual(aim.clipped_share(image), 0.2)

    def test_the_outline_comes_from_the_calibration_at_this_size(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "calibration-1600x1200.json"
            with mock.patch.object(aim.film, "calibration_path", lambda size: path):
                self.assertIsNone(aim.saved_outline((1600, 1200)))
                path.write_text(json.dumps({"corners": [[1, 2], [3, 4], [5, 6], [7, 8]]}))
                self.assertEqual(aim.saved_outline((1600, 1200)), [(1, 2), (3, 4), (5, 6), (7, 8)])

    def test_the_rating_follows_the_best(self):
        self.assertEqual(aim.rating(9.6, 10), (60, 220, 90))
        self.assertEqual(aim.rating(8.5, 10), (240, 200, 40))
        self.assertEqual(aim.rating(5, 10), (240, 70, 60))


if __name__ == "__main__":
    unittest.main()
