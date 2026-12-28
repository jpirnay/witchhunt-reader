# Indented poem lines break inside their first word

Status: open, planned for 2.61. Seen on an X4 Classic on 2026-12-28 (`alice.epub`, section 4, Noto Sans 16 pt, 480 px
wide) and reproduced on the host. Line numbers are those of `23c066aa0`.

## What one sees

The last line of the address on Alice's parcel, "(with Alice's love).", stands far to the right and breaks inside its
first word, without a hyphen: "(wit", and "h Alice's love)." at the left edge of the next line. In a narrower font or
at a smaller size the word stays whole.

It takes a line that the book indents with a margin on its `<span>`, as Project Gutenberg's poems do, in a column so
narrow or a font so large that the line does not fit in one piece.

## Cause

Two rules meet, both in `lib/Epub/Epub/ParsedText.cpp`.

1. The span's margin becomes the indent of the line (`parsers/ChapterHtmlSlimParser.cpp:5156`). The indent is
   shortened only when the whole text then fits on one line (`ParsedText.cpp:1834`). A longer text keeps all of its
   indent, however little room that leaves for the first word. This rule is older than 2.58 (`df8f24b28`).
2. A word that does not fit its line and has no place to be hyphenated is cut at the line's edge, without a hyphen
   (`cutAtEdge`, `ParsedText.cpp:3423`). English words of fewer than six letters have no such place, and in a longer
   one it can come too late for the room there is. This rule is newer than 2.58 (`e2aef1aa4`, 2026-12-24, for long
   words in narrow table columns). It asks whether the word fits the room that the indent leaves, not whether it fits
   the line.

2.58 has the first rule only. There "(with" stays whole and sticks out past the right edge of its column, in this book
into the poem's right margin.

## What it hits

Compared with the page dump of the host tests (`epub_pipeline_dump`), the code before and after `e2aef1aa4`. The one
before splits words and breaks lines as 2.58 does.

- **Poem lines with a span margin.** On a page 240 px wide, where the host breaks this line as the device does, a
  script found two cut lines in all of Alice: this one, and "Twinkle," in the Hatter's song. The code before cuts
  none.
- **Ordinary paragraphs: none found.** No cut in the rest of Alice, nor in the Odyssey (about 37,000 lines together).
- **A paragraph with a very large indent of its own** is hit in the same way. Made up for the test: an indent of 6 em
  on a page of 8 em ("Wit" / "h them she went"). With an indent of 1.25 em nothing was cut down to a page of 7 em.

## Possible fix

Let the indent give way to the first word. When the first word fits the line without the indent but not with it,
shorten the indent until the word fits, and wrap the rest as today. The place is the block at `ParsedText.cpp:1834`,
which has the widths of the words already. What is glued to the first word (a no-break space, an opening quote in
another style) counts with it.

Open: whether this is for span margins only, or for a paragraph's own indent as well. The block leaves the latter
alone on purpose, since it is typography and not the shape of a poem. A word cut in two is worse than a shorter
indent, so both is the proposal.

The cut at the line's edge itself stays: words wider than a table's column need it.

## Cost

- A few lines, no new memory: one comparison for each paragraph with an indent.
- `SECTION_FILE_VERSION` goes up, so every chapter is laid out again once after the update.
- Goldens: `test_poem_span_indent.epub` covers the first rule. It needs a line too long for the column, at a width
  where its first word does not fit beside the indent.
