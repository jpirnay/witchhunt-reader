# Reader architecture

Status: open items from an architecture review on 2026-12-23, made while TXT was moving onto the EPUB pipeline
([txt-pipeline.md](txt-pipeline.md), #1207, #1215). Read in the code, not measured. Code references are by symbol, checked
against master on 2026-12-23 (`ec810f362`). None of this has to come before the TXT move.

## What the review found

The structure is sound. A book passes through these stages:
1. the container: `ZipFile` and the OPF and TOC parsers in `Epub::load`;
2. the book index: `book.bin` (`BookMetadataCache`);
3. a spine's text: its HTML on the card, `spines/<bucket>/html_<n>.bin`, written by `Section::runBuildParse`;
4. the layout: `ChapterHtmlSlimParser` and the CSS, into a section file;
5. the reader: `EpubReaderActivity`, which decides when a build starts, stops, resumes or is thrown away.

**No generic reader base class.** `EpubReaderActivity` already shows section files and mostly does not care that they came
from an EPUB: a format that produces `book.bin` and section files gets the same reader. Its rules on the lent framebuffer,
the render lock and what the write buffer holds depend on each other, and a base class would spread them over several
files. What readers share lives in small helpers (`ReaderUtils`, `DeferredProgressSave`, `ReaderBuildSlice`); go on that
way. XTC stays apart: its pages are drawn in advance, so it has no layout and no builds.

## One way to read a spine's text

**Open.** First by value. A spine's text is fetched in four ways:
- `Section::runBuildParse`, with its own `ZipFile::EntryReader`;
- `Epub::readSpineItemToStream(index)`: `BodySize.cpp`, `BookFonts.cpp`;
- `Epub::readItemContentsToStream(href)`: `BookSearchActivity`, `ChapterXPathIndexerInternal.cpp`;
- a `ZipFile::EntryReader` of their own, after trying the HTML on the card: `HeadingCarry.cpp`, `FootnotePreviews.cpp`.

**Why it matters.** A format that is no ZIP needs a branch in each. Book search and the position mapping behind bookmarks
break if one is forgotten.

**Next step.** After the TXT move, see which of the four it had to branch in, and bring those behind one call on `Epub`.
`FootnotePreviews` and the section build read in slices, so the call must be able to stop and go on. Host tests:
`epub_pipeline`, `bookmarks`, `zip_entry_reader`, `carried_spine_nav`.

## Ask what a book can do, not what its extension is

**Open.** The reader, its menu and its bars need to know whether a book has KOReader sync, items in a ZIP or CSS. The TXT
move adds the first book without them. `hasSync` in `ReaderBarsController` is the pattern: a few such answers in one
struct on `Epub`.

## One function for a book's format

**Open.** 18 files under `src/` ask `FsHelpers` for an extension, most in `ReaderActivity`, `SleepActivity` and
`WebDAVHandler`. An `enum class` from one function in `FsHelpers`, with a `switch` at the callers, would let the compiler
name the places a new format has to touch.

## Split `EpubReaderActivity.cpp`

**Open.** 10,451 lines. `EpubReaderSync.cpp`, `EpubReaderAutoSync.cpp` and `EpubReaderLayoutPreview.cpp` are already files
of their own for parts of the same class. Candidates for the same: the background lanes, links and footnotes, the live
bars and search. Move code only, one part per PR, and compare the `RAM:` and `Flash:` lines with master.

## The ZIP fields in `SpineEntry`

**Open, low.** `book.bin` holds each spine item's `zip*` fields (`BookMetadataCache::SpineEntry`), which mean nothing for a
TXT. Moving them out changes `BOOK_CACHE_VERSION` and so rebuilds every book's cache: do it only along with another change
that bumps it.

## Markdown on the pipeline

**Decide,** once TXT has run on devices. `MdReaderActivity` lays out its own lines. Written as HTML for the section build,
as a TXT is, Markdown would gain bookmarks, search, the dictionary, justification, hyphenation, links that work and heading
levels below three.

- **Lost,** unless rebuilt: the frame around inline code, the hanging indent of wrapped code lines, Markdown's own fallback
  for wide tables. There is no monospaced face either way.
- **Reused from `lib/Txt`** (#1215): the UTF-8 decoder, the escaping, `visibleBytes()`, the spine cutting. Not the heading
  and paragraph rules: Markdown is cut at its `#` lines outside code fences, which `MdHeadingScan` already finds.
- **Pictures** need work: the layout finds images only inside a ZIP.
- **Goes with it:** `LineReaderActivity`, `LineIndexBuild` and their helpers, which serve Markdown alone once
  `TxtReaderActivity` is gone.
- **Until then,** the `txt*` font settings stay, as Markdown uses them, and so must its sleep overlay, which `SleepActivity`
  draws through `TxtReaderActivity::drawCurrentPageToBuffer`.
