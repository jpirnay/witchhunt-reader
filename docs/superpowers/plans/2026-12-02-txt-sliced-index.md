# TXT and Markdown: a sliced page index (implementation plan)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The TXT and Markdown readers build their page index in 40 ms slices on the loop task, so a first open
draws page 1 at once and Back, Home, sleep, orientation and page turns never wait longer than a slice.

**Architecture:**
- `LineIndexBuild` is a resumable, format-free step. It lays out pages through `LinePager`, which both readers
  implement with the layout code they have today, until a time budget runs out. A host test runs it against fake
  pagers.
- `LineReaderActivity::loop()` runs one step per idle pass, under a try-lock of the `RenderLock`. `render()` only
  draws: the page once the index covers it, else the "Indexing" popup, once.
- Markdown gathers its headings in the same pass: `MdHeadingScan` takes each page's bytes as the layout read them.
  The headings go into the index cache (version 12), so a cached open reads no more of the file than its index.

**Tech stack:** C++20 firmware (PlatformIO, ESP32-C3/S3), GoogleTest host suite under CMake (`test/shims`),
`tools/devctl.py` on the X3.

**Spec:** `docs/superpowers/specs/2026-12-02-txt-sliced-index-design.md` (approved 2026-12-02). Project rules:
`.skills/SKILL.md`. Worktree `C:/tmp/wt-txt-slice`, branch `feat/txt-sliced-index`.

## Global Constraints

- The spec binds. Where this plan and the code disagree, read the code, cite `file:line`, and fix the plan in the
  task's commit.
- Build: `-fno-exceptions`, no RTTI. No allocation whose failure aborts: use `makeUniqueNoThrow`, or hold the
  object by value. No new large buffers. The C3 rule is the binding one, and slices reuse today's 8 KB chunk per page.
- Integer maths only. Add every new `.cpp` to `FLOAT_FREE` in `scripts/check_no_float.py`.
- `render()` only reads and draws. Any state that `render()` reads and `loop()` writes is changed under a
  `RenderLock`. No lock is held across a navigation or a card scan. No new FreeRTOS task.
- The slice budget is `BG_BUILD_BUDGET_MS` (40), checked between pages. One slice per loop pass, under
  `RenderLock(RenderLock::Mode::Try)` and `HalPowerManager::Lock`.
- The TXT index keeps its format and `CACHE_VERSION` 2. The Markdown `CACHE_VERSION` goes from 11 to 12. Fetch master
  before any merge: master's version numbers stand, and ours move above them.
- The cache is written once, when the build is complete. A partial index is never saved.
- No new user-facing strings (the popup is the existing `STR_INDEXING`). Logs use `LOG_*` with the reader's
  `logTag` ("TRS"/"MDR").
- Host tests run from Git Bash, never PowerShell. Configure once:
  `cmake -S test -B build/test -G Ninja -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_SOURCE_DIR_SDFAT=<SdFat 2.3.1>`
  (the tarball, extracted, as `test/sdfat_alloc/CMakeLists.txt` pins it). Build all targets with
  `cmake --build build/test -j 8 -- -k 0`.
- Time on the host is frozen. A test of sliced work opens `host_clock::Ticking` and asserts more than one step.
- The firmware build: `PLATFORMIO_CORE_DIR='C:\pc3' "$HOME/.platformio/penv/Scripts/pio.exe" run -e default`
  (Git Bash). A cold build takes longer than 600 s: run it in the background.
- Format with clang-format 21: `bin/clang-format-fix -g`, plus `clang-format-21 -style=file -i` for new files.
  cppcheck findings get inline suppressions only. Classes in headers need member initializers.
- Commits: `type(scope): summary`, lowercase, imperative, one concern each, no AI trailers. Do not push before
  Task 9.

## Review Focus

1. **Leaving the book mid-build: Back, Home, sleep.** Nothing may be saved as complete. The reopen builds again and
   lands on the page last shown. Test `LineIndexBuildTest.CompleteOnlyAtTheEnd` (Task 4), device steps in Task 9.
2. **Forward on the last page laid out while the build runs, and on the real last page.** The reader waits one slice.
   The finished-book flow never starts before the build is complete. Test
   `IndexWaitTest.AWaitingReaderKeepsTheSlicesGoingThroughAPress` (Task 6), device step in Task 9.
3. **A saved position that no longer fits:** an offset past the end of a file that shrank, a bookmark jump's 6-byte
   record, an older firmware's 4-byte record. Tests `LineReadTargetTest.*` (Task 5).
4. **Markdown input that breaks a line scanner:** one line longer than 64 KB, CRLF, `#` lines inside fences, and a
   heading split between two pages or slices. Tests `MdHeadingScanTest.*` (Task 2) and
   `LineIndexBuildTest.SlicedMarkdownCarriesStateAndHeadings` (Task 4).
5. **A file whose build cannot finish normally:** an empty file, a read error, a layout that makes no progress. Each
   must complete the build; none may leave the popup up for good. Tests `EmptyFileCompletesWithNoPages`,
   `LayoutFailureEndsTheBuild` and `NoProgressEndsTheBuild` (Task 4).

## Planner's calls

The spec left these open ("Left to the builder", and what its sections leave unsaid). Each is tagged in its task.

