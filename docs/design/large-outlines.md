# Outlines of any size in the TrueType engine

Record of three changes to how the engine keeps a glyph's outline, all of 2027-01-01: the outline stream
(`lib/EpdFont/ttf/TtfOutlineStream.h`, `TtfOutlineStream.cpp`) for
[#1509](https://github.com/jpirnay/witchhunt-reader/issues/1509); the packed outline (`TtfPackedOutline.h`), which made
the scratch block small and one size for every font; and a larger block on the boards with PSRAM.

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

## The stream

A glyph that fits the block is held in it. One that does not is **not held at all**. Each step that needs the
outline runs the font's own data through once more, a point at a time (`PointSink`):

```
font data -> [matrix, scale] -> [bold] -> [stem fitter's maps, slant, move to the box] -> what the pass is for
```

What the pass is for: the control box (`load()`, and again after each step that moves points), the stem fitter's
segments (one pass an axis), or ftgrays' cells (one pass a raster band, as ftgrays walks a held outline too). Between
the passes `StreamState` keeps the source, the steps taken so far, the two knot maps and the box: a fixed size.

- **Memory.** `StreamState` and the CFF interpreter's state lie at the block's end, where a held outline's points would
  be. ftgrays gets the rest, 2,048 bytes at least.
- **Bold** needs each contour's last point before its first. One pass collects them for 32 contours; a glyph with more
  takes one more pass for every 32.
- **The limit left** is FreeType's own: 65,535 points, its 16-bit count. It also ends a hostile font's compound glyphs.
- **`maxp` is a hint now.** A font that understates it drew nothing for the glyphs past it; they are streamed.
- **Installed glyph stores** keep a mark for each glyph that was refused. `kOutlineVersion` is part of a store's
  identity, so a store from before is made anew once, when its font is next opened. Font IDs and laid-out chapters stay.

## The packed outline

The stream took the limit away; the arrays stayed. They cost every font 4.6 to 5.1 KB of the block, held beside the
cells though no glyph needs both in full, and a block of 10.4 to 21.5 KB in one piece is what a missing glyph asks of an
X3's or X4's heap. Without it the glyph is drawn as missing.

**Four bytes a point.** FreeType's outline takes nine, and two a contour. A glyph's bitmap is at most 255 px a side
(`EpdGlyph`), so once the outline's box is known, a coordinate modulo 256 px can mean one place only: 14 bits in 26.6.
Two of them, the curve tag and a mark on each contour's last point take 31 bits. There is no contour table. The box comes
from the load itself, which measures each point as it writes it down, and the orientation with it.

**One region.** Output first, then 6 KB for the rest (16 KB on the boards with PSRAM, below):

```
| bitmaps, from the start -> | free          ... cells ...          | <- records, from the end |
0                            output()                                                10,240 B
```

ftgrays' cells take all that is free between the bitmap drawn and the records. A Latin glyph of 30 points leaves nearly
everything to them, a dense one trades cells for points. The CFF interpreter's state while a glyph is loaded, and the
fitter's tables while it is fitted, use the first 2 KB of the second part, which no record reaches: 1,024 points are
held, and more are streamed.

**One way through the engine.** Held and streamed outlines feed the same code: the loaders give points to a `PointSink`
either way, and bold writes a held outline's points back over themselves. The array versions of loading, scaling, bold,
orientation and `FT_Outline_Decompose` are gone. The loops a held outline goes through most (the fitter's segments, its
map, the walk for ftgrays) read the records directly.

**12 bytes a cell.** ftgrays' cell was 16 bytes. x and the next cell, as an offset into the pool, share a word now
(`third_party/freetype/PATCHES.md`, 9): a third more cells in the same room.

**Arithmetic.** A coordinate whose product with the scale fits 32 bits is scaled in five instructions instead of
nineteen (`NearPoints`), and `mulDivWide()` divides in 32 bits when the dividend fits. Both give the same values. Bold no
longer computes a vertical move of strength zero.

## Exactness

A streamed glyph has the pixels a held one has. Tested (`test/ttf_rasterizer/TtfOutlineStreamTest.cpp`): every glyph
of 28 fonts both ways, in each combination of bold, fitting and slant, at three sizes, and built outlines against
FreeType. Whole fonts, each change against the engine before it, at 9, 14 and 30 pt, plain, bold, fitted and both,
111 fonts, 3,433,668 draws:

- the stream: 3,427,744 the same, 5,924 that were refused and now draw, none different;
- the packed outline: all the same.

## The loader's reads

The loader read a font a byte at a time, each through four calls and, in SD mode, a `memcpy` out of the page cache. It was
most of an SD-mode glyph's decoding, and a streamed glyph decodes once a pass. `Cursor` (`TtfRasterizer.cpp`) now walks a
window on the data, as the CFF interpreter does (`FontBytes::window()`). A streamed glyph has up to four cursors on one
record (contour ends, flags, x, y), so reading for one can read a page over the one another is in:
`FontBytes::windowEpoch()` changes then, and a cursor looks before each byte.

## Cost

Instructions of the C3's code per glyph at 14 pt, fitted unless it says otherwise (Unicorn, `-Os`, no LTO), load, fit
and raster together. The glyphs are drawn one after the other into a batch that fills the output region, as
`TtfFont::renderPending()` does. In brackets the bands a glyph took.
Flash mode: the font is mapped. SD mode: its outlines come from the card, without the card's own time here.

| | with the arrays | packed |
|---|---:|---:|
| Source Serif 4, ASCII | 38,372 (1.00) | 39,671 (1.00) |
| Noto Sans JP (CFF), dense kanji | 97,122 (1.00) | 100,119 (1.00) |
| Iansui, 38 everyday characters, SD mode | 168,953 (1.00) | 173,889 (1.00) |
| ... flash mode | 272,700 (2.58) | 171,782 (1.00) |
| ... SD mode, bold | 293,621 (1.00) | 282,832 (1.00) |
| ... SD mode, 26 pt, unfitted | 323,477 (2.26) | 300,307 (1.84) |
| Iansui, 62 characters over 512 points, SD mode | 776,405, streamed | 495,495 (1.77), held |
| ... bold | 2,284,224, streamed | 772,808 (1.68), held |
| Fredericka the Great, ASCII, 73 and 55 of 94 streamed | 1,260,832 (1.00) | 1,005,763 (1.01) |

The block, planned for a family's largest size:

| | with the arrays, flash / SD mode | packed |
|---|---:|---:|
| Source Serif 4, Inter | 10,450 / 14,546 B | 10,240 B |
| Noto Sans JP (TrueType) | 12,330 / 16,426 B | 10,240 B |
| Noto Sans JP (CFF) | 17,408 / 21,504 B | 10,240 B |
| Iansui | 16,954 / 21,050 B | 10,240 B |

**Why 6 KB.** With 4 KB the everyday Iansui characters take 1.37 bands and 23 % more than with the arrays, with 5 KB 6 %
more, with 6 KB or 8 KB 3 %. 8 KB help only the glyphs over 512 points (390,923 instead of 495,495).

## The boards with PSRAM

6 KB is what an X3 or X4 can spare. The S3 boards have the room, and there a block past 4,096 bytes lies in PSRAM
whatever its size, so a larger one takes no internal RAM. They take 16 KB for the work region (`kWorkBytesPsram`), a
block of 20,480 B, and hold up to 3,584 points. The pixels are the same at every size
(`TtfWorkRegion.ItsSizeNeverChangesTheOutput`). Instructions as above, SD mode, 14 pt, in brackets the bands:

| | 6 KB | 16 KB |
|---|---:|---:|
| Fredericka the Great, ASCII, 55 and none of 94 streamed | 1,005,763 | 534,974 |
| Iansui, 62 characters over 512 points | 495,495 (1.77) | 390,923 |
| ... bold | 772,808 (1.68) | 673,407 |
| ... 38 everyday characters at 26 pt, unfitted | 300,307 (1.84) | 201,401 |
| ... at 14 pt | 173,889 (1.00) | 173,889 (1.00) |

With 12 KB Fredericka takes 584,744, and 24 KB give nothing more. A font whose glyphs fit 6 KB gains nothing. During a
section build the block comes out of the lent arena, as on every board, and from the heap when that has no room.

The deepest stack, in C3 code with bold, fit and slant on: 2,192 bytes for a held glyph (2,112 with the arrays), 3,088
for a streamed one (3,120). The X3/X4 image is 2,162 bytes smaller.

## On the devices

X3 and X4 Classic, 2027-01-01, against the build before (master e1b9f1bc6 and 7c9062408). Every page drawn is the same
but for the clock: dense vertical and horizontal Iansui with bold and italic, Fredericka the Great, and on the X3 six
more pages of everyday characters.

On the X3 (Iansui, SD mode, 14 pt), a chapter laid out before, its glyphs not stored because another font was installed
in between, pages turned one after the other:

| | with the arrays | packed |
|---|---:|---:|
| the block a miss asks for, with its page cache | 21,158 B | 14,444 B |
| heap free before the next page's pre-render | 45,612 B | 46,040 B |
| what the pre-render asks for, once one has drawn misses | 48,384 B | 41,744 B |
| the least heap free during it | 19,260 B | 26,332 B |
| turns that found their page drawn | 1 of 7 | 7 of 7 |
| from the press to the page on the panel | 570 to 700 ms | 450 to 470 ms |

Laying a chapter out with its glyphs: the vertical Iansui page 770 to 617 ms, Fredericka 2,361 to 1,842 ms (X3) and
1,611 to 1,219 ms (X4 Classic). One run each.

The 16 KB work region on the X4 Classic, against the build before it (master b69b9610f): laying out a chapter with no
glyph stored, as another font was installed in between. Eight pages are the same but for the clock, and the lowest free
internal RAM is no lower. The ranges are two to four runs, a single value one run.

| | 6 KB | 16 KB |
|---|---:|---:|
| Fredericka the Great, 14 pt, 78 glyphs drawn | 679 to 681 ms | 404 to 410 ms |
| ... the page of #1509, 94 glyphs | 1,188 ms | 585 ms |
| ... 22 pt, 78 glyphs | 889 to 897 ms | 498 to 512 ms |
| Iansui, 63 glyphs, 45 of them characters of 336 to 665 points, 14 pt | 498 to 585 ms | 440 to 447 ms |
| ... 22 pt | 698 to 702 ms | 521 to 529 ms |

## Looked at and left

- **Filling whole runs in `packSpans()`**, which multiplies per pixel (11 to 16 % of the raster). Measured with the same
  pixels: it saves 0 to 2 % of a glyph.
- **Streaming every glyph** would hold no point and cost each common glyph a decode per pass.
- **A smaller output region.** Planned for the largest heading, 4 KB in nearly every font, where a body glyph takes
  about 250 bytes. The cells take what a bitmap leaves, so it is not idle, but a block of 8 KB would do for body text.
