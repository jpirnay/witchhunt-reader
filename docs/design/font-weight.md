# Font Weight: an outline font drawn heavier

**Font Weight** draws a TTF or OTF reading font heavier than its file: Normal, +½, +1 and +1½. Asked for in discussion
#1511, by a reader who embolds fonts on a computer to get past the thin strokes of a 220 ppi panel. It follows
KOReader's own font weight. This is the record of how it works and what the figures behind it were.

Code: `ttf::Strength` and `drawnStrength()` (`lib/EpdFont/ttf/TtfRasterizer.h`), `TtfFont::setBodySize()`,
`glyphstore::faceOf()`, `SdCardFontManager::computeFontId()`, `SdCardFontSystem::ensureLoaded()`. The setting is
`CrossPointSettings::fontWeight`.

## What a step does

- **Both axes.** A step adds half a pixel at 64 px per em to each stroke, across and down, through the emboldening
  that synthetic bold has ([cjk-ttf-fonts.md](cjk-ttf-fonts.md), 7.2). Synthetic bold grows strokes across only. At a
  weight's small strengths the stem fitter takes most of that back: it puts stems on whole pixels.
- **Bold text takes the step too,** a bold file's as well as a synthetic one's, so that it still stands out.
- **The lines move with it.** The outline grows up from the baseline, so the fitter's x-height and cap-height lines are
  raised by the same strength (`stemFitLines()`). With the lines left where they were, letter tops came out uneven.
- **Letters get wider.** The advance grows by the strength, as synthetic bold's does. At the old widths letters touch:
  in EB Garamond at 14 pt, 39 of 311 letter pairs at +½ against 3 at Normal. So a change lays the book out again.
- **Chinese, Japanese and Korean characters keep their width** (`Strength::kept`): the character grows by half the
  strength to each side inside its own square, so a line holds as many as before. The glyphs of a shaped run (Arabic,
  the Indic scripts, Burmese) keep theirs as well, because the shaper sets their widths from the font's own.

How much ink a step adds, measured on the host over EB Garamond, Literata, Lora and others at 10 to 18 pt:

| Step | Latin text |
|---|---|
| +½ | 4–17 % |
| +1 | 12–34 % |
| +1½ | 19–48 % |

At +1½ about a quarter of the enclosed gaps in dense Chinese characters fill at 10 to 14 pt. That is why it ends there.

## What keeps the weights apart

- **The glyph store.** A face's key has the weight in bits 16-23, which were 0. The weight alone makes no
  stored glyph invalid, and each weight takes one of the store's 32 face entries for every size it is used at. (The
  fitter's x-height fix that shipped with it does have the stores drawn again, once: `kStemFitVersion` 3.)
- **The laid-out chapters.** The body font's ID has the weight in it, and a section file is kept under that ID. Normal
  has the ID it always had, so no `SECTION_FILE_VERSION` went up. Going back to a weight finds its chapters again.
- **Headings and other sizes** keep one window of IDs at every weight: they are drawn at the body's, and what is laid
  out with them is kept under the body font's ID.

## Where it does not apply

- **Built-in and `.cpfont` fonts** are bitmaps. The setting is still offered with them, because a book's own fonts
  take it and a book can have a font of its own; its screen says which fonts it is for. On the Layout sheet the cell
  says so in the value's place (`ReaderSizeList::outlines`).
- **A family beside a built-in body font** (Backup Font, a book's accent fonts) is drawn at Normal: heavier, it would
  stand out of the text around it.
- **The interface** is drawn at Normal where it borrows glyphs from the reading font (`CjkUiFonts`).
- **The Murphy's Layout sheet** has no room for a fifth stepper (`ReaderLayoutSheet::Metrics::steppers`): 388 px of
  rows for 366. The weight is in the reader menu and the settings there.

The row on the Layout sheet is not final: a full row is too much room there for a setting that is changed now and then.
The sheet is to be laid out anew once the word and character spacings are done.

## Cost

One setting byte and no memory while reading. A glyph is emboldened when it is first drawn and comes from the store
afterwards. Measured on an X3 at 14 pt (b9f531a9f, 2027-01-01), the parse part of laying out one chapter:

| | Normal | +½ | +1 | +1½ |
|---|---|---|---|---|
| Chinese (Noto Sans TC), 979 glyphs not stored yet | 4,458–4,479 ms | 5,086 ms | 5,102 ms | 5,105 ms |
| the same, all stored | 844–847 ms | 844 ms | 846 ms | 839 ms |
| English (Bookerly), 174 glyphs not stored yet | 1,251 ms | 1,331 ms | 1,314 ms | 1,333 ms |

So a step adds about 0.6 ms to the first drawing of a Chinese character and about 0.4 ms to a letter's, whichever step
it is, and nothing after that. The Chinese chapter has 18 pages at every weight; the English one goes from 20 to 21.
Going back to a weight lays nothing out again.
