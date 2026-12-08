# Stem fitter: grid fitting for the TrueType engine

Record of the stem fitter (`lib/EpdFont/ttf/TtfStemFit.h`, `TtfStemFit.cpp`), added 2026-12-07. Code comments cite
it as "design 2.N": section 2 is the algorithm, step by step. The reference implementation is
`tools/stem-fitter/stemfit.py`; the C++ matches it point for point (section 5).

## 1. Why, and the result in short

The TrueType/CFF engine (`docs/design/cjk-ttf-fonts.md`) draws outlines unhinted. A stem whose edges fall inside
pixels draws as two gray columns instead of one dark one, and the same stroke comes out at a different weight in
each letter. FreeType's auto-hinter fixes that, and CrossPoint's S3 builds use it (`FtFont::HintingMode::Auto`,
`-DFREEINK_FONT_ENABLE_AUTOHINT=1`). The FreeType module costs the C3 62.5 KB of flash, and all of FreeType 188 KB
(measured 2026-12-07). The stem fitter does the part of the auto-hinter that carries the gain, in 8 KB (6.2 KB,
and 1.8 KB for the shaped scripts' rules):

1. Find the near-straight runs of the control polygon along each axis (segments), and pair facing ones into stems.
2. Per axis, give each stem a fitted width and a place on the pixel grid. Where stems crowd, drop the weakest.
3. Move **every** point through one monotone piecewise-linear map per axis, defined by the stems' edges. There is
   no per-point state, no strong and weak points, and no second pass.
4. On the y axis, the baseline, the x-height and the cap height are alignment lines. The x-height and cap height
   come from OS/2. The x-height row is taken from the top of 'o', and so is one standard stem width per axis.

It is judged in 2-bit AA, the display's normal mode: B/W is the exception. A stroke under a pixel stays a clean
gray row. A stroke a fraction above whole pixels keeps the fraction as one gray column, always on the right or top
side. Section 4 has the numbers.

v1 choices:

- Always on: a build constant (`kStemFitVersion`, 0 turns it off), no setting.
- No fitting above 48 px per em (`kStemFitMaxPpem26_6`), where unhinted measured level with fitted.
- Devanagari, Bengali, Arabic and Myanmar are fitted by their own characters' references: the headline or top line,
  and standard widths (2.13). The other shaped scripts, Gurmukhi to Sinhala, are drawn unfitted.
- The advance is never touched, so line breaking and the laid-out sections do not change.

## 2. The algorithm

### 2.0 Input, conventions, constants

Input: the outline after `load()` (and `embolden()`), at the glyph's origin, in 26.6. The fitter works on the
control polygon, so it treats off-curve points like on-curve ones; quadratic and cubic outlines need no separate
handling. The other inputs are `ppem` (26.6) and the reference values (2.12).

All values are integers. `>>` and `& ~63` floor negative values. `round(v) = (v + 32) & ~63`. The axis being fitted
is A (0: x, 1: y): for a point, `u` is its coordinate on A and `v` the other. The fitter does x first, so y sees
the x-fitted outline.

| constant | value | meaning |
|---|---|---|
| `kSlope` | 14 | a vector runs along the axis when `\|dv\| >= 14 * (\|du\| - 1)` and `\|dv\| > \|du\|` (FreeType's 4.1 degrees, one unit of slack) |
| `kMinLen` | 64 | shortest segment, along |
| `kMaxDrift` | 64 | widest a segment may wander, across |
| `kMinOverlap` | 48 | two segments make a stem when they face each other along at least this |
| max stem | `max(ppem / 4, 192)` | widest stem |
| min stem | `max(ppem / 64, 16)` | thinnest stem, a quarter pixel at reading sizes |
| `kDup` | 8 | two stems whose edges both agree this closely are one stroke |
| tolerance | `min(ppem / 40, 32)` | how near a line an edge must be (half a pixel from 20 px per em up) |
| `kBlueReach` | 64 | a line moves an edge at most this far |
| `kXHeightBias` | 40 | a top line's row is `(line + 40) & ~63` (FreeType's x-height threshold) |
| `kEdge` | 8 | a flat edge this near the glyph's own top or bottom may become a single |
| `kNear` | 16 | a single this near an item's edge is not added |
| `kThinMin` | 48 | a stroke under a pixel keeps its width, at least this |
| `kSoftLow`, `kSoftHigh` | 22, 42 | above a pixel: a fraction below 22/64 is dropped, from 42/64 it is a whole pixel, between it stays |
| `kStdDiv`, `kStdMax` | 6, 32 | a stem within `min(std / 6, 32)` of the standard width takes it |
| `kTie` | 3 | stems of one glyph whose widths differ by at most this get one fitted width |
| `kGapKeep`, `kMinGap` | 16, 64 | facing stems at least 16 apart stay at least a pixel apart |
| `kMaxSegments`, `kMaxItems` | 96, 48 | table sizes, per axis |
| `kCoordMax` | 30000 | a glyph with a coordinate beyond this either way is not fitted |
| `kStemFitMaxPpem26_6` | 3072 | no fitting above 48 px per em |

### 2.1 Gate

`Rasterizer::fit()` leaves the glyph as loaded when:

- it has no points;
- `ppem > kStemFitMaxPpem26_6`;
- a coordinate lies outside `[-kCoordMax, kCoordMax]`, so every table entry fits `int16`;
- the outline has no orientation (2.2).

It leaves one axis alone when:

- it is x, and the face is italic or the style will be slanted (3.1);
- it has no segment;
- the segment table or the item table overflows;
- it has no items;
- the knots are out of order (2.10);
- or the map's span exceeds 32,767 (2.11).

The outline is reboxed after the fit (`placeBox()`) in every case.

### 2.2 Orientation

The engine's `orientation()` (`TtfRasterizer.cpp`), through `Rasterizer::orientationNow()`: +1 TrueType (clockwise
outer contours), -1 PostScript, 0 none. Polarities in 2.3 depend on it.

