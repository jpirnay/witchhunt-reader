# Stem fitter: device checks and follow-ups

The stem fitter (`lib/EpdFont/ttf/TtfStemFit.cpp`, record `docs/design/stem-fitter.md`) was measured on the host
only: point for point against its reference and against FreeType's auto-hinter on 2-bit images. Nothing below has
run on a device.

## Time per store miss on the C3

The C3 never timed it. The design estimated it from operation counts: about 0.1 ms per Latin glyph and 0.35 ms per
typical CJK glyph, on top of a store miss of 0.48-0.67 ms (`docs/design/cjk-ttf-fonts.md`). Measure a cold store on
the X3, CJK and Latin, with `kStemFitVersion` 1 and 0. The serial API's glyph store stats give the miss counts. If
the pairing (segments squared) or the divide per point shows:

- sort the segments by position and scan only up to the widest stem;
- use one 16.16 slope per knot interval. That changes the rounding, so `stemfit.py` and the golden have to change
  with it.

## The look on the panels

Use a camera A/B (`tools/camera-lab`), fitted against unfitted, at 10, 12 and 14 pt, on the X4 Pro and then the X3:

- a Song/Ming CJK font and a sans CJK font;
- a Latin serif and a Latin sans.

Look for these, which the host numbers cannot settle:

- gray columns that sit on the same side in every stem;
- even weight along a line;
- x-height tops on one row.

## B/W pages

The thin rule keeps a stroke under a pixel at its width, at least 0.75 px, so in AA it is one gray row. On a B/W
page (text AA off) every level of 1 or more is black, so those hairlines draw a full pixel black, as unhinted
strokes of that width already do. Check Song/Ming text at 10 pt with AA off.

## Synthetic bold and italic

The order (`load -> embolden -> fit -> slant`, no x fit when slanted) was reasoned from the code. The host tests
only hold it to the reference. Look at a synthetic bold and a synthetic italic of a CJK font and a Latin font on a
device.

## Shaped scripts

Glyphs of shaped runs (keys from `0x110000`: Arabic, the Indic scripts, Myanmar) are drawn unfitted
(`fitsStems()` in `TtfFont.cpp`). The design's host sweeps found nothing unsafe. The lower edge of Noto Serif
Devanagari's headline sat on one row in 560 of 566 glyphs at 12 pt. The open questions:

- whether the other six break a line's headline;
- whether Arabic joins stay joined;
- whether marks still sit on their bases (GPOS anchors are in unfitted units, and the base moves by up to a pixel).

To answer them, render joined Arabic words, Devanagari words and stacked Vietnamese marks fitted, and look. Then
drop the `glyph_key::is()` condition and bump `kStemFitVersion`.

## Outlier stems in Latin

One letter in eleven differs from its siblings in 4 of 12 Latin cases: 'r' in Merriweather and 'h' in Lora, at 12
and 14 pt. In those letters a stem lies further from the standard width than the snap (`min(std / 6, 32)`), so it
gets its own width. FreeType has none of these. A wider snap, or a second standard width from 'n', are the
candidates. Each needs the AA numbers checked again.

## A setting

v1 is always on. Decide after the device look whether an off switch is wanted. A row in `src/SettingsList.h`
would hash its value in place of `kStemFitVersion` in `setIdentity()`, so a toggle rebuilds the glyph stores.

## Ink boxes cached in sections

An italic drop cap's width and a narrowed CJK mark's place come from ink boxes cached in the section file. They keep
the unfitted box, off by up to a pixel, until the section is rebuilt. This was accepted for v1. Bump
`SECTION_FILE_VERSION` with the next layout change if it shows.