| # | Call | Reason |
|---|---|---|
| P1 | The step lives in `src/activities/reader/LineIndexBuild.{h,cpp}`, next to the readers. The readers' layout code stays where it is and joins the step through a `LinePager` interface (`layoutIndexPage`, `addIndexPage`). | One step serves both formats. The layout needs `GfxRenderer` and stays untouched. The step is host-testable against fake pagers. |
| P2 | The new test target is `test/line_index` (`LineIndexTest`). It compiles `LineIndexBuild.cpp`, `lib/Md/MdHeadingScan.cpp` and `lib/Md/MdParser.cpp`, and the header-only `LineIndexHeader.h`, `MdHeadingRecords.h` and `LineReadTarget.h`, against `test/shims` (`millis()`, `host_clock::Ticking`, `HalFile::forReadWrite`) and `lib/Serialization`. It follows `test/input_first` and `test/md_parser`. | No host test compiles the activities or `lib/Txt`. Everything that can be decided apart from them is moved into these units and tested there. The activity glue is checked by the firmware build and on the device (Task 9). |
| P3 | `MdHeadingScan` sits in `lib/Md` beside `MdParser`. Markdown's `layoutIndexPage` feeds it each page's bytes from `pageBuffer`. It keeps at most 1,024 bytes of a line. | One read of the file serves layout and headings. The cap stops a long single-line file from growing a string without bound (`scanHeadings` does that today, `MdReaderActivity.cpp:155-168`). |
| P4 | `BG_BUILD_BUDGET_MS` moves to `src/activities/reader/BuildSliceBudget.h`, shared with EPUB. `InputFirst` is reused as it is. | One value for every loop-task build. The InputFirst rules are the spec's ("EPUB's `InputFirst` rule"). |
| P5 | `InputFirst::Press::turnWaiting` is `Activity::isUpdateSuperseded()`: a render was asked for and has not started. | A line-reader turn is `currentPage++` plus `requestUpdate()`. The queued render is the one sign that a turn waits for the lock, and `busyReason()` already reads it from the loop task (`ActivityManager.cpp:946`). |
| P6 | A slice waits for a pending refresh exactly as EPUB's does: `BuildDuringRefresh::sliceWaits` with `cardOffPanelBus = HalCapabilities::decodesThroughRefresh()`. | The decision is already tested. The line readers leave no refresh pending (`displayBuffer` blocks, and so does the popup, P7), so this only meets the frame of a screen just closed, and the render its return asks for finishes that frame. |
| P7 | The popup ships `PopupShip::Blocking`. `IndexingPopupGate::indexesThroughPopup` and its test go, because nothing calls them any more. | The popup now shows only in a rare case (the position lies beyond the pages laid out), and the slices run on another task than the popup. A blocking ship leaves no refresh for a slice to meet. The cost is about one FAST refresh, and only in that case. |
| P8 | `prepareIndex()` runs the build's first slice in `onEnter()` and in `applyOrientation()`, before the first render. | A slice lays out at least one page, so a first open's first render already has page 1 and shows no popup (spec, "What the reader shows"). |
| P9 | A forward turn from the last page laid out shows no popup. It is owed to the next slice (`IndexWait::NextPage`). If the build completes first, `goToNextPage()` runs again, and that turn starts the finished-book flow when the reader is on the last page. | A slice always lays out the next page, so the wait is one slice. Under the spec's "turning faster than the build" this is the "waits for the next slice" case, and a 40 ms wait gets no popup. |
| P10 | The reader's position is a `LineReadTarget`: the byte offset from a 7-byte `progress.bin` that lies inside the file, or else the page number (a 6-byte bookmark jump, a 4-byte record from older firmware, an offset past the end). A starred-page jump beyond the pages laid out is a page target, behind the popup. | It covers the spec's "saved offset", and it keeps the bookmark jump (`TxtReaderActivity.cpp:337-363`) and older files working. |
| P11 | After the build completes, the status bar keeps its "~" until the next render. | The user's rule for EPUB (2026-11-15, `EpubReaderActivity.cpp`, `keepBuildPageOnScreen`): redrawing the same text costs a refresh. |
| P12 | `std::optional<LineIndexBuild>` holds the build by value. | No allocation that could fail. |
| P13 | An empty TXT file builds to 0 pages and shows "Empty file", as Markdown does. Today it shows a blank page 1/1. | One step for both formats. An empty file's old 1-page cache still loads as before. |
| P14 | Markdown's cache v12 appends a heading count (`u32`) after the page records, then per heading `u32` offset, `u8` level, `u16` title length and the title's bytes. Limits: 65,535 headings, 1,024-byte titles. `pageIndex` is not stored; it is computed again. | It is compact, read in one pass, and has no field the reader can compute itself. |
| P15 | The TXT and Markdown `onButtonAction` cases `BTN_PAGE_FORWARD`/`BTN_PAGE_BACK` call `goToNextPage()`/`goToPreviousPage()`. A gesture bound to forward on the last page now opens the finished-book flow, as the button does. | Gestures then follow the build's rules. The base class says this was the intent (`LineReaderActivity.cpp:218-219`); the subclasses lost it when they overrode it. |
| P16 | ~~No `clearFontAccumulation()` per slice.~~ Reversed in the final review: every slice calls it, as EPUB lane C does. | The original reason ("only the task changes") was wrong. Page 1 is now drawn between slices, and that render leaves an SD-card font wired to the page's bitmap cache. The layout then loads nearly every other glyph from the card. |
| P17 | `STATE` gets `book=` and `page=n/total` (with `~` while building) for the line readers, and a full `IDLE` waits for the build. This is its own task (8). | The device run (Task 9) needs both. |

## File map

| File | Responsibility | Task |
|---|---|---|
| `src/activities/reader/LineIndexHeader.h` (new) | The index header shared by writer and sleep screen | 1 |
| `lib/Md/MdHeadingScan.{h,cpp}` (new) | `MdHeading`; a heading scan fed in pieces | 2 |
| `src/activities/reader/MdHeadingRecords.h` (new) | Headings in the Markdown index cache | 3 |
| `src/activities/reader/BuildSliceBudget.h` (new) | `BG_BUILD_BUDGET_MS` | 4 |
| `src/activities/reader/LineIndexBuild.{h,cpp}` (new) | `LinePageState`, `LinePager`, the step, the estimate, `IndexWait` | 4, 6, 7 |
| `src/activities/reader/LineReadTarget.h` (new) | Where the reader wants to be, and the page that holds it | 5 |
| `src/activities/reader/LineReaderActivity.{h,cpp}` | Slices, waits, popup, hints, cancellation | 4-8 |
| `src/activities/reader/TxtReaderActivity.{h,cpp}`, `MdReaderActivity.{h,cpp}` | `LinePager` over today's layout, caches, status bars | 1-7 |
| `test/line_index/*` (new) | `LineIndexTest` | 1-7 |

---

### Task 1: The sleep screen reads the TXT page count where the writer puts it

**Files:**
- Create: `src/activities/reader/LineIndexHeader.h`
- Modify: `src/activities/reader/TxtReaderActivity.cpp:482-491` (the header writes of `savePageIndexCache`)
- Modify: `src/activities/boot_sleep/SleepActivity.cpp:826-838` (the `index.bin` read with `seek(32)`)
- Create: `test/line_index/CMakeLists.txt`, `test/line_index/LineIndexHeaderTest.cpp`
- Modify: `test/CMakeLists.txt:243` (`add_subdirectory(line_index)` after `md_parser`)

**Interfaces:**
- Produces (`LineIndexHeader.h`, header-only, includes `<Serialization.h>`):
  ```cpp
  namespace LineIndexHeader {
  constexpr uint32_t TXT_MAGIC = 0x54585449;  // "TXTI"
  constexpr uint8_t TXT_VERSION = 2;
  struct Fields {
    uint32_t fileSize = 0;
    int32_t viewportWidth = 0;
    int32_t linesPerPage = 0;
    int32_t fontId = 0;
    int32_t sideMargin = 0;
    uint8_t alignment = 0;
    uint32_t pageCount = 0;
  };
  // magic 4 + version 1 + file size 4 + four int32 + alignment 1
  constexpr size_t PAGE_COUNT_OFFSET = 26;
  void write(FsFile& f, uint32_t magic, uint8_t version, const Fields& fields);  // writePod field by field, in order
  // From the start of f: false unless magic and version match; then the count at PAGE_COUNT_OFFSET.
  bool readPageCount(FsFile& f, uint32_t magic, uint8_t version, uint32_t& pageCount);
  }
  ```
  Add a `static_assert` that `PAGE_COUNT_OFFSET` equals the sum of the `sizeof`s before `pageCount`.

- [ ] **Step 1: Write the failing test** (`LineIndexHeaderTest.cpp`; target `LineIndexTest` per P2, with include dirs
  `test/shims`, `src/activities/reader`, `lib/Serialization`)

  ```cpp
  TEST(LineIndexHeaderTest, PageCountReadsBackWhereTheWriterPutsIt) {
    FsFile f = FsFile::forReadWrite();
    LineIndexHeader::Fields fields;
    fields.fileSize = 168000; fields.viewportWidth = 456; fields.linesPerPage = 18;
    fields.fontId = -1234567; fields.sideMargin = 20; fields.alignment = 3; fields.pageCount = 272;
    LineIndexHeader::write(f, LineIndexHeader::TXT_MAGIC, LineIndexHeader::TXT_VERSION, fields);
    EXPECT_EQ(f.size(), LineIndexHeader::PAGE_COUNT_OFFSET + 4);
    f.seek(0);
    uint32_t count = 0;
    ASSERT_TRUE(LineIndexHeader::readPageCount(f, LineIndexHeader::TXT_MAGIC, LineIndexHeader::TXT_VERSION, count));
    EXPECT_EQ(count, 272u);
  }
  TEST(LineIndexHeaderTest, RejectsAnotherMagicOrVersion) {
    // write with magic 0x4D4B4449 ("MKDI") -> readPageCount(TXT_MAGIC, TXT_VERSION) is false;
    // write with TXT_MAGIC and version 1 -> false.
  }
  ```

- [ ] **Step 2: Run it and see it fail**

  Run: `cmake --build build/test -j 8 -- -k 0 && ctest --test-dir build/test -R LineIndexHeaderTest --output-on-failure`
  Expected: the build fails, `LineIndexHeader.h` not found.

- [ ] **Step 3: Implement `LineIndexHeader.h`.** Then use it on both sides:
  - `TxtReaderActivity::savePageIndexCache` writes its header with `LineIndexHeader::write` (the offsets loop
    stays).
  - `SleepActivity` replaces lines 826-838 with `LineIndexHeader::readPageCount(indexFile, TXT_MAGIC, TXT_VERSION,
    totalPages)` and includes `"../reader/LineIndexHeader.h"`.
  - TXT's `CACHE_MAGIC`/`CACHE_VERSION` (`TxtReaderActivity.cpp:27-28`) become aliases of the header's constants.
    Leave the readers' field-by-field validation as it is.

