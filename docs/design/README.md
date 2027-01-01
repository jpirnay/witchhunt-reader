# Design records

These are design records for shipped features, cited from code comments by path (and, for the list scheme, the CJK fonts, `cjk-ttf-fonts.md`, and CJK typography, `cjk-typography.md`, by section number). They describe why the code is shaped as it is; the code is the authority on what it does now.
Open work lives in `docs/future_work/`.

Code in `lib/EpdFont/ttf/` cites `cjk-ttf-fonts.md` as "spec N.N"; older comments there cite the TTF engine spec,
`docs/superpowers/specs/2026-10-13-ttf-fonts-design.md`.

The CJK layout code in `lib/Epub/Epub/` (`CjkPunctuation`, `TypographyProfile`, `ParsedText`) and its tests
(`test/cjk_layout/`, `test/typography/`, `test/epub_pipeline/CjkRulesTest.cpp`) cite `cjk-typography.md` as
"spec 5.N" (punctuation widths, push-in, the CJK–Latin gap, the grid); its section 11 records what was built, from the
line breaking underneath to ruby and emphasis dots. Their ruby comments ("spec 7.N") and the rule
checker's "spec section 9.1" cite the earlier CJK layout spec, `docs/superpowers/specs/2026-10-16-cjk-layout-design.md`
on branch `docs/cjk-layout-design` (commit `7e1136008`). Section 11.8 of `cjk-typography.md` records line spacing;
`cjk-ttf-fonts.md` also records the page glyph arena of dense CJK pages (#500, section 14) and how the CJK work is
tested on a device (section 15).

`lib/Epub/Epub/BookFonts.cpp` cites `book-fonts-probe.md` for the Publisher Fonts probe: which spine heads it reads,
how it ranks a book's families by their text, which faces it copies, and the first-open times behind its budget.

`writing-modes.md` is the record of right-to-left and vertical text (writing modes steps 0-5): the steps and their PRs,
page progression, reading a Hebrew book, what vertical text does and its limits, UI text in Hebrew, Greek, Arabic, the
Indic scripts and Burmese, how build speed was won, and the analysis behind one shaper for Arabic and the Indic scripts.
The shaping itself is the reference page `docs/text-shaping.md`.

`flash-area.md` is the record of the raw flash area (`lib/hal/FlashArea.h`): what keeps caches in it and how each uses
it, the one `NorFlash` interface they go through, and its backends, the `spiffs` partition and an image in PSRAM kept as
a file on the card for a board without that partition.

`font-weight.md` is the record of the Font Weight setting: what a step adds to an outline font, which characters keep
their width, and what keeps the weights apart in the glyph store and the laid-out chapters.

`software-clock.md` is the record of the clock of a board without a clock chip, the X4: why it ran minutes a day fast
asleep, how it goes on over sleeps and restarts now, and the measurements behind it.

`c3-core-rebuild.md` is the record of the ESP32-C3 envs' Arduino core rebuild (`[firmware_tuned]`): the
options it compiles out and why, what it measured on the X3 (flash and heap), what it leaves out, and how to work
with it (the per-chip cache, regenerating the IRAM budget's linker script, the traps).

`reader-priority-scheme.md` is the record of the reader's priority scheme: the complete page first, then the page's own
pictures, then everything else, with input above all. Section 3 holds the rules R0-R8 (`InputFirst.h` cites R0,
`test/page_gray_during_build/BuildPageGrayTest.cpp` R2); section 4 what each panel controller reads from the host's
framebuffers and for how long (`BuildPageGray.h`, `IndexingPopupGate.h`). Sections 2, 5 and 7 hold the findings,
options and decisions behind #808-#823. `docs/background-rendering.md` describes the passes as they run.

`reader-bars.md` is the record of the reader bars (#747-#764): why they exist, their tabs and the Layout sheet on two of
them, what the Murphy's small screen changes, the book laid out live under the bars with the C3s' deferred font
change and its heap figures, and the profiling that cut the wait for a layout change.

`layout-preview.md` is the record of how a change on the Layout sheet shows: the page on screen laid out alone from its
place in the chapter's XHTML, the bars folded to the row pressed, the chapter laid out anew behind it, which of
its pages the one on screen then stands for, and where a page laid out alone differs from the chapter's own.

`stylesheet-scope.md` is the record of per-chapter stylesheet scope (#835, #843): the sheet table's order ranges and
import edges, the head scan, when every sheet still applies, what the scan does not see, and what stays book-wide.

`cache-cipher.md` is the record of D2, a protected book's cache enciphered at rest (`lib/CacheCipher`,
`lib/BookProtection/CacheAtRest`, the folder rule in `HalStorage`): why ChaCha20 as a keystream addressed by file
offset, the budgets and the X3 benchmark behind that choice, the one-sector header, the keys and nonces, how an older
cache is emptied, what stays plain by the owner's decision, and the chapter-build cost on the X3 and the Murphy. Code
cites it as "D2".

`integer-math.md` is the record of the firmware's move off floating point in six areas (#862-#868): why, the
fixed-point type each area chose (`ImageScale`, `TextScale`, `CssNumber`/`CssLength`, `ProgressPpb`, the clock's
drift model, `ByteSize`/`FixedDecimal`/`WeatherUnits`), the format bumps, what stays float, how
`scripts/float_inventory.py` measures and `scripts/check_no_float.py` guards it, and what no device has run.

`lto.md` is the record of link-time optimisation for every env (`custom_lto` in `platformio.ini`, `scripts/lto.py`,
`scripts/lto_link.py`): how the flags reach each source and the link, what it saved per env and in the C3's MMU
window, the device runs against master, and the traps: `--wrap` and the libraries kept out for it, IRAM, the float
check, renamed and inlined symbols, stack depth and `-fconserve-stack`, the map file.

`large-outlines.md` is the record of the outline stream (`lib/EpdFont/ttf/TtfOutlineStream.cpp`): how the TrueType
engine draws a glyph with more points than its scratch arrays hold without holding it, what that costs, and why it is not
the way for every glyph.

`stem-fitter.md` is the record of the stem fitter (`lib/EpdFont/ttf/TtfStemFit.cpp`), the TrueType engine's own grid
fit in place of FreeType's auto-hinter: why, the algorithm step by step (code cites it as "design 2.N"), where it sits
among synthetic bold and italic, how the glyph stores are keyed to it, the AA measurements behind its rules, its tests
against the reference in `tools/stem-fitter/`, and its cost on the C3.

[library-index.md](library-index.md) is the record of the Library screen and its background book index
(`lib/LibraryIndex`, `library.bin`): its four tabs (**Books**, **Recent**, **New**, **Authors**), storing paths rather
than row text so `BookRowResolver` and every view work unchanged, identity reconciliation across moves, write-then-rename
publishing, and why upstream CrossPoint's 128-byte-record index was not ported as is.

[list-input-harmonization.md](list-input-harmonization.md) is the record of the unified default button scheme for list
screens (issue #374, PRs #383–#387, #392): the normative rules R1–R9 (cited from code by rule number) for
`MenuListActivity`, `UiListActivity`, `TabbedUiListActivity`, and the OPDS screens — default button behavior that users
can amend individually under **Settings → Controls → Button Actions** — and moving list rendering onto FreeInkUI's
`list()`.

[reading-stats-slot-file.md](reading-stats-slot-file.md) is the record of the fixed-slot binary reading-stats store
(PR #353, `src/ReadingStatsSlotFile.h`, `src/ReadingStats.h`): the `/.crosspoint/reading-stats.bin` layout with two
alternating 6 KB meta copies and 101 1 KB book slots, copy-on-write atomic updates, stateless reads with no resident
history, one-time migration from `reading-stats.json`, and streamed JSON export.

[web-assets-on-sd.md](web-assets-on-sd.md) is the record of moving the web interface off flash onto the SD card
(`src/network/WebAssets.h`, `scripts/build_html.py`, `src/network/html/WebSetupPage.html`): the hash-pinned
`web-<hash>.bin` bundle, `DIGEST` vs. `PAGES_ID` and `WEB_API_VERSION`, automatic download or card/upload installation
from `/setup`, and gzipped serving from `/.crosspoint/web/`.

[x4-ram-ping-pong.md](x4-ram-ping-pong.md) is the record of the X4's SSD1677 keeping its own previous frame with RAM
ping-pong on (`FastBaseline::OldPlaneKept`): the camera test that showed the controller swaps its planes after every
fast refresh, how the SDK leaves RED to the controller and when it still loads it, why `fastRefreshNeedsHostFrame()`
answers false on such an X4 so the reader takes the X3's paths, what that buys in memory and refresh time, what still
needs the second framebuffer, and the risks and runs left open.

`lcp-loans.md` is the record of library loans (Readium LCP) through the Free-Ink LCP service: the flow from a catalog's
license link to an opened book, the reader's keys, what the service sees, what it costs and what it does not do.
