#!/usr/bin/env python3
"""
Write LICENSES.txt, the licence notices and texts that go with the firmware files: LICENSES/README.md, CREDITS.md, the
project's own LICENSE and every text in LICENSES/. The release workflows attach it to each release, and
stage_flasher_site.py puts it on the web flasher's site.

Usage: licence_texts.py <output file>
"""

import glob
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def sources():
    texts = sorted(glob.glob(os.path.join(ROOT, "LICENSES", "*.txt")))
    return [
        os.path.join(ROOT, "LICENSES", "README.md"),
        os.path.join(ROOT, "CREDITS.md"),
        os.path.join(ROOT, "LICENSE"),
        *texts,
        os.path.join(ROOT, "assets", "hyphenation-patterns", "hu", "COPYING"),
    ]


def write(path):
    with open(path, "w", encoding="utf-8", newline="\n") as out:
        for source in sources():
            name = os.path.relpath(source, ROOT).replace(os.sep, "/")
            with open(source, encoding="utf-8") as f:
                out.write(f"{'=' * 80}\n{name}\n{'=' * 80}\n\n{f.read().rstrip()}\n\n\n")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__.strip())
    write(sys.argv[1])