- [ ] **Step 4: Run it and see it pass.** Same command. Expected: 2 tests pass. Then build the firmware (`-e default`);
  expected `SUCCESS`.

- [ ] **Step 5: Commit**

  ```bash
  git add src/activities/reader/LineIndexHeader.h src/activities/reader/TxtReaderActivity.cpp \
    src/activities/boot_sleep/SleepActivity.cpp test/line_index test/CMakeLists.txt
  git commit -m "fix(sleep): read the txt page count where the index writes it"
  ```

### Task 2: A Markdown heading scan that takes the file in pieces

**Files:**
- Create: `lib/Md/MdHeadingScan.h`, `lib/Md/MdHeadingScan.cpp`
- Modify: `src/activities/reader/MdReaderActivity.h:11-16` (move `MdHeading` out, include `<MdHeadingScan.h>`)
- Modify: `src/activities/reader/MdReaderActivity.cpp:30-36` (`flattenHeadingText` moves into the scan) and
  `115-209` (`scanHeadings` becomes: clear, read 8 KB chunks into `pageBuffer`, `feed`, `finish`)
- Modify: `scripts/check_no_float.py` (`FLOAT_FREE` += `lib/Md/MdHeadingScan.cpp`)
- Test: `test/line_index/MdHeadingScanTest.cpp`. CMake: add `lib/Md/MdHeadingScan.cpp`, `lib/Md/MdParser.cpp` and the
  include dir `lib/Md`.

**Interfaces:**
- Produces:
  ```cpp
  struct MdHeading {
    size_t offset = 0;   // where the heading's line starts in the file
    int level = 1;       // 1-3; "####" and deeper count as 3
    std::string title;
    int pageIndex = -1;  // MdReaderActivity::assignHeadingPageNumbers()
    bool operator==(const MdHeading&) const = default;
  };
  class MdHeadingScan {
   public:
    static constexpr size_t MAX_SCANNED_LINE = 1024;
    explicit MdHeadingScan(std::vector<MdHeading>& out);
    void feed(const uint8_t* bytes, size_t len, size_t offset);  // the file's bytes [offset, offset + len), in order
    void finish();  // the file ended: scan a last line that has no '\n'
    void reset();   // a new build: drop the open line and the code-block state (leaves `out` alone)
  };
  ```
- The rules are those of `scanHeadings` today:
  - A line ends at `'\n'`; a trailing `'\r'` is dropped.
  - A line still open at the end of a piece is carried into the next `feed`.
  - `MdParser::isCodeFence` flips the code-block state, then `MdParser::parseLine(line, inCodeBlock)` runs.
    `Header1/2/3` gives level 1/2/3, with the title the concatenated span texts.
- New (P3): only a line's first `MAX_SCANNED_LINE` bytes are kept. A cut never keeps a UTF-8 lead byte without all of
  its continuation bytes. A gap between feeds (a Markdown page whose next offset passes its buffer, a line over 64 KB)
  continues the open line.

