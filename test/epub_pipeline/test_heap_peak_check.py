"""Checks for heap_peak_check.py itself: what it does with the notes in heap_peak_baseline.txt.

    python3 -m unittest discover -s test/epub_pipeline -v
"""

import contextlib
import importlib.util
import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock

SCRIPT = Path(__file__).resolve().parent / "heap_peak_check.py"
spec = importlib.util.spec_from_file_location("heap_peak_check", SCRIPT)
heap_peak_check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(heap_peak_check)

BASELINE = """\
# fixture mode heap-side-peak-bytes
epubs/a.epub arena 20000  # 2.58: 19000
epubs/a.epub heap 40000  # 2.58: 38000

# b came after 2.58
epubs/b.epub heap 50000
"""


class HeapPeakCheck(unittest.TestCase):
    def check(self, peaks, update=False):
        """Runs the script over BASELINE with `peaks` measured. Its exit status, its output and the file after it."""
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "baseline.txt"
            path.write_text(BASELINE, encoding="utf-8")

            def run(dump, epub, cache, arena):
                return peaks[(Path(epub).name, "arena" if arena else "heap")]

            env = {k: v for k, v in os.environ.items() if k != "UPDATE_HEAP_BASELINE"}
            if update:
                env["UPDATE_HEAP_BASELINE"] = "1"
            out = io.StringIO()
            with mock.patch.object(heap_peak_check, "run", run), mock.patch.dict(os.environ, env, clear=True), \
                    mock.patch("sys.argv", ["heap_peak_check.py", "dump", folder, str(path)]), \
                    contextlib.redirect_stdout(out):
                status = heap_peak_check.main()
            return status, out.getvalue(), path.read_text(encoding="utf-8")

    def test_a_note_behind_a_figure_is_not_part_of_it(self):
        peaks = {("a.epub", "arena"): 20000, ("a.epub", "heap"): 40000, ("b.epub", "heap"): 50000}
        status, out, _ = self.check(peaks)
        self.assertEqual(status, 0)
        self.assertEqual(out.count("+0  ok"), 3, out)

    def test_a_rise_past_the_margin_fails(self):
        peaks = {("a.epub", "arena"): 20000, ("a.epub", "heap"): 48193, ("b.epub", "heap"): 50000}
        status, out, _ = self.check(peaks)
        self.assertEqual(status, 1)
        self.assertEqual(out.count("REGRESSION"), 1, out)

    def test_new_figures_leave_the_notes(self):
        peaks = {("a.epub", "arena"): 21, ("a.epub", "heap"): 41, ("b.epub", "heap"): 51}
        status, _, after = self.check(peaks, update=True)
        self.assertEqual(status, 0)
        self.assertEqual(after, BASELINE.replace("20000", "21").replace("40000", "41").replace("50000", "51"))


if __name__ == "__main__":
    unittest.main()
