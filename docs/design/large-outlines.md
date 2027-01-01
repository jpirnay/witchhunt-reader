# Outlines of any size in the TrueType engine

Record of the outline stream (`lib/EpdFont/ttf/TtfOutlineStream.h`, `TtfOutlineStream.cpp`), added 2027-01-01 for
[#1509](https://github.com/jpirnay/witchhunt-reader/issues/1509).

## Why

The engine loaded a glyph's outline into arrays in its scratch block (9 bytes a point, 2 a contour), planned from the
font's `maxp` and capped at 512 points and 256 contours. A glyph past the cap was refused for good, at every size, and
drawn as the font's sign for a missing character. The cap came with the first version of the engine: the block is made
once for a font, never per glyph, and FreeType's outline has the same shape. Nothing in the font format or the chip asks
for it.

Brush, pencil and distressed typefaces go past it. Counted over whole fonts: Fredericka the Great 164 of 224 glyphs (an
English page was almost empty), LXGW WenKai TC 63, Klee One 60, IM Fell DW Pica 38, Iansui 1.012 86, 67 of them
characters, among them the everyday 變 繼 灣 戀 彎 鬱. Of our own families Noto Serif TC lacked 龘, and the two Noto Arabic
families one to five ligatures.

A larger cap moves the limit and takes the memory of every font near it. One contour at a time does not fit either:
single contours of 723 points (Homemade Apple) and 778 (IM Fell) exist.

## How

A glyph that fits the arrays is drawn as before. One that does not is **not held at all**. Each step that needs the
outline runs the font's own data through once more, a point at a time (`PointSink`):

```
font data -> [matrix, scale] -> [bold] -> [stem fitter's maps, slant, move to the box] -> what the pass is for
```

What the pass is for: the control box (`load()`, and again after each step that moves points), the stem fitter's
segments (one pass an axis), or ftgrays' cells (one pass a raster band, as ftgrays walks a held outline too). Between
the passes `StreamState` keeps the source, the steps taken so far, the two knot maps and the box: a fixed size.

- **Memory.** `StreamState` lies where the arrays and the end of the cell pool are, which a streamed glyph does not use.
  ftgrays gets what is left, 2,048 bytes at least. The block grows only for a font planned for under about 100 points,
  which had less than that.
- **Bold** needs each contour's last point before its first. One pass collects them for 64 contours; a glyph with more
  takes one more pass for every 64.
- **The limit left** is FreeType's own: 65,535 points, its 16-bit count. It also ends a hostile font's compound glyphs.
- **`maxp` is a hint now.** A font that understates it drew nothing for the glyphs past it; they are streamed.
- **Installed glyph stores** keep a mark for each glyph that was refused. `kOutlineVersion` is part of a store's
  identity, so a store from before is made anew once, when its font is next opened. Font IDs and laid-out chapters stay.

## Exactness

A streamed glyph has the pixels the arrays give. Tested (`test/ttf_rasterizer/TtfOutlineStreamTest.cpp`): every glyph
of 28 fonts both ways, in each combination of bold, fitting and slant, at three sizes, and built outlines against
FreeType. Against the engine before the change: 3,433,668 draws (111 fonts, 9, 14 and 30 pt, plain, bold, fitted, both),
3,427,744 the same, 5,924 that were refused and now draw, none different.

## The loader's reads

The loader read a font a byte at a time, each through four calls and, in SD mode, a `memcpy` out of the page cache. It was
most of an SD-mode glyph's decoding, and a streamed glyph decodes once a pass. `Cursor` (`TtfRasterizer.cpp`) now walks a
window on the data, as the CFF interpreter does (`FontBytes::window()`). A streamed glyph has up to four cursors on one
record (contour ends, flags, x, y), so reading for one can read a page over the one another is in:
`FontBytes::windowEpoch()` changes then, and a cursor looks before each byte.

## Cost

Instructions of the C3's code per glyph at 14 pt, fitted (Unicorn, `-Os`, no LTO), load, fit and raster together. Flash
mode: the font is mapped. SD mode: its outlines come from the card, without the card's own time here.

| | before | after |
|---|---:|---:|
| Source Serif 4, ASCII, 12 pt, flash mode | 36,103 | 35,668 |
| Noto Sans JP (CFF), dense kanji, 12 pt, flash mode | 121,064 | 122,037 |
| Iansui, 38 everyday characters, flash mode | 173,426 | 167,549 |
| ... SD mode | 244,483 | 168,954 |
| Iansui, 62 characters over 512 points, flash mode | refused | 768,168 |
| ... SD mode | refused | 776,407 |
| ... held in arrays of 2,048 points, flash mode, the old reads | | 404,547 |

A streamed glyph takes about twice the work of a held one, once: after that it comes from the glyph store. It takes about
1 KB more stack too: 3,072 bytes at the deepest against 2,048, in C3 code with every step on.

## Looked at and left

- **Streaming every glyph** would save the arrays, 4.6 to 5.1 KB, and cost each common glyph a decode per pass.
- **Compact records**: 6 bytes a point (16-bit coordinates at 26.6, a flags byte) in one region with the cell pool would
  take 1.6 to 2.0 KB off the block and hold 853 to 1,536 points before a glyph has to be streamed
  (`docs/future_work/font-flash.md`).