- [ ] **Step 1: Write the failing tests**

  ```cpp
  const std::string kDoc = "# One\ntext\n## Two ##\n```\n# not a heading\n```\n### Three\r\n#### Four\n#nospace\n# Last";
  // scan(doc, piece, finish = true): feeds doc in pieces of `piece` bytes with their offsets, then finish().
  TEST(MdHeadingScanTest, FindsLevelOneToThreeHeadingsAtTheirLineStarts) {
    const auto h = scan(kDoc, kDoc.size());
    ASSERT_EQ(h.size(), 5u);
    EXPECT_EQ(h[0], (MdHeading{0, 1, "One"}));
    EXPECT_EQ(h[1], (MdHeading{kDoc.find("## Two"), 2, "Two"}));
    EXPECT_EQ(h[2], (MdHeading{kDoc.find("### Three"), 3, "Three"}));
    EXPECT_EQ(h[3], (MdHeading{kDoc.find("#### Four"), 3, "Four"}));
    EXPECT_EQ(h[4], (MdHeading{kDoc.find("# Last"), 1, "Last"}));
  }
  TEST(MdHeadingScanTest, PiecewiseFeedFindsTheSame) {
    for (size_t piece : {1u, 2u, 3u, 7u, 64u}) EXPECT_EQ(scan(kDoc, piece), scan(kDoc, kDoc.size())) << piece;
  }
  TEST(MdHeadingScanTest, LastLineWaitsForFinish) { EXPECT_EQ(scan(kDoc, kDoc.size(), false).size(), 4u); }
  TEST(MdHeadingScanTest, LongLineIsCutOnACharacterAndTheNextLineStillFound) {
    std::string doc = "# x";
    for (int i = 0; i < 50000; ++i) doc += "\xC3\xA9";  // a 100 KB heading line of "é"
    doc += "\n## After\n";
    const auto h = scan(doc, 1000);
    ASSERT_EQ(h.size(), 2u);
    std::string title = "x";
    for (int i = 0; i < 510; ++i) title += "\xC3\xA9";  // 1,024 bytes kept would end inside the 511th "é"
    EXPECT_EQ(h[0].title, title);
    EXPECT_EQ(h[1], (MdHeading{doc.find("## After"), 2, "After"}));
  }
  TEST(MdHeadingScanTest, ResetForgetsTheOpenFence) {
    // feed "```\n# x" at 0, reset(), feed "# y\n" at 0, finish() -> exactly {0, 1, "y"}
  }
  ```

- [ ] **Step 2: Run them and see them fail**

  Run: `cmake --build build/test -j 8 -- -k 0 && ctest --test-dir build/test -R MdHeadingScanTest --output-on-failure`
  Expected: the build fails, `MdHeadingScan.h` not found.

- [ ] **Step 3: Implement `MdHeadingScan`, and make `scanHeadings` use it** (a local `MdHeadingScan scan(headings)`).
  `MdReaderTocSelectionActivity.h` keeps its include of `MdReaderActivity.h`.

- [ ] **Step 4: Run them and see them pass.** Expected: 5 tests pass. Firmware `-e default`: `SUCCESS`.

- [ ] **Step 5: Commit**

  ```bash
  git add lib/Md/MdHeadingScan.h lib/Md/MdHeadingScan.cpp src/activities/reader/MdReaderActivity.h \
    src/activities/reader/MdReaderActivity.cpp scripts/check_no_float.py test/line_index
  git commit -m "refactor(md): scan markdown headings in pieces of any size"
  ```

### Task 3: Markdown keeps its headings in the index cache (version 12)

**Files:**
- Create: `src/activities/reader/MdHeadingRecords.h` (header-only; includes `<MdHeadingScan.h>`, `<Serialization.h>`)
- Modify: `src/activities/reader/MdReaderActivity.cpp`:
  - `27-28`: `CACHE_VERSION` from 11 to 12; the comment says why ("the headings follow the page records").
  - `239-258`: `initializeReader` scans only on a cache miss.
  - `1032-1127`: `loadPageIndexCache` reads the headings last.
  - `1129-1154`: `savePageIndexCache` writes the header through `LineIndexHeader::write`, and the headings last.
- Modify: `docs/file-formats.md:87` (Markdown 12; "and its headings")
- Test: `test/line_index/MdHeadingRecordsTest.cpp`

**Interfaces:**
- Consumes: `MdHeading`, `MdHeadingScan::MAX_SCANNED_LINE` (Task 2); `LineIndexHeader::write` (Task 1).
- Produces (P14):
  ```cpp
  namespace MdHeadingRecords {
  constexpr uint32_t MAX_HEADINGS = 65535;
  // u32 count; per heading: u32 offset, u8 level, u16 title length, the title's bytes. pageIndex is not stored.
  void write(FsFile& f, const std::vector<MdHeading>& headings);
  // Replaces `headings`. False on a short read, a count over MAX_HEADINGS, a level outside 1-3, or a title longer
  // than MdHeadingScan::MAX_SCANNED_LINE. Check every read's byte count: serialization::readPod does not.
  bool read(FsFile& f, std::vector<MdHeading>& headings);
  }
  ```

- [ ] **Step 1: Write the failing tests**

  ```cpp
  TEST(MdHeadingRecordsTest, RoundTripsOffsetsLevelsAndTitles) {
    const std::vector<MdHeading> in = {{0, 1, "One"}, {1234567, 2, "\xC3\x9C" "ber"}, {70000, 3, ""}};
    FsFile f = FsFile::forReadWrite();
    MdHeadingRecords::write(f, in);
    f.seek(0);
    std::vector<MdHeading> out = {{9, 1, "stale"}};
    ASSERT_TRUE(MdHeadingRecords::read(f, out));
    EXPECT_EQ(out, in);
  }
  TEST(MdHeadingRecordsTest, AnEmptyListRoundTrips) { /* write {} -> read true, out empty */ }
  TEST(MdHeadingRecordsTest, RejectsATruncatedRecord) {
    // write two headings, read the bytes back, FsFile::fromString(bytes minus the last byte) -> read false
  }
  TEST(MdHeadingRecordsTest, RejectsAnOverlongTitle) {
    // hand-built: count 1, offset 0, level 1, length MAX_SCANNED_LINE + 1, that many 'a' -> false
  }
  TEST(MdHeadingRecordsTest, RejectsALevelOutsideOneToThree) { /* level 0 -> false; level 4 -> false */ }
  TEST(MdHeadingRecordsTest, RejectsMoreHeadingsThanTheCap) { /* count MAX_HEADINGS + 1, nothing after -> false */ }
  ```

- [ ] **Step 2: Run them and see them fail.** `ctest --test-dir build/test -R MdHeadingRecordsTest`. Expected: build
  error, header missing.

- [ ] **Step 3: Implement `MdHeadingRecords.h` and wire it in.**
  - `initializeReader`: `if (!loadPageIndexCache()) { scanHeadings(); buildPageIndex(); savePageIndexCache(); }`,
    then `assignHeadingPageNumbers()` and `loadProgress()` as today. The scan before the cache check goes.
  - `loadPageIndexCache`: after the page records, `if (!MdHeadingRecords::read(f, headings))` → log at DBG and return
    false (rebuild).

- [ ] **Step 4: Run them and see them pass.** Expected: 6 tests pass. Firmware `-e default`: `SUCCESS`.

- [ ] **Step 5: Commit**

  ```bash
  git add src/activities/reader/MdHeadingRecords.h src/activities/reader/MdReaderActivity.cpp docs/file-formats.md test/line_index
  git commit -m "perf(md): keep the headings in the markdown index cache"
  ```

### Task 4: Both readers build their index through one resumable step

The behaviour stays the same: the build still runs inside `render()` behind its popup. Only the loop changes, to
`step()` calls with `vTaskDelay(1)` between them.

**Files:**
- Create: `src/activities/reader/LineIndexBuild.h`, `src/activities/reader/LineIndexBuild.cpp`,
  `src/activities/reader/BuildSliceBudget.h`
- Modify: `src/activities/reader/EpubReaderActivity.cpp:317-319` (remove the constant and include
  `BuildSliceBudget.h`; the comment moves with it, P4)
- Modify: `src/activities/reader/LineReaderActivity.h` (`class LineReaderActivity : public Activity, protected
  LinePager`; `void addIndexPage(size_t, const LinePageState&) override;` pushes the offset and sets `totalPages`)
- Modify: `src/activities/reader/TxtReaderActivity.{h,cpp}`: `layoutIndexPage` override (wraps `loadPageAtOffset` with
  a local line vector); `buildPageIndex` 142-184
- Modify: `src/activities/reader/MdReaderActivity.{h,cpp}`:
  - Member `MdHeadingScan headingScan{headings};`, declared after `headings`.
  - `layoutIndexPage`: `loadPageAtOffset` with the state unpacked; then, when `nextOffset > offset`,
    `headingScan.feed(pageBuffer.data(), std::min(nextOffset - offset, pageBuffer.size() - 1), offset)`.
  - `addIndexPage` override: the base call plus both state vectors.
  - `buildPageIndex` 787-847.
  - `initializeReader` on a miss: `headings.clear(); headingScan.reset(); buildPageIndex(); headingScan.finish();
    savePageIndexCache();`.
  - Delete `scanHeadings` (P3).
- Modify: `scripts/check_no_float.py` (`FLOAT_FREE` += `src/activities/reader/LineIndexBuild.cpp`)
- Test: `test/line_index/LineIndexBuildTest.cpp`. CMake adds `src/activities/reader/LineIndexBuild.cpp`.

**Interfaces:**
- Produces (P1):
  ```cpp
  struct LinePageState {        // what a page start carries: Markdown's, zero for TXT
    uint8_t inCodeBlock = 0;    // 1: the page starts inside a fenced code block
    uint32_t table = 0;         // MdReaderActivity::TableContext::pack(); 0: no table open
    bool operator==(const LinePageState&) const = default;
  };
  class LinePager {
   public:
    virtual ~LinePager() = default;
    // Lays out the page at `offset`, starting in `start`. False when nothing was laid out (end of file, read error).
    virtual bool layoutIndexPage(size_t offset, const LinePageState& start, size_t& nextOffset, LinePageState& end) = 0;
    // A page starts at `offset` in `start`: page 0 first, then every page the build reaches.
    virtual void addIndexPage(size_t offset, const LinePageState& start) = 0;
  };
  class LineIndexBuild {
   public:
    enum class Status : uint8_t { Building, Complete };
    explicit LineIndexBuild(size_t fileSize);
    Status step(LinePager& pager, uint32_t budgetMs);
    bool complete() const;
    size_t cursor() const;        // where the next page starts: the bytes laid out
    size_t pagesLaidOut() const;
    uint32_t steps() const;       // calls of step() that ran
  };
  ```
- The body of `step()`, because it decides that the TXT cache keeps its format: it reproduces today's loop
  (`TxtReaderActivity.cpp:142-184`) except for the empty file (P13).
  ```cpp
  if (complete_) return Status::Complete;
  ++steps_;
  const unsigned long start = millis();
  if (!started_) {
    started_ = true;
    if (fileSize_ == 0) { complete_ = true; return Status::Complete; }
    pager.addIndexPage(0, state_);
  }
  for (;;) {
    size_t next = cursor_;
    LinePageState end = state_;
    if (!pager.layoutIndexPage(cursor_, state_, next, end) || next <= cursor_) { complete_ = true; break; }
    ++laidOut_; cursor_ = next; state_ = end;
    if (cursor_ >= fileSize_) { complete_ = true; break; }
    pager.addIndexPage(cursor_, state_);
    if (millis() - start >= budgetMs) break;
  }
  return complete_ ? Status::Complete : Status::Building;
  ```

- [ ] **Step 1: Write the failing tests.** The fakes:
  - `FakeTxtPager(std::string)`: a page is 18 lines; a line ends after `'\n'` or after 60 bytes. It records
    `offsets` and `states`.
  - `FakeMdPager`, derived from it, carries state through the page. A line starting "```" flips `inCodeBlock`. Outside
    a fence, a line starting `|` adds 1 to `table` and any other line sets it to 0. Like `MdReaderActivity`, it feeds
    each page's bytes to a real `MdHeadingScan` and keeps `headings`.
  - `makeText()` (~40 KB, lines of 0-139 bytes) and `makeMarkdown()` (~40 KB). The Markdown repeats one block:
    `"# Part\r\n"`, prose, a fence holding `"# not a heading"` and `"| a | b |"`, a 3-row pipe table, `"## Section\n"`.

  ```cpp
  TEST(LineIndexBuildTest, SlicedTxtMatchesOneRun) {
    const std::string text = makeText();
    FakeTxtPager whole(text), sliced(text);
    LineIndexBuild one(text.size());
    ASSERT_EQ(one.step(whole, UINT32_MAX), LineIndexBuild::Status::Complete);  // frozen clock: one call
    host_clock::Ticking tick(1);
    LineIndexBuild many(text.size());
    while (many.step(sliced, 3) == LineIndexBuild::Status::Building) {}
    EXPECT_GT(many.steps(), 1u);
    EXPECT_EQ(sliced.offsets, whole.offsets);
  }
  TEST(LineIndexBuildTest, SlicedMarkdownCarriesStateAndHeadings) {
    // as above with FakeMdPager and makeMarkdown(); after both, call scan.finish() on each; then
    // EXPECT_GT(many.steps(), 1u); EXPECT_EQ offsets, states and headings of both;
    // and the document really exercised them: some state has inCodeBlock == 1, some has table != 0,
    // headings.size() == 2 * the number of blocks (no "# not a heading").
  }
  TEST(LineIndexBuildTest, MatchesTheOldLoop) {
    // oldLoop(pager, size): TxtReaderActivity::buildPageIndex before this change ({0}, then push next while < size)
    // EXPECT_EQ(build's offsets, oldLoop's) for makeText(): the TXT cache keeps version 2.
  }
  TEST(LineIndexBuildTest, EmptyFileCompletesWithNoPages) {
    // LineIndexBuild(0).step(pager, 40) == Complete; pager.offsets empty
  }
  TEST(LineIndexBuildTest, LayoutFailureEndsTheBuild) {
    // a pager whose 3rd layoutIndexPage returns false: Complete; offsets.size() == 3; pagesLaidOut() == 2
  }
  TEST(LineIndexBuildTest, NoProgressEndsTheBuild) {
    // a pager whose 2nd page returns nextOffset == offset: Complete; offsets.size() == 2
  }
  TEST(LineIndexBuildTest, CompleteOnlyAtTheEnd) {
    // Ticking(1), budget 0 (one page a step): while Building, cursor() < size and complete() is false;
    // the last step returns Complete with cursor() == size
  }
  ```

