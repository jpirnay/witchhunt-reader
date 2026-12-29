# Markdown on the EPUB pipeline

Status: decided 2026-12-24, built: 1 to 5 of the [pull requests](#pull-requests). What is left is row 6 there. Follows
[txt-pipeline.md](txt-pipeline.md). Code references are by symbol, as of #1246 (`29004eadd`), which moved TXT; what 1
and 2 changed since is in [Sharing with TXT](#sharing-with-txt) and [The writer](#the-writer). "Ran" means the host tool
`epub_pipeline_dump` on EPUBs made for this (default profile 460x760, and 230x380); everything else was read. What a
device measured is under [Pull requests](#pull-requests).

## Decided before this

A `.md` becomes a book of `Epub` / `Section` / `EpubReaderActivity` as a `.txt` is: a spine is a byte range named in its
href, no HTML at first open, one class behind `Epub` per text format, old state converted, no codepage tables, no reader
base class, no stacked PRs. `LineReaderActivity` and all it serves go.

## Decisions

The maintainer's, 2026-12-24. "Decision 1" and the like below mean these rows.

| # | Question | Decided | The other way |
|---|---|---|---|
| 1 | Which headings start a new page (a spine) | `#` only, and the size cap. Needs [Headings inside a spine](#headings-inside-a-spine). Price: the bookmark list, search results and the sleep overlay name every place in a spine by its first heading ([Risks](#risks)) | Every heading: no layout change at all, but a README gets a page per section. None: a book of `#` chapters runs on without a break, as today |
| 2 | Lines of a paragraph | Joined, as CommonMark; two trailing spaces or `\` break | A line a paragraph, as today: notes typed line by line keep their look, wrapped files stay ragged |
| 3 | Code style (bar, frame, hanging indent) | A layout feature behind one build parameter, on for Markdown only | EPUB too: every `<pre>` gets the bar, poems included. None: Markdown loses what #546 built |
| 4 | The saved Markdown font | Dropped, as TXT's was; the reader font and per-book overrides apply | Carried as a per-book override at the first open: more migration code, and only for books opened before |
| 5 | A monospaced card font for code | Later, after a heap figure for a second family on the X3 | |
| 6 | Column alignment in tables | A follow-up for every book (`text-align` on grid cells): done, see [Tables](#tables) | Until then `:---:` and `---:` are lost |
| 7 | A word wider than its table cell, drawn over the next cell | Fixed for every book before Markdown moves (PR 3b) | Moving first: on a 240 px screen a Markdown table reads worse than today until the fix |
| 8 | The chapter the status bar and the chapter list name on a page with several headings | The last one begun there, which is what `Section::getTocIndexForPage` gives | The one in force at the top of the page: a second lookup, for Markdown's sake alone |

## Reference code

Upstream #3704 (`9c103c87f`) sends `.md` through its `TxtToHtml::stream` unchanged: a `<br />` per line, the marks shown
as text. Only the cache version tag differs. #4643 (`22ac5b74e`) repairs UTF-8, which `TxtUtf8` already does. Nothing in
either is worth taking for Markdown.

## What Markdown had before

Read in `MdReaderActivity`, `LineReaderActivity` and `MdParser`, which 5 removed:
- **Blocks,** each from one line: `#` to `###` (deeper counts as 3; bold, body size, the reader's alignment), a paragraph
  per line, `-` `*` `+` and `1.` items (nesting by four spaces, two levels shown), task boxes, one level of `>`, fences of
  three backticks or tildes, rules, pipe tables.
- **Spans:** bold, italic, both, `~~`, code, `[text](url)` as its text, `![alt](url)` as `[alt]`, backslash escapes.
- **State across lines:** two things only. Inside a fence (`pageCodeBlockState`), and the open table's columns and
  alignment (`TableContext`).
- **Code look** (#546): a rounded frame around a code span, a 2 px bar beside a code block, a wrapped code line's later
  lines 8 spaces deeper than its own indent (at most half the width), tabs to 4-column stops.
- **Reading state:** `progress.bin`, 7 bytes (page, byte offset, percent), and `index.bin` (`MKDI`, version 12: 9 bytes a
  page, then the headings). **No bookmarks,** no search, no dictionary, no per-book settings.
- **Font:** the `txt*` settings, its own.

## Sharing with TXT

Three shapes were weighed:
- **A second class `MdBook` beside `TxtBook`.** `Epub.cpp` asks `if (txt_)` in about twenty places; each would grow a
  second branch. Rejected: it is the scattered `if` under another name.
- **Markdown as an option of `TxtScan` and `TxtHtmlWriter`.** Their rules (heading table, paragraph shape, contents
  lists) share nothing with Markdown's. Rejected.
- **One book class, a format behind it.** Chosen. What a text book does for `Epub` does not depend on the format:
  fingerprint, record, `book.bin`, ranges, slices, the refusal. What differs is two objects, a scan and a writer.

Built (PR 1), with one format so far:
- **`lib/Txt/TextSource.h`:** `TextSpine` (begin, end, `state`: what the range starts in, the format's own),
  `TextHeading` (offset, `rank`, 0 the widest, title), `TextScanSink`, and the interfaces `TextScan` and
  `TextHtmlWriter`. `TextScanResult` has the language, the UTF-8 counts and the format's byte.
- **`TextFormat`** (`lib/Epub/Epub/TextFormat.h`): the `BookFormat`, its `version`, and the two functions that make a
  scan and a writer. `TextFormat::of(BookFormat)` gives it. Markdown's has two more things of its own: the
  folder of its hrefs (`hrefFolder`), and that headings share a spine (`headingsShareItems`, see Scan and spines).
- **`TextBook`** was `TxtBook`, and holds a `const TextFormat&`. `Epub::txt_` and its callers stay as they are.
  `Epub::formatOf` gives `BookFormat::Markdown` for a `.md`. The cache folder stays `/txt_<hash>`.
- **`txt_source::Range`** has `state` for `titled`. TXT's hrefs do not change (`txt/<begin>-<end>[h].html`), so no TXT is
  indexed again. Markdown's are `md/<begin>-<end>[s<n>].html`: the range starts inside a code block, and `n` is its
  fence as `MdFence::state()` packs it.
- **`IndexSink`** takes headings and spines apart. A TXT heading is at its spine's start, as before. The record beside
  `book.bin` keeps its form; its last byte is the format's (TXT: the shape; Markdown: 0). Each format has its own
  `version`, so a change to Markdown's writer re-indexes no TXT.
- **Out of `TxtScan` and `TxtHtmlWriter`, for both to use:** `HtmlOut` (the 4 KB buffer, the frame of the document,
  `put`, `escape`, the count of visible bytes) and `ScriptCount` (the language). `TxtUtf8` and `TextBook::isNotUtf8`
  serve both as they are, and so does `STR_TXT_NOT_UTF8`.
- **Where the code asks `format() == BookFormat::Txt`** it means "a text file": `EpubProgressRecord` (the 9-byte floor),
  `EpubReaderActivity` (migration, sleep), `SleepActivity`, `BookMetadataCache::buildBookBin`, `Section::isOfTxt`. These
  ask `Epub::txtBook() != nullptr`, or a `switch` where the two formats differ. `hasSyncPositions()` already covers
  Markdown, and `STR_SYNC_NOT_FOR_TXT` reads right for it.

## Scan and spines

`MdScan` (lib/Md, built) is to Markdown what `TxtScan` is to TXT: one pass, fixed buffers, no allocation per line. It
takes over `MdHeadingScan`'s job (headings outside fences, with their offsets) and adds the cuts. A heading set in by four
or more is none, as in CommonMark: a comment in unmarked code (`    # install`) would start a page.

**Where a file is cut:**
1. at a heading of the cutting levels (`#`, decision 1), when text came before it;
2. past `kSpineBytes`, at the next blank line that a line starting in column 0 follows, outside a fence. Such a point
   ends every open paragraph, list, quote and table, so the range after it starts clean;
3. past `kSpineHardBytes` (twice that), at the next line end, whatever is open;
4. with no line end either, between two characters, as TXT does;
5. after 128 headings in one spine: their ids count against the parser's caps (below), and each costs RAM in the
   reader.

**What a range starts in** is in its href, so a range written alone needs nothing else. Only the fence is carried: its
character and length, which also decide what closes it. Tables, lists and quotes are not carried, as rule 2 never cuts
inside one. Rule 3 can: the range then starts a new table without a header, a new list at the item's own number, a new
quote. Rule 4 starts a new paragraph, and an emphasis open across the cut is lost.
- **An unclosed fence** runs to the end of the file, cut by rule 3 every 128 KB, each range a `<pre>`.
- **A fence or table longer than the cap** is cut by rule 3 at a line end. A code block survives that whole; a table
  loses its header row and alignment in the later range.
- **A single very long line** is the usual unwrapped paragraph. The writer reads it in pieces, see below.
- A spine starts a page. So rules 2 to 5 put a page break where the text has none, as a TXT without headings has.
  Scanning back for an open fence, or a side file of states, would do the href's job worse: it cannot go stale.

**The TOC.** Every heading is an entry, at its level; the widest level the file uses is 1 (`IndexSink::depthOf`, by
rank). A heading that does not start its spine gets an anchor, `h<offset>`, which the writer puts on the tag as `id`.
`createTocEntry` takes an anchor already. A heading's spine is not known when it is read, only its offset. So the sink
writes offset, rank and title to `toc.txt.tmp`, and `writeToc` reads the spine items' hrefs in step with them, out of the
cache's own temporary file (`BookMetadataCache::nextSpineHref`). No RAM by heading count, and no second file. `kMaxSpines` holds as for TXT, and the TOC stops at the same number of headings.

### Headings inside a spine

**As the layout stands, every such heading would start a page.** The parser is given the spine's TOC anchors
(`BuildState::takeTocAnchorPool`) and emits the page before any id among them (`isTocAnchor`,
`breakPageBeforeTocAnchor`): in an EPUB a TOC entry is a chapter. Ran: one chapter of five short `<h2 id>` sections is
5 pages when the TOC names the ids and 1 page when it does not. Two ways out:
- **No anchor pool for a book that says so.** Chosen. `Epub::tocAnchorsStartPages()` answers from
  `TextFormat::tocAnchorsStartPages` (true for a ZIP book); `Section` asks it once, where it takes the pool. Nothing
  else in the parser changes: with an empty pool the ids take the ordinary path into the anchor map, and
  `Section::buildTocBoundariesFromFile` resolves TOC entries from that map whatever the pool held (read, not run).
- **Every heading a spine.** No layout change, but a page per section. Rejected with decision 1.

What follows from the first:
- **Not a section header field.** It is a constant of the book's format, and the format is in the path the cache folder
  is named by. Changing the answer for a format means raising that format's `version`, which indexes the book again and
  removes its sections (`removeSpineCaches`).
- **The ids lose a TOC anchor's exemption from the caps:** `MAX_ANCHORS_PER_CHAPTER` (32,767; 1,024 when this was written). Rule 5's 128 stays under it, as a Markdown spine has no other ids.
- **RAM, from the code:** `tocBoundaries` keeps 8 bytes an entry of the open spine. Building it takes about 28 bytes an
  anchored entry for the pass (an `int` and a `std::string`; `h<offset>` fits the string's own buffer), compares every
  anchor of the map with every entry still open, and calls `getTocItem`, a card read, twice an entry. At 128 headings:
  1 KB kept, 3.6 KB for the pass, both behind `heapHasBlockFor`. Computed for a 32-bit target, not measured.

### Several headings on one page

Normal for Markdown then, rare in an EPUB today (anchors in one table). The first two are fixed (3a, #1256):
- **Previous and Next Section stuck.** `getTocIndexForPage` gives the last entry begun at or before the page. With A and
  B on page 0, the reader is "in" B, and Previous went to A, on the same page, at every press. Next stuck too, in a file
  the TOC names twice without an anchor ("Part One", "Chapter 1"), and where the order below was lost. Now
  `Section::tocIndexBefore` gives the last entry that starts on an earlier page, and `tocIndexAfter` passes the entries
  that name the same file and no place in it.
- **The order could change.** `buildTocBoundariesFromFile` sorted on the start page alone, which may reorder entries
  that share one, and then "the last entry on the page" is any of them. It sorts by page, then TOC index.
- **The status bar's chapter and the chapter list's selected row** (`chapterTitle`, `SELECT_CHAPTER`) name the last
  heading begun on or before the page (decision 8). Choosing a row goes to its heading's page.
- **The chapter's page counter** stays per spine in an item with several entries. A heading that is its item's only one
  counts that item and those that go on with it (`ChapterBounds`, #1463). What is left:
  [chapter-page-counter.md](chapter-page-counter.md).
- **`getPageRangeForTocIndex`** has no caller outside `Section`.

A README of ten headings on two pages, one spine: page 1 names the fifth heading, page 2 the tenth. Next goes from
page 1 to page 2, then to the end of the book. Previous goes from page 2 to page 1, with the fix.
**Before,** `MdReaderActivity::jumpToHeading` took the heading in force at the top of the page and steps from it, each
press anew. So it is Next that sticks today, on any page whose next heading is on the same page. Its heading list
selects that heading at the top, and the status bar names the file.

## The writer

`MdHtmlWriter` (lib/Md, built), allocated once for phase (a) of `Section::runBuildParse`, as `TxtHtmlWriter` is. It holds
`HtmlOut`, one line buffer (2 KB), one for the open paragraph or a held table row (2 KB), and a stack of 8 lists and
quotes. That is 8,328 bytes in one block on the C3 (`sizeof`), and 2,228 for `MdScan`; a ZIP book holds its inflate ring
in the same phase and a text book does not.

**`MdParser` is replaced.** It returns `std::string` spans in vectors for each line, which on the C3 is allocation per
span in a loop the size of the file. Its grammar is kept and its tests are carried over:
- `MdLine::classify(std::string_view)`: the block a line starts, its indent, marker and content. `parseLine` without
  the copies.
- `MdInline::write(std::string_view, Out&)`: `parseInline`'s rules, writing tags. A paragraph is kept up to 2 KB, so a
  mark, a code span and a link reach over its line ends, and a mark without its second one is text. Today it styles the
  rest of the line.
- **A line or paragraph longer than the buffer** is written in pieces cut at a space. The first piece decides the block.
  What opens in one piece and closes in the next shows its marks. Today's reader holds up to 64 KB of one line in RAM
  instead.
  Behind a rule, a fence and the marks under a table's header more marks are dropped (`restIsMarks_`); text there is a
  paragraph, in a table a row.
- **A table padded to its widest cells** has a header and marks as wide as those. Where the start of a line fills the
  buffer, runs of spaces and of the dashes under a header are cut short (`mdWithoutPadding`), but not in code.
- **A first line of a fence longer than the buffer** is text, unless the fence is made of `~`: code in one line,
  ` ```{...}``` `, whose end is not seen yet.
- **Lookahead** is one line, for one question: is the row after a table's first row a separator. A first row with over
  2 KB of text has no header.
- **`MdLines`** cuts a file into lines and pieces for the scan and the writer alike, so both read the same ones.

Checked against markdown-it (CommonMark, tables, `~~`; what is left out below turned off there too) on 1,127 Markdown
files, this repository's and those of the ESP-IDF and Arduino packages: 1,105 give the same blocks, text and marks. Most
of the rest are tables that go on without a pipe, code spans or links longer than the buffer, and lists set in by four.

A heading is named by its offset in the file, so `TextFormat::makeWriter` is given the whole range. A paragraph is counted
when it ends, so `TextBook::visibleBytes` ends the document before it asks.

### What is supported

Today's subset, read by CommonMark's block rules where that costs nothing. Proportionate means no second pass and no
state beyond the stack above.

| Markdown | HTML | A reader sees |
|---|---|---|
| `#` to `######` | `<h1>` to `<h6>`, `id` where anchored | **Gain:** sizes 1.6, 1.4, 1.2 for the first three, all bold and centred (ran). Six levels in the TOC |
| paragraph | `<p>`, lines joined by a newline (decision 2) | **Gain:** justification, the reader's indent and spacing, hyphenation where a language is found. **Change:** lines join. Not in a paragraph set in by four or more, which is mostly unmarked code, and not before a line that starts with U+3000, a Chinese paragraph's indent |
| two trailing spaces, `\` at the end | `<br/>` | new |
| `-` `*` `+`, `1.` | `<ul>`, `<ol start>`, nested by the marker's column | **Gain:** nesting by 2 spaces too, three levels (27, 54, 72 px, ran), numbers counted by the layout. **Change:** `1. 1. 1.` reads 1, 2, 3 |
| `- [ ]`, `- [x]` | `<ul style="list-style:none">`, ☐ ☑ in the text | as today with the book's style on; a bullet before the box with it off (ran). The same two characters `MdParser` writes, so no new glyphs |
| `>`, `>>` | `<blockquote>`, nested | **Gain:** levels, paragraphs and lists inside (ran) |
| fences | `<pre>`, tabs to 4-column stops | see Code style |
| `---` `***` `___` | `<hr/>` | as today |
| pipe table | `<table>`, `<th><b>` when a separator follows (the layout sets a `<th>` as a `<td>`), `align` on each cell of a column whose separator has a colon | see Tables. **Gain:** without pipes at its sides too, where a separator follows the first row; as text its lines would join |
| `**` `*` `__` `_` `~~` | `<b>` `<i>` `<del>` | **Gain:** `2 * 3 * 4` and `L*` stay as they are |
| `` `code` `` | `<code>` | see Code style |
| `[text](url)`, `<url>` | the text | as today |
| `![alt](url)` | `[alt]` | as today |
| `\*` and the like | the character | as today |

**Left as text, as today:** setext headings, indented code (its lines stay apart), raw HTML, entities (`&amp;` shows as
typed), reference links and their definitions, footnotes, front matter (a rule, its lines, a rule). Each is listed under
Left out.

**Styles.** A text book has no stylesheet, but `Epub::parseCssFiles` makes the `CssParser` anyway, for inline styles.
Markdown uses a `style` attribute for one nicety (the task list above), and tags for everything else: sizes, insets,
markers, rules and grids are the parser's own for a tag. So with the book's style off, a Markdown book keeps its
structure and loses only that nicety. Code style is not CSS either, see below.

## Code style

**What the layout does today** (ran, book's style on):
- `<code>` changes nothing. `code { border: 1px solid }` draws nothing: boxes are for blocks (`planBox`).
- `<pre>` keeps its lines and spaces. A long line wraps at spaces, its later lines at the block's edge, so they pass for
  lines of their own. A word wider than the page is split. A blank line stays.
- `border-left: 2px solid; padding-left: 6px` on a `<pre>`, by class or by `style`, draws the bar (`PageBox`) and
  insets the text 8 px. With the book's style off, `planBox` draws nothing but a `<fieldset>`.
- A negative `text-indent` with padding hangs the first line of the `<pre>` only, not each of its lines.
- No monospaced face. `CssFontFamily` has slots for serif and sans-serif only; `monospace` names no face.

**Three ways to keep the look:**
- **CSS written by the writer.** The bar works today. The frame would need borders on inline elements for every book,
  which is the larger feature, and the hang cannot be said in CSS at all. All of it goes when the reader turns the book's
  style off. Rejected.
- **By tag, for every book.** But a book that sets verse or letters in `<pre>` would get a code bar. Not as a default.
- **By tag, behind a build parameter.** Chosen. `BuildParams::codeStyle`, set by the reader: on for
  `BookFormat::Markdown`. Turning it on for EPUBs later is one line, but reopens decision 3.

**What it is,** with `codeStyle` on (built, `CodeStyleLayoutTest`):
- **Bar.** `<pre>` gets a 2 px edge on its start side and padding, through `planBox`, as `<fieldset>` gets its outline.
  `PageBox` is in the section format already.
- **Hanging indent.** A block that keeps its spaces and wraps sets its later lines deeper by its leading spaces plus 8,
  at most half the width (`ParsedText::layoutAndExtractLines`). Word positions only.
- **Frame.** Words inside a `<code>` that is not in a `<pre>` become a run on their line: a new
  `TextBlock::AnnotationKind::Frame` beside `Ruby`, `Emphasis` and `Combine`, drawn as today's rounded rectangle, with
  4 px of padding added at the run's ends in layout. A run split by a line break gets a frame on each line, as today. In
  a table cell the frame is drawn as well.
- **Not covered:** a `<pre>` in a table cell has no bar and no hang; a vertical section has no frame; a run that a
  right-to-left line takes apart has none; an inline image in a run splits its frame in two.

**Cost.**
- Section format: one new annotation kind and one header byte, version 144, so every book is laid out again once, as
  with any bump.
- Page data: 10 bytes a framed run on its line (`kAnnotationRecordBytes`), and 4 more on a line without other
  annotations; nothing per word. Nothing for the bar beyond the `PageBox`. Nothing for the hang.
- Parse time: two bits a word, not one, or two `<code>` side by side would share a frame. They were spare in
  `TokenBoundary::Boundary`, so no word takes more memory.
- Flash: 4.5 KB on the X3/X4. Heap on the C3: not measured.

**A code font** (decision 5). `CssFontFamily`'s two bits for a generic family have one value free, and
`BlockFontFamilies` already sets a word in another family's face through a font slot. It would cost a setting, a second
family in RAM on the C3 and a font to ship. Not in this work, and never a built-in face: flash.

## Tables

The Markdown reader's grid copies the EPUB policy (`MAX_TABLE_COLS` 8, `MIN_COL_INNER_WIDTH` 24, 5 px padding), so the
same tables get a grid. Differences:
- **Too wide for the grid** (nine columns, ran): today a row is one flowed line, `a │ b │ c`. The EPUB layout sets each
  cell as a line of its own. More lines, nothing cut off.
- **A row taller than a page:** today flattened and truncated. The EPUB layout falls back to text for that row and
  loses nothing (ran: one such row over 5 pages).
- **Alignment:** a column's `:---:` and `---:` become `align` on its cells, as GitHub writes them. The layout reads
  `align` on a cell or a row, and `text-align` from CSS, under the rule of running text: centre and the end side stand,
  left and justify give way to the reader's Paragraph Alignment. `align` is markup, so it holds with Embedded Style
  off. Past the eighth column, or in a row set as paragraphs, there is no column and no alignment.
- **230 px** (ran at 230x380): three columns are a grid; five are a grid too, as today's rule also gives. The Markdown
  reader gives them 46 px each; the EPUB layout gives a column what its text needs (`TableColumns.h`), out of the same
  230 px.
- **A word wider than its cell** is split, as `wrapSpans` splits it today: at a hyphenation point where one fits, else at
  the cell's edge. It ran over the next cell until PR 3b, in EPUBs too: the maintainer saw it in *Through the Brazilian
  Wilderness* (Theodore Roosevelt). Decision 7.
- **Gain:** cells hold paragraphs of any length, and a table of more than 48 rows continues in fragments.

## Links and pictures

- **Web links** stay text. The layout sets an `<a>` to a URL as plain text anyway (ran).
- **`[text](#heading)`** is later. A `#id` link in one chapter is underlined and can be followed (ran). The target is a
  heading's slug, which may be in another spine: resolve it when followed, against the TOC titles. Footnotes likewise.
- **Pictures** stay `[alt]`. The image manifest and `ImageBlock` read from the ZIP; a second source is its own design.

## Reading state

- **Progress** is the same 7-byte record TXT had, so `TxtStateMigration` serves, by the same test (shorter than
  `EpubProgressRecord::kMinTxtSize`). The offset becomes spine and visible offset through
  `TextBook::visibleBytes`, which now runs the Markdown writer. A record with no offset (older firmware, Mark as Read)
  needs the old pages: `OldPages` takes the magic, version and record size (`MKDI`, 12, 9 bytes) as parameters.
- **Bookmarks:** none to move. `moveBookmarks` finds an empty store.
- **`index.bin`** goes last, as for TXT, so a power cut repeats the move.
- **The folder** is `/txt_<hash of the path>`, so a `.txt` and a `.md` never share one. `Txt` still finds the cover.
- **A rename between `.txt` and `.md`** makes another book: other spines, so the saved place means nothing. Drop the
  cache both ways (`BookRelocation`'s `txtBecomesMarkdown` becomes "the format changed"), keep the reading stats
  (`READING_STATS.renameBook`), which #1246's review asked for.
- **Downgrade:** the old reader takes the new record's first bytes for a page and an offset and opens somewhere wrong,
  then writes its own 7 bytes, which the next upgrade moves again. No crash path was found in `LineReadTarget`.
- **Asleep,** a `.md` with no `book.bin` yet is not scanned, as a TXT: the overlay goes on white until it is opened once.

## The sunset

**Deleted:**
- `MdReaderActivity.*`, `MdReaderTocSelectionActivity.*`, `MdHeadingRecords.h`, `LineReaderActivity.*`,
  `LineIndexBuild.*`, `LineReadTarget.h`, `src/util/LineBreakSearch.h`, `lib/Md/MdParser.*`, `lib/Md/MdHeadingScan.*`.
- `ReaderActivity::isMdFile`, `onGoToMdReader`, `loadTxt`; `.md` joins the branch of `.epub` and `.txt`.
- `SleepActivity`: the Markdown branch of the overlay text and the call of
  `LineReaderActivity::drawCurrentPageToBuffer`; `.md` joins `EpubReaderActivity::drawCurrentPageToBuffer`.
- `ensureSdFontLoadedForPath`'s Markdown branch (`main.cpp`): a `.md` gets per-book fonts as a `.txt` does.
- **Settings:** the rows `txtFontFamily` and `txtFontSize` in `SettingsList.h`, and with them the web API and serial
  `GET`/`SET` keys; `CrossPointSettings::txtFontFamily`, `txtFontPointSize`, `txtSdFontFamilyName`,
  `getTxtReaderFontId`; their lines in `JsonSettingsIO`; the `txt*` getters, setters and size lists in
  `SdCardFontGlobals.h` and `SdCardFontSystem.cpp`; `FontSelectionActivity::Target::TXT`; the special cases in
  `SettingActionDispatch.cpp`, `SettingsActivity.cpp`, `SettingsByKey.cpp`, `CrossPointWebServer.cpp` and
  `SettingsPage.html`; three entries
  in `SettingsHelp.js.inc`. A saved value stays in `settings.json` until the next save and is then gone.
- **Strings:** `STR_TXT_FONT_FAMILY`, `STR_TXT_FONT_SIZE`, `STR_MENU_TXT_FONT`, in every YAML. The packs' open item
  "TXT/MD" closes with them. `STR_EMPTY_FILE` too: the Markdown reader is its only user, and an empty `.md` becomes an
  empty chapter, as an empty `.txt` is.
- **Tests:** `test/md_parser`, `test/line_break_search`, and of `test/line_index` all but two files.
- **`scripts/check_no_float.py`:** the entries for `MdHeadingScan.cpp`, `LineIndexBuild.cpp`, `MdReaderActivity.cpp`;
  add the new lib/Md sources.
- **Serial API:** `activity=MdReader` with `page=n/count` becomes `activity=EpubReader` with `spine=` and the rest.

**Must gain `.md`,** each a silent bug if missed. They ask for `.epub` or `.txt` and mean "a book of the EPUB reader":
- `Epub::formatOf`, and `TextBook::titleOf`, which strips `.txt` only;
- `ReaderActivity::onEnter`'s routing;
- `RecentBookMetadata::refreshFromSidecar` and `overridesCacheDir`: without the second a `.md`'s per-book settings are
  not found;
- `BookInfoActivity`'s TXT branch: a `.md` is an unsupported file type there today;
- `SleepActivity`: `sleepCoverNeedsPreparing`, the overlay's title and progress, the cover branch, the page drawn;
- `WebDAVHandler::getMimeType`, for tidiness: a `.md` has no type there.

PR 4 gives them one question, `FsHelpers::hasTextBookExtension`, so the next format is one edit. Left on `.epub` alone,
rightly: KOReader sync, Publisher Fonts (`publisherFontsCache`), covers from the archive, the optimizer, the serial
upload. Found by listing `hasTxtExtension` and `hasEpubExtension` without `hasMarkdownExtension` on the line; do it
again on the day.

**Kept, because something else uses it:**
- `LineIndexHeader.h`: `TxtStateMigration` reads old indexes by it. Its test stays.
- `ReaderBuildSlice.h` and `ReaderBuildSliceTest.cpp`, which sits in `test/line_index`: move the test out first.
- `IndexingPopupGate.h`, `DeferredProgressSave.h`, `OpenBookkeeping.h`, `STR_INDEXING`: the EPUB or XTC reader.
- `Txt` (covers, thumbnails, the folder). `Txt::readContent` and `getFileSize` may lose their last caller: let the
  build say.
- The extension checks that choose a cover, an icon or a sidecar: `FileBrowserActivity`, `FileBrowserModel`,
  `FileContextMenuActivity`, `BookInfoActivity`, `BookDetails`, `FinishedBookActivity`, `UITheme`,
  `BookProgressPresentation` (the percent is byte 6 in both records), `WebDAVHandler`.

**Docs:** `file-formats.md` (the `index.bin` row, the Markdown progress record), `background-rendering.md` ("Markdown
index"), `contributing/architecture.md`, `contributing/board-support.md`, `contributing/font-cache-structures.md`,
`design/cjk-ttf-fonts.md`, `webserver-endpoints.md`, `serial-test-api.md`, `feature-comparison.md`, `dictionary.md`
("not `.md`"), `sidecar-files.md`, `user-guide/settings.md` (the Markdown Font submenu, the anti-aliasing note) and
`user-guide/reading.md`, and under `future_work/` the README, `reader-state.md`, `book-cache.md`, `cjk.md`,
`complex-scripts.md`, `display-and-refresh.md`, `list-input-harmonization.md`, `screen-layout.md` and this file's two
neighbours. These name the reader, its classes or its font settings today. The plans under `docs/superpowers/` stay.

## Pull requests

Each against master, each shippable alone.

| # | Contents | Host test | Device |
|---|---|---|---|
| 1 | Done: `refactor(txt)`: `TextSource.h`, `TextBook`, `HtmlOut`, `ScriptCount`, headings and spines apart in the sink, `Range::state`. No behaviour change, `kVersion` stays | `txt_scan`, `TxtBookTest`, `TxtHtmlTest`, `TxtStateMigrationTest` unchanged; hrefs and `book.bin` of the test files byte for byte as before | one TXT opened before the change opens at its place, without the Indexing popup |
| 2 | Done: `feat(md)`: `MdLine`, `MdInline`, `MdScan`, `MdHtmlWriter`. Not called by the firmware | `MdParserTest`'s cases as HTML; every range written alone against the file written whole; cuts by each rule; `visibleBytes` against `VisibleText` over the HTML written; random bytes through `SaxParser` without an error; chunk size 1 against 4096 | none |
| 3a | Done (#1256): TOC entries that share a page: the order, `Section::tocIndexBefore` and `tocIndexAfter`, both section jumps | `TocSharedPageTest`, on an EPUB whose TOC names rows of one table. The cells need a `<p>`: in plain cells the rows' ids are lost | ran on the Murphy: Next and Previous through a table of 39 named rows, and past a file named twice |
| 3b | Done (#1255): a word wider than its cell is split (decision 7), section version 143 | `WideWordLayoutTest`: no word past its cell from 230 to 740 px, on the tables of *Through the Brazilian Wilderness* | ran on the Murphy, both orientations: no word leaves its cell. The columns are as wide as their text needs since then ([what is left](memory-and-parsing/a-tables-columns-are-measured-from-its-plain-rows.md)) |
| 3 | Done: `codeStyle`, off for every book, section version 144 | `CodeStyleLayoutTest` (bar, hang, frame, frame at a line break, in a cell and on a right-to-left line); goldens unchanged with it off | ran on the Murphy with it off: 79 pages of four EPUBs the same as before. The style itself waits for 4 |
| 4 | Done (#1274): `feat(reader)`: `BookFormat::Markdown`, `kMarkdownFormat`, no anchor pool, the extension checks, sleep, fonts, migration, relocation, `codeStyle` on for Markdown. The two settings rows go | `MdBookTest` beside `TxtBookTest` (no line from `ZipFile`); five headings in one spine are one page, each resolves to it, and an EPUB with the same ids still breaks; migration from a 7-byte record with and without `index.bin` | ran on the EEGO A4 and the X3: below |
| 5 | Done: the deletions above, strings, docs | all targets build; `check_no_float` | `Flash:` and `RAM:` against master |
| 6 | Done: cell alignment, for every book, section version 150 | `CellAlignmentLayoutTest`; `MdHtmlWriter`'s and `MdBook`'s column tests | ran on the Murphy: a Markdown table with its columns aligned, Embedded Style on and off, and a centred caption beside its picture in an EPUB |
| 7 | later, each alone: `#heading` links, the code font, EPUB code style | | |

**Device run for 4,** 2026-12-25. On the EEGO A4: a card that used the old reader (progress kept, with and without
`index.bin`); a long `.md` with tables and code in each orientation; the sleep overlay before and after the first open;
Next and Previous Section across a spine and on a page with several headings; per-book settings kept over a reopen;
Info on a `.md`; a file that is not UTF-8; rename to `.txt` and back. All as designed. On the X3 the progress, a long
file and the heap. Search was not tried.

| X3 | |
|---|---|
| First open of 1.7 MB with 4,001 headings: the index | 4.7 s, first page about 5.3 s after the open |
| The first 128 KB of a long code block, one spine | 12.9 s for 300 pages; page 1 shows before that |
| Lowest free heap over the run, old reader / new | 47.2 KB / 45.8 KB, no failed allocation in a build |

The cap stays 64 KB, and twice that inside a fence: still a guess, but no figure here asks for another.

## Risks

- **A wrong start state shows a chapter as code,** or code as text. The href carries it, and the test that writes every
  range alone against the whole file is the guard. It must run on files with fences of both kinds, nested and unclosed.
- **The writer and the scan must read a line the same way,** or a heading has a TOC entry and no anchor. Both call
  `MdLine::classify`; nothing else decides a block.
- **Joined lines** will surprise someone whose notes rely on line breaks. Decision 2. Lines set in by four or more and
  lines that start with U+3000 are not joined.
- **Headings share pages,** which the reader has hardly met. 3a covers the section jumps and the order. The bars and Go to
  Percent were not read for this.
- **Some lists name a chapter by its spine,** not its page (`Epub::getTocIndexForSpineIndex`): the bookmark list
  (`StarredPagesActivity`), search results (`BookSearchActivity`) and the sleep overlay (`SleepActivity`). With `#` only,
  every place in a README of one spine carries the name of its first heading there. Not fixed by 3a; a part of
  decision 1's price.
- **An extension check missed** opens the book and silently loses its settings, cover or Info. The list above, and
  the one function.

## Left out

Setext headings; indented code; raw HTML; entities; reference links and definitions; footnotes; front matter (`title:`
as the book's title and `lang:` as its language would be the useful part); pictures; `#heading` links; the code font;
syntax colouring; KOReader sync; a converter for other encodings beyond the one TXT gets, which `.md` can use as it is.
