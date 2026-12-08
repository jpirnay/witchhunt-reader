# Stem fitter: device checks and follow-ups

The stem fitter (`lib/EpdFont/ttf/TtfStemFit.cpp`, record `docs/design/stem-fitter.md`) was measured on the host:
point for point against its reference, and against FreeType's auto-hinter on 2-bit images. On devices, the X3
measured its time and the X4 Pro was compared with the auto-hinter through the camera, both on 2026-12-07. On
2026-12-08 both boards compared a Latin TTF with its `.cpfont` and drew the four shaped scripts (design 4, "`.cpfont`
and the shaped scripts, on the X4 Pro and the X3").

## Time on the C3

The X3 timed the fitter before and after the speed-ups on 2026-12-08 (design section 5). The fit now adds about
0.1 ms to a Latin glyph, 0.15 ms to TrueType kana and kanji and 0.32 ms to its densest kanji, 0.27-0.30 ms to CFF
kana and kanji and 0.43-0.46 ms to its densest kanji, and 0.08-0.11 ms to a glyph of the four shaped scripts. A
fitted regular glyph takes 1.25-1.55 times as long as an unfitted one, against 1.52-2.16 before. What remains:

- Time a page on the X3 with a cold store, fitted and unfitted. The bench leaves out the store write and the
  page's other work.
- CFF text moves by up to 16 % with where the linker puts the code (design 5, the layout test). Time a CFF change
  with the same layout on both sides, or with a padded control.

## The look on the panels

The X4 Pro A/B covered a Song/Ming CJK font (Noto Serif SC) and a Latin serif (Merriweather) at 10, 12 and 14 pt
(design 4, "On the X4 Pro"). Fitted, both measured as FreeType's auto-hinter does. Both boards then drew Bitter as a
TTF and as `.cpfont` files: fitted, it measured as the auto-hinted `.cpfont` on each. Still to do:

- a CJK page on the X3;
- a sans CJK font and a Latin sans.

The camera resolves about 2.7 camera pixels per panel pixel, and the `SCREENSHOT` holds only the B/W plane, so
these questions are still open:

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

Devanagari, Bengali, Arabic and Myanmar are fitted by their own characters' references (design 2.13). The host
measured them (design 4, "Shaped scripts, on the host"), the X3 timed them (design 5), and both boards drew them
at 10-14 pt, fitted and unfitted. Devanagari, Bengali and Myanmar stems came out even (design 4, "`.cpfont` and the
shaped scripts"). Still to do:

- Arabic on a panel: its pages were drawn, but the stem measure counts only vertical stems, and nothing measured
  the joins. Look at joined words.
- Arabic at 10 pt: four join glyphs come out worse with the y width from tatweel than from lam. See whether a word
  shows it.
- Gurmukhi, Gujarati, Oriya, Tamil, Telugu, Kannada, Malayalam and Sinhala are drawn unfitted. FreeType has blue
  strings for most of them. Each needs its line characters, a host sweep like 2.13's and a look on a panel.
- A face of several shaped scripts (a pan-Indic font) leaves its glyph keys unfitted, because a glyph ID does not
  say its script. The shaper knows each run's script: passing it along with the glyph key would let such a face be
  fitted.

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