- [ ] **Step 2: Run them and see them fail.** `ctest --test-dir build/test -R LineIndexBuildTest`. Expected: build
  error, `LineIndexBuild.h` missing.

- [ ] **Step 3: Implement `LineIndexBuild`, `BuildSliceBudget.h` and the two pagers.** Each `buildPageIndex` keeps
  its popup and becomes: clear the index, then
  `LineIndexBuild build(txt->getFileSize()); while (build.step(*this, BG_BUILD_BUDGET_MS) == LineIndexBuild::Status::Building) vTaskDelay(1);`,
  then `totalPages = static_cast<int>(pageOffsets.size());`. The delay is today's yield
  (`TxtReaderActivity.cpp:176-179`).

- [ ] **Step 4: Run them and see them pass.** Expected: 7 tests pass, and the whole `LineIndexTest` too. Firmware
  `-e default`: `SUCCESS`.

- [ ] **Step 5: Commit**

  ```bash
  git add src/activities/reader/LineIndexBuild.h src/activities/reader/LineIndexBuild.cpp \
    src/activities/reader/BuildSliceBudget.h src/activities/reader/EpubReaderActivity.cpp \
    src/activities/reader/LineReaderActivity.h src/activities/reader/TxtReaderActivity.h \
    src/activities/reader/TxtReaderActivity.cpp src/activities/reader/MdReaderActivity.h \
    src/activities/reader/MdReaderActivity.cpp scripts/check_no_float.py test/line_index
  git commit -m "refactor(reader): build the txt and markdown index through one resumable step"
  ```

### Task 5: The reader reopens at its saved byte offset

A reopen after a font, margin or orientation change now lands on the saved text, not on the old page number. This is
the target the sliced build aims at.

**Files:**
- Create: `src/activities/reader/LineReadTarget.h` (header-only)
- Modify: `src/activities/reader/LineReaderActivity.h:94-97`, `.cpp:383-400` (`loadProgress()` becomes
  `LineReadTarget loadProgressTarget() const`, which reads up to 7 bytes)
- Modify: `TxtReaderActivity.cpp:136-137` and `MdReaderActivity.cpp` (`loadProgress()` call):
  `currentPage = std::max(0, resolveReadTarget(loadProgressTarget(), pageOffsets, txt->getFileSize(), true));`
- Modify: `TxtReaderActivity.cpp:350-351` (the comment: the 6-byte record now reads as a page by its length)
- Modify: `docs/file-formats.md:458` (the TXT/Markdown sentence: the 7-byte record's offset is the position, the
  shorter ones give the page)
- Test: `test/line_index/LineReadTargetTest.cpp`

**Interfaces:**
- Produces (P10):
  ```cpp
  struct LineReadTarget {
    enum class Kind : uint8_t { Offset, Page };
    Kind kind = Kind::Offset;
    uint32_t value = 0;
    static LineReadTarget atOffset(uint32_t byteOffset);
    static LineReadTarget atPage(uint32_t page);
    // progress.bin's first n bytes: 7 or more with the offset inside the file -> the offset; 2 to 6, or an offset at or
    // past the end -> the page; fewer than 2 -> offset 0.
    static LineReadTarget fromProgress(const uint8_t* data, size_t n, size_t fileSize);
  };
  // The page that holds `target`, or -1 while the index does not cover it. An offset is covered once the build has
  // passed it (cursor > offset) or is complete: the last page starting at or before it. A page is covered once laid
  // out (page < pageOffsets.size()) or when the build is complete (then clamped to the last page). An empty complete
  // index gives 0.
  int resolveReadTarget(const LineReadTarget& target, const std::vector<size_t>& pageOffsets, size_t cursor,
                        bool complete);
  ```

- [ ] **Step 1: Write the failing tests**

  ```cpp
  TEST(LineReadTargetTest, TheSevenByteRecordGivesItsOffset) {
    const uint8_t rec[7] = {5, 0, 0x10, 0x27, 0, 0, 42};  // page 5, offset 10000, 42 %
    const auto t = LineReadTarget::fromProgress(rec, 7, 20000);
    EXPECT_EQ(t.kind, LineReadTarget::Kind::Offset);
    EXPECT_EQ(t.value, 10000u);
  }
  TEST(LineReadTargetTest, ABookmarkJumpGivesItsPage) { /* {7,0,0,0,0,0}, n 6 -> Page 7 */ }
  TEST(LineReadTargetTest, AnOlderFourByteRecordGivesItsPage) { /* {3,1,0,0}, n 4 -> Page 259 */ }
  TEST(LineReadTargetTest, AnOffsetPastTheEndGivesThePage) { /* {5,0,0x30,0x75,0,0,42}, size 20000 -> Page 5 */ }
  TEST(LineReadTargetTest, NoRecordStartsAtTheTop) { /* n 0 and n 1 -> Offset 0 */ }

  const std::vector<size_t> kOffsets = {0, 100, 250, 400};
  TEST(LineReadTargetTest, AnOffsetResolvesToThePageHoldingIt) {
    // complete: Offset 0 -> 0, 99 -> 0, 100 -> 1, 399 -> 2, 400 -> 3, 5000 -> 3
  }
  TEST(LineReadTargetTest, AnOffsetWaitsUntilTheBuildPassesIt) {
    // building, cursor 400: Offset 399 -> 2; Offset 400 -> -1; Offset 10000 -> -1
  }
  TEST(LineReadTargetTest, APageWaitsUntilLaidOut) {
    // building: Page 3 -> 3, Page 4 -> -1; complete: Page 9 -> 3
  }
  TEST(LineReadTargetTest, AnEmptyIndexResolvesToZero) { /* {} complete -> 0 */ }
  ```

- [ ] **Step 2: Run them and see them fail.** `ctest --test-dir build/test -R LineReadTargetTest`. Expected: build
  error.

- [ ] **Step 3: Implement `LineReadTarget.h` and switch both readers over.**

