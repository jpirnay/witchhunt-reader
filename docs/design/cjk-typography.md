# CJK typography (PR A3) and per-language text rules: design

Status: Shipped: A3a #520, A3b #575. Design record; the code is the authority. Section 11 records what was built,
with the line breaking underneath (#481, #497), ruby and emphasis dots (#554, #566) and line spacing.

## 1. Why

CJK books now break lines correctly (A2, #497): no hyphens, kinsoku, Korean words whole. What they still lack
is the spacing a CJK typesetter would give them. The maintainer does not read CJK, so the bar is not "looks
right to us" but the published layout requirements:
- **JLREQ**, Requirements for Japanese Text Layout (W3C);
- **CLREQ**, Requirements for Chinese Text Layout (W3C);
- **KLREQ**, Requirements for Hangul Text Layout and Typography (W3C).

**The gaps, against those documents.** Upstream crosspoint-reader (checked at `upstream/develop`
261726f6, 2026-10-19) has kinsoku and basic ruby, and none of the rest:

| What the requirements describe | Upstream | KOReader | Here, after A3 |
|---|---|---|---|
| Full-width punctuation set half-width at line edges and in runs | no | yes, one table per language | yes, one table per language |
| Justified CJK lines that end flush | no, ragged by up to one glyph | yes, but the remainder is lost or biased | yes, remainder spread evenly |
| Push-in: shrink punctuation on a line before breaking it earlier | no | only to avoid a one-glyph hole | yes, in every breaker |
| A gap between CJK and Latin letters or digits | no | ¼ em, fixed | ¼ em, shrinks and stretches with the line |
| Characters on a whole-em grid | no | opt-in style tweak | on for Chinese and Japanese books |
| Rules chosen per language from one place | no | yes (`TextLangCfg`) | yes, the typography profile (section 3) |

## 2. Decided

By the maintainer, in conversation on 2026-10-19:
- **A3 is "CJK punctuation and spacing":** the planned justification, squeeze and grid, plus push-in, the
  per-language punctuation tables and the CJK–Latin gap.
- **Ruby's extras stay with ruby (PR B):** emphasis dots (傍点) and proper ruby spacing (section 9).
- **The book's language is enough.** `lang` attributes inside a book are not followed in this round.
- **One generic routine decides the typographic rules per language**, and text direction belongs in it even
  though only left-to-right horizontal text is implemented now.

## 3. The typography profile

**What it is.** One read-only description of how a language's text is laid out, chosen once from the book's
language tag. Layout code asks the profile instead of testing for "is this a CJK book" in several places, so a
new language, or a correction for an existing one, changes one table entry.

**Fields** (the names are the builder's):
- **Hyphenation:** the patterns to use. Today's `LanguageRegistry` lookup becomes the profile's; the profile
  replaces `Hyphenator::setPreferredLanguage(epub->getLanguage())`'s role of deciding it.
- **Line breaking:** at spaces (Latin and the default); between characters (Chinese, Japanese); whole words with
  line-end syllable splits when hyphenation is on (Korean). A2's character-class rules
  (`lib/Epub/Epub/CjkLineBreak`) stay character-driven (section 5.6); the profile only says which language rules
  apply on top.
- **Justification:** at word spaces, or at the gaps between characters.
- **Punctuation table:** none, Simplified Chinese, Traditional Chinese or Japanese (section 5.2).
- **CJK–Latin gap:** on or off (section 5.4).
- **Whole-em grid:** on or off (section 5.5).
- **Direction:** see section 4.

**Selection** (my call, matching KOReader's `TextLangCfg`, which is proven on these tags):

| Book language | Profile |
|---|---|
| `ja*` | Japanese |
| `zh-Hant*`, `zh-TW`, `zh-HK`, `zh-MO`, `lzh` (Classical Chinese) | Traditional Chinese |
| a bare `zh` (no script, no region) | Simplified Chinese across a line, Traditional Chinese down a column (#1209) |
| any other `zh*` | Simplified Chinese |
| `ko*` | Korean |
| anything else, missing or unknown | the language's existing behaviour: Latin rules, its hyphenation patterns |

**Where it lives:** with the layout code (`lib/Epub/Epub`), resolved once per section build from
`Epub::getLanguage()` and handed to the parser and `ParsedText`. How it is passed is the builder's call; it must
not become another global that a background task could see half-updated.

## 4. Direction (data only in this round)

There are three separate questions, and they have different owners:

| Question | Owner | Values | Now |
|---|---|---|---|
| Which way characters run inside a line | the script, so the profile | left-to-right; right-to-left for Arabic and Hebrew, with Latin and digits embedded left-to-right | only left-to-right is implemented |
| Whether lines are horizontal or vertical | the book (CSS `writing-mode`); the profile only says whether vertical is legitimate | horizontal; vertical, columns right-to-left (most Japanese novels, many Traditional Chinese books); vertical left-to-right (Mongolian) | only horizontal |
| Which way pages turn | the book (OPF spine `page-progression-direction`) | left-to-right; right-to-left (vertical Japanese and Chinese, Arabic, Hebrew) | only left-to-right |

**In A3:** the profile carries the inline direction (left-to-right for every language this round) and a
"vertical allowed" flag (Japanese, Chinese). Nothing reads them yet. The reserved RTL fields in
`lib/Epub/Epub/content/CompiledContent.h` (base direction bits, per-word bidi level) are where right-to-left
text will land; the profile is where it will be decided. Parsing `writing-mode` and `page-progression-direction`
is not part of A3.

## 5. A3: what changes on the page

### 5.1 Justification

- **CJK gaps stretch** when a line is justified; the CJK–Latin gap stretches too (5.4).
- **The remainder is spread:** after `spare / gaps`, the leftover pixels go 1 px each to evenly spaced gaps, so a
  justified CJK line ends flush. Upstream's lines are ragged by up to one glyph.
- **Latin rules stay as they are:** the `effWidth/8` cap. No stretch before closing punctuation, at a gap without a
  space; a word space stretches whatever follows it (since section version 170).
- **No guide dots** at a CJK gap (decided at render time from the boundary's codepoints; nothing stored).
- **Last lines** of a paragraph stay unjustified, as today. (KOReader gives the last line the spacing of the line
  above to keep columns; out of scope, section 10.)

### 5.2 Punctuation widths, per language

- **Classes:** the JLREQ character classes for punctuation: opening bracket, closing bracket, dividing
  punctuation (！？), middle dot (・：；), full stop (。．), comma (、，), ideographic space, the ambiguous quotes
  (＂＇), and curly quotes “”‘’ when they are full-width glyphs in CJK context.
- **Each class has a width per neighbour,** in eighths of an em: a **forced** width (always applied) and a
  **minimum** width (applied only when the line needs it, section 5.3).
- **The tables follow the requirements of each language:**
  - **Simplified Chinese (CLREQ):** punctuation is half-width at a line end and an opening bracket at a line start;
    in a run of punctuation all but one are half-width (」。, ）（); a closing-then-opening pair is 6 + 6 eighths;
    elsewhere half-width is allowed when needed. This is also the table for CJK punctuation met in a non-CJK book.
  - **Traditional Chinese (CLREQ):** punctuation glyphs are centred in their em, so everything stays full-width;
    it compresses (to 6 eighths, brackets 4) only when needed.
  - **Both Chinese tables, down a column:** ：；！？ stand upright there and keep their full width, at a column's end,
    before another mark and under push-in (CLREQ's fixed punctuation; [writing-modes.md](writing-modes.md), section 5).
    A Japanese column sets them as a line does.
  - **Japanese (JLREQ):** 。 stays full-width mid-line and may become half-width at a line end; a comma or closing
    bracket at a line end is half or full, nothing in between; ：； may halve; ？！ stay full-width; a quarter em is
    kept before an opening bracket and after a closing bracket.
  - **Korean:** Korean uses Western punctuation (KLREQ), so the Simplified Chinese table applies to the rare CJK
    punctuation in Korean text.
- **Licensing (my call):** the firmware is MIT, KOReader's crengine is GPL. The tables are written from the W3C
  requirements, which are free to use; crengine's tables (`textlang.cpp#L813-L972`, research copy in the
  session notes) are a cross-check, not a source to copy. This replaces the earlier plan to copy crengine's
  values.
- **Every squeezable punctuation mark is its own token** (my call). Kinsoku glues a run such as 字」。 into one
  token today, and `TextBlock` draws a token with one `drawText` at the font's advances, so a mark inside a token
  could be measured narrow but not drawn narrow. Splitting squeezable punctuation into glued tokens
  (`continues = true`: no space, no break, exactly as kinsoku needs) gives each mark its own x position.
  `TextBlock`, the section format and the render path do not change, and the rule checker reads every width from
  the page dump. The cost is more tokens, bounded by A2's 32-codepoint flush during layout and a few bytes per
  mark on a resident page.
- **Line edges vs mid-line:** an entry that depends only on the neighbour is applied to token widths before line
  breaking. An entry that depends on the break (line start, line end) is applied **by the breakers as well as by
  `extractLine`** (my call): every breaker measures a candidate line with its first and last token at their
  line-edge widths (forced entries applied, optional ones counted as shrinkable, 5.3). Otherwise a line that fits
  with a half-width 。 at its end would be broken early, and a line-edge width could exceed what the breaker
  measured. `extractLine` then applies exactly what the breaker measured, and the space freed goes to
  justification.
- **Placement:** a full-width glyph in a narrowed box sits by where its ink is: ink in the left half,
  left-aligned; in the right half, right-aligned (the token's drawing origin moves left by the width removed);
  otherwise centred. This uses the glyph metrics every font already reports (`left`, `width` against the
  advance); no per-character data.
- **An ideographic space at a paragraph start** keeps its full width.

### 5.3 Push-in before push-out

- **What it is:** JLREQ's preferred line adjustment. When the next token does not fit, or kinsoku glues it to a
  character that does not fit, the line first tries to *shrink*: mid-line punctuation down to its minimum width,
  then the CJK–Latin gaps (5.4). Only if that is not enough does the line break earlier and get *stretched*
  (push-out).
- **In every breaker:** the DP breaker (`computeLineBreaks`) and the three greedy ones
  (`computeSingleLineBreakNoHyphen`, `computeHyphenatedLineBreaks`, `computeHyphenatedLineBreaksFromIndex`). A2's
  lesson stands: a rule in one breaker only shows up as wrong lines elsewhere.
- **Fit test:** a line fits when its width with every shrinkable part at its minimum is within the available
  width. In the DP, a shrunk line costs more than an exact one and less than a badly stretched one, so it is
  chosen when it avoids a loose line, not by default. (The exact cost is the builder's; the requirement is that
  pure-CJK paragraphs with no punctuation lay out exactly as before.)
- **The order of shrinking** follows JLREQ's line adjustment priorities; `extractLine` applies the shrink it
  needs, in that order, and spreads any remainder as in 5.1.
- **KOReader** only pushes in to avoid a one-glyph hole at the line end; this is the general form.

### 5.4 The gap between CJK and Latin

- **Where:** at a boundary between a Han or kana character and a Latin letter or digit, in either order, when the
  source has no space there. Not next to punctuation, not next to an existing space, not for Hangul (Korean
  spaces its words; KLREQ asks for nothing here).
- **Width:** a quarter em of the CJK character's size. It stretches with justification and shrinks under
  push-in (5.3), within JLREQ's limits.
- **In which books:** Chinese and Japanese profiles. KOReader also applies it to Korean and to CJK runs in any
  book; this design does not (my call, KLREQ does not ask for it).
- **Not a break opportunity on its own:** A2's break rules decide where a line may end; the gap only adds width.
- **Beside a note mark:** none between a superscript or subscript and the character it stands on. After the mark the
  gap is the one that character has with what follows: none in 字¹字, a quarter em in iPhone¹手機.

### 5.5 The whole-em grid

- **When:** Chinese and Japanese profiles.
- **Width:** a paragraph's text width is rounded down to a whole number of ems of its font size, and half the
  difference goes to each side.
- **Indent:** a non-zero first-line indent rounds down to whole ems, at least 1 em (my call, as KOReader). Its ems
  are counted in the font's ascender, the unit it was made in, and drawn as that many characters. A
  paragraph with no indent keeps none: headings, centred text and paragraphs that indent with leading U+3000
  spaces (common in Chinese EPUBs) are unchanged.
- **The default indent:** where the book sets no indent and Extra Paragraph Spacing is off, Book's Style gives a
  Chinese body paragraph 2 em, and Japanese and Korean ones 1 em (`TypographyProfile::defaultIndentEms`); none where
  the text opens with U+3000. Headings and list items keep their 1 em; a cell of a
  table grid has none.
- **Effect:** pure CJK lines fill exactly and characters line up in columns. Mixed lines still justify (5.1).
- **Floats** keep their own width, as in KOReader.

### 5.6 A missing or wrong book language

Many Chinese EPUBs declare `en` or nothing. **My call:** the rules that follow from the characters apply in every
book, as A2's already do: line breaking, kinsoku, the Simplified Chinese punctuation table on CJK punctuation,
and stretching CJK gaps. The rules that need the language apply only with a Chinese or Japanese profile: the
Traditional Chinese and Japanese tables, the CJK–Latin gap and the grid. No content-based language detection in
this round.

## 6. Constraints

- **No new settings.** Everything is on by default for the profiles it belongs to (YAGNI; a setting can follow if
  readers ask).
- **Heap:** no new per-token field beyond one byte; the extra punctuation tokens of 5.2 are allowed. The tables are
  a few hundred bytes of flash. A2's host measurements (25 KB arena peak, 47-57 KB heap on the CJK excerpts) must
  not grow by more than 5 %.
- **Layout cost** (my call): a section build of the CJK excerpts on the X3 may take at most 10 % longer than with
  A2, and page time must not change beyond noise (the render path does not change, 5.2). Measured before merge;
  if the DP's push-in exceeds the budget, prefix sums of the shrinkable amounts are the expected fix.
- **Section file version** bumps (layout changes). Today it is 94.
- **Latin books lay out exactly as before:** the Latin goldens in `test/epub_pipeline` must not change. The CJK
  goldens (`test_cjk_*.golden.txt`) change, and each change must be explained by a rule in section 5.
- **KOSync positions** are unchanged: this is layout only.
- **Upstream contributors** are credited as in A1/A2 where their code is the base (the porting convention).

## 7. Validation

The maintainer does not read CJK, so pass or fail rests on rules and screenshots, as in A2.

- **Host rule checker** (`test/epub_pipeline/CjkRulesTest.cpp`) gains a rule per feature:
  - **justification:** a justified line's natural width plus its gaps equals the text width exactly;
  - **punctuation:** every squeezed character has the width its profile's table gives it, by class and
    neighbour;
  - **push-in:** no line is wider than the text width; a line that shrank could not have been laid out at its
    natural width;
  - **CJK–Latin:** every Han/kana–Latin boundary without a source space carries the gap, and no other boundary
    does;
  - **grid:** in Chinese and Japanese books the text width is a whole number of ems.
- **Profile selection:** a host test of the tag table in section 3, `lzh` and the region subtags included.
- **Books:** the A2 fixture (`make_test_cjk_line_breaking.py`) gains cases for punctuation runs, line-edge
  punctuation, push-in, CJK–Latin boundaries; the three real excerpts (Soseki, Hong Lou Meng, Hyeon Jin-geon)
  run through every rule; a Traditional Chinese excerpt is added (a public-domain text tagged `zh-Hant`).
- **Device:** X3 screenshots of the excerpts, reviewed by Claude for line edges, punctuation widths, CJK–Latin
  gaps and grid alignment; the language set with `CMD:SET:language` (#510) where the UI is involved.

## 8. Left to the builder

- names, and how the profile reaches the parser and `ParsedText`;
- the exact table values, written from JLREQ/CLREQ and cross-checked against crengine;
- the DP cost of a shrunk line, within the requirement in 5.3;
- whether the squeeze class is computed on the fly or cached per token (within the heap limit in section 6);
- how many PRs A3 becomes. A natural split: the profile and the per-language tables first (no visible change for
  Latin books), then push-in and the CJK–Latin gap.

## 9. Carried to PR B (ruby)

PR B is planned from the earlier spec (`docs/superpowers/specs/2026-10-16-cjk-layout-design.md`, section 7, on
branch `docs/cjk-layout-design`). Two additions decided here:
- **Ruby spacing (JLREQ):** when ruby and base differ in length, the shorter is spread across the longer with
  the 1:2:1 spacing JLREQ describes, instead of only being centred.
- **Emphasis dots (傍点, CSS `text-emphasis`):** dots or sesame marks above each character of a span, as
  Japanese fiction uses (Aozora Bunko books mark them). They share ruby's storage and its taller line.

## 10. Not in this round

- `lang` attributes inside a book (the book's language decides);
- right-to-left text, vertical text, `writing-mode` and `page-progression-direction` parsing (section 4);
- hanging punctuation (optional in JLREQ; KOReader does not hang CJK punctuation either);
- the special indent of an opening bracket at a paragraph start;
- last-line grid continuity;
- a CJK default for line spacing (to be judged from X3 screenshots first; built since, 11.8);
- hyphenating Latin words inside CJK books;
- content-based language detection.

Also not built after ruby and emphasis dots. Each of these, like the items above that section 11 does not record as
built, is a candidate for a plan of its own:
- CSS `line-break` and `word-break` parsing;
- even line height in ruby paragraphs;
- `<rtc>` and ruby below the text;
- `text-emphasis-position`: Chinese marks below the text (marks are always above);
- upstream's Latin dash split (crosspoint-reader #3883).

Vertical text, `writing-mode` and `page-progression-direction` were built with the writing modes
([writing-modes.md](writing-modes.md)).

## 11. As built

What A3 became, and the work on either side of it: the line breaking it builds on (A1, A2) and ruby with emphasis
dots (B1, B2). Section numbers in the bullets ("spec 5.3") are this record's. Open follow-ups are in
[../future_work/cjk.md](../future_work/cjk.md), "Follow-ups of the layout work".

The earlier CJK layout spec, `docs/superpowers/specs/2026-10-16-cjk-layout-design.md` on branch `docs/cjk-layout-design`
(commit `7e1136008`), is working material, not on master. Its section 7 is B (ruby), Appendix A the character sets;
its section 6, the first A3 design, is replaced by this record. Its section 3 explains each upstream-versus-KOReader
choice. Upstream is crosspoint-reader `upstream/develop`; port by hand, the histories are unrelated.

### 11.1 Token boundaries (A1, #481)

Every word carries a boundary record (`TokenBoundary::Boundary`: continues, no space before), so a break can be a zero-width CJK gap.

### 11.2 Line breaking (A2, #497)

- **Tokens and kinsoku.**
  - A CJK word becomes one token per allowed break (`ParsedText::addWord`, `CjkLineBreak::breakByteOffsets`).
  - Kinsoku works by gluing tokens. The sets are upstream's plus crengine's defaults, plus the straight quotes (never broken next to CJK, UAX #14 LB19), U+00B7 and U+3000 (`CjkLineBreak::isNoLineStart` / `isNoLineEnd`).
- **Note marks.** No line ends between a superscript or subscript and the text it stands on (CLREQ 6.1.2.3), nor inside
  a short one (注四): `ParsedText::addWord` glues both. What follows the mark breaks as if it stood next to that text
  (`ParsedText::leftOfSeam`). A raised inline image (a note's icon) is held the same way, and a table's columns are
  measured by the same rule (`TableColumnReader::character`). Until section version 175 a digit at the seam was taken
  for Latin text, and a note's number could start a line.
- **Hyphens and kerning.** No hyphen and no kerning next to CJK (`Hyphenator`, `EpdFont::getKerning`).
- **Korean.** Words stay whole, and split between syllables only at a line end with hyphenation on (`CjkLineBreak::hangulLineEndBreaks`).
- **The parser** (`ChapterHtmlSlimParser`):
  - a 32-token run flush;
  - a per-token table budget charge with an early degrade for long CJK cells;
  - the CSS Text 3 segment-break rule. A source newline between CJK characters, or next to a quote in CJK text, vanishes. It is decided when the word is flushed, and only inside inline formatting.
  - the nested `</table>` handler flushes the word buffer, which restarts the run count (`partWordCjkCodepoints_`); it
    used to clear the buffer and leave a stale count that could glue the next CJK character (fixed in #832).
- **Kept from upstream:** a word that holds CJK can split at an inner hyphen (`foo-bar`).
- **Section version** 92.
- **The dictionary** releases the font caches when a CJK page leaves no room (`DictionaryWordSelectActivity`).

### 11.3 Punctuation widths, flush justification, the whole-em grid (A3a, #520)

- **A profile per book language** (`TypographyProfile::forLanguage`, from the OPF `dc:language`): how lines break and justify, the punctuation table, the grid, the inline direction and the hyphenator. It travels `Section` → `ChapterHtmlSlimParser` → every `ParsedText`.
  - Traditional Chinese is `zh-Hant`, `-TW`, `-HK`, `-MO` and `lzh`; an explicit `-Hans` wins.
  - A bare `zh` is Simplified Chinese across a line and Traditional Chinese down a column, the style vertical Chinese
    books are mostly printed in: a vertical section takes `TypographyProfile::forColumns()` when it decides its frame
    (`ChapterHtmlSlimParser::decideFrame`), the Traditional Chinese table and centred marks (#1209).
  - The direction is data only: every book is laid out left to right, horizontally (spec section 4). Right-to-left
    and vertical text came later, with the writing modes ([writing-modes.md](writing-modes.md)).
- **Punctuation widths** (`CjkPunctuation`), written from W3C JLREQ and CLREQ; crengine's tables were a cross-check, not the source.
  - Every adjustable mark is a token of its own, glued where kinsoku holds it (`ParsedText::addWord`).
  - Mid-line widths are set before line breaking (`applyPunctuationWidths`). The line-edge widths are applied by all four breakers and `extractLine` (`markClass_`, `edgeTrim_`: two bytes a token).
  - A narrowed mark is drawn where its ink sits (`GfxRenderer::getGlyphInk`).
  - A mark is narrowed only when its font draws it full-width, at least 4/5 of the em of 一, so a Latin reader font changes nothing.
  - Simplified Chinese and Japanese narrow most marks next to other punctuation and at line edges; traditional Chinese keeps its centred marks full width.
- **Flush justification.** A justified line with CJK gaps spreads its remainder over the gaps and ends at the margin. Latin lines keep their rounding.
- **The whole-em grid** in Chinese and Japanese books.
  - A block's width rounds down to whole ems at the block's own font size, with half the cut on each side.
  - A first-line indent rounds down to whole ems, at least 1.
  - A block beside a float gets no grid. Nor does a cell of a table (section version 161): its column is only as wide as its widest word, and the grid cut numbers that fitted. The part of an em a cell's width has left over stays at the end of its justified lines (section version 165): spread between the few characters of a cell's line it set them apart.
- **Section version** 96.
- **Tests and books.**
  - `test/cjk_layout/CjkTypographyTest.cpp` and `test/typography/`.
  - The rule checker places every unspaced CJK character where the widths before it put it, and checks that justified lines with CJK gaps end flush on a whole-em grid (`CjkJustifiedRules`).
  - `test_cjk_zh_punctuation.epub`, generated by `make_test_cjk_zh_punctuation.py`: simplified-Chinese punctuation in runs and at line edges.

### 11.4 Push-in and the CJK–Latin gap (A3b, #575)

- **Push-in** (spec 5.3). A line one token too long first shrinks, in this order: the marks at its two edges, each all or nothing (spec 5.2: "half or full"), then every other mark down to its minimum width, then the CJK–Latin gaps. Only if that is not enough does it break earlier and stretch. Western word spaces do not shrink, so Latin lines do not move.
  - All four breakers test a line at its pushed-in width (`pushedInWidth`): the DP breaker (`computeLineBreaks`) and the three greedy ones, with the quantities `extractLine` uses, so a line a breaker accepts pushed in is one `extractLine` pushes in. `extractLine` takes the need tier by tier, shares each tier in line order, and aligns and justifies the line by its pushed-in width.
  - **The DP cost.** A line that fits only pushed in, the last line too, costs (1 + badness of its overrun)² + 1 (`kPushInPenalty`). An exact line costs 1, a pushed-in one at least 2, a stretched one with any badness at least 4: push-in wins against a loose line (about 1.3 em of slack on 28) and loses to a near-exact one. A paragraph with nothing that can give way breaks as before.
  - What each mark may give, mid-line and at a line edge, is layout scratch, two bytes a token (`shrink_`, `edgeShrink_`, set by `applyPunctuationWidths`). Nothing new in the section file.
- **The CJK–Latin gap** (spec 5.4). A quarter of the CJK side's em, `(em × 2 + 4) / 8` px, between Han or kana and a Latin letter or digit with no source space between them (`CjkPunctuation::takesCjkLatinGap`, `ParsedText::cjkLatinGapBefore`), in Chinese and Japanese books only (`TypographyProfile::cjkLatinGap`).
  - None next to punctuation, full-width letters, half-width katakana or Hangul, and none in a font without CJK glyphs.
  - It stretches with justification, keeps half of itself under push-in, and is dropped at a line break. It is not a break opportunity of its own.
- **The Japanese minimums** (JLREQ). 。 and ！？ keep their full width mid-line under push-in; 、 may halve; at a line end 。、 and a closing bracket are half or full.
- **Ruby gives nothing to push-in.** A ruby's overhangs and line-edge reserves stay as they are, a mark inside a ruby group does not shrink, and a mark a ruby overhangs shrinks only as far as the overhangs leave it room (`applyRubyWidths`).
- **Section version** 103.
- **Measured cost.** Cold section build on the X4 against master: total 0..+2 %, layout (`parse`) +2..+8 %; page turns unchanged.
- **Tests and books.**
  - `CjkPushIn` and `CjkLatinGap` in `test/cjk_layout/CjkTypographyTest.cpp`, both breakers; the minimums in `test/typography/`.
  - The rule checker lays every line out again from its dump, push-in included (`CjkRulesTest`, `LineLayout`): no line is wider than its text width, a line that shrank could not have kept its natural widths, and a line that was not pushed in holds the CJK–Latin gap exactly.
  - Cases 17 (CJK–Latin boundaries), 18 (a line that fits only pushed in) and 19 (note marks) of
    `test_cjk_line_breaking.epub`.

### 11.5 Ruby (B1, #554)

- **Parser** (`ChapterHtmlSlimParser`): `<ruby>` flushes and continues glued, `<rt>` collects the reading for the base tokens since the group start, `<rp>` is skipped in layout. A reading is capped at 255 bytes. No token-run split inside a group. `<rt>` and `<rp>` text still count toward visible offsets, so KOSync is unchanged.
- **Tokens and groups.** A group is `{firstWord, wordCount, text}` on token boundaries (`ParsedText`, `TextBlock`). `TextBlock`'s `hasSizes` byte is a flags byte (bit 1 = ruby); groups are stored only on lines that have ruby, so books without it cost nothing.
- **Widths.**
  - Ruby is drawn at half the base size (`getTextWidthScaled` / `drawTextScaled`).
  - A reading wider than its base overhangs, centred, over neighbouring kana and punctuation only, never over kanji.
  - JLREQ 1:2:1 spreading applies only when both the reading and the base are all CJK; any other pair is centred.
  - The margins (line-edge protection) are applied by all four breakers and `extractLine`.
- **Taller lines.** A line with ruby is taller by half an ascender: in `addLineToPage`, in table rows and cells, in `TextBlock::wordBox` (the dictionary boxes the base, not the ruby) and in link areas. Other lines keep their height.
- **Section version** 99.
- **Tests.** `dumpPage` prints the ruby groups, so the goldens see them; the rule checker checks ruby spacing and margins; stray ruby readings keep their spacing, pinned by x positions.

### 11.6 Emphasis dots (B2, #566)

- **CSS** (`CssParser`): `text-emphasis-style` and its `-epub-` and `-webkit-` forms, and the `text-emphasis` shorthand. The style is a mark: dot, circle, double circle, triangle or sesame, filled or open; `none` clears it. `CSS_CACHE_VERSION` 31.
- **Parser to page.** The mark travels as bits of the token boundary (`TokenBoundary::withEmphasis`), through splits and erases, and the parser marks every token of a span, links and a multi-word ruby base's kept space included. A run of tokens with one mark becomes one `Emphasis` annotation on its line, outside ruby groups (ruby wins over a mark on the same base).
- **Drawing** (`TextBlock`): one mark above each character that takes one (`TextEmphasis::takesMark`: not punctuation, not spaces, not a soft hyphen), centred, at half size, through the ruby box path, with no allocation. A run with no such character gets no record and no band. A wrapped span is marked on both lines.
- **Taller lines.** A line with a mark gets ruby's band, so marks never touch the line above.
- **Section version** 102.
- **Tests.** `test/cjk_layout/CjkEmphasisTest.cpp`, `RubyTextBlock.DrawingMarksAllocatesNothing`, the emphasis cases of `RubyLayoutTest`, the CSS tests, and case 16 of `test_cjk_line_breaking.epub` (the golden shows the `E` records).

### 11.7 Tests and books

- `test/epub_pipeline/CjkRulesTest.cpp`, the rule checker, lays out every line and asserts kinsoku, no hyphen, and no stray space between CJK characters.
- The books it runs on are in `test/epubs/`:
  - `test_cjk_line_breaking.epub`, the fixture, generated by `make_test_cjk_line_breaking.py`;
  - `test_cjk_ja_soseki`, `test_cjk_zh_honglou` and `test_cjk_ko_hyeon`, public-domain excerpts generated by `make_test_cjk_excerpts.py`;
  - `test_cjk_block_seams`, list items and `dl` after CJK text.
- Unit tests are in `test/cjk_line_break/` and `test/cjk_layout/`.

### 11.8 Line spacing (roadmap step 10)

Shipped on master directly (`3e89aaa86`, `3bdeb993c`, `2c14d8ae9`, `4d0c4c526`, `54b88fe7f`), after an X3 study of a
Japanese, a Chinese and a Korean book at 1.5, 1.7 and 2.0 em against the old Normal and Wide. Widened to nine steps in
#717. The mapping is `lib/Epub/Epub/LineSpacing.h`.
- **A CJK pitch in ems** (`LineSpacingScale::CjkPitch`). Chinese, Japanese and Korean books get a line pitch in ems of
  the body text, not a factor on the font's line height. JLREQ and CLREQ set the gap between lines at half to one
  character (a pitch of 1.5 to 2 em); KLREQ gives no figure (its example, and Hancom Hangul's default, is 160%). A CJK
  face's own line height, which the old Normal used, is about 1.45 em: below that range.
- **The steps.** First five, Tight to Widest: 1.5, 1.7, 1.85, 2.0 and 2.2 em for CJK books (maintainer). #717 made them
  nine, named by their percentage of Normal (90% to 175%), and kept the five's exact values as 95% to 130%: the CJK
  pitch runs 1.4, 1.5, 1.7, 1.85, 2.0, 2.2, 2.45, 2.7 and 3.0 em (`kCjkPitchHundredthsEm`). Other books keep factors on
  the font's line height (`kFontFactorPct`; lower ones for the built-in Noto Sans, `kNotoSansFactorPct`). Issue #931
  added 80% and 85% below them, a tenth of an em a step for CJK books (1.2 and 1.3 em) and 75% and 80% for the
  built-in Noto Sans; stored steps moved up two (`LINE_SPACING_ORDER_VERSION` 2).
- **Book's style** reads each block's `line-height`, inherited as CSS has it, floored at 95%. EBPAJ books declare 1.75;
  calibre conversions carry 1.2, which the floor lifts to 1.5 em in a CJK book.
- **A per-book override**, in the quick overrides and the reader menu (`QuickOverridesActivity`,
  `EpubReaderMenuActivity`).
- **Vertical text** (writing modes step 3): the column pitch is the line pitch in the turned frame, so the same steps
  set it.

Open follow-ups (lines that are not a block's in Book's style) are in
[../future_work/cjk.md](../future_work/cjk.md), "Line spacing".

### 11.9 The other style: Gothic beside Mincho

A Japanese novel sets signs, letters, headings and speakers' names in Gothic (`font-family: sans-serif`) beside its
Mincho text. The built-in Serif and Noto Sans stand for each other's generic family, but neither has CJK, and a family
from the card had no such partner: the text was drawn in the body font.

- **Which fonts.** Where the reader's font is one of the catalog's regional Noto CJK families, the other one of its
  region draws the other generic family, if it is installed (`SdCardFontSystem::cjkCounterpart`,
  `selectBookFamilies()`). No setting of its own: it belongs to Publisher Fonts' Accents and All Text, which already
  decide whether a book's choice of font counts.
- **Its place.** It takes the first accent place the book's own families leave, so loading, the section key and the
  memory ladder (`limitBookAccents()`) treat it as an accent. It is left out where the book's own font draws the
  body, or where the body itself asks for that style. A Backup Font that is the same family is loaded once.
- **Not asked: whether the book uses it.** The CSS of the common Japanese templates always names both styles, so the
  CSS cannot tell, and the cost of a family that draws nothing is small (below).

Measured on an X3 (2027-01-02, Noto Serif JP 19 pt, portrait, vertical text, one run each), without the pairing
(Publisher Fonts on Body Text) and with it (All Text):

| Chapter | Layout without | Layout with | Free heap while reading |
|---|---|---|---|
| 12,000 characters, no Gothic | 4.35 s | 4.32 s | 46.5 KB, 45.0 KB |
| the same, 10% in Gothic | 3.10 s | 4.03 s | 46.3 KB, 45.0 KB |
| the same, 50% in Gothic | 3.08 s | 3.67 s | 46.3 KB, 45.0 KB |
| a novel's chapter, 36,858 characters, 483 passages in Gothic | 30.7 s | 32.9 s | 41.6 KB, 40.6 KB |

The extra time is the first use of each Gothic character; the chapters ran in the table's order, so the first one also
paid for the Mincho characters. A page took as long to prepare with the pairing as without.