`fit()` takes the same sum in the pass that moves the outline to the glyph's origin. FreeType scales x and y to 14
bits before summing; within `kCoordMax` that changes nothing for an outline under 2^15 units high, which every box
`load()` accepts (255 px) is. A taller outline would be handed to `orientationNow()`.

### 2.3 Segments

Per contour, every point gets the class of the vector to its successor:

- `sign(dv)` when the vector runs along the axis (`kSlope`);
- 0 when it does not;
- none when it has zero length. Such a vector neither starts nor ends a run.

A run of points of one non-zero class is a candidate. A run may wrap round the contour's first point. The walk
starts there anyway: the edges before the first change of class belong to the run the contour ends with, which takes
in their extent when it closes, last, as a walk from the first change would close it. A run is a segment when its extent along is at least `kMinLen` and its spread across
is at most `kMaxDrift`. Its fields:

- `pos`: the middle of its spread across;
- `vmin`, `vmax`: its extent along;
- `pol`: +1 when the ink lies on its high side across (a stem's low edge), -1 when it lies on its low side.

What this means for shapes:

- A straight edge is one segment. A serif end shorter than a pixel is none.
- A round shape has a segment at each extreme where its control polygon is flat for a pixel or more, which is
  where the stems of 'o' come from.
- A diagonal has none.

### 2.4 Stems

Each segment's partner is the segment of the other polarity on its ink side that is between the min and max stem
width away and faces it along at least `kMinOverlap`. Of several, it is the nearest, then the one with the longest
overlap, then the first. A pair whose segments name each other is a stem:

- `lo`, `hi`: the two positions;
- `vmin`, `vmax`: the union of the two extents;
- strength: the overlap.

A counter (white between a falling and a rising edge) is never a stem.

A pair's distance and overlap are the same seen from either segment, so `pairStems()` looks at each pair of a low
edge and a high edge once and offers each to the other. The ties above are broken by index, so the order it looks
in does not change the result.

### 2.5 Selection

Stems in order of strength, strongest first, ties by `lo` then `hi` (a stable sort). A stem that overlaps one already
kept merges into it when both its edges agree within `kDup` (extents joined, strengths added), and is dropped
otherwise. The kept stems end ordered by `lo`. One map per axis cannot fit two overlapping stems.

### 2.6 Singles and the baseline (y axis only)

A segment that is not in a stem becomes a single (`lo == hi`) when it is any of:

- a low edge within `kEdge` of the glyph's bottom;
- a high edge within `kEdge` of its top;
- a low edge within the tolerance of the baseline;
- a high edge within the tolerance of a top line.

It is skipped when it lies within `kNear` of an item. Then, unless an item lies within `kNear` of y = 0, a baseline
item is added at 0 that is never dropped. The items are sorted by `lo`, then `hi`. A single at the previous item's
high edge is dropped (one single per place).

### 2.7 Widths

A stem within `min(std / kStdDiv, kStdMax)` of the standard width takes it. Its fitted width:

```
fitted(w):
  if w < 64: return max(w, kThinMin)       # under a pixel: kept, at least 3/4 px; one gray row in AA
  f = w & 63
  if f < kSoftLow:  return w - f           # the fraction dropped
  if f >= kSoftHigh: return w - f + 64     # a whole pixel more
  return w                                 # black core and one gray column
```

A stem whose width is within `kTie` of an earlier stem's takes that stem's fitted width, so equal strokes in one
glyph stay equal. A stem's footprint is its fitted width rounded up to whole pixels.

### 2.8 Places

A stem's low edge goes to `round(lo)`, so the fraction of a soft width is the gray column above or right of it.
Two exceptions on the y axis:

- an item whose low edge is within the tolerance of the baseline goes to 0;
- an item whose high edge is within the tolerance of a top line, with that line's row within `kBlueReach`, has its
  high edge put on the row (`ideal = row - footprint`, placed from the high side).

A place depends only on the stem's own edges, its width and the lines, so one design feature lands on the same row
in every glyph unless crowding drops it.

### 2.9 Crowding

Two facing stems (both `lo != hi`, overlapping along, at least `kGapKeep` apart) need `kMinGap` between their
footprints. From both ends the fitter computes how far each item may sit from its ideal place. Where an item cannot
sit at its ideal place with the footprints and gaps around it, the weakest such item is dropped, never the
baseline, and this repeats until none conflicts. Every surviving item then sits at its ideal place. A dropped stem
is not fitted: its points move with the map between its neighbours, as FreeType's skipped CJK stems do.

### 2.10 Knots and pins

Each item gives knots of origin and fitted place: its low edge, and its high edge when it is a stem. Pins keep the
glyph's own lowest and highest coordinates from being carried along with the outermost stem:

- An outer span may shrink to half; past that its end moves.
- On y, a bottom near the baseline pins to 0, and a top near a line pins to its row.

Two stems may share an edge, as crossing strokes drawn as separate contours do (囊, 晫), so origins only need to be
non-decreasing. Origins or places that decrease leave the axis alone.

### 2.11 Moving the points

```
warp(u):
  below the first knot or above the last: shifted with it
  between knots a and b: a.to + (2 * (u - a.from) * (b.to - a.to) + den) / (2 * den),  den = b.from - a.from
```

Every point, on and off curve, goes through the map, so straight lines stay straight and the order of points on
each axis is kept. Within 2^15 the products stay in 32 bits.

Points along a contour mostly stay in one knot interval or move to the next, so the interval is held until a point
leaves it, and the search steps from there. A point on the interval's upper knot (most points of a straight stroke)
takes that knot's place, which is what the formula gives there. Elsewhere the division by `2 * den` is a
multiplication by the interval's reciprocal `ceil(2^32 / (2 * den))`, whose high word is the quotient or one more;
one comparison corrects it. That is exact for every dividend below 2^32.

The ends of the axis's extent go through the same map. It is monotone, so they are the ends of the fitted extent, and
the bitmap box (3.2) is taken from them rather than from the points again.

### 2.12 Reference values

Per face, size, synthetic-bold state and script (`StemFitReferences`, 16 bytes; the scripts in 2.13):

- the lines, from OS/2 version 2 or later (`sxHeight`, `sCapHeight`), scaled with the engine's `mulFix`
  (`stemFitLines()`);
- `stdWidth[A]`: the width of the strongest stem of 'o' on each axis, or 0. 'o' is loaded as the style draws it,
  emboldened when the style is (`Rasterizer::measureStemFit()`);
- the x-height row: `(top of 'o' + 40) & ~63` when 'o' tops out within a pixel of the OS/2 x-height, else the
  line's own row. FreeType decides the row from the round letters' overshoot (`af_latin_metrics_scale_dim`).
  From the flat OS/2 height, Merriweather at 14 pt puts every x-height top on row 16, where FreeType and unhinted
  text reach 17.

`TtfFontSet::fitReferences()` measures them and keeps the last eight in `fits_`, round robin. That is enough for a
body's four styles, a heading size and an accent family. 'o' is loaded before the glyph being drawn, since both use
the scratch block.

### 2.13 Shaped scripts

The Latin references do not fit these scripts. Noto Sans Devanagari's OS/2 x-height and cap height are not its
headline, and Noto Naskh Arabic has none. FreeType's auto-hinter keeps one set of references per script, taken from
its own characters (`afblue.dat`, `afscript.h`). The fitter does the same for four scripts (`ScriptRules`,
`TtfStemFit.cpp`, and `SCRIPTS` in `stemfit.py`):

| Script | Top line from | Its tops | Standard widths from |
|---|---|---|---|
| Devanagari | क न म उ छ ट ठ ड | flat only: the headline | ठ व ट |
| Bengali | অ ড ত ন ব ভ ল ক | flat only: the headline | ০ ৪ |
| Arabic | none: the joins run on the baseline | | x: ل ح; y: ـ (tatweel, the join stroke itself) |
| Myanmar | ခ ဂ င ဒ ဝ ၥ ၊ ။ | the highest point | ဝ င ဂ |

- **The top line** is the median of the tops of the line characters the face has: after a sort, `tops[n / 2]`, as
  FreeType takes `flats[num_flats / 2]`. A flat top is the highest top edge among the glyph's y-axis segments (2.3).
  The line takes the x-height's place in `StemFitReferences`, and its row is `(line + 40) & ~63` as the x-height's.
  A shaped script has no cap-height line.
- **The standard width** on each axis is that of the strongest stem (2.12) of the first standard character the face
  has, else of the first line character. The y width of Arabic comes from tatweel, because lam's is thicker than the
  join stroke.
- **Marks.** GPOS placed a mark against its base's unfitted top, and the top line moves that top by `row - line`. A
  glyph wholly above the top line, whose lowest point is at least `line - tolerance` (2.0), moves by the same amount, as a
  whole, and nothing else of it is fitted. A mark that reaches lower is fitted as any other glyph.

Which references a glyph gets (`TtfFont::load()`):

- **A code point's glyph**: its Unicode block's script (`fitScriptOf()`). The Arabic blocks and both presentation-form
  blocks, Devanagari and its extension, Bengali, and Myanmar with its extensions. U+0A00-0DFF (Gurmukhi to Sinhala)
  are drawn unfitted. Everything else takes the default references of 2.12.
- **A glyph key** (a shaped run's glyph, from `0x110000`, `glyph_key::is()`): a glyph ID does not say its script, so
  the face's script is used (`shapedScriptOf()`). That is the one script of the four whose characters the face maps.
  When the face maps none of them, or also maps another shaped script, its keys are drawn unfitted. The test for
  another script includes the KA of each script without rules. Noto Sans has a Devanagari block, so its keys are
  Devanagari's.

`TtfFontSet::fitReferences()` keeps the references per script among its eight entries.

## 3. Integration

### 3.1 Order with synthetic bold and italic

`TtfFont::load()`: `load -> embolden -> fit -> slant`.

- **After embolden.** The fitter sees the bold stems and the bold gaps, and the gap rule protects them. The
  standard width is measured on the emboldened 'o' for the same reason.
- **Before slant.** The shear moves x by y and leaves y alone, so the fitted rows survive it.
- **No x fit for an italic face or a slanted style.** Italic stems are not vertical and the slope test finds none.
  The shear would move fitted columns off the grid again. FreeType skips the axis for italics too.

### 3.2 The box and the ladder

A fitted glyph's box can grow by a pixel at each end. `planScratch(..., fitted)` gives the output region 4 more rows
and columns. That costs 67-221 bytes for Noto Sans and Noto Sans JP at 12-30 pt (arithmetic from head's box), none
at the 4 KB cap, and only while a miss is drawn. A glyph whose fitted form still does not fit or cannot be placed
is drawn unfitted. That is the first rung of the ladder before "upright" and "unemboldened": each synthetic form is
tried fitted, then unfitted.

### 3.3 The glyph store's identity

`kStemFitVersion` is hashed into the **set** identity (`setIdentity()`, `TtfFamily.cpp`), not into `kRenderVersion`.
A change to the fitter rebuilds the glyph stores once, and font IDs, sections and line breaks stay.

Two values a section caches from ink boxes, an italic drop cap's width and a narrowed CJK mark's place
(`cjk-ttf-fonts.md`), keep the unfitted box until the section is rebuilt for another reason. They are off by at
most a pixel. `SECTION_FILE_VERSION` was not bumped for that.

## 4. Evaluation

Host measurements, made with the prototype harness before the port. The harness and the fonts beyond the repo's
test fonts are not in the repo. Each figure is at 10, 12 and 14 pt and 150 DPI, on the 2-bit levels the engine draws
(nibble >= 12 / 8 / 4).

The metrics:

- **fringe**: gray pixels in a straight run of three or more with ink across the run, per ink pixel of the
  unhinted page. These are blurred stroke edges, or a stroke straddling two rows. Lower is crisper.
- **ink**: the sum of levels against unhinted, which shows how faithful the weight is.

The table compares unhinted, FreeType's auto-hinter and the fitter:

| Font | fringe unhinted | FreeType auto | stem fitter | ink, FreeType auto | ink, stem fitter |
|---|---|---|---|---|---|
| Noto Serif SC | .30 .29 .29 | .15 .16 .06 | .16 .15 .05 | +1.9 +9.7 +5.1 % | 0.0 +9.5 +5.1 % |
| Noto Sans SC | .32 .29 .27 | .25 .14 .12 | .24 .09 .06 | -1.0 +2.8 -0.6 % | +3.0 +4.9 +0.2 % |
| Noto Serif JP | .36 .32 .27 | .13 .12 .10 | .13 .11 .11 | +1.6 +8.0 +2.7 % | -0.3 +6.8 +3.5 % |
| Merriweather | .19 .16 .14 | .16 .07 .12 | .16 .05 .10 | +3.3 +3.5 +6.6 % | +3.5 +7.3 +5.3 % |
| Lora | .14 .27 .23 | .01 .15 .01 | .02 .11 .05 | +7.0 +6.0 +4.0 % | +3.4 +4.3 +3.4 % |

- The fitter has less fringe than FreeType in 10 of 15 cells and is within .01 in two. It has more on Lora at 10 and
  14 pt (FreeType rounds Lora's 14 pt stems to 3 px) and on Noto Serif JP at 14 pt.
- **The thin rule.** At 10 pt the Song/Ming horizontals are 0.6-0.9 px. A one-pixel minimum draws them black: +8.9 %
  ink on Noto Serif SC, and the face's stroke contrast is gone. Kept at their width, at least 0.75 px, they draw as
  one clean gray row, as FreeType's do.
- **The low edge on the grid.** If the fitter put whichever edge was nearer on the grid, the gray column of a soft
  width would fall left in one letter and right in the next. Merriweather at 10 pt drew `331` in seven stems and
  `133` in four. With the low edge always on the grid, every stem has one pattern, and fringe and ink move by under
  .02 and 2 %.
- **Whole-pixel widths** (all fractions rounded) are crisper still: fringe .00-.05. They are uneven, though:
  - Noto Sans SC at 10 pt draws 括 and 四 with 2 px verticals beside the 1 px verticals of 域 and 辽.
  - The weight swings with size: Merriweather -6.4 % at 10 pt, Noto Serif SC +13.5 % at 12 pt.

  They are kept in the reference only as a possible "sharper" choice later.

### On the X4 Pro

A camera A/B was run on 2026-12-07 with `tools/camera-lab`. The two builds differed only in `kStemFitVersion`: 0
(off) and 1. Each build drew one page per font, in 2-bit AA, at 10, 12 and 14 pt:

- a Noto Serif SC subset (CFF), drawn by the engine;
- a Merriweather subset (TrueType), drawn by the engine;
- the same two fonts as `.cpfont` files from FreeType's auto-hinter. They draw the same bytes under both builds, so
  they serve as the reference and the drift check.

Two sources were measured:

- **The camera** gives the levels. It resolves about 2.7 camera pixels per panel pixel and the lens blurs, so a
  level is a local mean.
- **The `SCREENSHOT` of the B/W plane** is exact but shows no grays.

Figures at 10 / 12 / 14 pt, unfitted → fitted (auto-hinter in brackets):

| Measure | Noto Serif SC | Merriweather |
|---|---|---|
| Darkest 1 % of the page, camera level (0 black, 255 white) | 149.8 / 135.8 / 115.7 → 149.9 / 121.2 / 100.2 (146.7 / 120.3 / 99.9) | 90.6 / 81.4 / 62.4 → 86.9 / 58.6 / 55.2 (87.1 / 60.5 / 55.5) |
| Edge energy, camera (mean gradient) | 6.2 / 7.4 / 8.6 → 6.4 / 8.0 / 9.6 (6.6 / 8.1 / 9.6) | 14.8 / 15.4 / 14.6 → 15.6 / 16.5 / 15.4 (15.6 / 15.5 / 14.9) |
| Black pixels in the B/W plane | 38,239 / 41,077 / 44,023 → 35,099 / 38,973 / 39,537 (35,655 / 39,329 / 39,819) | n/a |
| Share of horizontal black runs 3 px wide, B/W plane | .086 / .168 / .326 → .080 / .124 / .177 (.078 / .130 / .181) | .523 / .478 / .335 → .648 / .554 / .145 (.630 / .580 / .102) |

The noise floor is the mean level difference per panel pixel between two shots of one page. It was 1.2-2.3 for the
same build and 1.3-2.7 for the auto-hinted fonts across builds, with one outlier at 5.0 (Merriweather 12 pt). The
fitted Noto Serif SC page came closer to the auto-hinted page: from 5.2 to 3.8 at 12 pt and from 5.3 to 3.7 at
14 pt. At 10 pt it did not (3.1 to 3.4).

The Latin pages are not compared pixel by pixel: the engine's page and the `.cpfont` page lay out differently.

In short:

- Fitted, both fonts measure as the auto-hinter does: in darkness, in edges, and in the stroke widths of the B/W
  plane.
- The B/W plane of the CJK page shows the gain: unfitted strokes straddle two pixels unevenly, fitted ones are
  single clean strokes.
- At 10 pt the CJK camera figures hardly move, although the B/W plane changes as at the larger sizes: 8 % fewer
  black pixels, against 5 % at 12 pt and 10 % at 14 pt. The camera does not resolve that page's difference.

Each picture below is one line of a page, in three rows: unfitted, fitted, and FreeType's auto-hinter. The B/W plane
is drawn at 4x. The camera pictures are mapped through the white and black baselines.

![Noto Serif SC 12 pt, B/W plane](../images/stem-fitter/cjk-12pt-bw.png)
![Noto Serif SC 12 pt, camera](../images/stem-fitter/cjk-12pt-camera.png)
![Noto Serif SC 14 pt, B/W plane](../images/stem-fitter/cjk-14pt-bw.png)
![Merriweather 12 pt, B/W plane](../images/stem-fitter/latin-12pt-bw.png)
![Merriweather 12 pt, camera](../images/stem-fitter/latin-12pt-camera.png)
![Merriweather 14 pt, B/W plane](../images/stem-fitter/latin-14pt-bw.png)

### Shaped scripts, on the host

Measured with the prototype harness before the port, on Noto Sans and Noto Serif Devanagari, Noto Sans Bengali,
Noto Naskh Arabic and Noto Sans Myanmar at 10, 12 and 14 pt. "With the Latin rules" means OS/2 lines and 'o', as
a code point's glyph was fitted before 2.13.

- **Headlines.** The core glyphs are those whose headline has the same top and bottom row unfitted: 651 in Noto
  Sans Devanagari, 515 in the serif and 449 in Bengali. The share of them that kept one top row and one bottom row
  in AA:
  - Devanagari, sans and serif: 100 % at every size. With the Latin rules: 73.4 % (sans) and 99.2 % (serif) at
    10 pt.
  - Bengali: 97.6 % at 10 pt and 100 % at 12 and 14 pt. With the Latin rules: 59.5 % at 10 pt.
- **Arabic joins.** The share of joining glyphs whose join stroke kept tatweel's rows in AA (right joins and left
  joins): 99.3 % and 97.5 % at 10 pt, 99.6 % and 100 % at 12 pt, 99.1 % and 99.4 % at 14 pt. No join edge moved
  inward, away from its neighbour, by a quarter pixel or more. Ten right joins at 12 pt and one at 14 pt moved
  outward by half a pixel or more (at most 47/64 px), so they overlap their neighbour. Four 10 pt glyphs came out
  worse than with the y width from lam (`uni0750.init`, `uni06AA.medi`, `uni06AA.init`, `_885`). At 12 and 14 pt
  none did.
- **Myanmar.** 220 of the 221 glyphs with a top at the line drew it on one row (99.5 %), at each size.
- **Marks.** The mark rule caught 85 of 169 marks in Noto Sans Devanagari, 116 to 122 of 212 in the serif, 13 of 57
  in Bengali and 35 of 241 in Myanmar. It also caught 1 to 3 glyphs per font that GDEF does not call marks, signs
  that sit above the line as well (Vedic signs, Myanmar's reduplication signs). For every base with a flat top at the line, the gap between it and
  a mark changed by less than half a pixel.

The panels' figures for Devanagari, Bengali and Myanmar are in the next section.

### `.cpfont` and the shaped scripts, on the X4 Pro and the X3

A second A/B was run on 2026-12-08 on both boards. The builds differed only in `kStemFitVersion`: 0 (off) and 2. Each
build drew one page per font, in 2-bit AA, at 10, 12 and 14 pt:

- Bitter, the weight 500 instance of the Google variable font (TrueType), drawn by the engine;
- the same instance as two `.cpfont` files. One was converted with CrossPoint's default load flags (`FT_LOAD_RENDER`),
  one with the auto-hinter forced, as this fork's converters do (`fontconvert_sdcard.py`). An instance of a Google
  variable font keeps a 7-byte `prep` and no other instructions, and that stops FreeType from auto-hinting it, so
  the default flags draw it unhinted. Both `.cpfont` pages drew the same bytes under both builds;
- Noto Sans Devanagari, Noto Sans Bengali, Noto Naskh Arabic and Noto Sans Myanmar, drawn by the engine. The X3 drew
  its card's own versions of the Devanagari and Bengali fonts.

The camera could not separate the builds: the same page differed by 5-10 levels between runs a few minutes apart, as
much as the builds did. The figures come from the `SCREENSHOT`'s B/W plane. A black pixel belongs to a vertical stem
if its column of black is at least 6, 7 or 8 rows long (10, 12, 14 pt). Each pixel row of a stem is counted by the
stem's width there. The tables give the share of stem rows at a width, X4 Pro / X3.

| Bitter | 10 pt, 2 px | 10 pt, 3 px | 14 pt, 3 px | 14 pt, 4 px or more |
|---|---|---|---|---|
| `.cpfont`, default flags | .462 / .462 | .285 / .284 | .537 / .536 | .172 / .178 |
| TTF, unfitted | .486 / .488 | .285 / .284 | .535 / .535 | .170 / .177 |
| `.cpfont`, auto-hinter | .713 / .716 | .053 / .053 | .650 / .648 | .055 / .067 |
| TTF, fitted | .712 / .712 | .050 / .051 | .634 / .630 | .052 / .064 |

At 12 pt Bitter's stems are close to a whole 3 px, and all four pages draw them alike (3 px: .57-.62).

| 12 pt, unfitted → fitted | 2 px | 3 px |
|---|---|---|
| Devanagari | .289 → .664 / .281 → .656 | .434 → .042 / .428 → .032 |
| Bengali | .274 → .667 / .260 → .653 | .426 → .040 / .422 → .036 |
| Myanmar | .375 → .416 / .382 → .413 | .193 → .051 / .195 → .052 |

At 10 pt the share at 3 px falls as well (Devanagari .109 → .053 / .099 → .037, Bengali .077 → .049 / .055 → .032,
Myanmar .141 → .055 / .141 → .054). At 14 pt Devanagari and Bengali gather on 3 px (Devanagari .515 → .561 / .506 →
.549, Bengali .483 → .562 / .461 → .537), and Myanmar moves from 3 px to 2 px. Arabic is left out: its strokes run
along the line, and this measure counts only vertical stems.

Controls: the `.cpfont` pages were bit-identical between the builds, and a repeated TTF page equalled its first shot.
On the X3 only the status-bar clock differed, so the page bodies were compared.

In short:

- Unfitted, the engine's TTF measures as the `.cpfont` from CrossPoint's default flags. Fitted, it measures as the
  auto-hinted `.cpfont`, on both boards.
- At 12 pt, unfitted, Devanagari and Bengali stems split between 2 and 3 px. Fitted, 3 px rows fall from about two
  in five to one in twenty-five; in Myanmar from one in five to one in twenty.
- On Bitter the two boards agree to .012. The shaped scripts differ by up to .025, with other font versions on the X3.

![Bitter 10 pt, B/W plane](../images/stem-fitter/bitter-10pt-bw.png)
![Noto Sans Devanagari 12 pt, B/W plane](../images/stem-fitter/devanagari-12pt-bw.png)

## 5. Tests and cost

- `test/ttf_rasterizer/TtfStemFitTest.cpp` compares every glyph of ten fonts at 8, 10, 12, 14 and 20 pt with the
  reference, as FNV-1a hashes of the fitted points in blocks of 256 glyphs. The fonts are Noto Sans Regular and
  Italic, Source Serif 4 Caption, and Noto Sans JP in TrueType and CFF and Noto Serif JP in CFF. Four more are
  fitted with their script's references (2.13): Noto Sans Devanagari, Noto Sans Bengali, Noto Naskh Arabic and Noto
  Sans Myanmar. That is 63,905 glyph fits, of which 61,676 move. `tools/stem-fitter/gen_golden.py` writes `stem_fit_golden.h` from
  `stemfit.py`, with outlines from FreeType unhinted (equal to the engine's, `TtfVsFreeTypeTest.cpp`). A change to
  the fitter changes both files and bumps `kStemFitVersion`.
- The rules the golden fonts do not show on their own are tested on a built font: the OS/2 lines, a stem put on the
  grid with its fraction above it, the x axis left alone, the size cap and the plan's room. For 2.13: the top line
  measured, a mark moved with it, a glyph below it fitted as any other, and a face of several shaped scripts left
  unfitted. The script of each block and of the shaped test fonts is tested too.
- `test/ttf_font/` draws its references fitted as the engine does, along the whole synthetic ladder.
- Flash: the C3 (`default`) grows by 6,222 bytes (6,144,863 to 6,151,085), by 1,752 more for 2.13 (to
  6,152,837), and by 1,214 more for the speed-ups below (to 6,154,051). The `RAM:` line is unchanged.
- Time, on the X3 (ESP32-C3), 2026-12-07: the font bench (`bench/ttf_raster_main.cpp`, env `bench_ttf_raster`)
  draws each glyph set unfitted, fitted, unfitted again, bold and bold fitted. Each figure is the mean per glyph
  for the load, the fit and the rasterization, with no store write. The 12 pt Japanese sets are 186 kana and kanji,
  or the 20 densest kanji.

  | Glyphs | Unfitted | Fitted | Added |
  |---|---|---|---|
  | Source Serif 4 Caption, 10 pt | 272 µs | 486 µs | 214 µs |
  | the same, 12 pt | 304 µs | 523 µs | 219 µs |
  | the same, 14 pt | 336 µs | 552 µs | 216 µs |
  | the same, 14 pt, synthetic bold | 589 µs | 835 µs | 246 µs |
  | Noto Sans JP TrueType, kana and kanji | 496 µs | 831 µs | 335 µs |
  | the same, kanji | 703 µs | 1,409 µs | 706 µs |
  | Noto Sans JP CFF, kana and kanji | 531 µs | 1,085 µs | 554 µs |
  | the same, kanji | 806 µs | 1,722 µs | 916 µs |
  | Noto Sans JP CFF with subroutines, kana and kanji | 551 µs | 1,125 µs | 574 µs |
  | the same, kanji | 839 µs | 1,806 µs | 967 µs |

  - The two unfitted passes give the same times and output, so the order of the passes does not show in the
    figures.
  - The fitted 14 pt serif output hashes as the host's does (`kSerifRegular14ptFitted`, checked by
    `TtfStemFitTest`'s `StemFitBench`).
  - The references take 340-400 µs for a TrueType face and 710-780 µs for a CFF face. They are measured once per
    face, size and weight.
  - The loop task's stack runs 416 B deeper: the lowest free fell from 14,056 to 13,640 B. The shaped scripts
    (2.13) took 48 B more (13,592 B on 2026-12-08). With the speed-ups below the lowest free is 13,640 B again,
    although `-fstack-usage` (RV32 `-Os`) gives their deepest frames 64 B more.
  - The estimate from operation counts was 0.1 ms for a Latin glyph and 0.35 ms for a CJK glyph. Latin costs twice
    that. TrueType kana and kanji cost what was estimated. CFF and dense kanji cost up to 2.8 times as much.
- Instructions, 2026-12-08: since that timing the fitter does the same work in fewer instructions, with every fit
  unchanged (39 fonts at 8 sizes, with the default references and with each shaped script's, and the same again in
  synthetic bold: 3,758,580 and 3,758,560 fits). The engine was built
  with the C3's compiler at `-Os` and run under an emulator (Unicorn), which counts RV32 instructions per glyph:

  | Glyphs, 12 pt | Load and raster | Fit, before | Fit, now |
  |---|---|---|---|
  | Noto Sans JP CFF, the 20 densest kanji | 89.8k | 71.3k | 31.5k |
  | the same, kana and kanji | 59.9k | 30.9k | 14.5k |
  | Source Serif 4 Caption, ASCII | 28.1k | 16.7k | 8.0k |

  Fitted over unfitted that is 1.79 to 1.35, 1.52 to 1.24 and 1.59 to 1.28 in instructions. Where they went: struct
  copies the compiler made calls to `memcpy` (136 a kanji), closures in the segment walk, a division per point (189
  divisions a kanji then, 25 now), each pair of segments looked at twice, and three passes over the points that the
  fit shares now. In synthetic bold the fit halves as well: 70.1k to 31.0k a kanji, 31.0k to 14.6k for kana and
  kanji. The unfitted load runs 120 instructions more a glyph (0.3 %), from the box function split in two.
- Time again, on the X3, 2026-12-08: the font bench with the fitter before the speed-ups (master 6bbce2868) and
  after them, two runs each, one after the other. Each figure is the mean of the two runs, which differ by under
  1 %. All 85 bench outputs hash the same in all four runs. Added is fitted minus unfitted in the same build.

  | Glyphs | Unfitted | Fitted, before | Fitted, now | Added, before | Added, now |
  |---|---|---|---|---|---|
  | Source Serif 4 Caption, 10 pt | 273 µs | 482 µs | 370 µs | 210 µs | 97 µs |
  | the same, 12 pt | 305 µs | 519 µs | 405 µs | 216 µs | 100 µs |
  | the same, 14 pt | 337 µs | 548 µs | 433 µs | 212 µs | 96 µs |
  | the same, 14 pt, synthetic bold | 588 µs | 833 µs | 700 µs | 244 µs | 112 µs |
  | Noto Sans JP TrueType, kana and kanji | 497 µs | 829 µs | 649 µs | 334 µs | 152 µs |
  | the same, kanji | 702 µs | 1,402 µs | 1,019 µs | 702 µs | 317 µs |
  | the same, kanji, synthetic bold | 1,384 µs | 2,114 µs | 1,713 µs | 726 µs | 330 µs |
  | Noto Sans JP CFF, kana and kanji | 540 µs | 1,081 µs | 812 µs | 554 µs | 273 µs |
  | the same, kanji | 808 µs | 1,731 µs | 1,234 µs | 931 µs | 426 µs |
  | the same, kanji, synthetic bold | 1,492 µs | 2,446 µs | 2,084 µs | 966 µs | 593 µs |
  | Noto Sans JP CFF with subroutines, kana and kanji | 559 µs | 1,129 µs | 859 µs | 581 µs | 300 µs |
  | the same, kanji | 845 µs | 1,802 µs | 1,309 µs | 964 µs | 464 µs |

  - The fit costs 48-55 % less, as the instructions said. Fitted over unfitted, Latin went from 1.63-1.77 to
    1.28-1.36, TrueType Japanese from 1.67-2.00 to 1.31-1.45, CFF Japanese from 2.05-2.16 to 1.51-1.55.
  - The bold CFF fit gained less in this image, 21 % for kana and kanji and 39 % for the dense kanji, and unfitted
    CFF glyphs took 1-2 % longer. Yet the bold fit's instructions halved as the others did, and the unfitted load
    runs only 0.3 % more. CFF times depend on where the linker puts the code, as the layout test below shows.
- The shaped scripts, on the X3, 2026-12-08: the bench also draws the book subsets of the four scripts of 2.13
  (`test/fixtures/fonts/`), every glyph at 12 pt, fitted with the references of the face's script as a shaped run's
  glyphs are. Two runs of each build; all 105 outputs hash the same in all four runs.

  | Book subset, 12 pt | Glyphs | Unfitted | Fitted, before | Fitted, now | Added, before | Added, now |
  |---|---|---|---|---|---|---|
  | Noto Sans Devanagari | 403 | 344 µs | 586 µs | 457 µs | 242 µs | 113 µs |
  | Noto Sans Bengali | 315 | 338 µs | 569 µs | 445 µs | 231 µs | 107 µs |
  | Noto Naskh Arabic | 303 | 285 µs | 460 µs | 370 µs | 175 µs | 85 µs |
  | Noto Sans Myanmar | 470 | 322 µs | 491 µs | 401 µs | 169 µs | 79 µs |

  Fitted over unfitted went from 1.52-1.70 to 1.25-1.33, and in synthetic bold from 1.31-1.38 to 1.17-1.21. A script's
  references take 0.7-1.6 ms, and 0.7-3.8 ms in synthetic bold, once per face, size and weight: they load the
  script's line and standard characters.
- A layout test, in that larger image (1.1 MB). Three builds ran twice each: master's fitter, master's fitter with
  1,152 bytes of code that never runs added to `TtfStemFit.cpp` (as much as the speed-ups add), and the new fitter.
  - The padding alone made unfitted CFF glyphs 1-6 % slower, 6-16 % in synthetic bold. It moved master's CFF fit by
    up to 84 µs.
  - TrueType, Latin and the shaped scripts moved by about 1 %, except the row that reads 8 KB of other flash per
    glyph.
  - With the new fitter, unfitted CFF glyphs were 3-9 % slower than with master's, within what the padding did. The
    CFF differences come from where the code falls in the C3's 16 KB flash cache, not from the new code.
  - The new fitter's own cost held from one image to the other: 426 and 430 µs for the dense CFF kanji, 100 and 99
    µs for Latin at 12 pt.
  - A CFF change timed on the C3 needs the same layout on both sides, or a padded control like this one.
- RAM:
  - the tables take 1,840 bytes in the scratch block's cell pool, between `load()` and `rasterize()`, which no
    other step uses then (`static_assert` in `setPlan()`), and nothing per point;
  - `TtfFontSet::fits_` holds 192 bytes;
  - the plan's room is described in 3.2.

## 6. Not done

The device checks are listed in `docs/future_work/stem-fitter.md`:

- a page timed with a cold store, fitted and unfitted (section 5);
- CJK on the X3, and sans fonts (the A/Bs are in section 4);
- B/W pages, where a 0.75 px hairline turns black;
- synthetic bold and italic;
- Arabic joins on a panel, and rules for the eight shaped scripts without them;
- whether to offer a setting.