- [ ] **Step 4: Run them and see them pass.** Expected: 9 tests pass. Firmware `-e default`: `SUCCESS`.

- [ ] **Step 5: Commit**

  ```bash
  git add src/activities/reader/LineReadTarget.h src/activities/reader/LineReaderActivity.h \
    src/activities/reader/LineReaderActivity.cpp src/activities/reader/TxtReaderActivity.cpp \
    src/activities/reader/MdReaderActivity.cpp docs/file-formats.md test/line_index
  git commit -m "fix(reader): reopen a txt or markdown book at its saved offset"
  ```

### Task 6: The index builds in slices on the loop task

**Files:**
- Modify: `src/activities/reader/LineIndexBuild.{h,cpp}` (`IndexWait`, the estimate)
- Modify: `src/activities/reader/LineReaderActivity.{h,cpp}` (as in the table below)
- Modify: `src/activities/reader/TxtReaderActivity.{h,cpp}`, `MdReaderActivity.{h,cpp}`:
  - Delete `initializeReader()`, `buildPageIndex()` and the popup code, and `initialized`
    (`LineReaderActivity.h:47`).
  - `loadPageIndexCache`/`savePageIndexCache` become protected overrides.
  - `render()` begins `if (!txt) return; if (renderIndexWait()) return;`.
  - The status bars (TXT 313-323, MD 915-924) pass `shownPageCount()` and `pageCountApproximate =
    indexBuild.has_value()`.
- Modify: `src/activities/reader/IndexingPopupGate.h:115-119`, `test/indexing_popup_gate/IndexingPopupGateTest.cpp`
  (the `using` at line 13, the test `TxtAndMarkdownIndexWhileThePopupPaintsWhereTheCardCanBeRead`, and line 165 in
  `NothingAsyncWhereTheDriverBlocks`) (P7)
- Modify: `docs/background-rendering.md`:
  - After the lanes table (line 58), add a short section "TXT and Markdown index": loop task, `BG_BUILD_BUDGET_MS`
    slices under a try-lock, Background-C's `InputFirst` rules, and the popup only while the position lies beyond
    the pages laid out, shipped blocking.
  - In lines 356-358, drop the TXT popup from "indexes through ... its own" and from "Blocking still".
- Modify: `docs/future_work/txt-pipeline.md:22` (the index is no longer built whole on open: it builds in slices)
- Test: `test/line_index/LineIndexBuildTest.cpp` (append)

**Interfaces:**
- Consumes: Tasks 4 and 5.
- Produces (`LineIndexBuild.h`, which includes `InputFirst.h`):
  ```cpp
  enum class IndexWait : uint8_t {
    None,      // the page on screen is laid out; nothing waits on the build
    NextPage,  // a forward turn from the last page laid out, owed to the next slice (P9); no popup
    Position,  // the target lies beyond the pages laid out: the Indexing popup
  };
  constexpr bool showsIndexPopup(IndexWait w);                // Position; behind the popup only Back acts
  constexpr InputFirst::Work indexSliceWork(IndexWait w);     // None: ChapterBehindPage; else ChapterForPage
  // in LineIndexBuild:
  int estimatedTotal(size_t pagesKnown) const;                // forwards to estimateTotal()
  // complete, or nothing laid out: pagesKnown; else max(pagesKnown, pagesLaidOut * fileSize / cursor) in 64 bits
  static int estimateTotal(uint32_t pagesLaidOut, uint32_t pagesKnown, uint32_t cursor, uint32_t fileSize,
                           bool complete);
  ```
- Produces (`LineReaderActivity`, protected unless noted):
  ```cpp
  std::optional<LineIndexBuild> indexBuild;  // P12; engaged while building; loop task writes under the RenderLock
  IndexWait indexWait = IndexWait::None;     // written under the RenderLock
  LineReadTarget readTarget;                 // what a Position or NextPage wait waits for
  bool indexPopupShown = false;              // render task: this wait's popup is up
  unsigned long indexBuildStartMs = 0;       // for the completion log
  virtual bool loadPageIndexCache() = 0;
  virtual void savePageIndexCache() const = 0;
  virtual void clearPageIndex();             // pageOffsets, totalPages = 0; MD: states, headings, headingScan.reset()
  virtual void onIndexComplete() {}          // MD: headingScan.finish(); assignHeadingPageNumbers();
  void prepareIndex(const LineReadTarget& target);  // loop task, RenderLock held
  IndexWait runIndexSlice();                 // RenderLock held; returns the wait it ended that needs the lock released
  void serviceIndexBuild();                  // loop task, no lock held
  void waitForIndex(IndexWait wait);         // loop task, no lock held: sets it under RenderLock(*this)
  bool renderIndexWait();                    // render(): true when the popup stands in for the page
  void jumpToPage(int page);                 // a starred page (P10)
  int shownPageCount() const;                // indexBuild ? indexBuild->estimatedTotal(pageOffsets.size()) : totalPages
  LineReadTarget currentReadTarget() const;  // Position: readTarget; else the offset of the page shown (0 if none)
  InputFirst::Press pressInFlight() const;   // down: CooperativeAbort::shouldAbortLongTask(); gestureOpen:
                                             // buttonEvents.isGestureInFlight(); turnWaiting: isUpdateSuperseded() (P5)
  bool skipLoopDelay() override;             // public
  bool preventAutoSleep() override;          // public
  ```

**The rules (`LineReaderActivity`):**

| Where | What it does |
|---|---|
| `onEnter()`, after the bookkeeping and before `requestUpdate()` | `{ RenderLock lock(*this); prepareIndex(loadProgressTarget()); }` |
| `prepareIndex(t)` | Reset the build, `clearPageIndex()`, wait `None`, the popup flag and `readTarget = t`; then `computeViewportLayout()`. Cache hit: `currentPage = max(0, resolveReadTarget(t, pageOffsets, size, true))`, `onIndexComplete()`, `onPageChanged()`, `LOG_INF` "index from cache: %d pages in %lu ms". Miss: `indexBuild.emplace(size)`, wait `Position`, `indexBuildStartMs = millis()`, `runIndexSlice()` (P8). |
| `runIndexSlice()` | Under `HalPowerManager::Lock`: `indexBuild->step(*this, BG_BUILD_BUDGET_MS)`. On `Complete`: `onIndexComplete()`, `savePageIndexCache()`, `LOG_INF` "index built: %d pages, %u slices, %lu ms", then reset the build. Then settle the wait; once the build is reset, the index counts as complete (`resolveReadTarget(..., fileSize, true)`). `Position`: when `resolveReadTarget` gives a page, set `currentPage`, wait `None`, clear the popup flag, `onPageChanged()`, `requestUpdate()`. `NextPage`: when `currentPage + 1 != readTarget.value`, the reader went elsewhere, so drop the wait silently; else, once the page is laid out or the build is complete, wait `None` and return `NextPage`. |
| `serviceIndexBuild()` | Return unless a build runs. Return unless `InputFirst::mayRunSlice(indexSliceWork(indexWait), pressInFlight())`. Return if `BuildDuringRefresh::sliceWaits({renderer.isRefreshPending(), HalCapabilities::decodesThroughRefresh(), false})` (P6). Take `RenderLock(RenderLock::Mode::Try)`, return unless it is owned, and `ended = runIndexSlice()`. After the lock scope, `NextPage` calls `goToNextPage()`. |
| `loop()` | Short Back and long Back keep their meanings. Every other button event `continue`s while `showsIndexPopup(indexWait)`, and so does the touch-menu gesture. Auto-rotation still applies. At the end: `if (prev) goToPreviousPage(); else if (next) goToNextPage(); else serviceIndexBuild();` |
| `goToNextPage()` | Behind the popup, return. With a next page laid out, turn as today. While building, `readTarget = LineReadTarget::atPage(currentPage + 1)` and `waitForIndex(NextPage)`. Else `launchFinishedBookFlow()`. |
| `goToPreviousPage()` | Behind the popup, return. Drop a `NextPage` wait, then turn as today. |
| `jumpToPage(p)` | A page already laid out, or the build complete: clamp, set it, `onPageChanged()`, `requestUpdate()`. Else, under the lock, `readTarget = atPage(p)` and wait `Position`; then `requestUpdate()`. |
| `renderIndexWait()` | If `!showsIndexPopup(indexWait)`, return false. Once per wait, inside `ReaderUtils::BookOpenRefreshHold`: `GUI.drawPopup(renderer, tr(STR_INDEXING), true, PopupShip::Blocking)` (P7). Return true. |
| `applyOrientation(o)` | In the lock scope that is already there (`LineReaderActivity.cpp:207-210`), replace `initialized = false` with `prepareIndex(currentReadTarget())`. Compute the target before anything is cleared. |
| `onExit()` | Before `pageOffsets.clear()`: `indexBuild.reset(); indexWait = IndexWait::None;`. Nothing is written. |
| `saveProgress()`, `screenshotInfo()` | The percent and the plugin events use `shownPageCount()`. |
| `preventAutoSleep()` | `indexBuild.has_value()`. |
| `skipLoopDelay()` | A build runs, `!RenderLock::peek()`, and `mayRunSlice(indexSliceWork(indexWait), pressInFlight())`. |

