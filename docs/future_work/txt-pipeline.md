# TXT on the EPUB pipeline

Status: decided 2026-11-06 and done: a `.txt` is a book of the EPUB reader (`lib/Epub/Epub/TxtBook.h`, `lib/Txt`,
`src/TxtStateMigration.h`), and the File Manager converts other encodings to UTF-8 ([converter](#converter)). What is left
is under [Tests](#tests) and [Open](#open). Code references are by symbol.

## Decisions

The maintainer's, 2026-11-06:
- TXT moves onto the EPUB pipeline (`Epub`, `Section`, `EpubReaderActivity`). The TXT reader goes.
- Firmware has no codepage tables. Files in other encodings are converted to UTF-8 in the browser, by a tool beside the
  EPUB optimizer.

## Reference code

Both are MIT.
- **Upstream #3704** (`9c103c87`, Phạm Bình An with Uri Tauber): TXT and Markdown through `Epub`, `TxtToHtml`,
  `Txt::buildTxtCache`. One spine for the whole file, which we cannot copy (see [Spines](#spines)).
- **crossmux** at `0ab0af23` (0x1abin): `TxtChapterIndex.cpp` for headings, `TxtCache.cpp` and `TxtProgress.cpp` for
  chapters and old progress.
- **Not ported:** crossmux's `TxtEncoding`, for its GBK table (47,880 B).

## Pipeline

### First open: one scan

`Epub::load` runs a scan (`TextBook::index`) where a ZIP book parses its OPF: one sequential pass, in fixed
chunks, no per-line allocation. It does five things at once:
1. checks the UTF-8 and counts bad sequences;
2. finds headings and chooses the spine boundaries;
3. counts the lines with text by width, for the paragraph shape ([below](#html-for-a-spine));
4. counts scripts over the first 64 KB, for the language;
5. writes `book.bin` through the usual calls: `beginWrite`, `beginContentOpfPass`, `createSpineEntry`,
   `endContentOpfPass`, `beginTocPass`, `createTocEntry`, `endWrite`, `buildBookBin`.

`TxtScan` does 1 to 4 and hands out the spines in order, each with its heading and the heading's level (`TxtLevel`,
where higher is wider; in the TOC 1 is the top). For 5 the
caller must keep an order: a TOC entry's href is looked up in the finished spine list, so `book.bin` wants every spine
entry before the first TOC entry. A TXT finds both in one pass, so the spines are written during the scan and the TOC
after it, from titles kept in a temporary file (`toc.txt.tmp`).

No HTML is written at the first open. A spine is turned into HTML when its section is built
([below](#the-section-build-reads-the-html)).

### Spines

**A spine is a byte range of the `.txt`.** A long file cannot be one spine: a section is built whole, so the reader would
wait behind the whole novel's layout for everything past its first page (shown mid-build since #789), and
`Page::MAX_PAGES_PER_SECTION` stops at 10,000 pages.
- **Boundaries:** at each heading, and at a line end once a spine reaches a size cap. 64 KB (about 21,000 CJK characters,
  60-70 pages) is a first guess, to tune on a device. The optimizer's own limit is 32 KB.
  A line that has not ended after twice that is cut before its next word, or between two characters where no space
  comes. The last spine ends with the text, as a broken download can be padded with NULs.
- **The range lives in the href,** `txt/<begin>-<end>.html` (`<end>h` where its first line is a heading, `TxtRange.h`),
  with the same string in the TOC, so the existing href pass matches TOC to spine and `book.bin` keeps its format.
  Of `SpineEntry`'s `zip*` fields only the size is set. `getSpineItemStat` is false for a TXT.
- **Many spines are fine:** King's Avatar has 1,732, and `spines/<n / 32>/` was built for that. The limit is 8,000
  (`kMaxSpines` in `TextBook.cpp`); the last one holds the rest of the text. It was set for the heap `buildBookBin`
  took on the C3, which no longer grows with the book: raising it needs a try with a longer one on a reader.
- **No headings at all:** size-cut spines and one TOC entry, the title. From eight spines on (about 450 KB) the reader's
  fallback for a TOC that names too little lists them as "Section N", unless it is switched off.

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
| CP1252 accented letters | opens, a box for each letter |
| C0 controls | opens |
| U+FFFE, U+FFFF | opens |
| **NUL** | **section build fails** (`SPINE 0 ERROR build failed`) |

`SaxParser` is yxml, and `yxml_isChar` accepts every byte: invalid UTF-8 is not a parse error, and `utf8NextCodepoint`
draws it as U+FFFD. So the writer drops NUL, turns other C0 controls into a space (keeping tab and newlines), skips a
BOM, and writes U+FFFD for a bad sequence: layout only ever sees valid text.

**Paragraphs.** TXT files come in two shapes, chosen per file from the scan's counts:
- **A line is a paragraph,** the usual Chinese form.
- **Hard-wrapped,** lines of nearly equal length, the usual Gutenberg form. Lines join until a blank line, a line that
  starts with space, or a heading. Blank lines alone are not enough: *Dream of the Red Chamber* marks a paragraph by its
  indent, and came out with one of 47,000 characters. Nothing needs joining by hand: the newline is written inside the
  `<p>`, and the segment-break rule (#497) makes it a space in Latin text and nothing between CJK characters.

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

**Font settings.** A TXT takes the reader's font and its own per-book overrides. The `txt*` settings, which it had, are
not used any more; a custom TXT size is not carried over.

### `Epub` and `BookMetadataCache`

`Epub::format()` tells, and `Epub` hands every read of a TXT to one class, `TextBook`. Nothing opens the file as an archive
(`TxtBookTest` fails on any line `ZipFile` logs):

| Where | TXT |
|---|---|
| `load` | `TextBook::index()`; an empty CSS cache, without which every open would count as the first |
| `loadForMetadata`, `loadForCover` | the file name; no cover (`Txt` finds the picture beside the file) |
| `computeZipFingerprint`, `fingerprint.bin` | size, FAT modify stamp and the format's `version` in `TextFormat.cpp`; the paragraph shape is kept beside it |
| `readSpineItemToStream`, `readItemContentsToStream` | the HTML writer over the range |
| `getSpineItemInflatedSize`, `getItemSize` | the range's length, marked as not exact |
| `buildBookBin` | sizes from the hrefs |
| `readItemContentsToBytes`, `readItemHeaderBytes`, `getStoredItemRange`, `getSpineItemStat` | false or nothing |
| `carryVerdict` | never: a volume's heading keeps a page of its own, as what decides reads the archive |

**The cache folder stays** `/txt_<hash>` (`Epub::cachePathFor`), which `Txt` uses for the cover and Markdown for all.

### The section build reads the HTML

`Section::runBuildParse` writes the spine's text to a file on the card first (phase (a)): for a TXT,
`TextBook::SpineWriter` in slices, with no inflate ring. The parser then reads that file (phase (b)) as an EPUB's. It is
kept as the spine's HTML cache, and reused while it ends as the writer ends every document: how long the HTML is, is
known only once it is written.

### The reader

`ReaderActivity` opens a `.txt` as it does an `.epub`. Markdown followed ([md-pipeline.md](md-pipeline.md)), once the
EPUB path had its code frames.

**KOReader sync is hidden** (`EpubReaderActivity::syncAvailable()`), as its positions name items in a ZIP; its key says so.

**Asleep,** a TXT that has no `book.bin` yet is not scanned: the overlay goes on white.

### Reading state

The first open takes over what the old reader left (`TxtStateMigration`):
- **Progress.** The old record is 7 bytes at most: page (2), byte offset (4), percent (1). 7 bytes is also a short EPUB
  record, so a TXT's own is never shorter than 9 (`EpubProgressRecord::kMinTxtSize`). By the length, not by a leftover
  `index.bin`, which the old reader wrote only once it had laid out the whole book. The new record has the spine and the
  offset's place in its visible text (`TxtHtmlWriter::visibleBytes()`), and is written by replacing the file: one cut short
  over the old can look old, so that is only the way out of a full card.
- **Bookmarks.** An old one is a page of the whole book. `index.bin` has the page's offset; without it, it is estimated
  from the page and offset in `progress.bin`. The star gets its spine, its text offset and `StarAnchor::kNotLaidOut`, and
  `StarAnchoring::settleKnown` moves it to its page once the chapter is laid out.
- **A power cut** leaves what is needed to do it again: `index.bin` goes last, and the global bookmark index gets the new
  places before `bookmarks.bin` does, so a jump from it names a place the next open gives the bookmark.

### A file that is not UTF-8

It is not opened, and `STR_TXT_NOT_UTF8` says why: for a UTF-16 BOM, NULs above 1% of the bytes, or bad sequences above
25%. All of it is counted up to the end of the last text, for a broken download is padded with NULs. The scan checks at
64 KB, where it stops, and at the end. Measured 2026-12-23, bad sequences to bytes:

| Text | Bad |
|---|---|
| GBK, Big5, Shift-JIS, EUC-JP, cp949, cp1251 | 52% to 84% |
| UTF-16 with no BOM, Chinese | 29%, and 2.6% NUL |
| CP1252, French with many accents | 20% |
| CP1252, English | 0.7% |

So 5% would have refused old French files, which read with a box for each accent. A 64-byte table for 0x80-0x9F plus
Latin-1 would read them properly, and is optional.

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

### How it works

`src/network/html/js/txt-converter.js`, loaded by the File Manager on first use. `TxtConverter.prepare()` looks at one file
and asks where it must. Two callers:
- **On upload** (`uploadFile`), for `.txt` and `.md`, before the check for a file of the same name.
- **On the card**, in the Optimize flow (`optimizeSelected`). `/api/book/replace` keeps the original as `.bak` and drops the
  reading state: every offset moved.

Files that come by USB, WebDAV or Calibre are not looked at.

### Detection

A clean decode says little. Shift-JIS and EUC-KR text decodes as `gb18030`, as valid but rare characters, and so did all 33
Big5 files tried. Nor does an error rule an encoding out: with one damaged byte in the sample, a strict decode loses the
right one. So every candidate decodes leniently and the share of common characters decides. In order:

1. A UTF-16 BOM, or NULs above 1% (as `TxtBook` has it), little or big endian by where they are.
2. No byte outside ASCII: UTF-8, unless there is an ISO-2022-JP escape.
3. The sample is 64 KB from the line with the first such byte, which can be far in, behind a licence in English.
4. UTF-8, if under half of its non-ASCII characters are errors; if not, the same question for the whole file. An English
   book with one damaged byte and its first accent behind the sample has nothing but the error in it, and converting it as
   `windows-1252` would garble every accent.
5. The best of `gb18030`, `big5`, `shift_jis`, `euc-jp`, `euc-kr`, if its share of common characters is above 0.15.
6. `windows-1252`, if under 10% of the bytes are outside ASCII. Otherwise no suggestion.

Measured 2026-12-24 on 315 files: two early Project Gutenberg texts in Big5, the test files of chardet (web pages for the
most part), and two novels re-encoded.

| | As found | One byte damaged |
|---|---|---|
| Right, of the files in an encoding it can suggest | 256 of 256 | 245 of 246 |

The one miss is 88 bytes long. Chrome 159, Safari 27 and Node 26 agree. The strict decode this page proposed first had 298 of 305
and 100 of 305, on the 305 files with 20 or more bytes outside ASCII, counting no suggestion as right for Cyrillic and Western
ones. The limits come from the same files:

| | Files that should pass | Files that should not |
|---|---|---|
| Share of common characters, limit 0.15 | 0.219 or more | 0.091 or less |
| Errors as UTF-8, limit 0.5 | none | 0.715 or more |
| Bytes outside ASCII for `windows-1252`, limit 10% | 3% or less | 12% or more (Cyrillic) |

**So the user decides.** The dialog has the suggestion, a list to change it, a preview of the first lines outside ASCII and the
number of characters that cannot be read. `gb18030` covers GB2312 and GBK; `euc-kr` covers cp949.

The list also has encodings that are never suggested: Central European (`windows-1250`, `iso-8859-2`), Baltic, Turkish, Greek,
Hebrew and Arabic. Polish, Croatian, Romanian or Turkish prose has few enough bytes outside ASCII to be taken for
`windows-1252`, which reads every one of them without an error. "Do the same for the other files" therefore remembers what was
chosen in place of a suggestion and uses it wherever that suggestion comes again. A French text among the Polish ones is then
converted as Polish: nothing in the bytes tells them apart.

A 19.7 MB file in GBK took 0.15 s in Chrome and 0.12 s in Safari on a Mac. The look at the whole file came later: in Node on a
PC it adds 0.2 to 0.5 s to 20 MB in another encoding, and nothing to an intact file in UTF-8.

## Tests

**Host.** `test/web/txt_converter_test.mjs`, from texts in each encoding. It runs on Node's `TextDecoder`, which differs from the
browsers' in places: its Big5 takes a lone 0xFF for a character.

**Device.** On the X3 and an X4:
- a 10 MB Chinese TXT: time and heap of the first open, the size cap's effect on a chapter open;
- the sleep overlay, old progress and bookmarks on a card that used the old reader;
- a GBK file copied by USB: the message, then the conversion on the card.

**Browsers.** Not tried: Firefox and Chrome on Android.

## Open

- The size cap and the shape rule: first guesses, to set on real files.
- The converter's limits were set and tried on the same files, few of them novels.
- **A text with more than 8,000 chapters** (`kMaxSpines` in `TextBook.cpp`, a Markdown file's sections of 64 KB
  included) has no contents entries after number 8,000: the rest of the file is that one chapter. It is laid out in one
  piece, stops at 10,000 pages (`Page::MAX_PAGES_PER_SECTION`), and nothing tells the reader. Read from the code; no
  such file is known, the longest here has 1,732 chapters. The limit stands for the heap of the C3 boards, where
  `BookMetadataCache::buildBookBin()` keeps an entry a chapter. Next step: once the file has more chapters than that,
  several of them share a spine item, as a Markdown file's headings do (`TextFormat::headingsShareItems`), so that the
  number of items stays under the limit and every chapter has its entry. Until then the book could at least say that its
  contents list is cut.
