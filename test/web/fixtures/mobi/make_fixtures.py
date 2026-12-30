#!/usr/bin/env python3
"""Writes the Kindle books that mobi_converter_test.mjs converts, from one small EPUB made here.

  python3 test/web/fixtures/mobi/make_fixtures.py     needs Calibre's ebook-convert, Pillow and fontTools

sample.azw3       Calibre's AZW3 (KF8): style sheet, embedded font, drawing, links by position
sample.mobi       Calibre's old MOBI 6 of the same book: one HTML text, links by byte, pictures by record
sample-huff.mobi  sample.mobi with its text packed again in HUFF/CDIC (huffpack.py), which Calibre does not write
sample.txt        the text of each chapter, a line each, with all white space taken out

The text was written for this test. The files are committed, so the test needs none of these programs.
"""

import io
import os
import re
import subprocess
import sys
import tempfile
import zipfile

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
FILLER = "The ferry left the quay at a quarter past nine and nobody on deck looked back at the town. "

CHAPTERS = {
    "one": f"""<h1 id="one">Part One</h1>
<p class="first">Ärger in 東京: “naïve” cafés, 3 &lt; 5 &amp; so on.<a epub:type="noteref" href="notes.xhtml#n1" id="r1">1</a></p>
<p>{FILLER * 3}</p>
<h2 id="one-a">A Smaller Heading</h2>
<p class="hang">Hanging: {FILLER}</p>
<p class="gap">After a gap, <i>italic</i>, <b>bold</b> and <span class="big">larger</span>.<br/>A new line.</p>
<p><img src="dot.png" alt="A dot"/> and <img src="stripe.gif" alt="A stripe"/></p>""",
    "two": f"""<h1>Part Two</h1>
<p>{FILLER * 6}</p>
<h2 id="two-a">Back and Forth</h2>
<p>See <a href="one.xhtml#one-a">the smaller heading</a> and <a href="https://example.org/">a page elsewhere</a>.</p>
<div><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 40 20" width="40" height="20"><rect width="40" height="20"/></svg></div>
<blockquote><p>A quotation stands here.</p></blockquote>""",
    "notes": """<h1>Notes</h1>
<p id="n1">The only note. <a href="one.xhtml#r1">Back</a></p>""",
}
CSS = """@font-face { font-family: Boxes; src: url(boxes.ttf); }
h1 { font-family: Boxes; text-align: center; page-break-before: always; }
p { margin: 0; text-indent: 1.5em; } .first { text-indent: 0; } .hang { margin-left: 2em; text-indent: -2em; }
.gap { margin-top: 2em; } .big { font-size: 1.5em; }"""


def picture(size, kind, colour):
    out = io.BytesIO()
    Image.new("RGB", size, colour).save(out, kind)
    return out.getvalue()


def font():
    pen = TTGlyphPen(None)
    pen.moveTo((100, 0)), pen.lineTo((100, 700)), pen.lineTo((500, 700)), pen.lineTo((500, 0)), pen.closePath()
    box = pen.glyph()
    names = [".notdef"] + [chr(c) for c in range(ord("A"), ord("Z") + 1)]
    fb = FontBuilder(1000, isTTF=True)
    fb.setupGlyphOrder(names)
    fb.setupCharacterMap({ord(n): n for n in names[1:]})
    fb.setupGlyf({n: box for n in names})
    fb.setupHorizontalMetrics({n: (600, 100) for n in names})
    fb.setupHorizontalHeader(ascent=800, descent=-200)
    fb.setupNameTable({"familyName": "Boxes", "styleName": "Regular"})
    fb.setupOS2(sTypoAscender=800, usWinAscent=800, usWinDescent=200)
    fb.setupPost()
    out = io.BytesIO()
    fb.save(out)
    return out.getvalue()


def write_epub(path):
    page = ('<?xml version="1.0" encoding="utf-8"?><html xmlns="http://www.w3.org/1999/xhtml" '
            'xmlns:epub="http://www.idpf.org/2007/ops"><head><title>x</title>'
            '<link rel="stylesheet" type="text/css" href="style.css"/></head><body>{}</body></html>')
    toc = ('<nav epub:type="toc"><ol><li><a href="one.xhtml">Part One</a><ol><li><a href="one.xhtml#one-a">A Smaller &amp; '
           'Nested Heading</a></li></ol></li><li><a href="two.xhtml">Part Two</a><ol><li><a href="two.xhtml#two-a">Back and '
           'Forth</a></li></ol></li><li><a href="notes.xhtml">Notes</a></li></ol></nav>')
    files = {f"{name}.xhtml": (page.format(body), "application/xhtml+xml", "") for name, body in CHAPTERS.items()}
    files["nav.xhtml"] = (page.format(toc), "application/xhtml+xml", ' properties="nav"')
    files["style.css"] = (CSS, "text/css", "")
    files["dot.png"] = (picture((24, 24), "PNG", (90, 90, 90)), "image/png", "")
    files["stripe.gif"] = (picture((32, 8), "GIF", (40, 40, 40)), "image/gif", "")
    files["cover.jpg"] = (picture((60, 90), "JPEG", (200, 200, 200)), "image/jpeg", ' properties="cover-image"')
    files["boxes.ttf"] = (font(), "font/ttf", "")
    items = "".join(f'<item id="i{i}" href="{n}" media-type="{t}"{p}/>' for i, (n, (_, t, p)) in enumerate(files.items()))
    spine = "".join(f'<itemref idref="i{i}"/>' for i in range(len(CHAPTERS)))
    opf = ('<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="u"><metadata '
           'xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="u">sample</dc:identifier><dc:title>Sample &amp; '
           'Test</dc:title><dc:creator>Ann Author</dc:creator><dc:creator>Ben Writer</dc:creator><dc:language>de</dc:language>'
           f'<dc:publisher>Nobody</dc:publisher></metadata><manifest>{items}</manifest><spine>{spine}</spine></package>')
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("mimetype", "application/epub+zip", zipfile.ZIP_STORED)
        z.writestr("META-INF/container.xml", '<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">'
                   '<rootfiles><rootfile full-path="content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
        z.writestr("content.opf", opf)
        for name, (data, _, _) in files.items():
            z.writestr(name, data)


def main():
    plain = {name: re.sub(r"<[^>]*>", "", body) for name, body in CHAPTERS.items()}
    with open(os.path.join(HERE, "sample.txt"), "w", encoding="utf-8") as f:
        for text in plain.values():
            text = text.replace("&lt;", "<").replace("&amp;", "&")
            f.write(re.sub(r"\s+", "", text) + "\n")
    with tempfile.TemporaryDirectory() as tmp:
        epub = os.path.join(tmp, "sample.epub")
        write_epub(epub)
        subprocess.run(["ebook-convert", epub, os.path.join(HERE, "sample.azw3"), "--no-inline-toc"], check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["ebook-convert", epub, os.path.join(HERE, "sample.mobi"), "--mobi-file-type", "old"], check=True, stdout=subprocess.DEVNULL)
    subprocess.run([sys.executable, os.path.join(HERE, "huffpack.py"), os.path.join(HERE, "sample.mobi"), os.path.join(HERE, "sample-huff.mobi")], check=True)


if __name__ == "__main__":
    main()