**Subclasses:**
- TXT and Markdown `onButtonAction` first return when `showsIndexPopup(indexWait)`, except for
  `BTN_EXIT_READER` and `BTN_CYCLE_ORIENTATION`. `BTN_PAGE_FORWARD`/`BTN_PAGE_BACK` call the base helpers (P15).
- The ±10 cases keep their clamp to `totalPages - 1`, the pages laid out.
- TXT's two starred-page result handlers (`TxtReaderActivity.cpp:110-119`, `688-695`) call
  `jumpToPage(starred.pageNumber)`.
- Markdown: while `indexBuild` is engaged, `onConfirmShortPress` returns false and `BTN_OPEN_TOC` does nothing (Task 7
  adds the wait). `clearPageIndex` and `onIndexComplete` are overridden as listed above.
- `LineReaderActivity.cpp:201-206`: rewrite the comment. The rebuild now starts in `applyOrientation`, and its first
  slice runs under this lock.

- [ ] **Step 1: Write the failing tests** (append to `LineIndexBuildTest.cpp`)

  ```cpp
  TEST(IndexWaitTest, OnlyAPositionWaitShowsThePopup) {
    EXPECT_FALSE(showsIndexPopup(IndexWait::None));
    EXPECT_FALSE(showsIndexPopup(IndexWait::NextPage));
    EXPECT_TRUE(showsIndexPopup(IndexWait::Position));
  }
  TEST(IndexWaitTest, AWaitingReaderKeepsTheSlicesGoingThroughAPress) {
    InputFirst::Press held;
    held.gestureOpen = true;
    EXPECT_FALSE(InputFirst::mayRunSlice(indexSliceWork(IndexWait::None), held));
    EXPECT_TRUE(InputFirst::mayRunSlice(indexSliceWork(IndexWait::NextPage), held));
    EXPECT_TRUE(InputFirst::mayRunSlice(indexSliceWork(IndexWait::Position), held));
    InputFirst::Press turn;
    turn.turnWaiting = true;
    EXPECT_FALSE(InputFirst::mayRunSlice(indexSliceWork(IndexWait::Position), turn));
  }
  TEST(LineIndexBuildTest, EstimateScalesThePagesLaidOutByTheBytes) {
    EXPECT_EQ(LineIndexBuild::estimateTotal(10, 11, 1000, 10000, false), 100);
    EXPECT_EQ(LineIndexBuild::estimateTotal(3, 4, 9000, 10000, false), 4);       // never below the pages known
    EXPECT_EQ(LineIndexBuild::estimateTotal(0, 1, 0, 10000, false), 1);          // nothing laid out yet
    EXPECT_EQ(LineIndexBuild::estimateTotal(2000, 2001, 1500000, 3000000, false), 4000);  // product > 2^32
    EXPECT_EQ(LineIndexBuild::estimateTotal(272, 272, 168000, 168000, true), 272);
  }
  ```

- [ ] **Step 2: Run them and see them fail.** `ctest --test-dir build/test -R "IndexWaitTest|LineIndexBuildTest"`.
  Expected: build error, `IndexWait` undeclared.

- [ ] **Step 3: Implement `IndexWait`, `showsIndexPopup`, `indexSliceWork` and the estimate.** Run the tests: 3 new
  tests pass.

- [ ] **Step 4: Move the build into the loop: the rules table, the subclass changes, the docs, and the removal of
  `indexesThroughPopup`.**

- [ ] **Step 5: Verify.** Build all host targets and run `ctest --test-dir build/test -R
  "LineIndex|IndexWait|MdHeading|LineReadTarget|IndexingPopupGate"`: every test passes. Firmware `-e default`:
  `SUCCESS`, and the float check passes. `grep -rn "initializeReader\|indexesThroughPopup" src test`: no match.

- [ ] **Step 6: Commit**

  ```bash
  git add src/activities/reader test/line_index test/indexing_popup_gate docs/background-rendering.md \
    docs/future_work/txt-pipeline.md
  git commit -m "feat(reader): build the txt and markdown index in slices on the loop task"
  ```

### Task 7: Markdown's ToC waits for the build behind the popup

**Files:**
- Modify: `src/activities/reader/LineIndexBuild.h` (`IndexWait::WholeIndex`)
- Modify: `src/activities/reader/LineReaderActivity.{h,cpp}`:
  - `virtual void onWholeIndexReady() {}`.
  - `runIndexSlice`: on `WholeIndex`, once the build is reset, set wait `None`, clear the popup flag and return
    `WholeIndex`.
  - `serviceIndexBuild`: `WholeIndex` calls `onWholeIndexReady()` after the lock is released.
  - `loop()`: a short Back with wait `WholeIndex` does `waitForIndex(IndexWait::None); requestUpdate(); return;`
    instead of leaving.
- Modify: `src/activities/reader/MdReaderActivity.{h,cpp}` (217-233, 1203-1216):
  - New private `void openToc()`, today's ToC launch.
  - `onConfirmShortPress()`: while building, `waitForIndex(IndexWait::WholeIndex)` and return true. Otherwise return
    false if `headings` is empty, else `openToc()`.
  - `BTN_OPEN_TOC` calls `onConfirmShortPress()`.
  - `onWholeIndexReady()`: if `headings` is empty, `requestUpdate()`; else `openToc()`.
- Test: `test/line_index/LineIndexBuildTest.cpp`

**Interfaces:**
- Consumes: Task 6's `waitForIndex`, `runIndexSlice`, `serviceIndexBuild`.
- Produces: `IndexWait::WholeIndex` (the popup shows; the work is `ChapterForPage`); `virtual void onWholeIndexReady()`.

- [ ] **Step 1: Write the failing test**

  ```cpp
  TEST(IndexWaitTest, TheTocWaitShowsThePopupAndKeepsTheSlicesGoing) {
    EXPECT_TRUE(showsIndexPopup(IndexWait::WholeIndex));
    InputFirst::Press held;
    held.gestureOpen = true;
    EXPECT_TRUE(InputFirst::mayRunSlice(indexSliceWork(IndexWait::WholeIndex), held));
  }
  ```

- [ ] **Step 2: Run it and see it fail.** `ctest --test-dir build/test -R IndexWaitTest`. Expected: build error,
  `WholeIndex` is not a member.

- [ ] **Step 3: Implement the enumerator and the wiring above.**

- [ ] **Step 4: Run it and see it pass.** Run the whole `LineIndexTest`. Firmware `-e default`: `SUCCESS`.

- [ ] **Step 5: Commit**

  ```bash
  git add src/activities/reader/LineIndexBuild.h src/activities/reader/LineReaderActivity.h \
    src/activities/reader/LineReaderActivity.cpp src/activities/reader/MdReaderActivity.h \
    src/activities/reader/MdReaderActivity.cpp test/line_index
  git commit -m "feat(md): open the toc once the index is complete when asked during a build"
  ```

