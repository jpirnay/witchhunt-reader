#!/usr/bin/env python3
"""Build test_table_narrow_columns.epub — the corpus book for words wider than their table column.

The two tables of Appendix B of Theodore Roosevelt's "Through the Brazilian
Wilderness" (1914): the daily ration (eight columns) and the analysis of matte
(five). A grid once gave every column the same width, which made the ration's
first column far narrower than "Gingersnaps" or "Dehydrated". Such a word stayed
whole and was drawn over the cells to its right: a cell's first line began one em
in, which left its first word no room for any cut, and a word whose hyphenation
points all came too late was not cut at all. Now such a word is cut, and a column
is as wide as its text needs; on a narrow page these tables still need more.

Some editions print these tables as pictures; the text here was typed from them.

Regenerate with:  python test/epubs/make_test_table_narrow_columns.py
then refresh goldens: UPDATE_GOLDENS=1 ctest -R EpubPipeline
"""

import os
import zipfile

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "test_table_narrow_columns.epub")

CONTAINER = """<?xml version="1.0" encoding="UTF-8"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles>
    <rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/>
  </rootfiles>
</container>
"""

OPF = """<?xml version="1.0" encoding="UTF-8"?>
<package version="2.0"
         xmlns="http://www.idpf.org/2007/opf"
         unique-identifier="BookId">

  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/"
            xmlns:opf="http://www.idpf.org/2007/opf">
    <dc:title>Narrow Table Columns Test</dc:title>
    <dc:creator>Test Suite</dc:creator>
    <dc:identifier id="BookId">urn:uuid:test-table-narrow-columns-001</dc:identifier>
    <dc:language>en</dc:language>
  </metadata>

  <manifest>
    <item id="ncx"      href="toc.ncx"        media-type="application/x-dtbncx+xml"/>
    <item id="chapter1" href="chapter1.xhtml" media-type="application/xhtml+xml"/>
  </manifest>

  <spine toc="ncx">
    <itemref idref="chapter1"/>
  </spine>

</package>
"""

NCX = """<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE ncx PUBLIC "-//NISO//DTD ncx 2005-1//EN"
  "http://www.daisy.org/z3986/2005/ncx-2005-1.dtd">
<ncx version="2005-1" xmlns="http://www.daisy.org/z3986/2005/ncx/">
  <head>
    <meta name="dtb:uid" content="urn:uuid:test-table-narrow-columns-001"/>
    <meta name="dtb:depth" content="1"/>
    <meta name="dtb:totalPageCount" content="0"/>
    <meta name="dtb:maxPageNumber" content="0"/>
  </head>
  <docTitle><text>Narrow Table Columns Test</text></docTitle>
  <navMap>
    <navPoint id="np1" playOrder="1">
      <navLabel><text>Narrow Table Columns Test</text></navLabel>
      <content src="chapter1.xhtml"/>
    </navPoint>
  </navMap>
</ncx>
"""

NONE = "..."

