# TXT on the EPUB pipeline

Status: decided 2026-11-06. The scan and the HTML writer are in `lib/Txt` (`TxtHeading`, `TxtScan`, `TxtToHtml`), and
`Epub` opens a `.txt` through them (`lib/Epub/Epub/TxtBook.h`). `EpubReaderActivity` can hold one, but none is sent there
yet: `TxtReaderActivity` still reads it. Open: [the reader](#the-reader), [the reading state](#reading-state) and the
[converter](#converter). Code references are by symbol.

## Decisions

The maintainer's, 2026-11-06:
- TXT moves onto the EPUB pipeline (`Epub`, `Section`, `EpubReaderActivity`). `TxtReaderActivity` goes.
- Firmware has no codepage tables. Files in other encodings are converted to UTF-8 in the browser, by a tool beside the
  EPUB optimizer.

Everything else below is a proposal, checked against the code but not yet agreed.

## Why

A Chinese novel is often a `.txt`, and that is where our CJK work stops. `TxtReaderActivity` has none of it:
- no kinsoku, no punctuation widths, no first-line indent, and `JUSTIFIED` falls back to left-aligned;
- no chapters (`TXT files have no headings/chapters`), and the setting for line spacing is ignored;
- no language, so `ReaderActivity` calls `clearReaderLanguage()`: Chinese text in a Latin font draws boxes;
- UTF-8 only;
- the whole file is still laid out to index it, though no longer whole on open: it builds in slices on the loop task
  (`LineIndexBuild`, `LineReaderActivity::serviceIndexBuild`). (Originally `parseAndWrapLines` measured a line
  backwards one character at a time with a temporary `substr` each step; PRs #992 and #999 replaced that loop with
  forward search via `LineBreakSearch::lineEnd()` in `src/util/LineBreakSearch.h` /
  `src/activities/reader/TxtReaderActivity.cpp:54-59`.)

**Historical wrap cost (before #992/#999),** from a simulation of that removed backwards loop at 28 characters a line,
on a 1M-character novel with no ASCII spaces. These were counts, not device times:

| Paragraph length | Glyph lookups | Temporary strings |
|---|---|---|
| 120 characters | 109 M | 1.7 M |
| 300 characters | 609 M | 4.9 M |
| 600 characters | 2.3 G | 10.3 M |

The page is still wrapped on every turn. A line longer than the 8 KB chunk (about 2,700 CJK characters) is cut
there, possibly mid-character.

## Reference code

Port by hand: the histories are unrelated. Both are MIT. Credit with Co-authored-by and a provenance line in the file
header; no AI trailers.
- **Upstream #3704** (`9c103c87`, Phạm Bình An with Uri Tauber): TXT and Markdown through `Epub`, `TxtToHtml`,
  `Txt::buildTxtCache`. 23 files, +611/−890. One spine for the whole file, which we cannot copy (see [Spines](#spines)).
- **crossmux** at `0ab0af23` (0x1abin): `TxtChapterIndex.cpp` for headings, `TxtCache.cpp` and `TxtProgress.cpp` for
  chapters and old progress.
- **Do not port:** crossmux's `TxtEncoding` (its GBK table, 47,880 B) and `TxtParagraph.h`, dead there since #3704, used
  only by its own test.

## Pipeline

### First open: one scan

`Epub::load` runs a scan in `Txt` where a ZIP book parses its OPF: one sequential pass, in fixed chunks, no per-line
allocation. It does five things at once:
1. checks the UTF-8 and counts bad sequences;
2. finds headings and chooses the spine boundaries;
3. counts the lines with text by width, for the paragraph shape ([below](#html-for-a-spine));
4. counts scripts over the first 64 KB, for the language;
5. writes `book.bin` through the usual calls: `beginWrite`, `beginContentOpfPass`, `createSpineEntry`,
   `endContentOpfPass`, `beginTocPass`, `createTocEntry`, `endWrite`, `buildBookBin`.

`TxtScan` does 1 to 4 and hands out the spines in order, each with its heading and the heading's level (`TxtLevel`,
where higher is wider; in the TOC 1 is the top). For 5 the
caller must keep an order: a TOC entry's href is looked up in the finished spine list, so `book.bin` wants every spine
entry before the first TOC entry. A TXT finds both in one pass, so write the spines during the scan and the TOC after
it, from titles kept in a temporary file.

No HTML is written at the first open. A spine is turned into HTML when its section is built
([below](#the-section-build-reads-the-html)).

### Spines

**A spine is a byte range of the `.txt`.** A long file cannot be one spine: a section is built whole, so the reader would
wait behind the whole novel's layout for everything past its first page (shown mid-build since #789), and
`Page::MAX_PAGES_PER_SECTION` stops at 10,000 pages.
- **Boundaries:** at each heading, and at a line end once a spine reaches a size cap. 64 KB (about 21,000 CJK characters,
  60-70 pages) is a first guess, to tune on a device. The optimizer's own limit is 32 KB.
  A line that has not ended after twice that is cut between two characters. The last spine ends with the text, as a
  broken download can be padded with NULs.
- **The range lives in the href,** `txt/<begin>-<end>.html` (`<end>h` where its first line is a heading, `TxtRange.h`),
  with the same string in the TOC, so the existing href pass matches TOC to spine and `book.bin` keeps its format. Of
  `SpineEntry`'s `zip*` fields only the size is set. `getSpineItemStat` is false for a TXT.
- **Many spines are fine:** King's Avatar has 1,732, and `spines/<n / 32>/` was built for that. The limit is 8,000
  (`kMaxSpines` in `TxtBook.cpp`), for the heap `buildBookBin` takes on the C3; the last one holds the rest of the text.
- **No headings at all:** size-cut spines and one TOC entry, the title. crossmux notes that an empty TOC breaks chapter
  stepping (`gotoChapterIndex`, `clamp` on an empty range); check ours.

**Headings** are `txtHeading` (`lib/Txt/TxtHeading.cpp`), which grew out of `TxtChapterIndex.cpp`: `第` + number + unit,
`Chapter`/`Book`/`Part` + number, `제N장`/`제N화`, and unnumbered ones (`序章`, `楔子`, `后记`, `番外`, `Prologue`). The
start of the line alone gave 25 false chapters in a novel of 1,372, such as a line starting `第一回合`. So:
- a unit other than `章` must be followed by the line's end, space, or the punctuation a title opens with, and an English
  number by that, a capital, a digit or a CJK character: not by a word in lower case;
- the line is at most 80 columns, two for a wide character and none for a vowel mark: 30 characters is too short for English titles;
- a Roman numeral is one as it is written, in one case: not `Book Mild` or `Chapter Did`. After a stop or a dash too, a
  word in lower case is text: `part I—though I say it`;
- it does not end in a full stop, comma, semicolon or enumeration comma of CJK, or in an ASCII comma or semicolon. `？`,
  `！`, `…` and `.` end many titles and pass.

A line such as `第一章裡說過這件事` still passes, the price of accepting `第12章空屋`.

Space inside a title is one space, in the TOC and in the `<h2>` alike: three of the nine books below set a chapter's name
off from its number with two to six, of either width.

**A contents list** is three or more headings with no text between them. Only its end can be real: a part, its volume,
its chapter and its section, each a level below the one before (`Book`, `Part` or 部, 卷 or 篇, 章, 節). Two in a row are a volume and its chapter, each a spine. "Another heading
within a few hundred bytes" would have dropped volumes and very short chapters. When a preface follows the list, its last
line becomes a chapter, which is wrong.

**Measured** 2026-12-23. The titles of the first are known from the EPUB it was made from; the others were compared by
their numbers. "Near" is the share of lines within 85% to 110% of the width nine lines in ten keep to.

| File | Headings | Shape | Width, near |
|---|---|---|---|
| a web novel of 1,372 contents entries | 1,369, none false; missing the title, the blurb and an afterword | lines | 127+, 18% |
| a web novel, a `.txt` as found | 443, no gap in the numbers of its six volumes | lines | 127+, 49% |
| *Romance of the Three Kingdoms*, *Journey to the West*, *Water Margin* (Gutenberg 23950, 23962, 23863) | 120, 100, 71 | wrapped | 70-76, 79-89% |
| *Dream of the Red Chamber* (24264) | 120; one shares its line with text, one is there twice | wrapped | 70, 66% |
| *Pride and Prejudice* (1342) | 61 | wrapped | 72, 80% |

### HTML for a spine

`<p>` per paragraph and `<h2>` for a heading, not crossmux's `<br />` per line: a block made by `<br>` takes no first-line
indent (`fromBrElement`). Escape `&`, `<`, `>`.

**The bytes,** tested through `epub_pipeline_dump` with a chapter holding each:

| In the text | Result |
|---|---|
| GBK bytes in a file read as UTF-8 | opens, garbled, boxes |
| CP1252 accented letters | opens, a box for each letter, as TXT does today |
| C0 controls | opens |
| U+FFFE, U+FFFF | opens |
| **NUL** | **section build fails** (`SPINE 0 ERROR build failed`) |

`SaxParser` is yxml, and `yxml_isChar` accepts every byte: invalid UTF-8 is not a parse error, and `utf8NextCodepoint`
draws it as U+FFFD. So the writer must drop NUL, and should turn other C0 controls into a space (keeping tab and
newlines), skip a BOM, and write U+FFFD for a bad sequence, so layout only ever sees valid text.

**Paragraphs.** TXT files come in two shapes, chosen per file from the scan's counts:
- **A line is a paragraph,** the usual Chinese form.
- **Hard-wrapped,** lines of nearly equal length, the usual Gutenberg form. Lines join until a blank line, a line that
  starts with space, or a heading. Blank lines alone are not enough: *Dream of the Red Chamber* marks a paragraph by its
  indent, and came out with one of 47,000 characters. Nothing needs joining by hand: write the newline inside the `<p>`, and the segment-break rule (#497)
  makes it a space in Latin text and nothing between CJK characters.

A file is wrapped when the width nine lines in ten keep to is 60 to 100 columns and half the lines are near it, given 20
lines with text. A wrong "hard-wrapped" runs poems together, so when in doubt it keeps lines: verse is as even as wrapped
prose, but narrower. Verse of 60 columns or more would still be joined.

**Leading whitespace** is stripped at a paragraph start, as the indent comes from the profile, but for the U+3000 of a file
whose lines are paragraphs: the profile's own indent needs Extra Paragraph Spacing off, so by default the text would have
none. A fixed Paragraph Indent adds to it, as in an EPUB that types them.
Latin text loses its spaces: upstream turns leading spaces into NBSP, which would add to our own indent.

**Indent.** Under the default Paragraph Indent, Book's Style (`ParagraphIndent::FromBook`, #717), a `<p>` with no CSS
gets the language's default, 2 em in Chinese and 1 em elsewhere (`TypographyProfile::defaultIndentEms`), and only with
Extra Paragraph Spacing off, which is not the default (`resolveParagraphIndent`, `ParagraphIndent.h`). A reader can
choose a fixed 2 em, which applies either way. A paragraph that opens with a literal U+3000 gets no default indent:
U+3000 opens 96% of the paragraphs in *Bei Jing Gu Shi* and 53% in the Hayakawa book.

### Language and font

The scan writes a language into `book.bin`, and `TypographyProfile::forLanguage` and `setReaderLanguage` work unchanged:
kana in the sample gives `ja`, mostly Hangul `ko`, Han `zh`, else none. A word of another script weighs as much as one
character: by letters, the English licence outweighs a short Chinese story. For Chinese, counting characters unique to
each script (这们说个 against 這們說個) gives `zh-Hans` or `zh-Hant`.

The other scripts with fonts of their own get a language by script, counted in words, and in consonants for Burmese, which
does not space its words: `he`, `my`, `und-Arab` (Arabic, Persian and Urdu look alike here), and for each Indic script its
largest language, so Marathi reads as `hi` and Assamese as `bn`. As with CJK, 30% is enough, so a bilingual book of English
and Arabic runs from right to left. Latin, Cyrillic, Greek and Thai text has no language, and so no hyphenation.

`ReaderActivity`'s `hasEpubExtension` check before the load then covers `.txt`, and the regional font switch follows.

**Font settings.** TXT has its own: `txtSdFontFamilyName`, `txtFontPointSize`, `getTxtReaderFontId`, and an `isTxtMd`
branch in `ensureSdFontLoadedForPath` that says TXT has no per-book override. On the pipeline TXT takes the reader's font
and per-book overrides. The `txt*` settings stay for Markdown. A custom TXT size is lost: decide whether to carry it over.

### `Epub` and `BookMetadataCache`

| Where | TXT |
|---|---|
| `load` | the scan (`TxtBook::index()`) instead of the OPF and TOC parsers; `book.bin` as usual |
| `loadForMetadata`, `loadForCover` | the file name; no cover (`Txt` finds the picture beside the file) |
| `clearCacheIfContentChanged`, `computeZipFingerprint` | file size, `getModifyDateTime` and `kVersion` in `TxtBook.cpp` instead of the central directory |
| `Section::runBuildParse`, phase (a) (today a `ZipFile::EntryReader` over the book) | the HTML writer over the spine's byte range, into the same file ([below](#the-section-build-reads-the-html)) |
| `getSpineItemInflatedSize`, `getItemSize` | the range's length, marked as not exact |
| `readSpineItemToStream`, `readItemContentsToStream`, `extractItemToFile` | the HTML writer over the range |
| `buildBookBin` | no ZIP walk: sizes from the hrefs (upstream's `isZip`) |
| `discoverCssFilesFromZip`, `parseCssFiles`, `loadImageManifest` | nothing to do |
| `readItemContentsToBytes`, `readItemHeaderBytes`, `getStoredItemRange`, `getSpineItemStat` | no archive entry: false or nothing |
| `ensureCoverImageCached`, `generateCoverBmp`, `generateThumbBmp*`, `beginThumbSession`, `openStoredCoverInPlace` | a companion image, as `Txt::findCoverImage`, else today's placeholder |
| `applyMetadataSidecar` | unchanged: sidecar titles keep working |

**The cache folder stays.** Have `Epub::cachePathFor` keep `/txt_<hash>` for `.txt`: the hash is the same, no folder moves,
and every `Txt(path, ...).getCachePath()` call keeps working. `Txt` stays for Markdown in any case.

### The section build reads the HTML

A section build does not read a spine through `readSpineItemToStream`. `Section::runBuildParse` writes the spine's text
to a file on the card first (phase (a): a `ZipFile::EntryReader` inflates the entry), and the parser then reads that file
in slices (phase (b)). The file is kept as the spine's HTML cache (`Section::sectionHtmlCachePath`,
`spines/<bucket>/html_<n>.bin`), keyed on the spine alone, and a later build reuses it when its size equals the size
`resolveSpineStat` resolved.

So the TXT branch replaces phase (a)'s source: the HTML writer over the spine's byte range writes that file, and phase
(b) and everything after it stay as they are. The HTML does reach the card, once a spine is built, as an EPUB's inflated
entry does, and a relayout reuses it. How long the HTML is, is known only once it is written, so the file is reused while
it ends as the writer ends every document (`TxtBook::isWholeDocument()`), not by its size.

### The reader

`.txt` goes through `onGoToEpubReader`, and `TxtReaderActivity` is deleted. `LineReaderActivity` stays for Markdown,
then with one subclass. Markdown stays out: our reader has its own tables and code frames, which the EPUB path would lose.

**Sites that tell the formats apart,** each to review:
- `ReaderActivity`: `isTxtFile`, `onGoToTxtReader`, `loadTxt`, and eight `hasEpubExtension` checks;
- `SleepActivity`: the overlay calls `TxtReaderActivity::drawCurrentPageToBuffer`; the progress and cover branches;
- `FinishedBookActivity`, `BookProgressPresentation`, `BookDetails`, `HomeActivity`, `LyraCarouselTheme`, `RecentBooksStore`;
- `FileBrowserActivity` (it writes `progress.bin`), `FileBrowserModel`, `FileContextMenuActivity`, `BookRelocation`,
  `CrossPointWebServer`, `WebDAVHandler`;
- `ClearCacheActivity`, `UITheme`, `RecentBookMetadata`;
- `main.cpp`: the `isTxtMd` branch.

**Hidden** (`Epub::hasSyncPositions()`): KOSync, as its positions name items in a ZIP: the reader menu's Sync tab
(`MenuTab::Sync`), the reader bars' Sync Pull and Sync Push (`ReaderBarsController`, `hasSync`), the `koreaderSync` key
action (`ButtonActionNames.h`) and the auto-sync (`KOReaderAutoSync`, called from the reader, `SleepActivity` and `main.cpp`).

**Comes free:** kinsoku, punctuation, the grid, justification, line spacing, hyphenation, the dictionary, pre-render,
background builds, the chapter menu, per-book overrides, book search (#768), bookmarks that follow their text through a
relayout (#785). A book's language also chooses right-to-left page turns and the
Hebrew, Arabic, Indic and Myanmar families and their shaping (#645, #656, #664, #665, #671); a TXT file gets those only
on this pipeline. Today, since #666, each TXT line goes through `GfxRenderer::drawText` and so is reordered line by line,
with no paragraph direction: a right-to-left line is right aligned only if the alignment setting says so.

### Reading state

Today's `progress.bin` is 7 bytes, page (2), byte offset (4) and percent (1), as `LineReaderActivity::saveProgress`
writes it; a bookmark jump writes 6 (`TxtReaderActivity::applyPendingBookmarkJump`). Beside it, `index.bin` holds every
page's offset. 7 bytes is also the short form of the EPUB progress record (`EpubProgressRecord.h`: spine, page, page
count, percent), so the EPUB reader writes a TXT's record with at least 9 (`EpubProgressRecord::kMinTxtSize`) and refuses a
shorter one. The migration goes by that length, not by a leftover `index.bin`, which the old reader writes only once it has
laid out the whole file. On the first open after the move:
- **Progress:** take the offset, find the spine whose range holds it, and write an EPUB record with that spine and the
  offset's place in the spine's visible text (`EpubProgressRecord::visibleOffset`), which the reader lands on under any
  layout; then delete `index.bin`. The visible text is the HTML writer's output, so the writer must map a byte offset to
  it (a dropped NUL, a skipped BOM, stripped leading whitespace): `TxtHtmlWriter::visibleBytes()`, fed
  the spine up to the offset.
- **Bookmarks:** a TXT bookmark is spine 0 plus a page number (`BookmarkStore`, `GLOBAL_BOOKMARKS`) with an empty anchor
  (`StarAnchor`, `src/Bookmark.h`). Their offsets come from `index.bin` the same way, but a page in the new layout needs
  the spine laid out. Decide:
  - **convert:** write each bookmark's spine and its text offset in that spine (`StarAnchor::offset`, mapped as for
    progress), and let `StarAnchoring::settleKnown` move it onto the page that holds it once the spine is built, as it
    moves an EPUB bookmark after a relayout (#785, #787). That needs only the mapping progress needs too. To check:
    `settleKnown` keeps the page of an anchor whose layout is 0, so a converted one must name a layout no build has.
  - **drop them**, which costs the reader's bookmarks.

### A file that is not UTF-8

Files copied over USB never meet the web page, so the device must say what to do. One string, `STR_TXT_NOT_UTF8`, along the
lines of "This file is not UTF-8. Convert it on the Files page of the web interface."
- **Show it** for a UTF-16 BOM, for many NULs (UTF-16 with no BOM), or when there is more than one bad sequence to four bytes of
  the file (`TxtScanResult::badSequences`, which counts sequences, not the bytes in them). GBK, Big5, Shift-JIS, EUC-JP,
  cp949 and cp1251 text has 52% to 84%, French in CP1252 up to 20%, and that reads but for its accents.
- **Otherwise open it,** with boxes for the bad bytes. A CP1252 file does that today, so it is no regression; a 64-byte table
  for 0x80-0x9F plus Latin-1 would read it properly, and is optional.

## Converter

Runs in the browser, so firmware pays nothing. `TextDecoder` holds every legacy table, and web pages sit in the SD bundle
(`docs/design/web-assets-on-sd.md`), out of flash.

| Tables in firmware instead | Raw | Compressed whole |
|---|---|---|
| GBK | 47,880 B | 16,408 B |
| Big5 | 39,564 B | 17,259 B |
| Shift-JIS (cp932) | 22,560 B | 11,056 B |
| EUC-KR (cp949) | 47,880 B | 13,190 B |
| All four | 157,884 B | 57,913 B |

[design/lto.md](../design/lto.md) gives the `default` build at 6,156,289 B of the 6,553,600 B app slot on 2026-12-07.
Compressed means delta plus zlib over a whole table; random access would need chunks and cost more. If a device-only
path is ever wanted, the tables can be an optional download to the card, still no flash.

### Where it sits

A new `src/network/html/js/txt-converter.js`, picked up by `build_html.py`'s walk, served at `/js/txt-converter.js`, loaded on
first use as `metadata-editor.js` is.
- **On upload** (`uploadFile`): read the first 64 KB of a `.txt`. If it is not UTF-8, offer the conversion before sending.
- **On the card:** the Optimize flow already downloads, transforms and puts back, keeping a `.bak` (`optimizeSelected`,
  `/download`, `/api/book/replace`). `optimizeCandidates` and `bookReplaceTarget` take `.epub` only and need `.txt`.
  `handleBookReplace`'s `dropLayoutCache` builds an `Epub`, so this comes after the pipeline.
- **`.md`** can use it too at no cost.

Offsets change with the encoding, so a converted file starts over. That loses nothing: such a file was unreadable before.

### Detection

A strict decode is not enough. Shift-JIS and EUC-KR text decodes cleanly as `gb18030`, as valid but rare characters, and
GBK passes as EUC-KR. Ranking by common characters separates them. Node 22, the core of it:

```js
const COMMON = new Set([...'的一是不了在人有我他这个们中来上大为和国地到以说时要就出会可也你对生能而子那得于着下自之年过发后作里用道行所然家种事成方多经么去法学如都同现当没动面起看定天分还进好小部其些主样理心她本前开但因只从想实日月水火山手口長時國來為個們這說過樣對學開關見書車馬門問間無與發經當後從會還進東西南北今思言語食読話聞']);
const HANGUL = new Set([...'이다는의에을를가고은한하지로서게도과나기그있어아리것으사라대자시들해인만수내면니더말보던']);
const CANDIDATES = ['gb18030', 'big5', 'shift_jis', 'euc-jp', 'euc-kr'];

function rate(text) {           // the share of non-ASCII characters that read as a language
  let all = 0, good = 0;
  for (const ch of text) {
    const c = ch.codePointAt(0);
    if (c < 0x80) continue;
    all++;
    if (COMMON.has(ch) || HANGUL.has(ch) || (c >= 0x3040 && c <= 0x30FF) || (c >= 0x3000 && c <= 0x303F) ||
        (c >= 0xFF01 && c <= 0xFF5E) || (c >= 0x2018 && c <= 0x201D) || c === 0x2014 || c === 0x2026) good++;
  }
  return all ? good / all : 0;
}

function detect(bytes) {
  if (bytes[0] === 0xFF && bytes[1] === 0xFE) return 'utf-16le';
  if (bytes[0] === 0xFE && bytes[1] === 0xFF) return 'utf-16be';
  try { new TextDecoder('utf-8', {fatal: true}).decode(bytes, {stream: true}); return 'utf-8'; } catch {}
  let best = null, bestRate = 0;
  for (const label of CANDIDATES) {
    try {
      const r = rate(new TextDecoder(label, {fatal: true}).decode(bytes, {stream: true}));
      if (r > bestRate) { best = label; bestRate = r; }
    } catch {}
  }
  return best;                  // null: no candidate decodes, so offer the list
}
```

`{stream: true}` keeps a character cut at the end of the sample from counting as an error.

**Result:** 36 of 36, on 18 files at 4 KB and 64 KB: 5 texts from our test books in the encodings each can be written in.
Treat it as a smoke test: the Hangul list was tuned after a first version with all syllables scored 33 of 36, GBK taken for
EUC-KR three times, and no real-world legacy file was tried. EUC-JP against `gb18030` stays close, 0.82 to 0.73.

**So the user decides.** The dialog shows the suggested encoding, a list to change it, and a preview of the first lines that
redraws on a change. Wrong text is obvious to a reader of the language and the preview costs nothing, which also covers what
cannot be detected: `windows-1252`, `windows-1251`, `koi8-r` belong in the list, with `iso-2022-jp`, and `windows-1252` is the
suggestion when few bytes are high. Convert the file in chunks with `{stream: true}`, count U+FFFD, warn when it is more
than a few, and write UTF-8 with no BOM. `gb18030` covers GB2312 and GBK; `euc-kr` covers cp949.

Node 22 accepted all twelve labels. The Encoding Standard requires them of browsers, but none was tried.

## Order of work

Each is its own plan and PR.
1. Done: the scan and the HTML writer in `lib/Txt`, with host tests, nothing routed to them.
2. Done: Book's Style's indent default in `TypographyProfile`, with U+3000 detection.
3. The move: the `Epub` branches, the reader, the state migration, the device message, `TxtReaderActivity` deleted.
4. The converter.

## Tests

**Host.**
- The scan: boundaries never mid-character, every guard on headings, contents lists, a file with no headings, a file of one
  long line, empty and BOM-only files.
- The writer: escaping, NUL, controls, bad sequences, both paragraph shapes, no output ever failing a build.
- TXT fixtures through `epub_pipeline_dump` goldens and the CJK rule checker (`CjkRulesTest`).
- The migration of an old cache.
- The converter beside `test/web/epub_optimizer_test.mjs`, from fixtures in each encoding, with real files once there are some.

**Device.** On the X3 and an X4:
- a 10 MB Chinese TXT: time and heap of the first open, the size cap's effect on a chapter open;
- a turn inside a long paragraph, against today's;
- the sleep overlay, old progress and bookmarks on a card that used the old reader;
- a GBK file copied by USB: the message, then the conversion on the card.

**Browsers.** Desktop Chrome and Firefox, Chrome on Android, Safari on iOS: the labels, a large file on a phone.

## Open

- Whether a custom TXT font size carries over.
- Bookmarks: convert or drop (converting is cheap now, under "Reading state").
- The size cap and the shape rule: first guesses, to set on real files.
- Is there a test file set? All detection so far used text re-encoded from our EPUBs. Real GBK, Big5 and Shift-JIS novels from
  the wild would test both the converter and the heading table.