### Task 8: `STATE` and `IDLE` see the line readers' index (P17)

No host test compiles the activities (P2). The firmware build and Task 9's device run check this task.

**Files:**
- Modify: `src/activities/reader/LineReaderActivity.{h,cpp}`:
  - `void appendDebugState(std::string& out) const override;` writes `book=<path>` and `page=<n>/<shownPageCount>`,
    with `~` appended while building (`page=3/412~`), through `SerialCommandGrammar::appendField`.
  - `#if SERIAL_TEST_API`: `bool hasPendingBackgroundWork() override { return indexBuild.has_value(); }`.
  - `#if CP_SCREEN_WORK_QUERY`: `bool hasPendingScreenWork() override { return indexWait != IndexWait::None; }`. The
    loop task is the only writer, so it reads without the lock.
- Modify: `docs/serial-test-api.md`: line 261 (the TXT and Markdown readers' `book` and `page`, with `~` while the
  index builds) and line 444 (`background` includes the TXT and Markdown index build)

- [ ] **Step 1: Implement.**
- [ ] **Step 2: Verify.** Firmware `-e default`: `SUCCESS`. `ctest --test-dir build/test -R SerialCommandGrammar`:
  every test passes.
- [ ] **Step 3: Commit**

  ```bash
  git add src/activities/reader/LineReaderActivity.h src/activities/reader/LineReaderActivity.cpp docs/serial-test-api.md
  git commit -m "test(reader): report the txt and markdown index to state and idle"
  ```

### Task 9: Full suite, builds, the X3 run, and the PR

**Files:** none in the repository, unless a step finds a defect. A defect gets its own fix commit and is reported.
Everything local stays in the scratchpad: test files, scripts, logs, screenshots, backups.

- [ ] **Step 1: The whole host suite.** `cmake --build build/test -j 8 -- -k 0`, then
  `ctest --test-dir build/test --output-on-failure -j 8` (default `TMPDIR`). Compare the failures with the known
  Windows-only list (`dev-tool-locations` memory). Re-run each other failure with `-j1` before believing it.
  Expected: no new failures, and all of `LineIndexTest` passes. Write down the totals.
- [ ] **Step 2: Format.** `bin/clang-format-fix -g` with clang-format 21, then `git status`. Commit any changes as
  `style(reader): format`.
- [ ] **Step 3: Firmware.** Build `gh_release` first and `default` last: in a fresh worktree a second env's build
  wipes the first's. Then check that `.pio/build/default/firmware.bin` exists. Record each `RAM:` and `Flash:` line.
  The PR quotes CI's `Build (X3/X4)` job against master's run at 85ce17ce1, never a local build against CI.
- [ ] **Step 4: Prepare the X3** (COM6, VID 303A:1001). Follow the rules in `docs/future_work/ble-c3-handover.md`,
  section "Device tests on the X3":
  - Make sure no other session holds the port or runs `pio`.
  - The otadata gate. Back up the card files it lists and the NVS.
  - Write `firmware.bin` (`default`) into app1 together with an app1 otadata record, in one esptool call.
  - Copy the build's `web-<hash>.bin` to the card root. Never delete `/web-*.bin`.
  - The first commands: `cmd:SET:koSyncOnBookClose=0` (a reader exit after 9+ turns pushes the position to the
    user's real sync server) and `cmd:GET:*` (save it, so it can be restored).
  - devctl: `PYTHONPATH=<scratchpad>/pydeps PYTHONUTF8=1 MSYS_NO_PATHCONV=1 python tools/devctl.py --port COM6 --log
    <scratchpad>/x3.log ...`.
- [ ] **Step 5: Test files.** Use the 24 KB and 168 KB synthetic TXT files of the `txt-index-timing-x3` memory. If
  they are gone, regenerate them with a seeded script: paragraphs of 250-750 characters. Also make a ~100 KB Markdown
  file with headings every ~25 lines, fences holding `#` lines, and pipe tables. `put:` each one under `/test/txt/`
  with a fresh name per run, so that each open is a first open. Books under `/test/` stay out of the recents and the
  statistics.
- [ ] **Step 6: Before flashing, if app1 runs a master build** (its boot log or version), get the baseline: the
  cached open of the 168 KB file, `cmd:ACT:READER:<path> idle:20000:SCREEN`, 3 times, recording the `IDLE` ms.
  Otherwise report that no baseline ran.
- [ ] **Step 7: The device checks.** Take a screenshot of each.
  1. First open, 168 KB: `cmd:ACT:READER:/test/txt/<a>.txt idle:20000:SCREEN state check:page=1/[0-9]+~`. `IDLE`
     arrives at about one page render, not 8 s. Right after it, during the build, `cmd:BTN:RIGHT idle:5000:SCREEN
     state check:activity=TxtReader check:page=2/.*~` (a turn, not the finished-book flow) and `cmd:BTN:LEFT`.
     `STATE` answers throughout (before, it was silent for the whole build).
  2. Leave during the build: a fresh copy, then `cmd:BTN:BACK idle:5000:SCREEN state`. The screen changes within a
     slice. Reopen: `page=1/..~` again (built anew, nothing saved).
  3. Finish: `idle:120000` (a full `IDLE` waits for the build). Then `state check:page=[0-9]+/[0-9]+$` (no `~`) and
     `expect:index built` in the log. Back out and reopen: no `~` right after `idle:20000:SCREEN`, and
     `expect:index from cache`. Run the cached open 3 times and compare its `IDLE` ms with the Step 6 baseline.
  4. A font change deep in the book, 24 KB file: about 30 × `cmd:BTN:RIGHT idle:5000:SCREEN`, a screenshot of the
     page, Back. Then `cmd:SET:txtFontSize=<one size up>` and reopen. `state` shows `popup=` until the page is laid
     out. Then the page that holds the saved offset appears: its first words match the earlier screenshot.
  5. Markdown, first open: page 1 at once. Confirm during the build: the popup (`state` `popup=`). Back: the page
     again, the reader still open. Confirm again: when the build ends, `state check:activity=MdReaderTocSelection`.
     Back. Reopen: the ToC lists the same headings, from the cache, at once.
  6. The sleep overlay: a `cover.bmp` beside a TXT book (any small BMP), `cmd:SET:sleepScreen=3` and
     `cmd:SET:sleepCoverOverlay=1`. Open the book, turn to page 5, `cmd:SLEEP:SCREEN`, screenshot. The overlay reads
     page 5 of the total that `STATE` showed (before Task 1 the total was garbage). End with `cmd:REBOOT`.
  7. If `GET:*` shows a button action that cycles the orientation: bind it, open a fresh copy, rotate during the
     build. The same text comes back in the new orientation (a popup is allowed until it is laid out). Otherwise
     report this check as not run.
- [ ] **Step 8: Restore.**
  - Set every setting back, then compare `settings.json`'s CRC with the backup.
  - Put back the card files and the NVS.
  - Write the saved otadata (the owner's slot), unless the user says to keep the test build.
  - Remove `/test/txt/`. Leave `/web-*.bin`.
  - In the report, say what ran on the X3 and what did not.
- [ ] **Step 9: The PR.**
  - `git fetch origin && git merge origin/master`. If master changed the Markdown `CACHE_VERSION`, move ours above
    it. Run Step 1 again on the merged tree.
  - `git push -u origin feat/txt-sliced-index`.
  - Open the PR against `master`, titled `feat(reader): build the txt and markdown index in slices`. The body, about
    2-4 KB:
    - what and why;
    - how it was verified: host totals, the X3 checks with their times;
    - the cost: CI's RAM and Flash lines;
    - open points: the Markdown sleep overlay shows no total (its magic is not read); the heap cost of `pageOffsets`
      is unchanged (a spec non-goal); `LineReaderActivity::onButtonAction` has no caller (both subclasses override
      it).
  - `gh pr checks` after the push.