RATION_HEAD = ("Daily Ration for Five Men", "Sun.", "Mon.", "Tues.", "Wed.", "Thur.", "Fri.", "Sat.")
RATION = (
    ("Rice", "16", NONE, "16", NONE, NONE, "16", NONE),
    ("Oatmeal", NONE, "13", NONE, NONE, "13", NONE, "13"),
    ("Bread",) + ("100",) * 7,
    ("Tea-biscuits", "18", NONE, "18", NONE, "18", NONE, NONE),
    ("Gingersnaps", NONE, "21", NONE, "21", NONE, "21", "21"),
    ("Dehydrated potatoes",) + ("11",) * 6 + (NONE,),
    ("Dehydrated onions",) + ("5",) * 6 + (NONE,),
    ("Erbswurst", NONE, "8", NONE, "8", NONE, "8", NONE),
    ("Evaporated soups", "6", NONE, "6", NONE, NONE, NONE, "6"),
    ("Baked beans", NONE, NONE, NONE, NONE, "25", NONE, "25"),
    ("Condensed milk",) + ("17",) * 7,
    ("Bacon",) + ("44",) * 7,
    ("Roast beef", NONE, "56&#189;", NONE, NONE, NONE, NONE, NONE),
    ("Braised beef", NONE, NONE, "56", NONE, NONE, NONE, "56"),
    ("Corned beef", NONE, NONE, NONE, "70", NONE, NONE, NONE),
    ("Ox tongue", NONE, NONE, NONE, NONE, "78", NONE, NONE),
    ("Curry and chicken", NONE, NONE, NONE, NONE, NONE, "71&#190;", NONE),
    ("Boned chicken", "61", NONE, NONE, NONE, NONE, NONE, NONE),
    ("Fruits: evaporated berries", NONE, "5", NONE, "5", "5", NONE, "5"),
    ("Figs", "20", NONE, "20", NONE, NONE, NONE, NONE),
    ("Dates", NONE, NONE, NONE, NONE, NONE, "16", NONE),
    ("Sugar",) + ("32",) * 7,
    ("Coffee",) + ("10&#189;",) * 7,
    ("Tea",) + ("5&#189;",) * 7,
    ("Salt",) + ("4",) * 7,
    ("Sweet chocolate", NONE, NONE, NONE, "16", NONE, NONE, NONE),
)
BOX = (
    ("Muslin, one yard",) + ("1",) * 7,
    ("Matches, boxes",) + ("2",) * 7,
    ("Soap, one cake",) + ("1",) * 7,
)

MATTE_HEAD = ("In 1,000 parts of", "Green Tea", "Black Tea", "Coffee", "Matt&#233;")
MATTE = (
    ("Natural oil", "7.90", "0.06", "0.41", "0.01"),
    ("Chlorophyl", "22.20", "18.14", "13.66", "62.00"),
    ("Resin", "22.20", "34.40", "13.66", "20.69"),
    ("Tannin", "178.09", "128.80", "16.39", "12.28"),
    ("Alkaloids: Mateina, Coffeina", "4.50", "4.30", "2.66", "2.50"),
    ("Extractive substances", "464.00", "390.00", "270.67", "238.83"),
    ("Cellulose and fibres", "175.80", "283.20", "178.83", "180.00"),
    ("Ashes", "85.60", "25.61", "25.61", "38.11"),
)


def row(cells, tag="td"):
    return "  <tr>" + "".join(f"<{tag}>{cell}</{tag}>" for cell in cells) + "</tr>\n"


def chapter():
    ration = row(RATION_HEAD, "th") + "".join(row(r) for r in RATION)
    ration += '  <tr><td colspan="8">Each box also contained</td></tr>\n' + "".join(row(r) for r in BOX)
    matte = row(MATTE_HEAD, "th") + "".join(row(r) for r in MATTE)
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml">
<head><title>Narrow Table Columns</title></head>
<body>
<p>The ration of a day, in ounces.</p>
<table>
{ration}</table>
<p>The analysis of matt&#233;.</p>
<table>
{matte}</table>
</body>
</html>
"""


def main():
    with zipfile.ZipFile(OUT, "w") as z:
        z.writestr(zipfile.ZipInfo("mimetype"), "application/epub+zip", compress_type=zipfile.ZIP_STORED)
        z.writestr("META-INF/container.xml", CONTAINER, compress_type=zipfile.ZIP_DEFLATED)
        z.writestr("OEBPS/content.opf", OPF, compress_type=zipfile.ZIP_DEFLATED)
        z.writestr("OEBPS/toc.ncx", NCX, compress_type=zipfile.ZIP_DEFLATED)
        z.writestr("OEBPS/chapter1.xhtml", chapter(), compress_type=zipfile.ZIP_DEFLATED)
    print(f"wrote {OUT}")


if __name__ == "__main__":
    main()
