#define DEBUG_MEMORY_CONSUMPTION 1
#define DEBUG_BACKGROUND_WORK 1
#define DEBUG_BACKGROUND_OVERLAY 0

#ifndef DEBUG_MEMORY_CONSUMPTION
#define DEBUG_MEMORY_CONSUMPTION 0
#endif

// When 1, draws a small overlay in the status bar showing background-work progress:
//   A<.|x>  next-page pre-render: '.' running/scheduled, 'x' ready
//   B<nn%>  next-section background build percent (omitted when inactive)
// and dumps A/B run+complete counters to serial every ~5s. Diagnostic aid for the
// Background A/B work; compiled out (zero cost) when 0.
#ifndef DEBUG_BACKGROUND_WORK
#define DEBUG_BACKGROUND_WORK 0
#endif

#include "EpubReaderActivity.h"

#include <CooperativeAbort.h>
#include <Epub/BodySize.h>
#include <Epub/FlowContext.h>
#include <Epub/FootnotePreviews.h>
#include <Epub/FootnoteShape.h>
#include <Epub/Page.h>
#include <Epub/SpineSizeLookup.h>
#include <Epub/TurnedFrame.h>
#include <Epub/TypographyProfile.h>
#include <Epub/blocks/ImageBlock.h>
#include <Epub/blocks/TextBlock.h>
#include <Epub/hyphenation/Hyphenator.h>
#include <FontCacheManager.h>
#include <FontDecompressor.h>
#include <FrameRegion.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <GlyphProvider.h>
#include <HalCapabilities.h>
#include <HalClock.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <RecordFile.h>
#include <ScratchLend.h>
#include <SdCardFont.h>
#include <Utf8.h>
#include <esp_heap_caps.h>
#include <esp_system.h>

#include <algorithm>
#include <climits>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

#include "BookEnd.h"
#include "BookPackOffer.h"
#include "BookRelocation.h"
#include "BookSearchActivity.h"
#include "BuildDuringRefresh.h"
#include "BuildSliceBudget.h"
#include "CarriedSpineNav.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "DarkMode.h"
#include "DictionaryWordSelectActivity.h"
#include "DisplayedPage.h"
#include "EpubReaderChapterSelectionActivity.h"
#include "EpubReaderFootnotesActivity.h"
#include "EpubReaderPercentSelectionActivity.h"
#include "EpubReaderPrintedPageInputActivity.h"
#include "FinishedBookActivity.h"
#include "FootnoteSheet.h"
#include "GlobalBookmarkIndex.h"
#include "HyphenationPacks.h"
#include "ImageOnlyPage.h"
#include "InPlaceBuildGate.h"
#include "KOReaderCredentialStore.h"
#include "KOReaderDocumentId.h"
#include "LastPushFile.h"
#include "LayoutPreview.h"
#include "LayoutPreviewPages.h"
#include "MappedInputManager.h"
#include "NetworkTestPort.h"
#include "PageComplete.h"
#include "PageLinkBoxes.h"
#include "PreRenderGate.h"
#include "QrDisplayActivity.h"
#include "QuickOverridesActivity.h"
#include "ReaderActivity.h"
#include "ReaderBarsController.h"
#include "ReaderBuildSlice.h"
#include "ReaderGrayCanvas.h"
#include "ReaderImageMode.h"
#include "ReaderLayoutControls.h"
#include "ReaderUtils.h"
#include "ReadingProfileChoice.h"
#include "ReadingProfiles.h"
#include "ReadingSessionTracker.h"
#include "ReadingStats.h"
#include "RecentBooksStore.h"
#include "SdCardFontGlobals.h"
#include "SdCardFontSystem.h"
#include "SerialTestApi.h"
#include "SilentRestart.h"
#include "StarAnchoring.h"
#include "StarredPagesActivity.h"
#include "SyncKey.h"
#include "TxtStateMigration.h"
#include "WordOutline.h"
#include "activities/home/BookInfoActivity.h"
#include "activities/settings/ClearCacheActivity.h"
#include "activities/settings/DictionarySelectionActivity.h"
#include "activities/settings/ReadingStatsBookDetailActivity.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/BookProgressPresentation.h"
#include "components/TapZones.h"
#include "components/UITheme.h"
#include "components/themes/ButtonHintStrip.h"
#include "components/themes/PanelMetrics.h"
#include "fontIds.h"
#include "util/PluginReaderEvents.h"
#include "util/ScreenshotUtil.h"
#include "util/SerialCommandGrammar.h"
#include "util/ToggleNotice.h"
#include "util/WakeTrace.h"

// Defined further down (near the other font helpers); declared here because
// buildRenderParams() above it needs the ladder.
static FontSizeLadder buildReaderFontSizeLadder(int bodyFontId);
static void buildBackupFonts(BackupFontSet& backups, int bodyFontId, uint8_t pointSize);
static void buildBookFontFamilies(BlockFontFamilies& families, const std::string& cachePath, int bodyFontId,
                                  uint8_t pointSize);

using Field = BookReaderOverrides::Field;

namespace {
TextSpacing textSpacingOf(const BookReaderSettings& settings) {
  return TextSpacing::ofSteps(static_cast<uint8_t>(settings.value(Field::WordSpacing)),
                              static_cast<uint8_t>(settings.value(Field::CharacterSpacing)));
}

// pagesPerRefresh now comes from SETTINGS.getRefreshFrequency()

// Whether the status bar shows the chapter page count, as text or as a chapter progress bar.
bool chapterCounterShown() {
  return SETTINGS.statusBarChapterPageCount ||
         SETTINGS.statusBarUpperProgressBar == CrossPointSettings::STATUS_BAR_PROGRESS_BAR::CHAPTER_PROGRESS ||
         SETTINGS.statusBarLowerProgressBar == CrossPointSettings::STATUS_BAR_PROGRESS_BAR::CHAPTER_PROGRESS;
}

// Human-readable effective refresh mode for the page-summary diagnostic log.
const char* refreshModeName(HalDisplay::RefreshMode mode) {
  switch (mode) {
    case HalDisplay::FULL_REFRESH:
      return "full";
    case HalDisplay::HALF_REFRESH:
      return "half";
    case HalDisplay::FAST_REFRESH:
      return "fast";
    default:
      return "?";
  }
}

// Parse a printed-page label as a non-negative integer. Returns nullopt for empty strings,
// strings with non-digit characters (e.g. roman "iv"), and overflow. Used both to gate the
// "go to printed page" menu item and to compute min/max for the numeric input.
std::optional<int> parsePrintedPageLabel(const std::string& label) {
  if (label.empty()) return std::nullopt;
  int value = 0;
  for (char c : label) {
    if (c < '0' || c > '9') return std::nullopt;
    value = value * 10 + (c - '0');
    if (value > 999999) return std::nullopt;  // sanity
  }
  return value;
}
// Pre-render of the next page within the current chapter only runs when heap is healthy: PreRenderGate has the
// floor, from the costs the passes measure (preRenderCostMax_).

// A page arena at least this large is freed once its page is on the panel (releasePageGlyphArena).
// An SD font's arena holds the page's distinct glyph bitmaps, copied from the card: 3-10 KB on a
// Latin page, which stays, but 25-31 KB on a dense CJK page (X3, NotoSansCJK 14pt), which otherwise
// stays for as long as the page is read and keeps the heap under the pre-render floor above. Every
// prewarm scope clears the cache before it prewarms (FontCacheManager), so a render, pre-render or
// redraw reads its glyphs from the card either way: the release adds no card reads to those.
constexpr size_t PAGE_ARENA_RELEASE_MIN_BYTES = 12 * 1024;

// A pre-render after a release does not replace a resident arena (the measured floor assumes it
// does, "net ~neutral"): it allocates the next page's whole arena on top. Measured on X3: a
// pre-render costs ~18 KB plus that arena (Hong Lou Meng 44-47 KB, Soseki 30 KB, with 29 KB and
// 12.6 KB arenas). The floor then has to leave the 16 KB trough the comment above keeps.
constexpr uint32_t PRE_RENDER_BASE_COST_BYTES = 18 * 1024;
constexpr uint32_t PRE_RENDER_TROUGH_BYTES = 16 * 1024;

// Background B (next-section pre-build) builds ONLY inside the borrowed secondary framebuffer.
// It used to carry a second, heap-backed admission path (BG_BUILD_PARSE_MIN_FREE / EXTRACT_BASE /
// MIN_CONTIG and a 72 KB CSS floor, derived from a 40 KB resolver floor no build has used since
// every build went lean) for the case where there is no buffer to lend. The HEAP_GATE trace never
// saw those gates admit on any spine of any book on either device -- ~57 KB free / ~25 KB contig
// is the reading steady state and the floors started at 63 KB / 41 KB -- so the path was dead
// code that cost a central-directory scan per target spine. Deleted (memory audit 2026-09, R3):
// with no buffer to lend, B waits; Background-C builds the section on navigation.
//
// Floors for the BORROWED-buffer B build (beginBackgroundBorrow). The gates above size a build
// that allocates from the heap; a borrowed build does not — its parse working set, inflate ring
// and CSS index all bump-allocate inside the lent ~48 KB region (see Section::runBuildParse's
// sharedZipScope and runBuildSetup's setIndexArena/setLeanResolve). What still comes from the
// heap is the small fixed setup (parser object, file handles, std::string paths) plus whatever
// the CSS resolver needs above the LEAN floor it drops to in arena mode. These floors cover that
// remainder with reserve, and are reachable from the ~57 KB reading steady state.
//
// Re-derived 2026-09-26 from device measurements (memory audit 2026-09, section 8; X3 runs 18-20):
//  - the reading state is no longer ~57 KB: the free heap B sees after a page's deferred AA pass
//    has a median of ~37 KB, a 25th percentile of 34-36 KB and a floor of ~32.5 KB. 40 KB was out
//    of reach on the X3, so B never ran at all (run 18: waited in WaitHeap for a whole chapter);
//  - a borrowed build's heap cost, from its start to its lowest per-page reading, is 22.6 KB on
//    the heaviest chapter measured (Chapter 3 of Strange Pictures, 27 images) and 16.2 KB on a
//    text chapter. Since the image-header probe went into the arena (5ce8564ee) nothing larger
//    than that happens between two readings;
//  - the parser aborts below MIN_FREE_HEAP_FOR_TEXT_LAYOUT_HARD (9 KB), and B discards an aborted
//    build (three in a row switch B off for the book).
// 35 KB keeps the worst chapter's low at ~12.4 KB, 3 KB clear of the abort, and is met in most
// quiet moments. A render never overlaps B's heap: it takes the buffer back and the live build
// is discarded first (recoverSecondaryBufferIfNeeded).
//
// Now 14 KB (2026-10-01): a floor that predicts a whole build's cost will always be a guess, and a
// cautious one keeps B from running at all -- on the X3 it read 31-36 KB and stayed in WaitHeap for
// every chapter of a book. A build already protects itself while it runs, as the foreground build
// does at whatever heap the reader has: the parser stops below MIN_FREE_HEAP_FOR_TEXT_LAYOUT_HARD
// (9 KB) and leaves a truncated section, CSS lookups degrade instead of failing, an image header
// that does not fit is refused -- and B discards every such result, skips that chapter and pauses
// until the next one (backgroundPausedForChapter_). So the floor only has to get a build STARTED
// before those checks take over: 9 KB of cushion, the ~2 KB a build's setup takes (X3, Venus in
// Copper: start 49 276 -> setup done ~47 490, extraction another ~0.2 KB) and ~3 KB of margin.
// What a build really cost is logged when it hands the buffer back (endBackgroundBorrow).
#ifndef BG_BUILD_BORROW_MIN_FREE_HEAP_BYTES
#define BG_BUILD_BORROW_MIN_FREE_HEAP_BYTES (14 * 1024)
#endif
#ifndef BG_BUILD_BORROW_MIN_CONTIG_HEAP_BYTES
#define BG_BUILD_BORROW_MIN_CONTIG_HEAP_BYTES (12 * 1024)
#endif
// The allocator reports its largest free block a few bytes under the round number (the block
// header), so a contig floor sitting exactly on a power of two is refused by a heap that has the
// memory -- the parser file documents the same 12-bytes-short refusals. Every contig floor in
// this file whose refusal changes the build path subtracts it.
constexpr uint32_t LARGEST_FREE_BLOCK_SLACK = 16;
// Added to the free-heap floor (either path) for a target that still owes the inline-footnote
// resolve. That pass holds a SAX parser (~9 KB), a 1 KB stream chunk and the store's index on the
// HEAP for as long as it runs — and because it runs in slices, that is across every page render
// in between, not for one transient moment. (Its one big allocation, the inflate ring for an
// un-banked note document, comes out of the build's arena instead; see DocStream::open.)
// Deliberately smaller than the ~14 KB the pass wants: the floors above already carry reserve,
// and the reading steady state is ~51 KB free (device trace, issue #211), so a bigger number
// would push the gate out of reach and re-lose the look-ahead it exists to protect. A resolve
// that still cannot fit fails cleanly — the build is discarded and the foreground rebuilds the
// spine released, where it has ~52 KB more to work with.
//
// Zero since 5ce8564ee (memory audit 2026-09, section 8): the pass's SAX state (9 832 B) now comes
// from the build's arena, which holds ~4 KB while the pass runs, and what stays on the heap (a
// 1 KB chunk, the archive reader, the target list) is taken while the build holds only its setup
// heap -- well under the layout peak the free floor above is derived from. Kept as a knob.
#ifndef BG_BUILD_RESOLVE_EXTRA_HEAP_BYTES
#define BG_BUILD_RESOLVE_EXTRA_HEAP_BYTES 0
#endif

// Quiet period after the last page reached the screen before B may take the buffer. B's borrow
// costs a page's AA if the reader turns during it, and a preempted slice is wasted work — so
// only start once the reader has settled. Below this the reader is flipping (skimming, or
// holding the button), which is when B should stay out of the way.
//
// 4000 -> 1500 (2026-08-11), because the two things that made 4000 conservative are both gone:
//   - a preempted attempt used to throw away its inflated XHTML, so a retry re-paid the whole
//     extraction. It now keeps it (Section::abortSectionBuild keys on extractDone), which is
//     what makes attempt 2 cheap.
//   - B used to start with a button edge already queued and hand the buffer straight back. It
//     now consults CooperativeAbort before taking it.
//
// Sized against what B actually needs rather than what feels safe. Measured X3, alice spine 1
// (16340 bytes, 17 pages): attempt 1 is 1652 ms total, attempt 2 skips the extract and is
// setup 123 + parse 818 = ~950 ms. 1500 clears that with margin. The old 4000 asked for ~4x
// the stillness B needs to finish, which during genuine reading (20-60 s per page) it got
// trivially, but while skimming — when chapters are crossed fastest and lookahead matters most
// — it never got at all: observed turn intervals were 1.2-5.6 s.
//
// The signal that this is wrong is `preempt=` in the BG work line. It was 0 for a whole session
// after the two fixes above; if it starts climbing toward BG_BUILD_MAX_PREEMPTIONS, B is losing
// races again and this is the number to raise.
#ifndef BG_BUILD_BORROW_QUIET_MS
#define BG_BUILD_BORROW_QUIET_MS 1500UL
#endif

// Build-through: on the last pages of a chapter, B's build of the NEXT chapter keeps the borrowed
// buffer across page turns instead of being discarded by each one, and it starts without waiting
// for BG_BUILD_BORROW_QUIET_MS. A reader moving fast enough never leaves a quiet window -- X3,
// 2026-10-01: turns 1-2 s apart through a 26-page chapter, B waited 10 s without starting and the
// next chapter opened on "Indexing". A text chapter builds in 0.4-1 s of slices, which fits into
// the waveforms of the few turns left.
//
// The window is the page with BG_BUILD_THROUGH_PAGES pages after it and every page after that,
// so the last four (nearChapterEndForBuildThrough). Build-through happens only when the next chapter
// is not laid out yet once the reader is in it. B lays it out as soon as fewer than
// BG_BUILD_LOOKAHEAD_PAGES of runway are left and a page has stayed up for the quiet period, so at
// a steady pace it is cached long before, and the last pages draw like any other. It is not when:
//   - the reader lands in the window: opens the book, follows a link or a contents entry, or
//     jumps there, or the chapter has four pages or fewer;
//   - B lost the next chapter to page turns earlier in the chapter (BG_BUILD_MAX_PREEMPTIONS) and
//     retries it here;
//   - B was held back: the image lane had pictures to decode first (LaneBeforeBuild), or the last
//     build ran short of memory and B pauses until the next chapter.
//
// The price is paid on those pages only, and only while the build runs: a page turned to then
// draws in BW with the normal refresh, without anti-aliasing or a pre-render of the page after
// (X4, 2026-11-17: text chapters of 31 and 54 pages built in 1.3 and 2.1 s). At that pace the AA
// was already being lost ("AA replay skipped: page preempted by navigation"). The page still on
// screen when the buffer comes back gets its gray then (serviceBuildThroughGray); before, it
// stayed BW until the next turn. If the reader reaches the next chapter first, Background-C
// adopts the live build (see buildSection).
//
// The X3's controller keeps the displayed frame as the diff baseline, so its FAST refresh needs no
// host-side copy of the previous frame. The X4 diffs against RED: B's borrow seeds it from the
// secondary buffer while that still holds the frame on screen (beginBackgroundBorrow), and the
// build-through keeps its pages FAST on it (beginBuildThrough, single-buffer fast differential).
// Where an image decode has lent the buffer since the page went out, B waits for the next page.
// X4, 2026-11-16, a page every 2.5 s through The Odyssey: B lost every attempt at the next chapter
// to page turns, and every crossing laid it out in the foreground (page 1.2 s, settled 3.7 s).
// Not where B lends a PSRAM arena (BuildThroughGate).
#ifndef BG_BUILD_THROUGH_PAGES
#define BG_BUILD_THROUGH_PAGES 3
#endif
// Every page a decode can meet the build on gets its yield (see kMaxYields).
static_assert(LaneBeforeBuild::kMaxYields >= BG_BUILD_THROUGH_PAGES + 1,
              "B must be able to yield to the pictures on every page it builds through");

// The image lane's settle after a page turn, a draw or a preempted decode (see
// stepImageWarmLocked). Short on purpose: the lane also waits for any gesture in flight and for
// the deferred AA pass, which are the real hazards; this only keeps a fast flipper from being
// handed a decode to abort on every page.
#ifndef IMAGE_LANE_SETTLE_MS
#define IMAGE_LANE_SETTLE_MS 300UL
#endif
// See backgroundPreemptCount_: give up on a target after this many preempted attempts. Two is
// deliberate — attempt 1 banks the inflated XHTML in the book-keyed HTML cache (kept on abort,
// see Section::abortSectionBuild), so attempt 2 skips inflation and is the one that gets a fair
// shot at the parse. A third would just repeat attempt 2's losing race.
#ifndef BG_BUILD_MAX_PREEMPTIONS
#define BG_BUILD_MAX_PREEMPTIONS 2
#endif
// How long the B/W page stays up before inline AA commits, for a press to arrive that takes the pass
// away: AaSettle.h. Polled at this interval.
constexpr uint32_t AA_SETTLE_POLL_MS = 5;

// Background-B keeps a page-budgeted window of layout ready ahead of the reading position rather
// than a fixed number of sections: it pre-builds whole subsequent spines until roughly this many
// pages of runway exist (counting the current section's unread tail plus the subsequent sections
// built so far), then idles until the reader advances and the window re-anchors. A page budget
// spans spine boundaries naturally — front matter of many tiny one-page spines gets several built,
// while one big chapter already covers the budget on its own. Bounds continuous CPU/SD cost on a
// battery e-reader (vs. indexing the whole book up front).
//
// Adapted from crosspoint-reader's BUILD_WINDOW_AHEAD (PR #2452 by GitHub user itsthisjustin,
// "Lazy incremental EPUB section indexing"); here the window is a page budget that spans spines
// rather than a per-section count.
#ifndef BG_BUILD_LOOKAHEAD_PAGES
#define BG_BUILD_LOOKAHEAD_PAGES 50
#endif

// The in-place build floors (IN_PLACE_BUILD_*) live in InPlaceBuildGate.h with the rule that applies them.
// Proactive low-heap guard for a resident (AA-buffer-kept) Background-C build. The in-place start
// floors can't bound the parse's transient working set, which can ride free heap well down on a
// big chapter (a 123 KB CSS section was observed dipping to ~24 KB). If the between-slice baseline
// falls below these, abandon the resident build and rebuild on the released path (frees the
// ~48 KB buffer) before an allocation fails. Pinned below typical mid-build baselines so a build
// that is coping is not aborted, but above the ~13-15 KB zone where heap-pressure faults appear.
#ifndef RESIDENT_BUILD_ABORT_FREE_HEAP_BYTES
#define RESIDENT_BUILD_ABORT_FREE_HEAP_BYTES (30 * 1024)
#endif
#ifndef RESIDENT_BUILD_ABORT_CONTIG_HEAP_BYTES
#define RESIDENT_BUILD_ABORT_CONTIG_HEAP_BYTES (16 * 1024)
#endif

// The link Back stack's file in the book's cache directory, beside progress.bin (EpubLinkBackStack).
constexpr const char* LINK_STACK_FILE = "/linkstack.bin";

// --- Heap-gate instrumentation (temporary; heap/gate-rederivation branch) --------------------
// The reader path has ~8 free/contig floors (PRE_RENDER_, BG_BUILD_*, IN_PLACE_BUILD_*,
// RESIDENT_BUILD_ABORT_*) that predate the build arena. Several of them REJECT SILENTLY, so a
// device trace cannot show which floor sent a build down the released path — and the released
// path is where the X3 fragmented-heap restart happens. Device-measured example (X4):
//
//   heapAllowsInPlaceBuild=0 css=1 ring=15799 free=71544(floor=83383) contig=59380(floor=32768)
//
// contig passes with 26 KB to spare; `free` fails against a floor that is UNREACHABLE (post-font
// free peaks at ~97 KB and is ~71 KB by reader time), because the floor added ringBytes on top of
// a base already sized for the working set. Meanwhile the arena serves every build with
// failedAlloc=0 at ~30 KB high-water. One line per gate, so one trace shows every decision and
// the arithmetic behind it.
//
// RESOLVED for that gate (2026-08-15): heapAllowsInPlaceBuild now takes max(parse, extract+ring)
// instead of parse+ring — see the derivation there, and the X4 trace that measured it.
//
// The two Background-B heap-backed gates (bgB_waitheap, bgB_cssResident) that the same trace
// showed never admitting on any spine were deleted in the 2026-09 memory audit (R3); B now builds
// only in the borrowed buffer. See the note above the BG_BUILD_BORROW_* floors.
//
// HEAP_GATE_TRACE=0 compiles it out. Default OFF (2026-08-11). It did its job twice over — the
// unreachable in-place floor above and B's contig-floor miss were both found with it — so it
// stays available rather than being deleted: build with -DHEAP_GATE_TRACE=1 when tuning a floor.
// At ~1 Hz per waiting gate it is far too loud to leave on.
#ifndef HEAP_GATE_TRACE
#define HEAP_GATE_TRACE 0
#endif

#if HEAP_GATE_TRACE
// `floor` of 0 means "not a numeric floor" (e.g. a delegated predicate); printed as `-`.
void logHeapGate(const char* gate, const bool passed, const uint32_t freeHeap, const uint32_t freeFloor,
                 const uint32_t contigHeap, const uint32_t contigFloor) {
  LOG_INF("HEAP", "gate=%-22s %s free=%lu(floor=%lu) contig=%lu(floor=%lu)", gate, passed ? "PASS" : "REJECT",
          static_cast<unsigned long>(freeHeap), static_cast<unsigned long>(freeFloor),
          static_cast<unsigned long>(contigHeap), static_cast<unsigned long>(contigFloor));
}
#define HEAP_GATE(gate, passed, f, ff, c, cf) logHeapGate((gate), (passed), (f), (ff), (c), (cf))
#else
#define HEAP_GATE(gate, passed, f, ff, c, cf) ((void)0)
#endif

#ifdef ENABLE_BOOT_HEAP_DIAGNOSTICS
// Temporary corruption tripwire: walks the entire heap and names the checkpoint that
// sees damage. DANGEROUS on this platform: the ESP32-C3 startup-stack heap region
// ([SOC_ROM_STACK_START - SOC_ROM_STACK_SIZE, SOC_ROM_STACK_START)) carries trampled
// TLSF metadata from boot, and tlsf_check chasing its garbage pointers crashes the
// walker (observed: Load access fault inside block_is_free on X4, decoded via
// addr2line). Only enable for dedicated diagnostics sessions, never in normal builds —
// gated on the same flag as the BootHeapProbe static-init probes.
void checkHeapIntegrity(const char* checkpoint) {
  static bool corruptSeen = false;
  if (heap_caps_check_integrity_all(true)) {
    return;
  }
  LOG_ERR("ERS", "HEAP CORRUPT at checkpoint: %s%s", checkpoint, corruptSeen ? " (repeat)" : " <-- FIRST");
  corruptSeen = true;
}
#else
inline void checkHeapIntegrity(const char*) {}
#endif

// Pin forensics for a failed secondary-framebuffer realloc: which USED blocks split the big free
// spans. heap_caps_dump() cannot be used for this -- it prints every block (hundreds of lines)
// while holding the heap lock with interrupts masked, and on X3 2026-09-25 that tripped the
// 300 ms Interrupt WDT mid-dump (Guru Meditation, reboot). The walker callback runs under the same
// lock, so it only copies into a fixed static table; the printing happens after the walk returns.
//
// Recorded: every free span >= PIN_SPAN_MIN, and every used block bordering one (the candidate
// pins), with its first words. With CONFIG_HEAP_POISONING_LIGHT the block starts with the poison
// head {0xABBA1234, requested size}; the words after it are the payload -- a vtable pointer
// (0x3cxxxxxx rodata: `nm -n firmware.elf` finds the "vtable for X" at or below it) or text
// identifies the owner. A payload of two heap pointers is usually an unwritten block's stale
// TLSF free-list links.
struct HeapPinEntry {
  uintptr_t addr;
  uint32_t size;
  bool used;
  uint32_t words[4];
};
struct HeapPinWalk {
  static constexpr size_t MAX_ENTRIES = 24;
  static constexpr size_t PIN_SPAN_MIN = 1024;
  HeapPinEntry entries[MAX_ENTRIES];
  size_t count = 0;
  size_t dropped = 0;
  HeapPinEntry prev{};  // previous block of the current heap
  bool prevValid = false;
  bool prevRecorded = false;
  intptr_t heapStart = 0;

  void record(const HeapPinEntry& e) {
    if (count < MAX_ENTRIES) {
      entries[count++] = e;
    } else {
      ++dropped;
    }
  }
};

HeapPinEntry makePinEntry(const walker_block_info_t& block) {
  HeapPinEntry e{reinterpret_cast<uintptr_t>(block.ptr), static_cast<uint32_t>(block.size), block.used, {}};
  if (block.used && block.size >= sizeof(e.words)) memcpy(e.words, block.ptr, sizeof(e.words));
  return e;
}

bool heapPinWalker(walker_heap_into_t heap, walker_block_info_t block, void* user) {
  auto& w = *static_cast<HeapPinWalk*>(user);
  if (heap.start != w.heapStart) {  // new heap: adjacency does not cross heap boundaries
    w.heapStart = heap.start;
    w.prevValid = false;
  }
  const HeapPinEntry cur = makePinEntry(block);
  const bool curBigFree = !cur.used && cur.size >= HeapPinWalk::PIN_SPAN_MIN;
  const bool prevBigFree = w.prevValid && !w.prev.used && w.prev.size >= HeapPinWalk::PIN_SPAN_MIN;
  bool curRecorded = false;
  if (curBigFree) {
    if (w.prevValid && w.prev.used && !w.prevRecorded) w.record(w.prev);  // used block before the span
    w.record(cur);
    curRecorded = true;
  } else if (cur.used && prevBigFree) {
    w.record(cur);  // used block after the span
    curRecorded = true;
  }
  w.prev = cur;
  w.prevValid = true;
  w.prevRecorded = curRecorded;
  return true;
}

void logHeapPinForensics() {
  // ~700 B: too big for the render-task stack, and not worth permanent BSS for a once-per-boot
  // diagnostic. Allocated before the walk and freed after, so it cannot be a pin it reports.
  auto walkOwner = makeUniqueNoThrow<HeapPinWalk>();
  if (!walkOwner) {
    LOG_ERR("ERS", "  (no heap for the pin walk)");
    return;
  }
  HeapPinWalk& walk = *walkOwner;
  heap_caps_walk(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT, heapPinWalker, &walk);
  for (size_t i = 0; i < walk.count; ++i) {
    const HeapPinEntry& e = walk.entries[i];
    if (e.used) {
      LOG_ERR("ERS", "  pin  0x%08x size=%5lu words=%08lx %08lx %08lx %08lx", static_cast<unsigned>(e.addr),
              static_cast<unsigned long>(e.size), static_cast<unsigned long>(e.words[0]),
              static_cast<unsigned long>(e.words[1]), static_cast<unsigned long>(e.words[2]),
              static_cast<unsigned long>(e.words[3]));
    } else {
      LOG_ERR("ERS", "  free 0x%08x size=%5lu", static_cast<unsigned>(e.addr), static_cast<unsigned long>(e.size));
    }
  }
  if (walk.dropped != 0) LOG_ERR("ERS", "  (+%u entries not recorded)", static_cast<unsigned>(walk.dropped));
}

#if DEBUG_MEMORY_CONSUMPTION
// The `Min Free` in the periodic [MEM] line is esp_get_minimum_free_heap_size() — a boot-wide
// watermark with no timestamp, so it tells you the session dipped to N and nothing about where.
// X3 2026-08-11 reported 7772 (against 23960 the run before, and a documented fault zone of
// ~13-15 KB) while the lowest value any probe actually logged was 23028, so the dip is happening
// between the points that sample.
//
// A watermark only ever falls, so noticing the fall is enough: sample it wherever we already
// sample the heap and report only when it MOVED, naming the interval it moved in. The label is
// the stage the drop was DETECTED at, i.e. the dip happened somewhere between the previous
// snapshot and this one — that is the bracket, not a point measurement.
uint32_t g_lastHeapWatermark = 0;

// The watermark of the pool that can actually run out on THIS board.
//
// esp_get_minimum_free_heap_size() sums every heap the allocator owns. On the
// C3 that is the one pool the whole hunt above was about, so it is exactly
// right. On a PSRAM board it also sums in 8 MB of SPI RAM, and the number stops
// meaning anything: the X4 Pro reported drops of 152, 296 and 656 bytes against
// an 8.4 MB total -- noise at ERROR level, several lines per page turn, in a
// diagnostic whose entire job is to make a real dip stand out.
//
// Internal RAM is the pool under pressure there (DMA buffers, task stacks, and
// everything under the 4 KB CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL threshold), and
// it is what the periodic [MEM] line already reports as `internal=`. So watch
// that instead. On a board without PSRAM the two are the same pool and the C3
// behaviour is unchanged -- which is the point: this narrows the question to the
// scarce resource rather than muting the alarm.
uint32_t scarceHeapWatermark() {
#if defined(BOARD_HAS_PSRAM) && BOARD_HAS_PSRAM
  return heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
#else
  return esp_get_minimum_free_heap_size();
#endif
}

void noteHeapWatermark(const char* stage) {
  const uint32_t mark = scarceHeapWatermark();
  if (g_lastHeapWatermark == 0) {
    g_lastHeapWatermark = mark;  // first call: establish the baseline, nothing to report yet
    return;
  }
  if (mark >= g_lastHeapWatermark) return;
  LOG_ERR("MEM", "Watermark DROP %lu -> %lu (-%lu) in the interval ending at [%s]",
          static_cast<unsigned long>(g_lastHeapWatermark), static_cast<unsigned long>(mark),
          static_cast<unsigned long>(g_lastHeapWatermark - mark), stage);
  g_lastHeapWatermark = mark;
}

void logReaderMemSnapshot(const char* stage) {
  noteHeapWatermark(stage);
#if LOG_LEVEL >= 2
  // Only where the LOG_DBG below is compiled in. Both calls walk the heap's block lists, a fragmented heap's worth of
  // blocks each time, at five points of every page render; a release build (LOG_LEVEL 1) used to run them all and
  // throw the result away. The watermark check above is a single read and stays in every build: its LOG_ERR is what a
  // user's log shows of a dip.
  const uint32_t freeHeap = esp_get_free_heap_size();
  const uint32_t contigHeap = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  // free+contig alone cannot tell "something is retaining bytes" from "the same bytes have
  // fragmented": both show up as contig falling. The block counts separate them --
  //   allocated rising, free bytes falling  -> a session-lifetime allocation is accumulating
  //   allocated flat, freeBlk rising        -> pure fragmentation, the bytes came back split
  // The X3 trace has contig decaying 49140 -> 38900 -> 15860 across one session with the
  // secondary buffer RELEASED at each sample, so the cause is resident, not the framebuffer.
  multi_heap_info_t info{};
  heap_caps_get_info(&info, MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  LOG_DBG("ERS", "Reader mem[%s]: free=%lu contig=%lu allocBlk=%lu freeBlk=%lu allocBytes=%lu", stage, freeHeap,
          contigHeap, static_cast<unsigned long>(info.allocated_blocks), static_cast<unsigned long>(info.free_blocks),
          static_cast<unsigned long>(info.total_allocated_bytes));
#endif
}
#else
inline void logReaderMemSnapshot(const char*) {}
inline void noteHeapWatermark(const char*) {}
#endif

// Computes the [0..100] EPUB progress percent: where the page's top falls in the book, rounded half
// up, and 100 on the book's last page only (BookEnd). With no pageCount, where the chapter begins.
uint8_t epubProgressPercentByte(const Epub& epub, const int spineIndex, const int currentPage, const int pageCount,
                                const bool textGoesOn = false) {
  const ProgressPpb top =
      epub.calculateProgress(spineIndex, pageCount > 0 ? ProgressPpb::of(currentPage, pageCount) : ProgressPpb());
  return static_cast<uint8_t>(BookEnd::pagePercent(top.percentHalfUp(), spineIndex, epub.getSpineItemsCount(),
                                                   currentPage, pageCount, textGoesOn));
}

int clampPercent(int percent) {
  if (percent < 0) {
    return 0;
  }
  if (percent > 100) {
    return 100;
  }
  return percent;
}

// The two panel-native planes a page render fills as it draws (GfxRenderer::beginGrayCapture), for a page that goes out
// with its gray in one push; the capture begins here and the caller ends it. Both or neither: false, with both null,
// when they cannot be had, and the page goes out without them.
bool beginGrayCapturePlanes(GfxRenderer& renderer, std::unique_ptr<uint8_t[]>& lsb, std::unique_ptr<uint8_t[]>& msb) {
  const size_t planeBytes = static_cast<size_t>(renderer.getDisplayWidthBytes()) * renderer.getDisplayHeight();
  lsb = makeUniqueNoThrow<uint8_t[]>(planeBytes);
  msb = lsb ? makeUniqueNoThrow<uint8_t[]>(planeBytes) : nullptr;
  if (!msb) {
    lsb.reset();
    return false;
  }
  memset(lsb.get(), 0, planeBytes);
  memset(msb.get(), 0, planeBytes);
  renderer.beginGrayCapture(lsb.get(), msb.get());
  return true;
}

// A block on `arena`, released with the scope; nothing without an arena. Declared before what lives in the block.
class ScopedArenaBlock {
 public:
  explicit ScopedArenaBlock(BuildArena* arena) : arena_(arena) {
    if (arena_) block_ = arena_->reserveBlock();
  }
  ~ScopedArenaBlock() {
    if (arena_ && !arena_->release(block_)) LOG_ERR("ERS", "Image lane page block not released (out of order)");
  }
  ScopedArenaBlock(const ScopedArenaBlock&) = delete;
  ScopedArenaBlock& operator=(const ScopedArenaBlock&) = delete;

 private:
  BuildArena* arena_;
  BuildArena::Block block_;
};

}  // namespace

EpubReaderActivity::EpubReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                       std::unique_ptr<Epub> epub)
    : Activity("EpubReader", renderer, mappedInput), epub(std::move(epub)) {}

EpubReaderActivity::~EpubReaderActivity() = default;

void EpubReaderActivity::onEnter() {
  Activity::onEnter();
  logReaderMemSnapshot("onEnter_begin");
  WakeTrace::mark(WakeTrace::Phase::ActivityEnter);
  // Bisect anchor: corruption already present HERE means the writer ran before the
  // reader (Home sidecar JPEG conversion / thumb generation are prime suspects — see
  // the long-standing "heap may be corrupt after image decode failures" note below).
  checkHeapIntegrity("reader_onEnter");
  // Start the Background-B settle window now, so the interval is measured from entering the
  // reader rather than from millis()==0. Otherwise B's quiet check is satisfied before the book
  // has drawn anything, which is the worst possible moment to take the display buffer.
  lastPageOnScreenMs_ = millis();
  imageDecodeFailures_.clear();
  ImageBlock::setDecodeFailures(&imageDecodeFailures_);
  secondaryBufferDegraded_ = !renderer.hasSecondaryBuffer();
  // A panel that shows pictures on its own gray canvas (displayPageOnGrayCanvas) has no use for the Bayer cache the
  // anti-aliasing passes replay: the warms make each picture's 8-bit gray cache in its place.
  if constexpr (HalDisplay::kMayLendGray8Canvas) {
    ImageBlock::setGrayVariant(renderer.getGrayLevels() > 4 ? ImageBlock::GrayVariant::Gray8
                                                            : ImageBlock::GrayVariant::Bayer);
  }
  // Cold open: arm the dramatic-transition HALF for the first section entry only (cleared by any
  // non-incremental entry in buildSection). Also clear any stale post-popup HALF left armed if the
  // previous reader session was abandoned mid-build.
  coldOpenHalfRefreshArmed_ = true;
  forceHalfRefreshAfterPopup_ = false;
  // Start the refresh cadence at the configured frequency so the first page uses a fast
  // differential. RED RAM is valid: the previous activity's last displayBuffer() called
  // syncRedRamFromFrameBuffer(). If the previous activity set a HALF_REFRESH override via
  // enforceExitFullRefresh(), consumeRefreshOverride() will honour it on the first display call.
  pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();

  // Drop any input events that arrived from the activity that launched us (e.g. a wake-up power
  // button hold) before they reach the page-turn handling — see ReaderUtils::InputDrainGuard.
  inputDrainGuard.arm();

  if (!epub) {
    return;
  }

  takeOverFromReopened();

  // Configure screen orientation based on settings
  // NOTE: This affects layout math and must be applied before any render calls.
  {
    RenderLock lock(*this);
    ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);
  }
  logReaderMemSnapshot("onEnter_after_orientation");

  epub->setupCacheDir();
  logReaderMemSnapshot("onEnter_after_setupCacheDir");

  // What the old readers of text files left, before anything here reads it. The jump the user asked for names one of
  // those bookmarks.
  bool stateMoved = true;
  if (isTextFile(epub->format())) {
    auto& asked = APP_STATE.pendingBookmarkJump;
    TxtStateMigration::Jump jump{asked.spineIndex, asked.pageNumber};
    const bool ours = asked.active && asked.bookPath == epub->getPath();
    stateMoved = moveOldTextState(ours ? &jump : nullptr);
    if (ours) {
      asked.spineIndex = jump.spineIndex;
      asked.pageNumber = jump.pageNumber;
    }
  }

  // Load the persistent baseline (progress.bin) first. Pending session state
  // (sync result, bookmark jump) is then overlaid on top — this is the only order
  // that lets a Kind::Paragraph / Kind::ListItem / Kind::VisibleOffset navTarget set by
  // applyPendingSyncSession survive into render(). The previous order (apply then load)
  // clobbered the LUT target with Kind::Page from progress.bin, which is why XPath-precision
  // sync silently degraded to the rough page estimate.
  bool hadSavedProgress = false;
  if (!stateMoved) {
    unreadPlace_.begin();
  } else {
    uint8_t data[EpubProgressRecord::kMaxSize];
    size_t size = 0;
    switch (RecordFile::read("ERS", epub->getCachePath() + "/progress.bin", data, sizeof(data), size)) {
      case RecordFile::Read::Whole:
        if (const auto record = EpubProgressRecord::decode(data, size, epub->format())) {
          goToSavedPlace(*record);
          hadSavedProgress = true;
        }
        break;
      case RecordFile::Read::None:
        break;
      case RecordFile::Read::Unread:
        unreadPlace_.begin();
        break;
    }
  }
  bool placeIsOurs = hadSavedProgress;
  if (currentSpineIndex < 0 || currentSpineIndex >= epub->getSpineItemsCount()) {
    LOG_ERR("ERS", "Invalid saved spine index %d (valid 0..%d), resetting to start", currentSpineIndex,
            epub->getSpineItemsCount() > 0 ? epub->getSpineItemsCount() - 1 : 0);
    currentSpineIndex = 0;
    navTarget = NavigationTarget::makePage(0);
    placeIsOurs = false;
  }
  navTarget.asOpened = true;
  if (!placeIsOurs && !unreadPlace_.waiting()) forgetLastPush();

  // A place that could not be read is one all the same: a session that applied nothing leaves it.
  applyPendingSyncSession(hadSavedProgress || unreadPlace_.waiting());
  const bool bookmarkJumpApplied = applyPendingBookmarkJump();
#if SERIAL_TEST_API
  applyPendingPercentJump();
#endif
  logReaderMemSnapshot("onEnter_after_pending_sync");

  // True first open only: no progress.bin record. Skip the front matter to the text reference.
  // A saved position of spine 0 (reading the cover/chapter 0) must NOT be overridden — the old
  // `currentSpineIndex == 0` test couldn't tell "never opened" from "saved at chapter 0" and
  // bounced the reader to the text start on every reopen at the cover.
  if (!hadSavedProgress && currentSpineIndex == 0) {
    int textSpineIndex = epub->getSpineIndexForTextReference();
    if (textSpineIndex != 0) {
      currentSpineIndex = textSpineIndex;
      LOG_DBG("ERS", "Opened for first time, navigating to text reference at index %d", textSpineIndex);
    }
  }
  logReaderMemSnapshot("onEnter_after_progress_load");
  // Covers setupCacheDir + the image manifest + progress.bin + the sync/bookmark overlays —
  // i.e. everything needed to know WHICH page to show, before anything is read to show it.
  WakeTrace::mark(WakeTrace::Phase::ProgressLoaded);

  loadBookmarks();
  // A jump from the global bookmarks screen goes by the star's text, not by a page number of a layout that may be gone:
  // its stored offset, or, with none to trust, its XPath (the layout the chapter will be shown in is not known before
  // the first render).
  if (bookmarkJumpApplied && navTarget.kind == NavigationTarget::Kind::Page && navTarget.page >= 0 &&
      navTarget.cachedSpineIdx == currentSpineIndex) {
    RenderLock lock(*this);
    navTarget = starJumpTarget(static_cast<uint16_t>(currentSpineIndex), static_cast<uint16_t>(navTarget.page), 0);
  }
  logReaderMemSnapshot("onEnter_after_bookmarks_loaded");
  loadLinkBackStack();

  // The last-book state and the recent books: written once the first page is up (OpenBookkeeping).
  std::string series = epub->getSeries();
  if (!series.empty() && !epub->getSeriesIndex().empty()) {
    series += " #" + epub->getSeriesIndex();
  }
  openBookkeeping_.owe(epub->getPath(), epub->getTitle(), epub->getAuthor(), std::move(series));
  settings_ = bookReaderSettings(epub->getPath());
  RECENT_BOOKS.holdReaderOverrides(epub->getPath(), settings_.own);
  renderer.setTextDarkness(getEffectiveTextDarkness());
  loadImageManifestIfShown(getEffectiveImageRendering());
  logReaderMemSnapshot("onEnter_after_image_manifest");
  // Found by the builds (adoptBuiltBodySize); taken into account with Normalize Font Size and the book's style on
  // (makeSectionBuildParams).
  const uint8_t bodySize = BodySize::read(epub->getCachePath());
  if (bodySize != 0) bookBodySizePct_ = bodySize;
  bodySizeUndecided_ = bodySize == 0;
  LOG_INF("ERS", "Body size %u%%%s", static_cast<unsigned>(bookBodySizePct_),
          bodySizeUndecided_ ? " (to measure)" : "");
  // The book's hyphenation patterns, from its language's pack, before the first lookup of them below and before any
  // build. A pack not yet in the flash store is copied in here, once (German: about a second), under a popup. Its
  // displayBuffer() consumes any pending HALF override, so on a panel that diffs against a host frame the first page
  // is forced to HALF, as after the font-room popup in buildSection().
  bool hyphenationPopupDrawn = false;
  HyphenationPacks::prepareForBook(epub->getLanguage(), [this, &hyphenationPopupDrawn] {
    RenderLock lock(*this);
    GUI.drawPopup(renderer, tr(STR_PREPARING_HYPHENATION));
    hyphenationPopupDrawn = true;
  });
  if (hyphenationPopupDrawn && renderer.fastRefreshNeedsHostFrame()) forceHalfRefreshAfterPopup_ = true;
  bookVerticalAllowed_ = TypographyProfile::forLanguage(epub->getLanguage()).verticalAllowed;
  logReaderMemSnapshot("onEnter_after_recent_books");

  // Take the scaled-glyph cache now, before any page is laid out. It is never released, and
  // allocating it on first use meant a permanent block landed wherever the first heading happened
  // to be drawn -- measured on X3 as 5120 of contig lost inside a mid-build page draw, for the
  // rest of the session. Here it sits with the other permanent allocations. Sized for the body
  // font this book reads in, now that its overrides are known: ~4.9 KB at a real size, ~9.5 KB
  // when the size is synthesised. A size changed mid-book keeps the cache it has until the next
  // book opens -- more resampling there, never a wrong glyph.
  renderer.ensureScaledGlyphCache(getEffectiveReaderFontId());
  logReaderMemSnapshot("onEnter_after_glyph_cache");

  // Start a reading-stats session. We use the cheap filename-based hash here:
  // computing the content hash would re-read the file on every reader open,
  // and a renamed book getting a new stats entry is acceptable — it'll still
  // accumulate going forward. A device test's book is no history (SerialTestApi::isTestBook).
  plugin_events::reader::opened(epub->getPath());
  if (const std::string& bookPath = epub->getPath(); !SerialTestApi::isTestBook(bookPath)) {
    globalReadingSessionTracker().begin(KOReaderDocumentId::calculateFromFilename(bookPath), epub->getTitle(),
                                        epub->getAuthor());
  }
  askReadingPace();
  // Bookmarks + recent-books overrides + the stats session. These are the loads a wake
  // shortcut would most plausibly skip or cache in RTC, so they get their own bucket.
  WakeTrace::mark(WakeTrace::Phase::StoresLoaded);

#if CROSSPOINT_KOREADER_AUTOSYNC
  if (epub->hasSyncPositions() && (KOReaderAutoSync::sleepPushEnabled() || KOReaderAutoSync::intervalPushEnabled())) {
    AUTOSYNC_STATE.seedLastSeen(
        currentSpineIndex, navTarget.kind == NavigationTarget::Kind::Page ? navTarget.page : navTarget.fallbackPage);
  }
  autoSyncPullPending = epub->hasSyncPositions() && KOReaderAutoSync::pullEnabled() && WakeTrace::isResume();
  autoSyncIndicator = SyncIndicator::None;
  if (epub->hasSyncPositions() && KOREADER_STORE.getShowSyncIndicator() && AUTOSYNC_STATE.lastSyncFailed()) {
    autoSyncIndicator = SyncIndicator::Failed;
  }
#endif  // CROSSPOINT_KOREADER_AUTOSYNC

  // A book whose language hyphenates from a pack the card lacks, or whose script no installed font draws, asks once
  // whether to download them, before its first page is laid out: the answer renders it (offerBookPacks(), from the
  // first loop()). Not a device test's book, which runs unattended.
  if (!SerialTestApi::isTestBook(epub->getPath())) {
    pendingBookOffer_ = BookPackOffer::due(epub->getLanguage(), getEffectiveHyphenation());
    if (pendingBookOffer_) {
      logReaderMemSnapshot("onEnter_ready_offer");
      return;
    }
  }

  // Trigger first update
  logReaderMemSnapshot("onEnter_before_request_update");
  requestUpdate();
  logReaderMemSnapshot("onEnter_ready");
  checkHeapIntegrity("reader_onEnter_ready");
}

void EpubReaderActivity::onExit() {
  Activity::onExit();
  // The live bars and the footnote sheet go with the reader, their result unused but for what they show as changed.
  // ActivityManager holds the render lock here.
  auto owedLayout = owedLiveLayout();  // stored below: until then the page on screen is drawn with the old one
  applyLiveBarsToggles();
  dismissLiveBars();
  dismissLiveNote();
  // A book's own darkness stays with the book: every other screen draws with the setting.
  renderer.setTextDarkness(SETTINGS.textDarkness);
  logReaderMemSnapshot("onExit_before_release");
  ImageBlock::setDecodeFailures(nullptr);
  imageDecodeFailures_.clear();
  if constexpr (HalDisplay::kMayLendGray8Canvas) ImageBlock::setGrayVariant(ImageBlock::GrayVariant::Bayer);
  ImageBlock::setOneBitRule(OneBitRule::UnderGrays);

  // Leave the panel a clean baseline for whatever screen comes next.
  //
  // Every other reader (Xtc, the BMP viewer) has always done this; the
  // EPUB reader did not, and got away with it because the two-push AA ended by
  // reseeding the differential baseline (cleanupGrayscaleWithPreviousBuffer).
  // The single push deliberately does no such cleanup — the panel canvas holding
  // the finished page IS the next baseline — so the greys are still on the glass
  // when the reader closes, and the home screen's FAST diff drives them from a
  // level the differential bank's columns do not start from. That showed as
  // heavy ghosting across Home and Settings.
  //
  // Only when anti-aliasing actually ran: a plain B/W page leaves the panel on
  // its rails already, and a clean-bank refresh costs about a second and a half.
  //
  // ...except where that premise does not hold. It is a statement about the X3/X4
  // controllers, whose B/W path drives to the rails. On the LGFX panels -- the ones that
  // answer supportsGrayFrame(), i.e. the T5 S3 -- EVERY push goes through the same graded
  // canvas, and FAST maps to a differential bank that deliberately skips the eraser
  // (LgfxEpdDriver::epdModeFor). So a B/W page leaves the canvas holding the page just as a
  // grey one does, and the home screen's FAST diff runs against it. Reported from hardware
  // as the last reader page and the home screen superimposed, settling a refresh later.
  //
  // And in Dark Mode, which anti-aliases no text, when a picture's gray is on the glass.
  if (PageGrayPass::exitOwesHalf(getEffectiveTextAntiAliasing(), renderer.supportsGrayFrame(),
                                 renderer.graysPicturesWhileInverted(), pictureGrayOnGlass_)) {
    ReaderUtils::enforceExitFullRefresh(renderer);
  }

#if CROSSPOINT_KOREADER_AUTOSYNC
  maybeAutoPushOnSleep();
  releaseAutoSyncSlot();
#endif  // CROSSPOINT_KOREADER_AUTOSYNC

  // If a pre-render left the next page in the frame buffer, redraw the current page so the
  // next activity (notably SleepActivity's OVERLAY mode) sees what the user was looking at.
  // Must run before section.reset() and the orientation reset below.
  restoreCurrentPageToBufferIfPreRendered();

  // Record the paragraph under the saved page, so a reopen under a different layout lands on it
  // (EpubProgressRecord), and what the status bar shows for that page -- its place in the whole
  // chapter and its printed page -- for the sleep screen's overlay, which runs right after this and
  // cannot lay the book out to work them out. Here, not per page turn: these lookups read the
  // section cache and the page index, and the per-page saves only need to survive a reboot, which
  // comes back to the same layout, or to a cut-off chapter that buildSection() takes the text from first. Past the last
  // spine the finished-book flow has written its own 100% record; leave that alone.
  if (NavigationTarget::isLaidOut(section.get()) && readerPhase_ == ReaderPhase::READING && epub &&
      currentSpineIndex < epub->getSpineItemsCount()) {
    const auto page = static_cast<uint16_t>(section->currentPage);
    saveProgress(currentSpineIndex, section->currentPage, section->pageCount, section->getParagraphIndexForPage(page),
                 shownProgress(), readingPlace());
  } else if (!savePlaceInText()) {
    writeOwedPageSave();
  }

  // A star made since the reader was last idle has no XPath yet: name its text now, or a relayout before the next open
  // would leave it on its page number (StarAnchoring). One chapter parse a star, and there is rarely more than one.
  // In the secondary framebuffer when it can be lent, else on the heap: the last chance before the book closes. The
  // lend keeps the page on the glass, so the secondary comes back as that frame; lent as the frame being drawn, it came
  // back seeded from a write buffer two frames behind wherever no pre-render was put back above.
  // Not for as long as it takes: the bookmarks of a text file moved from the old reader are all to be named, one parse
  // each. A star left without a name has its offset, which finds its text while the section format stands.
  constexpr unsigned long kNamingAtCloseMs = 3000;
  if (auto next = epub ? StarAnchoring::owed(bookmarkStore, nullptr, -1) : std::nullopt) {
    // The builds end before it, not further down: the place is saved, and beside one the parse would have neither the
    // buffer, which the build holds, nor the heap for its inflate ring.
    resetBackgroundBuild();
    if (section) section->abortSectionBuild();
    BuildArena* const held = secondaryBorrowed_ ? buildScratch_.get() : nullptr;  // Background-C's; goes back below
    if (held) held->reset();
    ScratchLend lend(renderer, quietLendKeeps(), held);
    const unsigned long start = millis();
    while (next && StarAnchoring::parse(bookmarkStore, *next, epub, nullptr, lend.arena()) &&
           millis() - start < kNamingAtCloseMs) {
      next = StarAnchoring::owed(bookmarkStore, nullptr, -1);
    }
  }
  saveStarsOfOpenBook();
  saveLinkBackStack();
  // A search still open ends with the book, and its hits' file with it.
  if (search_) Storage.remove(search_->hitsPath.c_str());
  if (epub) GLOBAL_BOOKMARKS.listOpenBook(listedBook());

  // Reset orientation back to portrait for the rest of the UI
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);

  // A reader left before its first page was up (Back during the open, a sleep) still lists the book.
  openBookkeeping_.writeIfOwed();
  // The next open lays the book out with it, and lands on the text saved above.
  if (owedLayout && epub) {
    storeReaderLayout(owedLayout->change, owedLayout->fontAtEntry());
    renderer.setTextDarkness(SETTINGS.textDarkness);
  }
  saveOwedSettings();
  APP_STATE.readerActivityLoadCount = 0;
  const uint32_t readerExitSaveHeap = esp_get_free_heap_size();
  if (!APP_STATE.saveToFile()) {
    LOG_ERR("ERS", "Failed to save reader exit state: book=%s loadCount=%u heap=%lu", APP_STATE.openEpubPath.c_str(),
            APP_STATE.readerActivityLoadCount, static_cast<unsigned long>(readerExitSaveHeap));
  } else {
    LOG_INF("ERS", "Saved reader exit state: book=%s loadCount=%u heap=%lu", APP_STATE.openEpubPath.c_str(),
            APP_STATE.readerActivityLoadCount, static_cast<unsigned long>(readerExitSaveHeap));
  }
  // Release any deferred AA page before tearing down the section/epub.
  pendingGrayscale_ = {};
  // Abort any in-flight Background-B build (deletes its partial cache file) before the
  // epub it references goes away.
  resetBackgroundBuild();
  layoutPreview_.reset();
  section.reset();  // also aborts an in-flight Background-C build of the current section
  // Background-C may have BORROWED the secondary buffer for headroom (lent, not freed); the
  // build is now aborted (section.reset above released into the arena), so hand the block back.
  // The return cannot fail — the region never entered the heap.
  if (secondaryBorrowed_) {
    buildScratch_.reset();
    renderer.returnSecondaryBuffer();
    secondaryBorrowed_ = false;
    secondaryBufferDegraded_ = false;
    LOG_INF("ERS", "onExit: returned secondary buffer borrowed by Background-C");
  } else if (secondaryBufferDegraded_ && !renderer.hasSecondaryBuffer()) {
    // Background-C may INSTEAD have RELEASED the secondary buffer for headroom; the build is now
    // aborted, so restore the global "buffer resident" invariant before the next activity renders.
    // `else if` because borrowed and released are alternatives, never both: returning a borrow
    // above already makes the buffer resident. That used to be expressed by the borrow branch
    // clearing secondaryBufferDegraded_, which left this branch's reachability depending on a
    // flag write two lines up rather than on the state it actually tests.
    if (reallocSecondaryEvictingCaches()) {
      LOG_INF("ERS", "onExit: restored secondary buffer released by Background-C");
    }
    secondaryBufferDegraded_ = false;
  }
  // Restore the display-global single-buffer fast-diff flag unconditionally. Background-C
  // (buildSection) sets it true alongside its release; the two designed restore sites
  // (recoverSecondaryBufferIfNeeded, compileSectionCache) clear it, but exiting mid-build
  // reaches neither. The flag lives on the shared EInkDisplay and outlives this activity,
  // so a stale true would make the next activity's first FAST refresh diff against the
  // controller's retained RED RAM instead of its host baseline (ghosting). No-op on X3.
  renderer.setSingleBufferFastDiff(false);
  settleHeldLayout();  // the place saved above is in the text, which both layouts have
  UITheme::getInstance().getMutableTheme().onBookWillClose(epub ? epub->getPath() : "", epub.get(), nullptr, nullptr);
  // Delete Book Cache from the reader menu. Not before now: the progress, bookmarks and link Back
  // stack saved above are what Keep keeps, and every build that writes into the folder has stopped.
  // The covers stay either way, for Home, which shows the book next.
  if (clearCacheOnExit_ && epub) {
    epub->clearCache(*clearCacheOnExit_, /*preserveThumbs=*/true);
    // Reset: syncFromStore() above has just listed the bookmarks that went with the folder.
    if (*clearCacheOnExit_ == BookCache::Keep::Nothing) GLOBAL_BOOKMARKS.removeBySourcePath(epub->getPath());
  }
  epub.reset();
  std::vector<FootnoteEntry>().swap(currentPageFootnotes);
  // The book's hyphenation trie: every build has stopped and the section and book are gone, so nothing lays out its
  // text from here on. On the X3 and X4 its MMU pages go back to the font cache (HyphenationPacks::bookClosed()).
  HyphenationPacks::bookClosed();

  // The glyph caches go back before the stats flush below, which wants the heap, and so Home and
  // Settings do not run 7-12 KB short after every book. The next onEnter takes them again, still
  // at a stable point rather than mid-build (GfxRenderer::ensureScaledGlyphCache).
  renderer.releaseGlyphCaches();

  // Flush the reading-stats session LAST: end() writes the book and the global figures in place
  // (~10 KB of heap whatever the history holds), and it needs nothing of the reader (the tracker
  // copied the id, title and author at begin()). Here it has the heap the teardown just freed.
  // Deep sleep ends the session here too (goToSleep() replaces the activity, which runs this);
  // the silent restarts, which skip onExit(), end it themselves (main.cpp).
  plugin_events::reader::closed();
  globalReadingSessionTracker().end();

  // Last: everything above saved under the book's path, which the finished-book flow may have moved.
  BookRelocation::bookClosed();
}

void EpubReaderActivity::offerBookPacks() {
  const PackOffer::Offer offer = pendingBookOffer_;
  pendingBookOffer_ = {};
  // Yes opens the Font Manager in the reader's place, and leaving it restarts into this book, drawn in the font and
  // hyphenated by the pack. Without it, the book's first page, after a full-screen prompt.
  const auto drawBook = [](Activity& host) {
    auto& reader = static_cast<EpubReaderActivity&>(host);
    ReaderUtils::enforceExitFullRefresh(reader.renderer);
    reader.requestUpdate();
  };
  if (!PackOffer::ask(*this, renderer, mappedInput, offer, FontDownloadActivity::ReturnTo::Book, drawBook)) {
    requestUpdate();  // no prompt was drawn
  }
}

void EpubReaderActivity::loop() {
  if (!epub) {
    // Should never happen
    finish();
    return;
  }

  // The book's pack offer goes first: the book is not laid out until it is answered.
  if (pendingBookOffer_) {
    offerBookPacks();
    return;
  }

  // Periodic serial dump of background-work counters (DEBUG_BACKGROUND_WORK, defined at the top of
  // this file -- on in release builds too).
  serviceBackgroundDebugLog();

  askReadingPace();  // the time left was switched on over the open book

  const bool leftRightSwapped = mirrorsLeftRight();

  // Under the RenderLock, which every post and every other writer of one holds. A heap-recovery restart saves the live
  // page under it and keeps it up to the reboot; without it, an older post written beside that save or after it (in
  // the restart's delay(50) or image warm pass) would reopen the book on the older page. Try, never wait: a busy lock
  // leaves the post for the next pass, or for writeOwedPageSave() at exit, rather than hold input behind a pass.
  // Nor through a refresh where the card is on SPI: its writes take the bus lock, which the render task holds while it
  // waits a refresh out, and the loop task would wait there with it: 540 ms a turn pressed during the waveform on the
  // EEGO A4 (2026-12-12).
  if (pendingProgressSave.pending.load(std::memory_order_acquire) &&
      !(HalCapabilities::sdUsesSpi() && renderer.isRefreshPending())) {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock() && pendingProgressSave.pending.exchange(false, std::memory_order_acquire)) {
      writePostedPageSave();
    }
  }
  if (savedPlaceFound_.load(std::memory_order_acquire)) {
    RenderLock lock(*this);
    if (!savedPlace_) moveOldTextStateLate();
    if (savedPlace_) {
      goToSavedPlace(*savedPlace_);
      section.reset();
      requestUpdate();
    }
    savedPlaceFound_.store(false, std::memory_order_release);
  }
  // Outside the lock: the render task never waits for these writes.
  openBookkeeping_.writeOnceShown();
  saveSettingsOncePageIsUp();
  if (onceShown_ && openBookkeeping_.pageShown()) {
    std::exchange(onceShown_, nullptr)(*this);
    return;
  }

  // Deferred by the render task (renderFinishedBookPass) because it ends in pushActivity().
  // After the progress flush and before input handling: this is the reader's LAST loop() pass —
  // the launch pushes it onto the activity stack, which stops loop() being called — so anything
  // still owed is flushed above (a busy lock leaves it to writeOwedPageSave()), and nothing below
  // it will run again.
  if (finishedBookLaunchPending_.load(std::memory_order_acquire)) {
    serviceFinishedBookLaunch();
    return;
  }

#if CROSSPOINT_KOREADER_AUTOSYNC
  if (autoSyncPullDialogLaunched) {
    return;
  }
  serviceAutoSync();
  if (autoSyncPullDialogLaunched) {
    return;
  }
#endif  // CROSSPOINT_KOREADER_AUTOSYNC

  if (inputDrainGuard.shouldDrain(mappedInput)) {
    buttonEvents.drain();
    return;
  }

  // The live bars take the input, ahead of the automatic page turn, which waits under them.
  if (liveBarsOpen()) {
    serviceLiveBars();
    return;
  }
  if (liveNote_) {
    serviceLiveNote();
    return;
  }

  if (startOwedSync()) return;

  if (automaticPageTurnActive) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) ||
        mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      buttonEvents.drain();
      stopAutomaticPageTurn();
      // updates chapter title space to indicate page turn disabled
      requestUpdate();
      return;
    }

    // Skips page turn if renderingMutex is busy
    if (RenderLock::peek()) {
      return;
    }

    // Counted from when the page landed: a page that took long to build still gets its full time, and the background
    // work after it takes none. Restarting the count while the lock was busy made 8 s a 13 s page on the X3.
    // From the first page on: a book opened again keeps its turn (AfterReopen), and has none up yet.
    if (openBookkeeping_.pageShown() &&
        (millis() - std::max(lastPageTurnTime, lastPageOnScreenMs_)) >= pageTurnDuration) {
      const bool noPageLeft = atCutOfBook();
      pageTurn(true);
      if (noPageLeft) {
        // Left on, it asked again at every interval and kept the reader awake for good.
        stopAutomaticPageTurn();
        requestUpdate();
      }
      return;
    }
  }

  bool buttonPrevTurn = false;
  bool buttonNextTurn = false;
  using BA = CrossPointSettings::BUTTON_ACTION;

  ButtonEventManager::ButtonEvent ev;
  while (buttonEvents.consumeEvent(ev)) {
    // A search hit on the page: its strip takes Back, Confirm, Left and Right (handleBookSearchKey).
    if (handleBookSearchKey(ev)) return;
    if (ev.button == MappedInputManager::Button::Confirm) {
      if (ev.type == ButtonEventManager::PressType::Long) {
        // The default of a long Confirm, named KOReader Sync in the settings: the action itself, so that it answers as
        // an assigned key does where there is nothing to sync. It did nothing then (reported by notoriouslab, #1304).
        onButtonAction(BA::BTN_KOREADER_SYNC, 0);
        return;
      }
      if (ev.type == ButtonEventManager::PressType::Short) {
        if (pageHasPlaceholders) {
          forceLoadLargeImages = true;
          pageHasPlaceholders = false;
          requestUpdate();
          return;
        }
        openReaderBars();
        return;
      }
    }

    if (ev.button == MappedInputManager::Button::Back) {
      if (ev.type == ButtonEventManager::PressType::Long) {
        ReaderUtils::enforceExitFullRefresh(renderer);
        if (tryAutoPushOnClose()) return;
        onGoHome();
        return;
      }
      if (ev.type == ButtonEventManager::PressType::Short) {
        if (footnoteDepth > 0) {
          restoreSavedPosition();
          return;
        }
        ReaderUtils::enforceExitFullRefresh(renderer);
        if (tryAutoPushOnClose()) return;
        finish();
        return;
      }
    }

    // Built-in default for a long-press on a page-turn button is chapter skip
    // (prev for Left/PageBack, next for Right/PageForward). Non-default long
    // actions are dispatched by the global handler in main.cpp and never reach
    // here, so a Long event arriving for these buttons with the setting at
    // BTN_DEFAULT is the built-in case. The FSM emits no Short for a press that
    // already produced a Long, so the release cannot also turn the page.
    if (ev.type == ButtonEventManager::PressType::Long) {
      // A right-to-left book under Follow Book turns the other way on Left and Right; the side buttons
      // (PageBack/PageForward) and assigned actions keep their meaning.
      const bool leftIsPrev = !leftRightSwapped;
      const bool prevChapter =
          (ev.button == MappedInputManager::Button::PageBack && SETTINGS.btnLongPageBack == BA::BTN_DEFAULT) ||
          (ev.button == MappedInputManager::Button::Left && SETTINGS.btnLongLeft == BA::BTN_DEFAULT && leftIsPrev) ||
          (ev.button == MappedInputManager::Button::Right && SETTINGS.btnLongRight == BA::BTN_DEFAULT && !leftIsPrev);
      const bool nextChapter =
          (ev.button == MappedInputManager::Button::PageForward && SETTINGS.btnLongPageForward == BA::BTN_DEFAULT) ||
          (ev.button == MappedInputManager::Button::Right && SETTINGS.btnLongRight == BA::BTN_DEFAULT && leftIsPrev) ||
          (ev.button == MappedInputManager::Button::Left && SETTINGS.btnLongLeft == BA::BTN_DEFAULT && !leftIsPrev);
      if (prevChapter || nextChapter) {
        onButtonAction(nextChapter ? BA::BTN_NEXT_SECTION : BA::BTN_PREV_SECTION, 0);
        return;
      }
    }

    // Page turns for all four navigation buttons come from the event queue, so a burst of
    // presses during a slow slice (AA pass, pre-render, section build) is replayed press by
    // press instead of collapsing into one: a turn ends this pass, and the presses behind it
    // stay queued for the next. Reading on to the end of the queue made one turn of them all.
    // (crosspoint-reader PR #4428.) A non-default short action never arrives here —
    // main.cpp dispatches it globally — but the setting is re-checked so a future caller
    // that pushes events directly cannot turn a remapped button into a page turn.
    if (ev.type == ButtonEventManager::PressType::Short) {
      const bool leftIsPrev = !leftRightSwapped;
      if ((ev.button == MappedInputManager::Button::PageBack && SETTINGS.btnShortPageBack == BA::BTN_DEFAULT) ||
          (ev.button == MappedInputManager::Button::Left && SETTINGS.btnShortLeft == BA::BTN_DEFAULT && leftIsPrev) ||
          (ev.button == MappedInputManager::Button::Right && SETTINGS.btnShortRight == BA::BTN_DEFAULT &&
           !leftIsPrev)) {
        buttonPrevTurn = true;
        break;
      }
      if ((ev.button == MappedInputManager::Button::PageForward && SETTINGS.btnShortPageForward == BA::BTN_DEFAULT) ||
          (ev.button == MappedInputManager::Button::Right && SETTINGS.btnShortRight == BA::BTN_DEFAULT && leftIsPrev) ||
          (ev.button == MappedInputManager::Button::Left && SETTINGS.btnShortLeft == BA::BTN_DEFAULT && !leftIsPrev)) {
        buttonNextTurn = true;
        break;
      }
    }
  }

  // A tap on the search's strip is the strip's (ActivityManager::dispatchHintStripTap, after this loop), not the page
  // turn or the link beneath it. Not compiled without touch, where the strip records nothing to hit.
#if CP_TOUCH_UI
  if (bookSearchShown() && ButtonHintStrip::takesTap(mappedInput)) return;
#endif  // CP_TOUCH_UI

#if CP_TOUCH_UI
  // A long press on a link, which the gesture layer left to the reader (longPressSpotAt): before the tap below, which
  // the press's lift would otherwise also be.
  if (handleLinkLongPress()) {
    return;
  }
#endif  // CP_TOUCH_UI

  // A tap on a footnote marker or cross-reference follows the link. Tested before the page-turn
  // zones and the menu tap: a marker can sit anywhere on the page, including inside one of them,
  // and it is the more specific target.
  if (handleLinkTouch()) {
    return;
  }

  // A tap on the status bar opens the reader bars. Before the page-turn zones, whose outer thirds run the full height
  // and so take in the status bar: there the tap means the bar (TapZones::statusBandFor).
  if (statusBarTapped()) {
    openReaderBars();
    return;
  }

  // A centre-third tap, or the top-edge menu swipe, opens the reader bars, as Confirm does.
  // Kept next to the page-turn zones so both touch paths live in one place; the
  // zones do not overlap (outer thirds vs centre), so the order is not
  // load-bearing. Inert unless the board has touch and the user left touch
  // reading controls on.
  if (ReaderUtils::isTouchMenuGesture(renderer, mappedInput)) {
    openReaderBars();
    return;
  }

  // Auto-rotate: the device was turned and held. The orientation action's path, so the chapter is laid out again from
  // this page. A pose that settled while the bars or a dialog were up waits in the HAL until here.
  uint8_t heldOrientation = 0;
  if (ReaderUtils::takeAutoRotation(heldOrientation) && heldOrientation != SETTINGS.orientation) {
    applyOrientation(heldOrientation);
    requestUpdate();
    return;
  }

  auto [prevTriggered, nextTriggered] = ReaderUtils::detectTiltPageTurn();
  // Touch page turns join tilt here rather than in the button event queue: both
  // are gesture sources the queue does not carry, and both must lose to an
  // explicit button press. Inert on non-touch boards and when the user has set
  // touchReaderControls to Off.
  const ReaderUtils::TouchPageTurn touchTurn =
      ReaderUtils::detectTouchPageTurn(renderer, mappedInput, pageProgressionRtl_.load());
  prevTriggered = prevTriggered || touchTurn.prev;
  nextTriggered = nextTriggered || touchTurn.next;
  if (!prevTriggered && !nextTriggered) {
    if (!buttonPrevTurn && !buttonNextTurn) {
      // Input-idle and no page turn pending: hand the idle slice to the background
      // routines (deferred AA, then Background A pre-render, then Background B).
      serviceOwedPeriodicRefresh();
      serviceBackgroundWork();
      return;
    }
    prevTriggered = buttonPrevTurn;
    nextTriggered = buttonNextTurn;
  }
  if (!prevTriggered && !nextTriggered) {
    return;
  }

  // At end of the book, forward button opens the finished-book flow and back returns to last page
  if (currentSpineIndex > 0 && currentSpineIndex >= epub->getSpineItemsCount()) {
    if (nextTriggered) {
      const int lastSpineIndex = epub->getSpineItemsCount() - 1;
      int lastPageIndex = 0;
      int lastPageCount = 0;
      {
        RenderLock lock(*this);
        if (section && currentSpineIndex == lastSpineIndex) {
          lastPageCount = section->pageCount;
          lastPageIndex = std::max(0, section->pageCount - 1);
        }
      }
      writeReaderProgressCache(epub->getCachePath(), epub->format(), lastSpineIndex, lastPageIndex, lastPageCount, 100);
      finishedBookSyncSpineIndex_ = lastSpineIndex;
      finishedBookSyncPage_ = lastPageIndex;
      finishedBookSyncPageCount_ = lastPageCount;

      BookFinished::launchFinishedBookFlow(*this, renderer, mappedInput, epub->getPath(), epub->getSeries(),
                                           epub->getSeriesIndex(), epub->getAuthor(), nullptr, nullptr,
                                           finishedBookSync(), this);
    } else {
      {
        RenderLock lock(*this);
        currentSpineIndex = epub->getSpineItemsCount() - 1;
        navTarget = NavigationTarget::makeLastPage();
      }
      requestUpdate();
    }
    return;
  }

  // This lock is the first the turn waits on, so this is where the AA pass has to hear about it. And where the turn
  // was asked for: the wait that follows is the pass's, not the reader's pace (AaSettle).
  turnAskedMs_ = millis();
  pageTurnWaitingForLock_.store(true, std::memory_order_release);
  // No current section, attempt to rerender the book
  {
    RenderLock lock(*this);
    if (!section) {
      pageTurnWaitingForLock_.store(false, std::memory_order_release);
      requestUpdate();
      return;
    }
  }

  if (prevTriggered) {
    pageTurn(false);
  } else {
    pageTurn(true);
  }
}

void EpubReaderActivity::serviceOwedPeriodicRefresh() {
  // Settled means: no pass running or queued (the turn's pre-render is requested only after its
  // AA), no deferred AA still to run, no waveform still on the panel.
  if (!periodicRefreshOwed_ || RenderLock::peek() || isUpdateSuperseded()) {
    return;
  }
  {
    RenderLock lock;
    if (pendingGrayscale_.active || renderer.isRefreshPending()) {
      return;
    }
  }
  periodicRefreshOwed_ = false;
  // The tick's own checks: a turn since has drawn the new minute, and there is nothing left to
  // do. A pass that started in between owes it again.
  if (!shouldSkipPeriodicUpdate()) {
    requestUpdate();
  }
}

void EpubReaderActivity::serviceBackgroundWork() {
  // Priority order, highest first. Each routine self-gates on its own pending state and
  // is expected to do a bounded amount of work and return so the next loop tick can
  // service input. Background A is already scheduled inside render() via pendingPreRender
  // and runs as the PreRender pass when requestUpdate() fires; from the idle loop we run
  // the deferred AA pass first, then Background B (next-section pre-build) — B also
  // self-gates on A having finished, since A drives perceived page-turn speed.
  runDeferredGrayscalePass();
  if (RenderLock::peek()) {
    return;
  }
  {
    RenderLock lock;
    if (pendingGrayscale_.active) {
      return;  // AA still owed (display bus busy); it keeps priority over B/C
    }
    // So is the gray of the page a build-through left in black and white, once the buffer is back.
    if (serviceBuildThroughGray()) {
      return;
    }
    if (startRelayoutBehindPreview()) {
      return;
    }
  }
  // Background C (build of the section the reader is waiting on) takes priority over A and B:
  // the user has nothing to read until it produces pages. A/B are look-ahead work for a section
  // that is already displayed, so they only matter once the current section is built.
  bool currentSectionBuildActive = false;
  bool askedPageDrawn = false;
  {
    RenderLock lock;
    currentSectionBuildActive = section && section->hasActiveBuild();
    askedPageDrawn =
        currentSectionBuildActive && buildDisplayedPage_ >= 0 && buildDisplayedPage_ == section->currentPage;
  }
  // Input first (InputFirst.h): a pass that found no event still has a press on its way to one.
  const InputFirst::Press press = pressInFlight();
  if (currentSectionBuildActive) {
    const InputFirst::Work work = InputFirst::chapterWork(askedPageDrawn);
    if (!InputFirst::mayRunSlice(work, press)) return;
    // A star set meanwhile does not wait for the end of a layout that can take minutes: a reset before it lost the
    // star.
    if (saveChangedStars()) return;
    // The page being read outranks the pages after it: its gray (BuildPageGray), a picture on it (LaneBeforeBuild).
    if (!askBuildPageGray() && !stepImageLaneDuringBuild()) stepCurrentSectionBuild(work, press);
    return;
  }
  if (!InputFirst::mayRunSlice(InputFirst::Work::LookAhead, press)) return;
  // Room in the glyph store comes before Background-B's look-ahead; the section the reader waits on and the AA pass
  // keep priority.
  if (stepGlyphStoreRoom()) return;
  if (saveChangedStars()) return;
  if (stepStarredPages()) return;
  stepBackgroundSectionBuild();
}

InputFirst::Press EpubReaderActivity::pressInFlight() const {
  return ReaderBuildSlice::pressInFlight(buttonEvents, pageTurnWaitingForLock_.load(std::memory_order_acquire));
}

LookAheadGate::Reader EpubReaderActivity::readerAtWork() const {
  return {.hasPage = epub && section,
          .isLayingOut = readerPhase_ != ReaderPhase::READING,
          .isSuspended = backgroundWorkSuspended_,
          .areBarsOpen = liveOverlayOpen(),
          .isPreRendering = pendingPreRender || usePreRenderedBuffer,
          .isRefreshing = renderer.isRefreshPending(),
          .isDecoding = imageProcessingActive_,
          .isStale = sectionStale()};  // laid out anew first (startRelayoutBehindPreview)
}

bool EpubReaderActivity::mayArmPreRender() const {
  PreRenderGate::PageOnScreen page;
  page.isReadersPage =
      section && lastRenderedSpineIndex_ == currentSpineIndex && lastRenderedPageIndex_ == section->currentPage;
  page.overlayOver = overlayLeftOnPanel_;
  page.redrawAsked = pageRedrawAsked();
  return PreRenderGate::mayArm(page);
}

bool EpubReaderActivity::stepGlyphStoreRoom() {
  // One step reclaims a whole segment (copies, retire, erase): it cannot be aborted, and holds the render lock and this
  // loop. So it waits for what Background-B waits for, and for the same quiet after a page lands.
  if (!lookAheadMayRun() || CooperativeAbort::shouldAbortLongTask() ||
      (millis() - std::max(lastPageTurnTime, lastPageOnScreenMs_)) < BG_BUILD_BORROW_QUIET_MS) {
    return false;
  }
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock() || !lookAheadMayRun()) return false;
  return sdFontSystem.makeTtfRoom(FlashGlyphStore::Budget::Idle, {});
}

GlobalBookmarkIndex::Book EpubReaderActivity::listedBook() const {
  return {epub->getPath(), epub->getCachePath(), epub->getTitle()};
}

// The list of all books' bookmarks has the changed ones once the book closes: until then a note stands for that.
void EpubReaderActivity::noteBookmarkChanges() {
  bookmarkStore.beforeWriting([this] { GLOBAL_BOOKMARKS.noteChange(listedBook()); });
}

void EpubReaderActivity::loadBookmarks() {
  noteBookmarkChanges();
  bookmarkStore.load(epub->getCachePath());
  StarAnchoring::oweNames(bookmarkStore, *epub);
  // Nothing else says that the stars are not shown for that, or that none can be set.
  if (!bookmarkStore.wasRead()) {
    ToggleNotice::showMessage(tr(STR_BOOKMARKS_UNREADABLE), ToggleNotice::Stays::MustBeSeen, /*afterFrame=*/true);
  }
}

void EpubReaderActivity::tellBookmarkLost() {
  if (!bookmarkStore.takeSaveFailure()) return;
  ToggleNotice::showMessage(tr(STR_BOOKMARKS_NOT_SAVED), ToggleNotice::Stays::MustBeSeen, /*afterFrame=*/true);
}

void EpubReaderActivity::saveStarsOfOpenBook() {
  bookmarkStore.save();
  tellBookmarkLost();
}

bool EpubReaderActivity::saveChangedStars() {
  // No quiet period as for the upkeep below: one small file, and until it is written a crash or an empty battery takes
  // the star. The naming that follows is a change of its own, and saved the same way.
  const auto isDue = [this] { return starSave_.isDue(bookmarkStore, readerAtWork()); };
  if (!isDue()) return false;
  // A restart out of a render pass saves the stars too (saveStateForRestart), by way of the same new file.
  RenderLock lock(RenderLock::Mode::Try);
  // cppcheck-suppress knownConditionTrueFalse ; the render task may have changed it before the lock was taken
  if (!lock.ownsLock() || !isDue()) return false;
  if (starSave_.run(bookmarkStore, readerAtWork())) tellBookmarkLost();
  return true;
}

bool EpubReaderActivity::stepStarredPages() {
  // A chapter parse cannot be aborted, and holds the render lock and this loop: it waits for what the glyph-store step
  // waits for, and for no gesture in flight, as the image lane does (imageLaneMustWait): the abort hook fires on new
  // edges only, and a tap already released but still inside the double-click window would sit out the parse. Most
  // books have no stars, and then this is one test.
  const auto inputWaits = [this] {
    return CooperativeAbort::shouldAbortLongTask() || buttonEvents.isGestureInFlight();
  };
  if (bookmarkStore.isEmpty() || !lookAheadMayRun() || inputWaits() ||
      (millis() - std::max(lastPageTurnTime, lastPageOnScreenMs_)) < BG_BUILD_BORROW_QUIET_MS) {
    return false;
  }
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock() || !lookAheadMayRun() || section->hasActiveBuild()) return false;
  if (starMarkerRedraw_.owed) {
    const bool stillOnScreen = starMarkerRedraw_.spine == lastRenderedSpineIndex_ &&
                               starMarkerRedraw_.page == lastRenderedPageIndex_ &&
                               starMarkerRedraw_.drawnAt == lastPageOnScreenMs_;
    starMarkerRedraw_ = {};
    if (stillOnScreen) {
      requestUpdate();
      return true;
    }
  }
  const StarUpkeep shown{currentSpineIndex, section->layoutFingerprint(), section->pageCount, bookmarkStore.count()};
  if (!starUpkeep_.isFor(shown)) starUpkeep_ = shown;
  // What is owed is read from the card, so while the buffer is out this asks once a second, as Background-B does.
  if (starUpkeep_.isDone || (starsWaitForBuffer_ && millis() - starsAskedMs_ < 1000UL)) return false;
  starsWaitForBuffer_ = false;
  const auto spine = static_cast<uint16_t>(currentSpineIndex);
  const auto page = static_cast<uint16_t>(section->currentPage);
  const bool wasStarred = bookmarkStore.has(spine, page);
  using StarAnchoring::Settled;
  const Settled settled = StarAnchoring::settleSome(bookmarkStore, *section, currentSpineIndex, starUpkeep_.lookFrom);
  if (settled == Settled::LookOn) return true;
  if (settled == Settled::None) {
    const auto next = StarAnchoring::owed(bookmarkStore, section.get(), currentSpineIndex);
    if (!next) {
      starUpkeep_.isDone = true;
      return false;
    }
    // A parse works in the secondary framebuffer, as the image lane's decodes do, never in the heap: the reader on the
    // X3 has been measured with less contiguous heap than the inflate ring's 32 KB. Out with Background-B, or
    // released, the buffer is waited for. Lent only for a parse: a lend is not free (the buffer comes back seeded from
    // the framebuffer).
    ScratchLend lend(renderer, quietLendKeeps());
    if (!lend.arena()) {
      starsWaitForBuffer_ = true;
      starsAskedMs_ = millis();
      return false;
    }
    HalPowerManager::Lock powerLock;  // full clock, as for the image lane's decodes
    if (!StarAnchoring::parse(bookmarkStore, *next, epub, section.get(), lend.arena())) starUpkeep_.isDone = true;
  }
  // A star settled onto the page on screen, or off it: the status bar's star changes. Not while input waits: a turn
  // pressed during the parse waited out a whole refresh of the page it was leaving (Murphy: 1.88 s from press to page
  // against ~1.15 s, the redraw "superseded during its display"). Owed instead, until input is idle and only if that
  // page is still the one on screen; the page a turn lands on draws its own star.
  if (bookmarkStore.has(spine, page) != wasStarred) {
    if (inputWaits()) {
      starMarkerRedraw_ = {true, lastRenderedSpineIndex_, lastRenderedPageIndex_, lastPageOnScreenMs_};
    } else {
      requestUpdate();
    }
  }
  return true;
}

void EpubReaderActivity::serviceBackgroundDebugLog() {
#if DEBUG_BACKGROUND_WORK
  const unsigned long now = millis();
  if (lastBgDebugLogMs_ != 0UL && (now - lastBgDebugLogMs_) < 5000UL) {
    return;
  }
  // Never waits for the lock: DEBUG_BACKGROUND_WORK is on in every build, and a blocking take
  // here held the loop task -- input, the IDLE answer, the minute tick -- for as long as the pass
  // in flight, up to a page turn's 2.4 s HALF refresh, every 5 s. A busy lock tries again on the
  // next loop pass.
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) {
    return;
  }
  lastBgDebugLogMs_ = now;
  // B state + gate inputs so a stalled B explains itself from the log alone (e.g. parked
  // in waitheap because free/contig sit below the BG_BUILD_* floors, or css=1 with too
  // little heap for Section::heapAllowsEmbeddedStyle()).
  static constexpr const char* kBStateNames[] = {"probe", "waitheap", "building", "settled"};
  LOG_INF("ERS",
          "BG work: A runs=%lu completes=%lu | B runs=%lu completes=%lu | C runs=%lu completes=%lu state=%s spine=%d "
          "css=%d borrow=%d preempt=%u | preReady=%d buildPct=%d free=%lu contig=%lu",
          static_cast<unsigned long>(bgCounters_.aRuns), static_cast<unsigned long>(bgCounters_.aCompletes),
          static_cast<unsigned long>(bgCounters_.bRuns), static_cast<unsigned long>(bgCounters_.bCompletes),
          static_cast<unsigned long>(bgCounters_.cRuns), static_cast<unsigned long>(bgCounters_.cCompletes),
          kBStateNames[static_cast<uint8_t>(backgroundBuildState_)], backgroundBuildSpineIndex_,
          lastRenderStats.embeddedStyle ? 1 : 0, backgroundBorrowActive_ ? 1 : 0,
          static_cast<unsigned>(backgroundPreemptCount_),
          (preRenderedPage.ready && preRenderedPage.spineIndex == currentSpineIndex) ? 1 : 0, backgroundBuildPercent_,
          static_cast<unsigned long>(esp_get_free_heap_size()),
          static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
  checkHeapIntegrity("idle_5s");
#endif
}

void EpubReaderActivity::runDeferredGrayscalePass() {
  // Guard: do not start the AA pass while the render task is still inside
  // completeDisplay() — both paths touch the SPI display bus and must not
  // run concurrently. isRefreshPending() is true from triggerDisplay() until
  // completeDisplay() clears it; when it returns false the render task has
  // finished all post-waveform SPI work and it is safe to issue new SPI writes.
  if (RenderLock::peek()) {
    return;
  }
  // Serialize both the guard reads and deferred AA with the render task. Reading
  // the shared_ptr itself before taking this lock is a C++ data race even when
  // the same conditions are checked again afterwards.
  RenderLock lock;
  if (!pendingGrayscale_.active || !pendingGrayscale_.page || renderer.isRefreshPending()) {
    return;
  }
  if (dropStagedWorkIfPositionMoved("deferred AA")) {
    return;  // the page this AA belongs to is no longer the one being read
  }
  // Full clock for the pass, as for the Background-B/C build slices. Usually redundant — the AA
  // pass is normally owed within IDLE_DOWNCLOCK_MS of the page turn that armed it, so the idle
  // saver has not downclocked yet (device trace 2026-08-07: AA ran ~1.7 s after the button press,
  // at 160 MHz). It matters in the case this pass is built around: AA self-gates on
  // !isRefreshPending(), and on X3 that stays asserted for the whole multi-second waveform, so a
  // HALF or full refresh can defer AA past the 3 s threshold and into low-power mode.
  // Taken after the early returns above so the idle ticks (the overwhelmingly common case) never
  // toggle the clock, and safe to take here because the render lock is already held, which the
  // render task's own per-render power lock also requires. The waveform waits this pass triggers
  // still downclock normally: they run on this same task, so enterWaveformWait() sees its own
  // lock owner rather than a foreign one.
  HalPowerManager::Lock powerLock;
  // The AA pass is the largest window in the reader with no heap sampling in it: 200-450 ms of
  // plane rendering plus a grayscale replay, all on the loop task. It is the prime suspect for
  // the unattributed Min Free watermark, so bracket it.
  logReaderMemSnapshot("aa_begin");
  pendingGrayscale_.active = false;
  const int fontId = pendingGrayscale_.fontId;
  const int marginLeft = pendingGrayscale_.marginLeft;
  const int contentTop = pendingGrayscale_.contentTop;
  const PageGrayPass::Covers covers = pendingGrayscale_.covers;
  const bool picturesGray = pendingGrayscale_.picturesGray;
  const Page* pagePtr = pendingGrayscale_.page.get();
  // This pass runs ON the loop task, so while it is in flight no input is sampled or dispatched
  // at all (measured: 1237 ms max loop duration on X3; a measurement at full clock on X3
  // 2026-08-07 showed ~530 ms — planes 133 + gray 230 + restore 49). The plane render therefore
  // aborts per element, and a bailed plane forces the pass to abort regardless of what the
  // predicate says — never let a partially drawn plane reach the panel.
  bool planeAborted = false;
  const OverlayFullToneScope fullTone(covers.pictures);
  const auto gt = renderer.renderGrayscalePlanesSequential(
      [&](GfxRenderer::RenderMode) {
        if (!PageGrayPass::drawPlane(*pagePtr, renderer, fontId, marginLeft, contentTop, covers)) planeAborted = true;
      },
      [&] { return planeAborted || aaPreemptedByNavigation(); });
  logReaderMemSnapshot("aa_after_planes");
  pendingGrayscale_.page.reset();
  logReaderMemSnapshot("aa_end");
  LOG_DBG("ERS", "Deferred AA%s%s: planes=%lums gray=%lums restore=%lums", covers.text ? "" : " (pictures only)",
          gt.aborted ? " ABORTED" : "", gt.planesMs, gt.displayMs, gt.restoreMs);
  if (!gt.aborted && picturesGray) pictureGrayOnGlass_ = true;
  // The page a build drew has its gray, asked for while the build goes on: the build's end leaves it as it is.
  if (!gt.aborted && buildPageOnScreen_.gray == BuildPageGray::Gray::Asked) {
    buildPageOnScreen_.gray = BuildPageGray::Gray::Shown;
  }
  checkHeapIntegrity("after_deferred_aa");
  // The page is on the panel with its grey levels: nothing reads its glyphs until the next render,
  // which prewarms them again. Freed before the pre-render below is requested, so it can start.
  releasePageGlyphArena("the AA pass");
  // The AA cleanup just reseeded frameBuffer from frameBufferActive (the current page),
  // so the buffer state is now correct for a pre-render. Whoever armed this pass left the next
  // page's pre-render to it: an update asked for before the pass would abort it, and render()
  // holds a PreRender pass off while the gray is owed. Ask whenever one waits, whatever the panel
  // does by now: usesDeferredAa() is true for the first page after Dark Mode, drawn while the
  // polarity change is still owed to the panel, and false once that page is out. Asked here, the
  // pre-render of that page never ran on an X4 Pro, and with it the look-ahead (lookAheadMayRun()).
  if (pendingPreRender) requestUpdate();
}

uint32_t EpubReaderActivity::preRenderMinFreeHeap(const bool inkOnly) const {
  const uint32_t floor = PreRenderGate::minFreeHeap(preRenderCostMax_, lastPageDrewMisses_ ? preRenderMissCostMax_ : 0);
  if (releasedPageArenaBytes_ == 0) return floor;
  // An ink-only pre-render keeps half the 2-bit bytes the last page's arena held.
  const uint32_t arena = inkOnly ? releasedPageArenaBytes_ / 2 : releasedPageArenaBytes_;
  return std::max<uint32_t>(floor, PRE_RENDER_BASE_COST_BYTES + PRE_RENDER_TROUGH_BYTES + arena);
}

bool EpubReaderActivity::inkOnlyPrerenderAvailable() const {
  if (renderer.supportsGrayFrame()) return false;
  const int fontId = getEffectiveReaderFontId();
  const auto it = renderer.getSdCardFonts().find(fontId);
  return it != renderer.getSdCardFonts().end() && it->second && it->second->hasTwoBitBitmaps() &&
         renderer.fontBaseScale(fontId).isOne();
}

bool EpubReaderActivity::pageDrawsUnscaled(const Page& page) {
  for (const auto& element : page.elements) {
    if (element->getTag() != TAG_PageLine) return false;  // tables, images: not worth proving
    const TextBlock* block = static_cast<const PageLine*>(element.get())->getBlock();
    if (block && !block->drawsUnscaled()) return false;
  }
  return true;
}

void EpubReaderActivity::releasePageGlyphArena(const char* after) {
  FontCacheManager* fontCache = renderer.getFontCacheManager();
  if (!fontCache) return;
  const size_t freed = fontCache->releaseLargeSdPageArenas(PAGE_ARENA_RELEASE_MIN_BYTES);
  // The latest page's: the next page is likely to need an arena of about the same size.
  releasedPageArenaBytes_ = static_cast<uint32_t>(freed);
  if (freed > 0) {
    LOG_DBG("ERS", "Released the %u B page glyph arena after %s", static_cast<unsigned>(freed), after);
  }
}

Section::BuildParams EpubReaderActivity::makeSectionBuildParams() const {
  const RenderLayout layout = computeRenderLayout();
  Section::BuildParams p;
  p.fontId = getEffectiveReaderFontId();
  const LineSpacing lineSpacing = getEffectiveLineSpacing();
  p.lineCompression = lineSpacing.compression;
  p.bookLineHeightFloor = lineSpacing.bookFloor;
  p.lineHeightEmPx = lineSpacing.emPx;
  p.extraParagraphSpacing = getEffectiveExtraParagraphSpacing();
  p.paragraphIndent = SETTINGS.paragraphIndent;
  p.textSpacing = textSpacingOf(settings_);
  p.paragraphAlignment = getEffectiveParagraphAlignment();
  p.viewportWidth = layout.viewportWidth;
  p.viewportHeight = layout.viewportHeight;
  p.hyphenationEnabled = getEffectiveHyphenation();
  if (epub) p.hyphenationLayoutKey = Hyphenator::layoutKey(epub->getLanguage(), p.hyphenationEnabled);
  p.widowOrphanControl = SETTINGS.widowOrphanControl != 0;
  p.pageFill = SETTINGS.pageFill != 0;
  p.fontSizeNormalization = getEffectiveFontSizeNormalization();
  p.embeddedStyle = lastRenderStats.embeddedStyle;
  if (p.fontSizeNormalization && p.embeddedStyle) {
    p.bodySizePct = bookBodySizePct_;
    p.measureBodySize = bodySizeUndecided_;
  }
  p.bionicReadingEnabled = getEffectiveBionicReading();
  // The SETTING, nothing else. Availability is guaranteed by construction: a preview-enabled
  // build resolves the note text its own spine needs before it lays out a single line (see
  // Section::resolveInlineFootnotePreviews), so this key can never describe a page cache that
  // says "previews on" while showing bare markers. It used to be ANDed with "is the book-level
  // cache ready", which meant the key flipped mid-session and dragged a rebuild behind it.
  p.inlineFootnotePreviews = getEffectiveInlineFootnotePreviews();
  p.verticalText = getEffectiveVerticalText();
  p.codeStyle = epub && epub->format() == BookFormat::Markdown;
  p.imageRendering = lastRenderStats.imageRendering;
  p.fontSizeLadder = buildReaderFontSizeLadder(p.fontId);
  const uint8_t pointSize = static_cast<uint8_t>(settings_.value(Field::FontSize));
  if (epub) {
    buildBookFontFamilies(bookFontFamilies_, epub->getCachePath(), p.fontId, pointSize);
    p.fontFamilies = &bookFontFamilies_;
  }
  buildBackupFonts(backupFonts_, p.fontId, pointSize);
  p.backupFonts = &backupFonts_;
  return p;
}

bool EpubReaderActivity::adoptBuiltBodySize(const Section& built) {
  if (!bodySizeUndecided_ || !epub) return false;
  const BodySize::Sample& sample = built.bodySizeSample();
  if (sample.pct == 0) {
    if (sample.chars != 0) {
      LOG_DBG("ERS", "Body size: %lu characters of running text in this build, too few to decide",
              static_cast<unsigned long>(sample.chars));
    }
    return false;
  }
  BodySize::record(epub->getCachePath(), sample.pct);
  bodySizeUndecided_ = false;
  LOG_INF("ERS", "Body size %u%%, decided by a build of %lu characters of running text",
          static_cast<unsigned>(sample.pct), static_cast<unsigned long>(sample.chars));
  if (sample.pct == bookBodySizePct_) return false;
  // The chapters so far were laid out at the old size; their caches miss now (the size is in their key), and the one
  // on screen is laid out again.
  bookBodySizePct_ = sample.pct;
  return true;
}

bool EpubReaderActivity::settleForScreen(const char* screen) {
  auto owedLayout = owedLiveLayout();
  {
    RenderLock lock(*this);
    // Another screen opens over the live bars (a global action, the light drawer): they come down without their result
    // but for what they show as changed, and the page is drawn afresh when that screen closes.
    applyLiveBarsToggles();
    dismissLiveBars();
    dismissLiveNote();
    prepareForOverlay(screen);
    saveStarsOfOpenBook();  // as the settings below: a restart under the screen skips onExit()
  }
  // As when the bars close and then open a screen (onReaderBarsClosed). True: the book opens again, without the screen.
  if (owedLayout && applyReaderLayout(owedLayout->change, owedLayout->fontAtEntry()) == LayoutApplied::BookReopens) {
    afterReopen_.screenGaveWay = true;
    return true;
  }
  saveOwedSettings();  // loop() does not run under the screen, which may end in a restart (a Wi-Fi session's)
  return false;
}

void EpubReaderActivity::startActivityForResult(std::unique_ptr<Activity>&& activity,
                                                ActivityResultHandler resultHandler) {
  if (settleForScreen(activity ? activity->getName().c_str() : "<null>")) return;
  // What prepareForOverlay() dropped can be staged again before the screen covers the page: the push waits for the end
  // of this loop pass (navigation is queued), and the reader runs until then. Opened by an action dispatched from
  // main.cpp (a double or long press, a gesture), which runs before ActivityManager::loop(), the reader's own loop()
  // still runs on this tick: it finds no event and hands the pass to the background work, whose Background-A re-arm
  // (stepBackgroundSectionBuild) passes its #354 gate -- the page drawn last is still the current one, under the screen
  // about to cover it -- and arms the pre-render again. The render the screen's return asks for was then classified as
  // that pre-render: it drew the next page off-screen and shipped nothing, so the screen stayed on the panel (the shape
  // of #351; Quick Overrides on a double press, X3 2026-12-02, 4 runs in 5). So the work staged for the page is dropped
  // again when the screen closes, before its result is handled: whatever armed it, the page it was for is not on the
  // panel, and the return's render is a Normal pass that draws it.
  Activity::startActivityForResult(std::move(activity),
                                   [this, handler = std::move(resultHandler)](const ActivityResult& result) {
                                     {
                                       RenderLock lock(*this);
                                       dropStagedPageWork("Screen closed");
                                       // A page or an Indexing popup a running build drew once is under that screen.
                                       oweBuildPageAfterOverlay();
                                     }
                                     if (handler) handler(result);
                                   });
}

// See the header: B's borrow must not outlive the reader being the top activity, or every redraw the child makes runs
// a HALF waveform. No-op unless B currently holds the block.
//
// endBackgroundBorrow() rather than resetBackgroundBuild(): the former discards only a build that is still live, and
// keeps a COMPLETED one for buildSection() to adopt. Resetting would throw that finished section away and make the
// next page turn rebuild it — paying for the refresh fix with a page-turn stall.
//
// Under the render lock, like every other endBackgroundBorrow() call site. This runs on the loop task, and the render
// task calls the same function from recoverSecondaryBufferIfNeeded() at the top of every render(). Its
// `if (!backgroundBorrowActive_) return;` is a plain bool, not a guard against concurrency: unlocked, both tasks pass
// it and both run the teardown — double-destroying backgroundSection_ and buildScratch_ (two frees into TLSF, which
// corrupts the free list and hangs a later malloc) while returnSecondaryBuffer() memcpy's 48 KB into a framebuffer the
// render task is using.
void EpubReaderActivity::prepareForOverlay(const char* overlay) {
  if (backgroundBorrowActive_) {
    LOG_INF("ERS", "Overlay '%s' opening; returning Background-B's borrowed buffer so its refreshes stay fast",
            overlay);
  }
  // Not a preemption. backgroundPreemptCount_ measures one specific thing — a build that keeps losing the race
  // against page turns — and BG_BUILD_MAX_PREEMPTIONS (2) makes B abandon the spine to the foreground once it is hit.
  // An overlay opening says nothing about whether the parse fits between two turns, so letting it burn that budget
  // would mean two visits to the reader menu permanently demote the next section to a blocking Background-C build with
  // its popup. So it is not counted: B resumes with exactly the budget it had.
  endBackgroundBorrow(/*preemption=*/false);
  // The child draws over the page, so nothing staged for this screen survives it: the owed deferred AA of the page on
  // it, and a queued or finished pre-render of the next page (it lives in the write framebuffer, which the child draws
  // into). Left armed, the render that follows the child's return was classified as that pre-render and drew nothing
  // -- the menu stayed on screen until the next page turn (X3 run 23: a lane redraw finished 11 ms before the menu
  // press, arming the pre-render, which the heap floor then skipped). Dropped, that render is a Normal pass that
  // redraws the page and stages its AA afresh.
  dropStagedPageWork(overlay);
}

void EpubReaderActivity::dropStagedPageWork(const char* by) {
  if (pendingGrayscale_.active || pendingPreRender || usePreRenderedBuffer || preRenderedPage.ready) {
    LOG_DBG("ERS", "%s: dropping the%s%s%s staged for the page", by, pendingGrayscale_.active ? " deferred AA" : "",
            pendingPreRender ? " pre-render request" : "", preRenderedPage.ready ? " pre-rendered page" : "");
  }
  pendingGrayscale_ = {};
  pendingPreRender = false;
  usePreRenderedBuffer = false;
  preRenderedPage = {};
  preRenderedPlanesStaged_ = false;
}

void EpubReaderActivity::suspendBackgroundWork() {
  {
    // Under the render lock, like every other borrow teardown: the render task
    // calls endBackgroundBorrow() from the top of every render(), and two
    // unlocked teardowns double-free the same Section.
    RenderLock lock(*this);
    if (backgroundWorkSuspended_) return;
    backgroundWorkSuspended_ = true;
    // The page on the panel back in the write buffer, where the next one was pre-rendered. Before the borrow is given
    // back: the secondary comes back as a copy of the write buffer, and what is painted over the page takes it from
    // there (openFootnoteSheet). The footnote sheet stood on the next page while the next chapter was built (X3).
    if (preRenderedPage.ready) redrawVisibleFrame();
    // endBackgroundBorrow(), NOT resetBackgroundBuild(). This releases what is
    // actually large — the lent 48 KB region and the build arena inside it —
    // and aborts only a build that is still live, which is resumable by design:
    // abortSectionBuild() keeps a completed extraction, so the retry skips the
    // inflate. A build that already FINISHED is left alone. Its Section is a
    // few hundred bytes of page-offset LUT, and the work itself is not in RAM
    // at all: the cache file on the card is the durable artifact, which is why
    // the look-ahead's own Probe state discards the Section object the moment
    // loadSectionFile() finds the file. Dropping it here would free nothing
    // worth having and cost the next visit a needless re-open.
    // Not a preemption, for the same reason as in startActivityForResult: an
    // overlay opening says nothing about whether the parse fits between two
    // page turns, so it must not burn the budget that makes B abandon a spine.
    endBackgroundBorrow(/*preemption=*/false);
    // Discard the pre-rendered next page: it lives in the WRITE framebuffer
    // (renderPageContentOnly draws there, not into the secondary), which is exactly
    // what the overlay is about to draw over.
    preRenderedPage = {};
  }
  LOG_INF("ERS", "Background work suspended for an overlay (dictionary, search)");
}

void EpubReaderActivity::resumeBackgroundWork() {
  {
    RenderLock lock(*this);
    if (!backgroundWorkSuspended_) return;
    backgroundWorkSuspended_ = false;
  }
  // Nothing to restart explicitly: the look-ahead re-probes from Probe on the
  // next loop() and the pre-render re-arms on the next render().
  LOG_INF("ERS", "Background work resumed");
}

void EpubReaderActivity::resetBackgroundBuild() {
  endBackgroundBorrow();       // returns the lent buffer (and aborts the build) if B held it
  backgroundSection_.reset();  // ~Section aborts a partial build and deletes its partial file
  backgroundBuildSpineIndex_ = -1;
  backgroundBuildNeedsResolve_ = false;
  backgroundBuildGateCheckMs_ = 0;
  backgroundBuildState_ = BackgroundBuildState::Probe;
  backgroundBuildPercent_ = -1;
  backgroundPreemptCount_ = 0;
  backgroundStoppedAfterAbandon_ = false;
  backgroundPreemptedStayMs_ = 0;
  backgroundImageYields_ = 0;
  backgroundBuildStarved_ = false;
  backgroundSecondTry_ = false;
}

bool EpubReaderActivity::beginBackgroundBorrow() {
  if (backgroundBorrowActive_ || secondaryBorrowed_ || !backgroundSection_) {
    return false;  // already lent (to B or to C) — never two arenas over one region
  }
  // Lent as ScratchLend's are, but held across ticks. Nothing draws while a quiet borrow is out (every render gives it
  // back before it draws, an overlay suspends the work first), so it keeps the page on the glass unless a pre-render
  // waits in the framebuffer (quietLendKeeps). Where a FAST reads the controller's previous-frame plane (the X4's RED),
  // the lend writes the frame on the glass there first if the plane does not hold it; what lets a build-through keep
  // its pages FAST (beginBuildThrough). The gate still asks whether that held at the lend: on such a panel, with the
  // secondary holding the frame on the glass. Not the PSRAM arena, which takes no frame.
  const bool seedRed = BuildThroughGate::seedsRed(buildThroughPanel(), renderer.secondaryHoldsFrameOnScreen());
  const bool keepsPage = quietLendKeeps() == ScratchLend::Keeps::PageStaysOnGlass;
  size_t borrowedSize = 0;
  uint8_t* borrowed = renderer.lendScratch(
      keepsPage ? HalDisplay::LendKeeps::DisplayedFrame : HalDisplay::LendKeeps::WriteBuffer, &borrowedSize);
  if (!borrowed) {
    return false;  // no secondary buffer to lend (X3 baseline, or already released for a C build)
  }
  buildScratch_ = makeUniqueNoThrow<BuildArena>(borrowed, borrowedSize);
  if (!buildScratch_ || !buildScratch_->valid()) {
    buildScratch_.reset();
    // Cannot fail: the region never entered the heap. Nothing was drawn.
    renderer.endScratchLend(keepsPage ? HalDisplay::WriteBufferHolds::DisplayedFrame
                                      : HalDisplay::WriteBufferHolds::Unknown);
    return false;
  }
  backgroundSection_->setExternalBuildScratch(buildScratch_.get());
  secondaryBorrowed_ = true;
  backgroundBorrowActive_ = true;
  backgroundRedSeeded_ = seedRed;
  backgroundSeedFrame_ = renderer.framesShipped();
  backgroundLendKeptPage_ = keepsPage;
  backgroundDrewWhileLent_ = false;
  // Mark AA unavailable while the block is away (renderContents gates on this as well as on
  // hasSecondaryBuffer). Unlike the Background-C borrow this does NOT opt in to single-buffer fast
  // differential: no refresh runs during a quiet borrow, since every render calls
  // recoverSecondaryBufferIfNeeded() first, which hands the block back before the pass draws; if
  // one ever did slip through, an un-opted-in FAST downgrades to HALF (slow, correct). A
  // build-through, whose pages do draw while B holds the block, opts in (beginBuildThrough).
  secondaryBufferDegraded_ = true;
  // What this build will really cost: the heap's low point while it holds the buffer, read back
  // in endBackgroundBorrow(). The allocator tracks it from here (it is a global setting, so the
  // [MEM] ticks' "Min Free" shows the same local low until the buffer goes back).
  backgroundBorrowFreeAtStart_ = static_cast<uint32_t>(esp_get_free_heap_size());
  backgroundHeapLowTracked_ = heap_caps_monitor_local_minimum_free_size_start() == ESP_OK;
  LOG_INF("ERS", "Background-B: borrowed secondary buffer for spine %d build (%u bytes, free=%lu contig=%lu)",
          backgroundBuildSpineIndex_, static_cast<uint32_t>(borrowedSize),
          static_cast<unsigned long>(esp_get_free_heap_size()),
          static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
  return true;
}

bool EpubReaderActivity::beginBackgroundRelease() {
  if (backgroundBorrowActive_ || secondaryBorrowed_ || !backgroundSection_) return false;
  // The next page staged in the write buffer goes: that buffer takes the frame on the glass (HalDisplay), which is then
  // the only copy of it.
  if (preRenderedPage.ready) redrawVisibleFrame();
  dropStagedPageWork("Second try");
  // As before a build the reader waits for (compileSectionCache): the heap's room for the chapter.
  renderer.clearFontAccumulation();
  renderer.releaseFontKernClasses();
  if (FontCacheManager* fontCache = renderer.getFontCacheManager()) fontCache->clearCache();
  const uint32_t freeBefore = esp_get_free_heap_size();
  if (renderer.hasSecondaryBuffer()) renderer.releaseSecondaryBuffer();
  const bool released = !renderer.hasSecondaryBuffer();
  if (!released) return false;
  // Nothing is drawn while the build runs: a render takes the memory back first (recoverSecondaryBufferIfNeeded). For
  // the pages after it, should the buffer stay away.
  renderer.setSingleBufferFastDiff(true);
  secondaryBufferDegraded_ = true;
  backgroundBorrowActive_ = true;
  backgroundReleased_ = true;
  noRestartSpine_ = currentSpineIndex;
  backgroundBorrowFreeAtStart_ = static_cast<uint32_t>(esp_get_free_heap_size());
  backgroundHeapLowTracked_ = heap_caps_monitor_local_minimum_free_size_start() == ESP_OK;
  LOG_INF("ERS", "Background-B: released secondary buffer for spine %d (free %lu->%lu contig=%lu)",
          backgroundBuildSpineIndex_, static_cast<unsigned long>(freeBefore),
          static_cast<unsigned long>(backgroundBorrowFreeAtStart_),
          static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
  return true;
}

void EpubReaderActivity::endBackgroundBorrow(const bool preemption) {
  if (!backgroundBorrowActive_) {
    return;
  }
  // Order matters: the build allocates INSIDE the region being handed back, so it must be torn
  // down first. ~Section aborts the in-flight build (releasing into the arena) and deletes the
  // partial cache file; the book-keyed inflated-HTML cache survives when phase (a) completed,
  // so a later attempt skips re-inflation (see Section::abortSectionBuild).
  const bool buildWasLive = backgroundSection_ && backgroundSection_->hasActiveBuild();
  if (backgroundSection_) {
    backgroundSection_->setExternalBuildScratch(nullptr);
    // Only a LIVE build still points into the region. A finished one tore its state down in
    // stepSectionBuild (buildState_.reset() before Done/Failed), so the Section is arena-free
    // and worth keeping — buildSection() can still adopt it as a completed target.
    if (buildWasLive || backgroundReleased_) {
      backgroundSection_.reset();
    }
  }
  buildScratch_.reset();
  // Before the buffer comes back: on its way out of a tight heap, that drops B's work, and would end the borrow again.
  backgroundBorrowActive_ = false;
  bool home = true;
  if (std::exchange(backgroundReleased_, false)) {
    home = reallocSecondaryEvictingCaches();
    if (home) {
      renderer.setSingleBufferFastDiff(false);
      noRestartSpine_ = -1;
    } else {
      LOG_ERR("ERS", "Background-B: the secondary buffer did not come back (free=%lu); reading on without it",
              static_cast<unsigned long>(esp_get_free_heap_size()));
    }
    preRenderRearmSpine_ = -1;  // the next page staged before was given up for the build
  } else {
    // Cannot fail: the region never entered the heap. A borrow that kept the page comes back as the frame on the glass
    // unless a build-through page was drawn while it was out.
    const bool pageStayed = backgroundLendKeptPage_ && !backgroundDrewWhileLent_;
    renderer.endScratchLend(pageStayed ? HalDisplay::WriteBufferHolds::DisplayedFrame
                                       : HalDisplay::WriteBufferHolds::Unknown);
  }
  if (backgroundBuildThroughFastDiff_) {
    renderer.setSingleBufferFastDiff(false);
    backgroundBuildThroughFastDiff_ = false;
  }
  backgroundBuildThrough_ = false;
  backgroundRedSeeded_ = false;
  backgroundLendKeptPage_ = false;
  backgroundDrewWhileLent_ = false;
  secondaryBorrowed_ = false;
  secondaryBufferDegraded_ = !home;
  backgroundBuildPercent_ = -1;
  // A build that was still live has been discarded: count the preemption and re-probe the target
  // (phase (a) may have banked the inflated HTML, so the retry can be much cheaper). The counter
  // is deliberately NOT reset here — it is what stops this from looping forever on a spine whose
  // parse cannot fit between two page turns.
  if (buildWasLive) {
    if (preemption) {
      backgroundPreemptCount_++;
      const auto stayMs = static_cast<uint32_t>(millis() - backgroundBorrowActivityMs_);
      backgroundPreemptedStayMs_ = std::max(backgroundPreemptedStayMs_, stayMs);
    }
    backgroundBuildState_ = BackgroundBuildState::Probe;
    backgroundBuildGateCheckMs_ = 0;
  }
  uint32_t lowWhileLent = 0;
  if (backgroundHeapLowTracked_) {
    lowWhileLent = static_cast<uint32_t>(esp_get_minimum_free_heap_size());
    heap_caps_monitor_local_minimum_free_size_stop();
    backgroundHeapLowTracked_ = false;
  }
  LOG_INF("ERS", "Background-B: %s secondary buffer (spine %d, %s, preemptions=%u; heap %lu at start, %lu lowest)",
          home ? "returned" : "ended without the", backgroundBuildSpineIndex_,
          buildWasLive ? "build discarded" : "no build live", static_cast<unsigned>(backgroundPreemptCount_),
          static_cast<unsigned long>(backgroundBorrowFreeAtStart_), static_cast<unsigned long>(lowWhileLent));
  // A status refresh (clock minute, battery step) was held back while the buffer was lent; the
  // buffer is home, so draw it now. Not when a render is what took the buffer back: render()
  // clears the flag before it gets here, since it redraws the status bar anyway.
  if (statusRefreshDeferred_) {
    statusRefreshDeferred_ = false;
    requestUpdate();
  }
}

void EpubReaderActivity::yieldBackgroundBorrowToImages(const char* to) {
  if (!backgroundBorrowActive_) return;
  LOG_INF("ERS", "Background-B: giving the buffer back to %s (spine %d, yield %u of %u)", to,
          backgroundBuildSpineIndex_, static_cast<unsigned>(backgroundImageYields_ + 1),
          static_cast<unsigned>(LaneBeforeBuild::kMaxYields));
  endBackgroundBorrow(/*preemption=*/false);  // a yield instead (LaneBeforeBuild)
  backgroundImageYields_++;
}

bool EpubReaderActivity::beginSecondTry(const uint32_t borrowFreeFloor) {
  const std::optional<SecondTry::Memory> memory = secondTry_.memoryNow(
      renderer,
      [this] {
        if (preRenderedPage.ready) redrawVisibleFrame();
      },
      [this, borrowFreeFloor] {
        return !secondaryBorrowed_ && esp_get_free_heap_size() >= borrowFreeFloor &&
               heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT) >=
                   BG_BUILD_BORROW_MIN_CONTIG_HEAP_BYTES - LARGEST_FREE_BLOCK_SLACK;
      });
  if (!memory) return false;
  const bool lent = *memory == SecondTry::Memory::Lent;
  if (!section->beginTry()) {
    secondTry_.drop();
    return false;
  }
  if (!(lent ? beginBackgroundBorrow() : beginBackgroundRelease())) {
    section->takeBackTry();
    return false;
  }
  // Picture headers an earlier build had no memory to read: known before the build starts, it has nothing to wait for
  // (compileSectionCache). In the lent buffer, or in the hole the released one left.
  if (const EpubImageManifest* manifest = epub->getImageManifest(); manifest && manifest->hasPending()) {
    epub->persistImageManifest(buildScratch_.get());
    if (buildScratch_) buildScratch_->reset();
  }
  LOG_INF("ERS", "Section %d: second try behind page %d of %u, secondary buffer %s", currentSpineIndex,
          section->currentPage + 1, section->pageCount, lent ? "lent" : "released");
  return true;
}

bool EpubReaderActivity::secondTryDue() const {
  if (!secondTry_.owed(currentSpineIndex) || heldLayout_) return false;
  // On the chapter's last pages the reader is about to need the next one, which goes first. Not where this one is cut
  // short: there the reader needs the rest of it.
  return section->isTruncatedCache() || !nearChapterEndForBuildThrough() || backgroundNextSettled_ ||
         backgroundPausedForChapter_ || nextReadingSpine() >= epub->getSpineItemsCount();
}

void EpubReaderActivity::finishSecondTry(const Section::BuildStep step) {
  backgroundBuildPercent_ = -1;
  Section& built = *backgroundSection_;
  const bool done = step == Section::BuildStep::Done;
  // The build is gone, and its memory free: picture headers it had to leave out are read now, and it is made once more
  // with them. As for the builds the reader waits for (afterCurrentSectionSlice, compileSectionCache).
  if (buildScratch_) buildScratch_->reset();
  const bool imageHeadersResolved = epub->persistImageManifest(buildScratch_.get());
  if (done && built.isImageHeaderDegraded() && imageHeadersResolved) {
    LOG_INF("ERS", "Section %d: image headers resolved after the second try; building once more", currentSpineIndex);
    built.dropLayout();
    return;  // the next slice begins it, in the same memory
  }

  const bool better = done && SecondTry::better(built, *section);
  const bool whole = done && !built.isTruncatedCache() && ChapterRebuilds::lacksOf(built) == 0;
  const uint16_t pages = built.pageCount;
  const Section::Held held = built.held();
  if (done && !better) built.discardBuild();
  if (done && adoptBuiltBodySize(built)) {
    relayoutPending_ = true;
    preRenderedPage = {};
    requestUpdate();
  }
  // The buffer first, before anything else takes memory: what is noted now would lie in the hole it left.
  backgroundSection_.reset();
  endBackgroundBorrow(/*preemption=*/false);

  LOG_INF("ERS", "Section %d: second try %s, %u pages (had %u)%s", currentSpineIndex, done ? "done" : "failed",
          static_cast<unsigned>(pages), section->pageCount,
          !better ? "; what there is stays" : (whole ? "; shown from the next turn on" : "; better, not whole"));
  secondTry_.ended(better && whole);
  if (better) {
    heldLayout_ = held;
    // With the power gone before the new layout has its place, the chapter is tried again.
    section->takeBackTry();
    // Its pages have other numbers: the place is saved as its text, for a book opened next in the new layout.
    pendingProgressSave.pending.store(false, std::memory_order_relaxed);
    const auto page = static_cast<uint16_t>(section->currentPage);
    saveProgress(currentSpineIndex, section->currentPage, section->pageCount, section->getParagraphIndexForPage(page),
                 shownProgress(), readingPlace());
    SerialTestApi::noteBuildDone(currentSpineIndex, pages);
  } else if (!secondTry_.owed(currentSpineIndex)) {
    section->endTry();
    noteIfCutShort();
  }
  backgroundBuildState_ = BackgroundBuildState::Probe;
  backgroundBuildGateCheckMs_ = 0;
  backgroundPreemptCount_ = 0;
}

void EpubReaderActivity::settleHeldLayout() {
  if (!heldLayout_) return;
  const Section::Held held = *std::exchange(heldLayout_, std::nullopt);
  const bool placed = Section::takePlace(*epub, held);
  // The file there was may be cut short, and a turn past its end would leave the chapter. Built once more before its
  // page, as without a page to show first: that build is read from where it lies if the card does not move it either.
  if (!placed) chapterRebuilds_.owe(held.spine);
  imageWarmCleanSpine_ = -1;  // looked at in the pages of the layout before
  LOG_INF("ERS", "Section %d: the second try's layout %s", held.spine,
          placed ? "takes its place" : "did not get its place; the chapter is built once more");
}

void EpubReaderActivity::stepBackgroundSectionBuild() {
  // B does SD I/O only, no SPI — but it must not contend with the render task for the
  // render lock while a waveform (or a render) is in flight: a blocked loop task cannot
  // service input. Skip the tick instead; idle ticks are plentiful while the user reads.
  // Note RenderLock::peek() returns true when the mutex is HELD (busy), not when free.
  if (RenderLock::peek()) {
    return;
  }
  // One lock for the whole step: every branch below touches the SD (even discarding a
  // stale build removes its partial file) and the parse slice reads glyph metrics from
  // the shared renderer, so all of it must be serialised against the render task.
  RenderLock lock;
  if (!lookAheadMayRun()) {
    return;
  }

  // B no longer has to wait for footnotes.bin. makeSectionBuildParams() now keys the variant on
  // actual preview availability, so a build started before the gather is cached under the
  // previews-OFF hash rather than masquerading as preview-enabled. Background A keeps priority:
  // pendingPreRender clears whether or not it produced a ready page.

  // Background A re-arm (one retry per displayed page): A's pass runs right after the
  // page render, while the deferred AA still holds the just-rendered page (~10 KB) —
  // its heap floor (preRenderMinFreeHeap) can refuse at that moment (first seen as
  // 55.9 KB free against what was then a 56 KB floor) and nothing retries it. Done HERE, under the render lock, because
  // it dereferences section state the render task mutates — an earlier unlocked version in serviceBackgroundWork()
  // raced buildSection's reassignment of `section`. B keeps waiting behind pendingPreRender until the retry has run,
  // preserving A's priority.
  //
  // Only for the page ON SCREEN. A navigation dispatched from main.cpp (double/long press, gesture)
  // moves the position and requests its render on this same tick, before the render task has run;
  // arming here then made that render a PreRender pass, which draws the page after the new one
  // off-screen and never flushes — the panel stayed on the old page (issue #351). The render that
  // draws the new page arms its own pre-render. The same holds for a live overlay closed on this
  // tick (overlayLeftOnPanel_): the page is the current one, but the panel still shows the overlay
  // over it until the pass the close asked for has drawn it (#1117). And for a redraw of the page
  // itself, asked for on this tick (Refresh Screen, the panel at rest): mayArmPreRender().
  const uint32_t preRenderFree = esp_get_free_heap_size();
  // Everything except the heap floor, so the floor can be reported on its own. Pre-render is a
  // nice-to-have (page-turn latency), not correctness — but a floor that rejects it constantly is
  // still evidence the floors are mistuned.
  const bool preRenderWanted =
      !preRenderedPage.ready && !backgroundBuildThrough_ && !backgroundReleased_ && !heldLayout_ &&
      section->currentPage + 1 < section->pageCount && mayArmPreRender() &&
      (preRenderRearmSpine_ != currentSpineIndex || preRenderRearmPage_ != section->currentPage);
  const uint32_t preRenderFloor = preRenderWanted ? preRenderMinFreeHeap(inkOnlyPrerenderAvailable()) : 0;
  if (preRenderWanted && preRenderFree < preRenderFloor) {
    HEAP_GATE("preRenderArm", false, preRenderFree, preRenderFloor, 0, 0);
  }
  if (preRenderWanted && preRenderFree >= preRenderFloor) {
    preRenderRearmSpine_ = currentSpineIndex;
    preRenderRearmPage_ = section->currentPage;
    pendingPreRender = true;
    markStagedForCurrentPage();
    requestUpdate();
    return;
  }
  // Images the reader is about to reach outrank a section fifty pages away (LaneBeforeBuild): the lane looks at its
  // window first, takes the buffer back from a B build when it has a decode to do, and B takes the buffer only once
  // the lane has found nothing (WaitHeap below).
  const LaneBeforeBuild::Window laneWindow = stepImageWarmLocked();
  if (laneWindow == LaneBeforeBuild::Window::Dirty) {
    return;
  }

  const int spineCount = epub->getSpineItemsCount();
  // Re-anchor the lookahead window whenever the reading position moves (any navigation):
  // the per-target state held below is then stale, and the cursor restarts at the new +1.
  // The chapter on screen comes before those after it where it is owed a second try.
  const bool tryFirst = secondTryDue();
  if (backgroundBuildBaseSpine_ != currentSpineIndex ||
      (tryFirst != backgroundSecondTry_ && backgroundBuildState_ != BackgroundBuildState::Building)) {
    resetBackgroundBuild();
    if (backgroundBuildBaseSpine_ != currentSpineIndex) {
      backgroundPausedForChapter_ = false;  // a new chapter: B may try again
      backgroundNextSettled_ = false;
    }
    backgroundAbandonedSpine_ = -1;
    backgroundBuildBaseSpine_ = currentSpineIndex;
    backgroundBuildSpineIndex_ = tryFirst ? currentSpineIndex : currentSpineIndex + 1;
    backgroundSecondTry_ = tryFirst;
    backgroundWindowPagesBuilt_ = 0;
  }
  // The next chapter lost its build to page turns mid-chapter and was left to the foreground. On
  // the last pages a page turn no longer discards a build of it (BG_BUILD_THROUGH_PAGES), so it
  // gets one more try there. The window restarts with it: the chapters after it are cached and
  // settle for free, and their pages count against the budget again.
  if (backgroundAbandonedSpine_ == nextReadingSpine() && backgroundBuildState_ != BackgroundBuildState::Building &&
      nearChapterEndForBuildThrough()) {
    LOG_INF("ERS", "Background-B: retrying spine %d on the last pages, after it was abandoned mid-chapter",
            backgroundAbandonedSpine_);
    resetBackgroundBuild();
    backgroundBuildSpineIndex_ = backgroundAbandonedSpine_;
    backgroundAbandonedSpine_ = -1;
    backgroundWindowPagesBuilt_ = 0;
  }
  // Walk forward from currentSpineIndex+1 to the book end. The cursor advances as each target
  // settles (Settled case below); already-cached spines settle for free in Probe.
  const int firstTarget = backgroundSecondTry_ ? currentSpineIndex : currentSpineIndex + 1;
  if (backgroundBuildSpineIndex_ < firstTarget || backgroundBuildSpineIndex_ >= spineCount) {
    return;
  }
  // Page-budget gate: stop pre-building once ~BG_BUILD_LOOKAHEAD_PAGES of runway is laid out ahead
  // of the reader — the current section's unread tail plus the subsequent sections built so far.
  // Only gate at a section boundary (state==Probe, no build in flight) so a section in progress is
  // never abandoned mid-build; the runway shrinks as the reader advances, re-opening the window.
  if (backgroundBuildState_ == BackgroundBuildState::Probe && !backgroundSecondTry_) {
    // The last background build ran short of memory and was skipped: wait for the reader to
    // enter the next chapter before trying another (see backgroundPausedForChapter_). Gated here,
    // at a section boundary with no build in flight, for the same reason as the page budget
    // below: a section already in progress must never be abandoned holding the borrowed buffer.
    if (backgroundPausedForChapter_) {
      return;
    }
    const int currentTailPages = (section && section->pageCount > 0)
                                     ? std::max(0, static_cast<int>(section->pageCount) - 1 - section->currentPage)
                                     : 0;
    // A later file of the chapter on screen is built whatever the runway: the chapter counter is an
    // estimate ("~") until it is. A long text file followed by a one-page illustration kept the
    // illustration outside the budget, and the "~" with it, until the chapter's last pages (#580).
    if (currentTailPages + backgroundWindowPagesBuilt_ >= BG_BUILD_LOOKAHEAD_PAGES &&
        !chapterCounterAwaits(backgroundBuildSpineIndex_)) {
      return;
    }
  }
  const int targetSpine = backgroundBuildSpineIndex_;

  switch (backgroundBuildState_) {
    case BackgroundBuildState::Settled: {
      // Target indexed (freshly built or already cached): advance the cursor to the next
      // section. The window/navigation guard above stops the walk at the window or book end.
      const int next = targetSpine + 1;
      if (targetSpine == nextReadingSpine()) backgroundNextSettled_ = true;
      resetBackgroundBuild();
      backgroundBuildSpineIndex_ = next;
      return;  // re-probe `next` on the following tick
    }

    case BackgroundBuildState::Probe: {
      if (backgroundSecondTry_) {
        section->takeBackTry();  // of a build a page turn took away
        backgroundSection_ = std::make_unique<Section>(epub, targetSpine, renderer);
        backgroundSection_->holdBeside();
        backgroundBuildNeedsResolve_ =
            getEffectiveInlineFootnotePreviews() && !FootnotePreviews::spineResolved(epub->getCachePath(), targetSpine);
        backgroundBuildState_ = BackgroundBuildState::WaitHeap;
        return;
      }
      // One SD probe per target: if the exact cache variant already exists there is
      // nothing to pre-build.
      backgroundSection_ = std::make_unique<Section>(epub, targetSpine, renderer);
      const Section::BuildParams p = makeSectionBuildParams();
      const bool cached = backgroundSection_->loadSectionFile(p);
      // One left without the book's style for want of memory is left to the reader's entry, as every file whose build
      // ran short is.
      if (cached && !ChapterRebuilds::wantsStyle(*backgroundSection_, /*isDue=*/false)) {
        backgroundWindowPagesBuilt_ += backgroundSection_->pageCount;  // already-built runway counts toward the budget
        backgroundSection_.reset();
        backgroundBuildState_ = BackgroundBuildState::Settled;
      } else {
        // Does this spine still owe the footnote resolver? Its build then runs one extra pass
        // before the layout parse — a SAX scan of the extracted XHTML, plus a stream of any note
        // document it points at that is not banked yet — which FootnotePreviews::Resolver spreads
        // across slices like any other build work.
        //
        // B used to refuse such a spine outright and leave it to the foreground, back when that
        // pass ran to completion inside one slice. The refusal was self-perpetuating: the
        // resolved bit is only ever set BY a build, and the only spine the foreground ever builds
        // is the one the reader just entered, so every subsequent chapter stayed unresolved, B
        // refused all of them, and look-ahead was dead for the whole book (issue #211, regression
        // in 2.24). The flag no longer gates the build — it only buys the pass the heap it holds
        // across those slices, and a resolve that fails anyway is discarded below, not cached.
        backgroundBuildNeedsResolve_ =
            getEffectiveInlineFootnotePreviews() && !FootnotePreviews::spineResolved(epub->getCachePath(), targetSpine);
        backgroundBuildState_ = BackgroundBuildState::WaitHeap;
      }
      return;  // one bounded step per tick
    }

    case BackgroundBuildState::WaitHeap: {
      // Re-check at most ~1×/s: the gates walk the heap free-list, and their outcome
      // only changes when other allocations move — not per ~70 ms loop tick.
      const unsigned long now = millis();
      if (backgroundBuildGateCheckMs_ != 0 && now - backgroundBuildGateCheckMs_ < 1000UL) {
        return;
      }
      backgroundBuildGateCheckMs_ = now;
      // Give-up latch: this target has already burned its retry budget being preempted. Leave it
      // to Background-C (the reader gets the popup, exactly as before this feature), and stop: the
      // reader turns faster than a chapter builds, so the chapters after it would lose the same race,
      // each at the cost of a turn's one-pass refresh (LookAheadPause). The cursor stays here until the
      // reader pauses, or moves it by entering another chapter.
      if (backgroundPreemptCount_ >= BG_BUILD_MAX_PREEMPTIONS) {
        if (!backgroundStoppedAfterAbandon_) {
          backgroundStoppedAfterAbandon_ = true;
          LOG_INF("ERS",
                  "Background build spine=%d abandoned after %u preemptions; look-ahead stopped until a page stays "
                  "up %lu ms or the chapter changes",
                  targetSpine, static_cast<unsigned>(backgroundPreemptCount_),
                  static_cast<unsigned long>(
                      LookAheadPause::pauseMs(backgroundPreemptedStayMs_, BG_BUILD_BORROW_QUIET_MS)));
          if (targetSpine == nextReadingSpine() && !nearChapterEndForBuildThrough()) {
            backgroundAbandonedSpine_ = targetSpine;  // retried on the last pages, see above
          }
          backgroundSection_.reset();
        }
        backgroundBuildStarved_ = false;  // it waits for the reader, not for memory: still pending (CMD:IDLE)
        const auto pageUpForMs = static_cast<uint32_t>(now - std::max(lastPageTurnTime, lastPageOnScreenMs_));
        if (!LookAheadPause::readerPaused(pageUpForMs, backgroundPreemptedStayMs_, BG_BUILD_BORROW_QUIET_MS,
                                          CooperativeAbort::shouldAbortLongTask())) {
          return;
        }
        LOG_INF("ERS", "Background-B: page up for %lu ms, trying spine %d again",
                static_cast<unsigned long>(pageUpForMs), targetSpine);
        backgroundStoppedAfterAbandon_ = false;
        backgroundPreemptCount_ = 0;
        backgroundPreemptedStayMs_ = 0;
        backgroundBuildState_ = BackgroundBuildState::Probe;  // its Section went with the abandon
        backgroundBuildGateCheckMs_ = 0;
        return;
      }
      // Preferred path: build inside the BORROWED secondary framebuffer. This is what makes B
      // viable at all on the reading heap — the arena absorbs the parse working set, the inflate
      // ring and the CSS index, so the heap-backed floors below (which the ~57 KB/~24 KB reading
      // steady state cannot reach) stop being the binding constraint. Only once the reader has
      // settled on a page: the borrow costs this page's AA if a turn lands during it.
      // beginBackgroundBorrow() self-declines when there is no secondary buffer to lend (X3
      // baseline, or a Background-C build already holds it), so this needs no device split.
      // Settle check. Measured from the last page ON SCREEN, not the last page TURN:
      // lastPageTurnTime is only stamped by turns, so before the reader's first turn it still
      // holds 0 and the quiet period is vacuously satisfied — B would take the buffer moments
      // after a book's first page appeared, which is precisely when the next turn is coming.
      // max() of the two so an explicit turn still resets the window even if no render followed.
      const unsigned long lastActivityMs = std::max(lastPageTurnTime, lastPageOnScreenMs_);
      // And do not start when a button edge is already queued: the borrow would be handed back
      // on the very next loop tick, wasting the slice AND burning one of the two attempts
      // BG_BUILD_MAX_PREEMPTIONS allows before B abandons the spine. This is the same predicate
      // the image decoders bail on, so "the user is waiting" means the same thing everywhere.
      // Safe to gate B on: nothing waits on B. (Background-C must NEVER be gated this way — the
      // foreground draws mid-build pages out of C's own progress, so blocking C on a pending
      // foreground draw deadlocks: the page is never built, so the draw stays pending forever.)
      const bool inputQueued = CooperativeAbort::shouldAbortLongTask();
      // A build that still owes the footnote resolve allocates that pass out of the heap even
      // when everything else it does lives in the borrowed arena, so it needs the margin on top.
      const uint32_t borrowFreeFloor =
          BG_BUILD_BORROW_MIN_FREE_HEAP_BYTES + (backgroundBuildNeedsResolve_ ? BG_BUILD_RESOLVE_EXTRA_HEAP_BYTES : 0);
      // The next chapter, a few pages away, does not wait for a quiet window: page turns no longer
      // discard its build (see BG_BUILD_THROUGH_PAGES). On the X4 only while the buffer still holds the
      // frame on screen, which the borrow seeds RED from (beginBackgroundBorrow); else it waits as
      // any other build, and the next page put on screen makes it so again.
      const BuildThroughGate::Panel panel = buildThroughPanel();
      const bool buildThrough = targetSpine == nextReadingSpine() && nearChapterEndForBuildThrough() &&
                                (!panel.fastRefreshNeedsHostFrame ||
                                 BuildThroughGate::seedsRed(panel, renderer.secondaryHoldsFrameOnScreen()));
      // Either way B waits for the image lane: the pictures about to be read are decoded before the build may take
      // the buffer they need (LaneBeforeBuild). Not starved, the lane is a few pages from done; and asked again on the
      // next tick rather than in a second.
      if (!LaneBeforeBuild::buildMayBorrow(laneWindow)) {
        backgroundBuildStarved_ = false;
        backgroundBuildGateCheckMs_ = 0;
        return;
      }
      if (backgroundSecondTry_) {
        const bool quiet = !inputQueued && (now - lastActivityMs) >= BG_BUILD_BORROW_QUIET_MS;
        const bool begun = quiet && beginSecondTry(borrowFreeFloor);
        if (begun) {
          backgroundBorrowActivityMs_ = lastActivityMs;
          backgroundBuildState_ = BackgroundBuildState::Building;
        }
        backgroundBuildStarved_ = quiet && !begun;
        return;
      }
      if (!inputQueued && (buildThrough || (now - lastActivityMs) >= BG_BUILD_BORROW_QUIET_MS) &&
          esp_get_free_heap_size() >= borrowFreeFloor &&
          heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT) >=
              BG_BUILD_BORROW_MIN_CONTIG_HEAP_BYTES - LARGEST_FREE_BLOCK_SLACK &&
          beginBackgroundBorrow()) {
        backgroundBorrowActivityMs_ = lastActivityMs;
        if (buildThrough && beginBuildThrough()) {
          LOG_INF("ERS", "Background-B: building spine %d through page turns (page %d of %u)", targetSpine,
                  section->currentPage + 1, section->pageCount);
        }
        backgroundBuildState_ = BackgroundBuildState::Building;
        backgroundBuildStarved_ = false;
        return;
      }
      // Settled and nothing queued, so only the heap or the buffer said no: see hasPendingBackgroundWork().
      backgroundBuildStarved_ = !inputQueued && (buildThrough || (now - lastActivityMs) >= BG_BUILD_BORROW_QUIET_MS);
      // No buffer to lend (a C build holds it, or a realloc never came back), or the reader is
      // not settled: wait. There is no heap-backed B any more (see the BG_BUILD_BORROW_* note).
      return;
    }

    case BackgroundBuildState::Building: {
      // A render that ran before this build's first slice returned the borrow with no build live and left the state
      // here: stepping now would build on the heap, not in the borrowed arena. Re-probe, no preemption counted.
      if (!backgroundBorrowActive_) {
        backgroundBuildState_ = BackgroundBuildState::Probe;
        backgroundBuildGateCheckMs_ = 0;
        return;
      }
      // Layout needs glyph metrics only (advance/kerning), never bitmaps — but the
      // reading-path prewarm leaves SD-font styles wired to a page-scoped FULL (bitmap)
      // cache covering only the displayed page's glyphs, and ensureFontReady's mmap
      // metadata fast-path no-ops when any cache is already wired. The build's layout
      // then misses on nearly every glyph and pulls BITMAPS through the 8-slot overflow
      // loader (~180 ms each; measured 7.4 s of a 9.6 s background build). Reset
      // accumulation so the parser's next metadata-only prewarm re-wires the
      // flash-resident full metric tables — the same thing the foreground indexing path
      // does before createSectionFile. Re-done every slice because an interleaved page
      // render re-enters page mode; for mmap fonts the re-wire is pointer assignments,
      // and the next foreground render rebuilds its page cache in its normal prewarm.
      renderer.clearFontAccumulation();
#if DEBUG_BACKGROUND_WORK
      bgCounters_.bRuns++;
#endif
      Section::BuildStep step;
      {
        // Run the slice at the normal clock. B is idle-time work by definition, so main.cpp's
        // idle power saver has already dropped the CPU to LOW_POWER_FREQ (10 MHz) by the time it
        // gets here — and BG_BUILD_BUDGET_MS is wall-clock, checked between ~1 KB visitor chunks.
        // At 10 MHz a single chunk's layout can run well past the whole budget on its own: measured
        // on device, 40 ms slices became 1220 ms loop stalls and a 57-page section took 28 s.
        // Holding the clock for the slice restores the intended granularity, and race-to-idle also
        // costs LESS energy than grinding at 10 MHz for 10x the wall time. Scoped to the slice
        // rather than the whole build so the render task's own per-render power lock (and the
        // waveform-wait downclock that depends on no foreign lock being held) still work normally;
        // safe because B only reaches here holding the render lock, which that path also needs.
        // Deliberately NOT taken for the Probe/WaitHeap ticks, which idle for minutes at a time
        // and would otherwise toggle the CPU clock on every loop iteration for no work.
        HalPowerManager::Lock powerLock;
        step = backgroundSection_->stepSectionBuild(makeSectionBuildParams(), BG_BUILD_BUDGET_MS);
      }
      checkHeapIntegrity("after_b_slice");
      // For a build that comes to nothing. Where the chapter has a file without the book's style, that counts as tried
      // from then on: the look-ahead would begin it again from every chapter before it. The reader's entry still does.
      const auto noteStyleTry = [this] {
        if (backgroundSection_->loadSectionFile(makeSectionBuildParams())) backgroundSection_->noteStyleTry();
      };
      if (backgroundSecondTry_) {
        if (step != Section::BuildStep::More) {
          finishSecondTry(step);
          return;
        }
        // Short of memory in the lent buffer: not laid out to its end where there is more to give.
        if ((backgroundSection_->activeBuildCssDegraded() || backgroundSection_->activeBuildLeavesStyleOut()) &&
            secondTry_.releaseInstead()) {
          LOG_INF("ERS", "Section %d: second try short of memory for the style; again with the buffer released",
                  targetSpine);
          endBackgroundBorrow(/*preemption=*/false);  // drops the build; probed again
          return;
        }
        backgroundBuildPercent_ = static_cast<int8_t>(backgroundSection_->activeBuildPercent());
        return;
      }
      if (step == Section::BuildStep::More) {
        // Heap can drop after the WaitHeap gate passed (an interleaved page render allocates).
        // The moment the CSS resolver starts skipping lookups the result is doomed to be
        // css-degraded and discarded — bail now instead of grinding through the rest of the
        // build. Background-C will rebuild it released (clean) when the reader navigates in.
        if (backgroundSection_->activeBuildCssDegraded()) {
          LOG_INF("ERS", "Background build spine=%d css-degrading mid-build; aborting early for foreground rebuild",
                  targetSpine);
          backgroundSection_->abortSectionBuild();
          noteStyleTry();
          backgroundSection_.reset();
          endBackgroundBorrow();  // no build left to discard; just hands the block back
          backgroundBuildPercent_ = -1;
          backgroundBuildState_ = BackgroundBuildState::Settled;
          return;
        }
        backgroundBuildPercent_ = static_cast<int8_t>(backgroundSection_->activeBuildPercent());
        return;
      }

      backgroundBuildPercent_ = -1;
      if (step == Section::BuildStep::Done) {
        if (ChapterRebuilds::canComeOutBetter(*backgroundSection_) ||
            backgroundSection_->isFootnotePreviewsUnresolved()) {
          // Memory ran short mid-parse: pages are missing (cut short), CSS lookups were skipped
          // (styles silently absent from the cached pages), the footnote resolve could not
          // complete (markers left plain in a cache keyed "previews on"), an image was dropped
          // to alt text because its header read was refused, or a table row was demoted. Or a
          // shaped-script run was laid out unshaped (no memory for it, or the font could not
          // shape it; only the first is the heap's doing). Don't hand any of them to the
          // foreground: its blocking path runs with the secondary buffer released (~52 KB more
          // headroom) and will likely build it clean. A chapter that its own markup cuts short is
          // kept: every build ends it at the same place.
          //
          // B is the caller most exposed to the last two: it builds with the framebuffer
          // borrowed, which is exactly when the largest free block is small.
          const char* reason = backgroundSection_->isCutForHeap()                   ? "cut short"
                               : backgroundSection_->isCssLowHeapDegraded()         ? "css-degraded"
                               : backgroundSection_->isFootnotePreviewsUnresolved() ? "footnotes unresolved"
                               : backgroundSection_->isImageHeaderDegraded()        ? "image degraded"
                               : backgroundSection_->isTableRowDegraded()           ? "table row demoted"
                                                                                    : "shaping degraded";
          LOG_INF("ERS",
                  "Background build spine=%d %s; discarding for foreground rebuild, look-ahead paused until the "
                  "next chapter",
                  targetSpine, reason);
          backgroundSection_->discardBuild();
          noteStyleTry();
          backgroundSection_.reset();
          backgroundPausedForChapter_ = true;
        } else {
#if DEBUG_BACKGROUND_WORK
          bgCounters_.bCompletes++;
#endif
          backgroundWindowPagesBuilt_ += backgroundSection_->pageCount;  // count this section toward the page budget
          LOG_INF("ERS", "Background build spine=%d complete: %u pages", targetSpine, backgroundSection_->pageCount);
          SerialTestApi::noteBuildDone(targetSpine, backgroundSection_->pageCount);
          // The look-ahead found the book's body size, and the chapter on screen was laid out at another: laid out
          // again at its text. This build's own cache misses when the reader gets there, as the size is in its key.
          if (adoptBuiltBodySize(*backgroundSection_)) {
            relayoutPending_ = true;
            preRenderedPage = {};
            requestUpdate();
          }
          // The build recorded its page count (SpinePageIndex). If that firms up the chapter
          // counter on screen, redraw it now rather than at the next page turn:
          // endBackgroundBorrow() below requests the deferred status refresh.
          chapterSpanSpine_ = -1;
          if (section && chapterCounterShown()) {
            const ChapterPageSpan::Display chapter = chapterPageDisplay();
            if (chapter.total != lastStatusBarChapterTotal_ || chapter.approximate != lastStatusBarChapterApprox_) {
              statusRefreshDeferred_ = true;
            }
          }
          // The image lane's window may reach into this section: a window marked clean before
          // its cache existed has to be looked at again.
          imageWarmCleanSpine_ = -1;
        }
      } else {
        LOG_ERR("ERS", "Background build spine=%d failed; look-ahead paused until the next chapter", targetSpine);
        noteStyleTry();
        backgroundSection_.reset();
        backgroundPausedForChapter_ = true;
      }
      // Terminal for this target: the build state is torn down either way, so give the borrowed
      // framebuffer back at once rather than holding it across the Settled tick — AA is off for
      // every render until it returns. A completed backgroundSection_ survives this (it no longer
      // references the arena) so buildSection() can still adopt it.
      // Resolve the image headers this build deferred BEFORE the borrowed framebuffer goes back
      // (#249): device-measured on the X3, reader-time contiguous heap tops out around 31.7 KB
      // while the walk's ring needs 33.3 KB — at every moment of a session, this one included.
      // The borrowed region is the only block of that size, and the build that used it as an
      // arena is finished (its state is torn down before Done/Failed; a completed Section no
      // longer references it), so reset() reclaims the build's bump allocations and the walk
      // carves its ring there. Also flushes whatever this build resolved (valid regardless of the
      // build's outcome). One write per completed background section, under the render lock.
      if (buildScratch_) buildScratch_->reset();
      epub->persistImageManifest(buildScratch_.get());
      endBackgroundBorrow();
      backgroundBuildState_ = BackgroundBuildState::Settled;
      return;
    }
  }
}

bool EpubReaderActivity::imageLaneMustWait() const {
  const unsigned long lastActivityMs = std::max({lastPageTurnTime, lastPageOnScreenMs_, imageWarmPreemptedMs_});
  return CooperativeAbort::shouldAbortLongTask() || buttonEvents.isGestureInFlight() ||
         millis() - lastActivityMs < IMAGE_LANE_SETTLE_MS;
}

bool EpubReaderActivity::imageLaneWarmsGrayscale() const {
  if constexpr (HalDisplay::kMayLendGray8Canvas) {
    if (ImageBlock::grayVariant() == ImageBlock::GrayVariant::Gray8) return picturesGoOutInGray();
  }
  // A borrow degrades the buffer only until it goes back: a page is looked at as it will be drawn then. Black & White
  // images never replay a gray cache.
  return grayPassGiven(/*pageHasPictures=*/true).pictures && (!secondaryBufferDegraded_ || secondaryBorrowed_);
}

// Whether a page with pictures goes out on the panel's own gray canvas, its pictures' gray caches the variant to warm
// (ImageBlock::GrayVariant::Gray8): the panel and the Images setting's half of ReaderGrayCanvas::pageGoesOutOnCanvas().
bool EpubReaderActivity::picturesGoOutInGray() const {
  return ReaderGrayCanvas::pageGoesOutOnCanvas(renderer.getGrayLevels(), /*pageHasPictures=*/true,
                                               /*picturesAreBoxes=*/false, getEffectiveImageRendering());
}

BuildArena* EpubReaderActivity::arenaOfBuildHoldingBuffer() const {
  const bool held = section && section->hasActiveBuild() && secondaryBorrowed_ && !backgroundBorrowActive_;
  return held && buildScratch_ && buildScratch_->valid() ? buildScratch_.get() : nullptr;
}

ScratchLend::Keeps EpubReaderActivity::quietLendKeeps() const {
  // Keeping the page lends the framebuffer's block, which holds an older frame, and makes the page the framebuffer
  // (ScratchLend): a page pre-rendered there would be gone, and its turn would show the page on the glass again.
  return (preRenderedPage.ready || usePreRenderedBuffer) ? ScratchLend::Keeps::FrameBeingDrawn
                                                         : ScratchLend::Keeps::PageStaysOnGlass;
}

bool EpubReaderActivity::stepImageLaneDuringBuild() {
  if (RenderLock::peek()) return false;
  RenderLock lock;
  if (!section || !section->hasActiveBuild() || imageProcessingActive_) return false;
  // The decode writes no framebuffer byte, so it can use the waveform that shows the page, 1.5 s for the HALF a new
  // chapter opens with, where nothing it needs is on the bus the refresh holds. Elsewhere it would wait there, holding
  // the render lock.
  // cppcheck-suppress knownConditionTrueFalse ; a constant of each board: always true on a C3 build, not on the X4 Pro
  if (renderer.isRefreshPending() && !HalCapabilities::decodesThroughRefresh()) return false;
  return stepImageWarmLocked() == LaneBeforeBuild::Window::Dirty;
}

LaneBeforeBuild::Window EpubReaderActivity::stepImageWarmLocked() {
  using LaneBeforeBuild::Window;
  const bool building = section && section->hasActiveBuild();
  if (!section || (!building && section->pageCount == 0)) return Window::Closed;
  BuildArena* const buildArena = arenaOfBuildHoldingBuffer();
  if (building) {
    // Background-C leaves the lane the page on screen, and what it leaves free of the buffer where it holds that.
    const bool bufferFree = !secondaryBorrowed_ && renderer.hasSecondaryBuffer();
    if (!LaneBeforeBuild::decodeOnScreenDuringBuild(buildArena || bufferFree,
                                                    buildDisplayedPage_ == section->currentPage)) {
      return Window::Closed;
    }
  } else if (backgroundBorrowActive_) {
    // B's borrow does not close the lane: the lane takes the buffer back from B for a decode while B has yields left
    // (LaneBeforeBuild), and waits for B's build once it has none.
    if (LaneBeforeBuild::decodeWhileBuilding(backgroundImageYields_) == LaneBeforeBuild::Decode::AfterBuild) {
      return Window::Unknown;
    }
  } else if (secondaryBorrowed_ || !renderer.hasSecondaryBuffer()) {
    return Window::Closed;
  }
  const int cur = section->currentPage;
  if (imageWarmCleanSpine_ == currentSpineIndex && imageWarmCleanPage_ == cur &&
      imageWarmCleanDuringBuild_ == building) {
    return Window::Clean;
  }
  // When to start. A decode holds the loop for seconds and yields to input only by aborting, so:
  //  - no gesture in flight: the abort hook fires on NEW edges, and a tap whose edges were
  //    already drained (released, waiting out the 300 ms double-click window) would be held for
  //    the whole decode -- runs 17/18 caught three page turns firing 18 ms after a lane decode;
  //  - a short settle after a turn, a draw or a preemption, so a reader flipping pages is not
  //    handed a decode to abort on every page. The deferred AA pass needs no allowance of its
  //    own: the scheduler runs nothing while it is owed, and it ends ~0.35 s after the draw.
  // It used to wait B's 1.5 s borrow settle. Run 18, at 6-7 s per page: a 570 KB progressive
  // (~4.5 s) lost to the page turn four times, once within ~100 ms of finishing; the second
  // that settle sat on was the difference. An abort costs the turn a few ms (the decoders poll
  // per band and every few KB of the index pass), so starting early is cheap.
  const CooperativeAbort::TapStopsJob tapStops;  // whatever the tap does, the next quiet moment goes on from here
  if (imageLaneMustWait()) return Window::Unknown;

  // Large images are warmed too (forceLoad), whatever the placeholder setting says: that setting
  // exists because a decode on a page turn is slow, and this is the decode nobody waits for.
  // Once the cache exists the image renders directly (wouldShowPlaceholder is false for a cached
  // image). Run 17: the chapter's opening illustration was left as a placeholder and cost 6.3 s
  // when the reader asked for it.
  // Grey caches included while a build holds the buffer: a window found clean then stays clean after it.
  const bool warmGrayscale = imageLaneWarmsGrayscale();
  const auto rememberClean = [&] {
    imageWarmCleanSpine_ = currentSpineIndex;
    imageWarmCleanPage_ = cur;
    imageWarmCleanDuringBuild_ = building;
  };

  // The window, in reading order: the page on screen first (a placeholder there is what the
  // reader is looking at), then the next kImageWarmLookahead pages of this section. Loading a
  // page is an SD read of a few KB, so the scan checks for input between pages.
  // During a build the list is the page on screen alone, from what the build has written, its bytes in a block above
  // the build's cursor. One look: what does not fit beside the build waits for the lane after it, and the build goes
  // on.
  if (building) rememberClean();
  const ScopedArenaBlock pageBlock(buildArena);
  const int lastPage = building ? cur : static_cast<int>(section->pageCount) - 1;
  const int windowEnd = building ? cur : cur + kImageWarmLookahead;
  for (int p = cur; p <= std::min(lastPage, windowEnd); ++p) {
    // A page the reader's own ladder just gave up on is not climbed again here: every step was refused a moment ago.
    if (imageWarmGaveUp(currentSpineIndex, p) || memoryDegradedPage(currentSpineIndex, p)) continue;
    const bool preview = p == cur && previewShown();  // not a page of the section
    // Looked at on an earlier turn and found without a picture: nothing on it can ever need warming.
    if (!preview && section->pageKnownWithoutPictures(p)) continue;
    if (CooperativeAbort::shouldAbortLongTask()) return Window::Unknown;
    std::unique_ptr<Page> page;
    if (p == cur) {
      page = loadShownPage(buildArena);
    } else {
      section->currentPage = p;
      page = section->loadPageFromSectionFile();
      section->currentPage = cur;
    }
    if (!page) continue;
    if (!page->hasImages()) {
      if (!preview) section->notePageWithoutPictures(p);
      continue;
    }
    if (!page->hasUncachedImages(/*forceLoad=*/true, /*monochromeOutput=*/true, warmGrayscale)) continue;
    // Nothing to lend after all: the lane cannot run, and B must not wait for it.
    return warmPageTakingBuffer(*page, currentSpineIndex, p, /*onScreen=*/p == cur, warmGrayscale) ? Window::Dirty
                                                                                                   : Window::Closed;
  }

  // The window runs past this section's end: continue into the next section's first pages when
  // their cache exists (Background-B built it, or an earlier session did). A chapter often opens
  // on an illustration, and without this the turn onto it always decoded in the foreground. A
  // cache without the book's style is skipped: the reader may build that one again on entry.
  const int spill = windowEnd - lastPage;
  const int nextSpine = nextReadingSpine();
  // Not the section B is building: it has no cache yet, and its file is being written.
  const bool nextBeingBuilt =
      backgroundBuildSpineIndex_ == nextSpine && backgroundSection_ && backgroundSection_->hasActiveBuild();
  if (spill > 0 && nextSpine < epub->getSpineItemsCount() && !nextBeingBuilt) {
    auto next = makeUniqueNoThrow<Section>(epub, nextSpine, renderer);
    if (next && next->loadSectionFile(makeSectionBuildParams()) && !next->isEmbeddedStyleFallback()) {
      const int nextLast = std::min<int>(static_cast<int>(next->pageCount), spill) - 1;
      for (int p = 0; p <= nextLast; ++p) {
        if (imageWarmGaveUp(nextSpine, p)) continue;
        if (CooperativeAbort::shouldAbortLongTask()) return Window::Unknown;
        next->currentPage = p;
        auto page = next->loadPageFromSectionFile();
        if (!page || !page->hasUncachedImages(true, true, warmGrayscale)) continue;
        return warmPageTakingBuffer(*page, nextSpine, p, /*onScreen=*/false, warmGrayscale) ? Window::Dirty
                                                                                            : Window::Closed;
      }
    }
  }
  // Nothing to warm in the window: remember that until the position changes (or B completes a
  // section the window reaches into -- see the Background-B completion).
  rememberClean();
  return Window::Clean;
}

bool EpubReaderActivity::warmPageTakingBuffer(const Page& page, const int spine, const int pageIndex,
                                              const bool onScreen, const bool warmGrayscale) {
  yieldBackgroundBorrowToImages("the image lane");  // no-op unless B holds the buffer
  return warmPageForImageLane(page, spine, pageIndex, onScreen, warmGrayscale);
}

bool EpubReaderActivity::warmPageForImageLane(const Page& page, const int spine, const int pageIndex,
                                              const bool onScreen, const bool warmGrayscale) {
  // What the page on screen shows is the 1-bit variant; if that was already cached (only the
  // Bayer companion is missing) the screen is right and needs no redraw.
  const bool shownWasUncached = onScreen && page.hasUncachedImages(true, /*monochromeOutput=*/true, false);

  // The lent secondary buffer is the decoders' scratch (work pool, bands, progressive
  // workspace), exactly as the page-turn warm borrows it; the framebuffer is not written at
  // all (ScopedCacheOnlyImageWrites), so the page on screen -- or a pre-rendered next page --
  // is untouched and no clearScreen follows. One page per tick.
  // At the offsets the page render draws the images at, not (0, 0): the ordered dither baked into a
  // .pxc follows screen position, so a lane-warmed cache used to differ in phase from the one a
  // page render writes -- and a decode the lane parks (see RenderConfig::checkpointPath) resumes
  // only for the very same configuration, so a page turn onto the image could never pick it up.
  const RenderLayout layout = computeRenderLayout();
  const int viewportHeight =
      std::max(0, renderer.getScreenHeight(renderer.getHeldOrientation()) - layout.marginTop - layout.marginBottom);
  const int contentTop = layout.marginTop + ReaderPageLayout::imageOnlyPageYOffset(page, viewportHeight);

  const bool building = section && section->hasActiveBuild();
  ScratchLend lend(renderer, quietLendKeeps(), arenaOfBuildHoldingBuffer());
  BuildArena* const arena = lend.arena();
  if (!arena) return false;
  // Full clock: a waveform wait downclocks unless someone holds it up.
  HalPowerManager::Lock powerLock;
  const unsigned long t0 = millis();
  imageProcessingActive_ = true;
  CooperativeAbort::clearAborted();
  ImageMemoryLadder::Action ladder;
  {
    image_scratch::ScopedArena scratchScope(arena);
    // The lane after the build has the whole buffer: what does not fit beside the build is better left to it.
    image_scratch::ScopedCanWait canWait(building);
    GfxRenderer::ScopedCacheOnlyImageWrites cacheOnly(renderer);
    // Cheaper here than on a page turn: a page whose images the lane decodes is drawn from their caches.
    ladder = warmImagesClimbingLadder(page, layout.marginLeft, contentTop, /*forceLoad=*/true, warmGrayscale, arena,
                                      /*drawsPage=*/false);
  }
  // Preempted by input: not a failure, the next quiet moment retries.
  const bool preempted = CooperativeAbort::consumeAborted();
  imageProcessingActive_ = false;
  lend.giveBack();
  if (finishLadder(ladder)) return true;

  const bool complete = !page.hasUncachedImages(true, true, warmGrayscale);
  if (!complete && !preempted && !building) noteImageWarmMiss(spine, pageIndex);  // a build's lane tries nothing twice
  if (preempted) imageWarmPreemptedMs_ = millis();
  // The lazy load: the page on screen showed these images as placeholders, and their caches now
  // exist, so a plain redraw renders them (from the cache, no decode). Not while a press waits --
  // it is about to replace this page anyway. A tap may do nothing, and nothing would ask for the
  // redraw again: the placeholder would stay.
  const bool shownNowCached = shownWasUncached && !page.hasUncachedImages(true, true, false);
  const bool inputWaiting = mappedInput.hasPendingKey();
  const bool redraw = shownNowCached && !inputWaiting;
  if (building && redraw) {
    buildDisplayedPage_ = -1;  // the build's pass draws a page once: this one again, from its caches
    buildPageAskedFor_ = -1;
  }
  // The page after the one on screen just became pre-renderable. Its pre-render ran when this
  // page was drawn and skipped it for its uncached images (as did the one re-arm, if it has run
  // since), so nothing would try again before the turn. Keyed on the page actually on screen,
  // not on currentPage: a navigation dispatched from main.cpp moves the position before its
  // render runs, and arming then would shelve that render as a PreRender pass (#351). Nor while a
  // closed overlay is still on the panel over it (overlayLeftOnPanel_, #1117), or a redraw is asked for.
  const bool nextPageNowPreRenderable = complete && !inputWaiting && spine == currentSpineIndex && mayArmPreRender() &&
                                        pageIndex == section->currentPage + 1 && !preRenderedPage.ready &&
                                        !pendingPreRender && !backgroundBuildThrough_;
  if (nextPageNowPreRenderable) {
    pendingPreRender = true;
    markStagedForCurrentPage();
  }
  const char* note = !complete                  ? (preempted  ? " -- preempted by input, retries after the next settle"
                                                   : building ? " -- left for the lane after the build"
                                                   : imageWarmGaveUp(spine, pageIndex) ? " -- incomplete, giving up on this page"
                                                                                       : " -- incomplete, will retry once")
                     : redraw                   ? " -- on screen, redrawing"
                     : shownNowCached           ? " -- on screen, input waiting (the next render shows it)"
                     : nextPageNowPreRenderable ? " -- next page, pre-rendering it"
                                                : "";
  LOG_INF("ERS", "Image lane: spine %d page %d warmed in %lums%s (free=%lu contig=%lu)", spine, pageIndex,
          millis() - t0, note, static_cast<unsigned long>(esp_get_free_heap_size()),
          static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
  checkHeapIntegrity("after_image_lane");
  if (redraw || nextPageNowPreRenderable) requestUpdate();
  return true;
}

bool EpubReaderActivity::imageWarmGaveUp(const int spine, const int page) const {
  return std::any_of(imageWarmMisses_.begin(), imageWarmMisses_.end(), [&](const ImageWarmMiss& m) {
    return m.spine == spine && m.page == page && m.tries >= kImageWarmMaxTries;
  });
}

namespace {
// The ladder's log names its actions, the relief steps among them, by these.
constexpr const char* kLadderActionNames[] = {
    "done", "light relief", "heavy relief", "an accent family fewer", "emergency: images as boxes", "restart"};
static_assert(sizeof(kLadderActionNames) / sizeof(kLadderActionNames[0]) ==
                  static_cast<size_t>(ImageMemoryLadder::Action::Restart) + 1,
              "a name for every ImageMemoryLadder::Action");
const char* ladderActionName(const ImageMemoryLadder::Action action) {
  return kLadderActionNames[static_cast<uint8_t>(action)];
}
}  // namespace

void EpubReaderActivity::prewarmPageFonts(const Page& page, const int xOffset, const int yOffset) {
  auto scope = renderer.getFontCacheManager()->createPrewarmScope();
  page.renderTextOnly(renderer, getEffectiveReaderFontId(), xOffset, yOffset);  // scan pass
  scope.endScanAndPrewarm();
}

ImageMemoryLadder::Action EpubReaderActivity::warmImagesClimbingLadder(const Page& page, const int xOffset,
                                                                       const int yOffset, const bool forceLoad,
                                                                       const bool warmGrayscale, BuildArena* arena,
                                                                       const bool drawsPage) {
  using ImageMemoryLadder::Action;
  using ImageMemoryLadder::Decode;
  using ImageMemoryLadder::Step;
  // What is loaded, and whether a build is live, stay as they are while the ladder climbs: only the heavy step, the
  // last, unloads the set, and no build steps beside a decode (imageProcessingActive_).
  ImageMemoryLadder::Input in;
  in.accents = sdFontSystem.bookAccentsLoaded();
  in.ttfLoaded = sdFontSystem.ttfLoaded();
  // A live build has laid text out with the set, and goes on from where it is.
  in.canUnload =
      !(section && section->hasActiveBuild()) && !(backgroundSection_ && backgroundSection_->hasActiveBuild());
  in.canRelieve = !(section && section->hasActiveBuild());
  unsigned long reloadMs = 0;
  image_scratch::CoarseNeed coarse;  // what the plain step's coarse pictures need for a finer one
  for (;;) {
    const uint32_t heapShortBefore = image_scratch::heapShortCount();
    image_scratch::takeCoarseNeed();  // none from a decode before the step's
    if (arena) arena->reset();        // nothing of the step before lives in it
    if (in.step != Step::Plain) {
      const bool light = in.step == Step::LightRelief;
      // The light step puts the page's glyphs into the store first, drawn in the lent region: from there the page
      // needs no miss after. Both steps free the built-in font caches; the light one then what the TrueType set's
      // misses hold, the heavy one the whole set.
      if (light && drawsPage) {
        const glyph_miss::Scope misses(arena);
        prewarmPageFonts(page, xOffset, yOffset);
      }
      const uint32_t freeBefore = esp_get_free_heap_size();
      renderer.releaseFontCaches();
      if (light) {
        sdFontSystem.releaseTtfMissMemory();
      } else {
        sdFontSystem.suspendTtf(renderer);
      }
      const uint32_t freeNow = esp_get_free_heap_size();
      LOG_INF("ERS", "Memory ladder: %s, %ld B freed (free=%lu)",
              ladderActionName(light ? Action::LightRelief : Action::HeavyRelief),
              static_cast<long>(freeNow) - static_cast<long>(freeBefore), static_cast<unsigned long>(freeNow));
    }
    if (SerialTestApi::takeDecodeRefusal()) {
      // A test build's CMD:HEAP:REFUSE: the step's decode fails as one the heap refused would.
      image_scratch::noteHeapShort();
      LOG_INF("ERS", "Memory ladder: decode refused (CMD:HEAP:REFUSE)");
    } else {
      // A relief step decodes a coarse picture again too, only where, with what it freed, the workspace of a finer one
      // can be had now; the picture stays until a decode replaces it.
      const bool finer = in.step != Step::Plain && image_scratch::coarseNeedFits(coarse);
      if (in.step != Step::Plain && coarse.bytes != 0 && !finer) {
        LOG_INF("ERS", "Memory ladder: still no %lu B for a finer picture: the coarse one stays",
                static_cast<unsigned long>(coarse.bytes));
      }
      page.warmImageCaches(renderer, xOffset, yOffset, forceLoad, /*monochromeOutput=*/true, warmGrayscale,
                           /*redecodeCoarse=*/finer, /*stopForInput=*/!drawsPage);
    }
    // The set comes back at once, while the decode's buffers are just freed and the heap least broken up. What the
    // light step freed, the next prewarm and the next miss make again.
    if (in.step == Step::HeavyRelief) {
      const unsigned long start = millis();
      in.fontsBack = sdFontSystem.resumeTtf(renderer);
      reloadMs = millis() - start;
    }
    // Short of memory with every image cached: a decode published a coarse picture (image_scratch::noteCoarse); a
    // decode the heap refused leaves none.
    const bool heapShort = image_scratch::heapShortCount() != heapShortBefore;
    if (in.step == Step::Plain) coarse = image_scratch::takeCoarseNeed();
    if (CooperativeAbort::wasAborted()) {
      in.decode = Decode::Failed;
    } else if (page.hasUncachedImages(forceLoad, true, warmGrayscale)) {
      in.decode = heapShort ? Decode::HeapShort : Decode::Failed;
    } else {
      in.decode = heapShort ? Decode::Coarse : Decode::Done;
    }
    if (in.decode == Decode::Coarse && in.step == Step::Plain) {
      // Worth the light step only where what it frees, the TrueType misses' memory, makes room for a finer one.
      in.coarseFits = image_scratch::coarseNeedFits(coarse, sdFontSystem.ttfMissMemoryBytes());
      LOG_INF("ERS", "Memory ladder: a coarse picture, %lu B from a finer one%s",
              static_cast<unsigned long>(coarse.bytes), in.coarseFits ? "" : " that cannot be had: kept");
    }
    const Action action = ImageMemoryLadder::next(in);
    switch (action) {
      case Action::LightRelief:
        in.step = Step::LightRelief;
        continue;
      case Action::HeavyRelief:
        in.step = Step::HeavyRelief;
        continue;
      case Action::DropAccent:
        // For good (BookFonts::accentLimit); finishLadder() loads the fonts the book keeps.
        sdFontSystem.limitBookAccents(static_cast<uint8_t>(in.accents - 1));
        break;
      case Action::Done:
      case Action::Emergency:
      case Action::Restart:
        break;
    }
    if (in.step == Step::Plain && in.decode == Decode::Done) {
      LOG_DBG("ERS", "Memory ladder: decoded without relief (free=%lu)",
              static_cast<unsigned long>(esp_get_free_heap_size()));
    } else {
      // The set's reload, by the heavy step: one that failed is what DropAccent and Restart are for.
      LOG_INF("ERS", "Memory ladder: %s after step %u (reload %lu ms, free=%lu)", ladderActionName(action),
              static_cast<unsigned>(in.step), reloadMs, static_cast<unsigned long>(esp_get_free_heap_size()));
    }
    return action;
  }
}

bool EpubReaderActivity::finishLadder(const ImageMemoryLadder::Action action) {
  switch (action) {
    case ImageMemoryLadder::Action::Done:
    case ImageMemoryLadder::Action::LightRelief:
    case ImageMemoryLadder::Action::HeavyRelief:
    case ImageMemoryLadder::Action::Emergency:
      return false;
    case ImageMemoryLadder::Action::DropAccent:  // the family is left out already (warmImagesClimbingLadder)
      break;
    case ImageMemoryLadder::Action::Restart:
      // The images are cached by now; a fresh heap is what the fonts need. The state is saved for a restart that
      // will happen, not for one the latch refuses.
      if (heapRecoveryRestartAvailable()) {
        saveStateForRestart();
        if (trySilentRestartToReaderForHeapRecovery()) return true;
      }
      // Refused: one heap restart since the last cold boot already. The page is drawn with its images as boxes
      // then, without the ladder, or the next render would climb it to here again.
      if (section) {
        memoryDegradedSpine_ = currentSpineIndex;
        memoryDegradedPage_ = section->currentPage;
      }
      break;
  }
  // The book's fonts as it has them now, with an install for a set the store does not hold, and the chapter laid out
  // with them at the next render.
  ensureSdFontLoadedForPath(epub->getPath().c_str());
  preRenderedPage = {};  // a font popup may have drawn over it
  relayoutPending_ = true;
  requestUpdate();
  return true;
}

void EpubReaderActivity::noteImageWarmMiss(const int spine, const int page) {
  for (auto& m : imageWarmMisses_) {
    if (m.spine == spine && m.page == page) {
      if (m.tries < kImageWarmMaxTries) m.tries++;
      return;
    }
  }
  auto& slot = imageWarmMisses_[imageWarmMissNext_];
  imageWarmMissNext_ = static_cast<uint8_t>((imageWarmMissNext_ + 1) % imageWarmMisses_.size());
  slot.spine = static_cast<int16_t>(spine);
  slot.page = static_cast<int16_t>(page);
  slot.tries = 1;
}

void EpubReaderActivity::stepCurrentSectionBuild(const InputFirst::Work work, const InputFirst::Press& press) {
  // The gate (ReaderBuildSlice.h): the press, then the render lock, tried and never waited for, then a refresh in
  // flight, which holds the panel's bus. Where the card is on another one and the build's memory is PSRAM, the slice
  // runs through it, as an image decode does (HalCapabilities::decodesThroughRefresh): on the X4 Pro the build under
  // the live bars sat out 1.3 s of refreshes in a 6.2 s rebuild. Where the card shares the bus, it runs through the
  // refresh of the page the build drew, whose wait has let go of the bus (displayBuildPage).
  ReaderBuildSlice::Request request;
  request.work = work;
  request.press = press;
  request.buildPageWaitOffBus = &buildPageWaitOffBus_;
  ReaderBuildSlice::run(renderer, request, [this] { runCurrentSectionSlice(); });
}

bool EpubReaderActivity::residentBuildHeapLow(const uint32_t freeBytes, const uint32_t contig) const {
  return !secondaryBufferDegraded_ && (freeBytes < RESIDENT_BUILD_ABORT_FREE_HEAP_BYTES ||
                                       contig < RESIDENT_BUILD_ABORT_CONTIG_HEAP_BYTES - LARGEST_FREE_BLOCK_SLACK);
}

void EpubReaderActivity::runCurrentSectionSlice() {
  if (!epub || !section || !section->hasActiveBuild() || imageProcessingActive_) {
    return;
  }

  // Layout needs glyph metrics only; reset accumulation so the next prewarm re-wires the
  // flash-resident metric tables rather than the page-scoped bitmap cache (see
  // stepBackgroundSectionBuild for the full rationale).
  renderer.clearFontAccumulation();
#if DEBUG_BACKGROUND_WORK
  bgCounters_.cRuns++;
#endif
  // Full clock: the gate holds HalPowerManager::Lock around the slice (ReaderBuildSlice.h).
  const Section::BuildStep step = section->stepSectionBuild(makeSectionBuildParams(), BG_BUILD_BUDGET_MS);
  checkHeapIntegrity("after_c_slice");

  afterCurrentSectionSlice(step);
}

void EpubReaderActivity::afterCurrentSectionSlice(const Section::BuildStep step) {
  // Discard the in-flight build and re-render with more headroom. Two retry flavours, chosen by
  // the caller via `retryIncremental`:
  //  - true  (low-heap abort of a RESIDENT build): retry as IncrementalReleased — the release
  //    frees the ~52 KB the build was starved of, and the build stays sliced so the first page
  //    still appears mid-build. Latched via forceReleasedBuildSpine_.
  //  - false (parse failure / truncated / css-degraded): retry on the old blocking released path
  //    (latched via forceBlockingBuildSpine_; compileSectionCache honours the latch by forcing
  //    the buffer release).
  const auto fallbackToReleasedRebuild = [&](const char* reason, const bool retryIncremental) {
    LOG_ERR("ERS", "Background-C spine=%d %s; falling back to released %s rebuild", currentSpineIndex, reason,
            retryIncremental ? "incremental" : "blocking");
    // Why did the BORROWED build fail — was the arena out of room, or the heap? The comment below
    // asserts the latter ("CSS-heavy books need the full freed block"), and the whole released
    // path rests on it, but the claim has never been separated from its alternative. It is also
    // circular as stated: a released build has no arena, so CSS resolves from the HEAP, and that
    // is what needs ~90 KB — a borrowed build resolves out of the arena at the lean floor.
    //
    // BuildArena exposes exactly the pair that decides it (see BuildArena.h: failedAllocSize is
    // the last REFUSED size, highWater only records successes):
    //   failedAlloc != 0                     -> the arena really ran out; the release is earned.
    //   failedAlloc == 0, highWater << cap   -> the arena was never the constraint; the failure is
    //                                           heap-side and the release treats the wrong cause.
    // Logged before the teardown below destroys the arena. See
    // docs/memory-allocation-strategy.md §9.2.
    if (buildScratch_) {
      LOG_ERR("ERS", "Background-C spine=%d arena: highWater=%u/%u failedAlloc=%u releaseFails=%lu free=%lu contig=%lu",
              currentSpineIndex, static_cast<uint32_t>(buildScratch_->highWater()),
              static_cast<uint32_t>(buildScratch_->capacity()), static_cast<uint32_t>(buildScratch_->failedAllocSize()),
              static_cast<unsigned long>(buildScratch_->releaseFailures()),
              static_cast<unsigned long>(esp_get_free_heap_size()),
              static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
    } else {
      LOG_ERR("ERS", "Background-C spine=%d arena: none (heap-backed build) free=%lu contig=%lu", currentSpineIndex,
              static_cast<unsigned long>(esp_get_free_heap_size()),
              static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
    }
    // The page the reader is on, by its text: with what this build lacked, its number is another page's. Taken while
    // the layout is there to ask; of one that failed, the page it drew last is known.
    auto pageStart = readingOffset();
    if (!pageStart && buildPageOnScreen_.spine == currentSpineIndex &&
        buildPageOnScreen_.page == section->currentPage) {
      pageStart = buildPageOnScreen_.start;
    }
    navTarget = navTarget.acrossRebuild(*section, currentSpineIndex, landedPlace(), pageStart);
    // What it left on the card stays, or what was there before it: something to read should the next one fail.
    section->abortSectionBuild();
    section->dropLayout();
    chapterRebuilds_.owe(currentSpineIndex);
    if (!retryIncremental && liveBarsOpen() && previewShown() && goBackToWholeSection()) {
      // Nobody waits for it under the bars, which hold some of the heap and could not be used during a blocking build.
      layoutPreview_->waitsForBars = true;
      return;
    }
    if (previewShown()) {
      // The page laid out alone stays up through the second build too.
      layoutPreview_->onGlass = buildDisplayedPage_ >= 0;
      aimAtPreviewedPlace();
    }
    section.reset();  // aborts the in-flight build, releasing into the scratch arena
    // If this build ran inside the BORROWED secondary buffer, hand it back before the released
    // rebuild: borrow only gives phase-b reading-heap (~62 KB), so CSS-heavy books that need the
    // full freed block (~90 KB) fall back here to the legacy release path, which needs the buffer
    // back on the heap first. The return cannot fail (the region never entered the heap). Leave a
    // clean flag state; compileSectionCache re-establishes release/degraded/fast-diff as needed.
    if (secondaryBorrowed_) {
      buildScratch_.reset();
      renderer.returnSecondaryBuffer();
      secondaryBorrowed_ = false;
      secondaryBufferDegraded_ = false;
      renderer.setSingleBufferFastDiff(false);
      LOG_INF("ERS", "Background-C spine=%d: returned borrowed secondary buffer before released rebuild",
              currentSpineIndex);
    }
    if (retryIncremental) {
      forceReleasedBuildSpine_ = currentSpineIndex;
    } else {
      forceBlockingBuildSpine_ = currentSpineIndex;
    }
    readerPhase_ = ReaderPhase::READING;
    buildingPopupShown_ = false;
    buildDisplayedPage_ = -1;
    buildPageAskedFor_ = -1;
    backgroundBuildPercent_ = -1;
    requestUpdate();  // -> BuildSection -> released (incremental or blocking) build
  };

  if (step == Section::BuildStep::More) {
    // No memory for the book's style, which is known before there is a page: not kept, so not laid out to its end or
    // shown either.
    if (section->activeBuildLeavesStyleOut()) {
      fallbackToReleasedRebuild("goes without the book's style", /*retryIncremental=*/false);
      return;
    }
    // Proactive low-heap guard: while the build is resident (AA buffer kept), bail to the released
    // path before heap reaches the fault zone. Only meaningful when the buffer is still resident —
    // a build already running released has that headroom and should ride it out.
    const uint32_t residentFree = esp_get_free_heap_size();
    const uint32_t residentContig = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
    if (residentBuildHeapLow(residentFree, residentContig)) {
      HEAP_GATE("residentAbort", false, residentFree, RESIDENT_BUILD_ABORT_FREE_HEAP_BYTES, residentContig,
                RESIDENT_BUILD_ABORT_CONTIG_HEAP_BYTES - LARGEST_FREE_BLOCK_SLACK);
      fallbackToReleasedRebuild("low heap mid-build", /*retryIncremental=*/true);
      return;
    }
    backgroundBuildPercent_ = static_cast<int8_t>(section->activeBuildPercent());
    // A chapter-list jump (TocIndex) or a link into this spine (Anchor) used to resolve only when
    // the build completed, so the reader sat behind the popup for the whole build even when its
    // page was the first one laid out (device run 14: 7.6 s for "Chapter Three"). Ask the live
    // build where the target lands; once known it becomes a page target, which the draw below
    // and the completion path both understand -- and the answer is the one the finished cache
    // would give.
    if (previewShown() && layoutPreview_->awaitsPage()) {
      // The page on screen is laid out already: the build only says which of its own it stands for.
      if (const auto page = previewedPageInSection()) landOnPreviewedPage(*page);
    } else if (navTarget.kind == NavigationTarget::Kind::TocIndex || navTarget.kind == NavigationTarget::Kind::Anchor ||
               navTarget.kind == NavigationTarget::Kind::VisibleOffset) {
      const auto landed = navTarget.kind == NavigationTarget::Kind::VisibleOffset ? navTarget.pageIn(*section)
                          : navTarget.kind == NavigationTarget::Kind::TocIndex
                              ? std::optional<int>(section->activeBuildPageForTocIndex(navTarget.tocIndex))
                              : std::optional<int>(section->activeBuildPageForAnchor(navTarget.anchorStr));
      if (landed) {
        // A turn back out of the chapter: its first page.
        section->currentPage = std::max(0, *landed + navTarget.thenPages);
        LOG_INF("ERS", "Background-C spine=%d: target resolved mid-build to page %d", currentSpineIndex,
                section->currentPage);
        settleFollowedLink(section->currentPage);
        noteLandedText(navTarget);
        // A target in the text is saved as that text (savePlaceInText).
        if (navTarget.kind != NavigationTarget::Kind::VisibleOffset) postPlaceDuringBuild();
        navTarget = NavigationTarget::makePage(section->currentPage);
      }
    }
    // If the page the user is waiting on just became readable, ask the render task to draw it. Once: the pass that
    // wakes draws it. Asked on every slice until a pass drew it, the requests queued passes behind that one, and one
    // that ran after the build had ended found no build and drew the page again: on the X4 Pro a crossing whose build
    // ran through its Indexing popup's refresh, and ended 0.2 s after its page went up, refreshed that page twice,
    // 3 of 3 (2026-11-17).
    const int want = section->currentPage;
    if (navTarget.kind == NavigationTarget::Kind::Page && want >= 0 &&
        want < static_cast<int>(section->activeBuildPageCount()) && want != buildDisplayedPage_ &&
        want != buildPageAskedFor_) {
      buildPageAskedFor_ = want;
      requestUpdate();
    }
    return;
  }

  backgroundBuildPercent_ = -1;

  // Failed, or finished but cut short for want of memory / CSS-degraded / with a table row demoted to paragraphs:
  // discard and retry on the released path. The latch (set inside the helper) stops buildSection
  // from re-entering Background-C for this spine.
  //
  // The demoted row counts here because a build that survives must escalate on purpose, or the
  // demoted layout is what gets cached. Arena builds lay a grid row's cell lines out in the lent
  // region (ChapterHtmlSlimParser::layoutTableRow), so a borrowed build now demotes a row only
  // when even the row's few KB of heap objects are refused (docs/memory-allocation-strategy.md
  // §8.4a). Before that, the X3 demoted every row of the Roosevelt appendix-b at 11-18 KB free
  // (2026-09-26); the released rebuild, with ~95 KB free, lays the table out.
  if (step == Section::BuildStep::Failed || section->isCutForHeap() || section->isCssLowHeapDegraded() ||
      section->isTableRowDegraded() || section->isShapingDegraded()) {
    fallbackToReleasedRebuild(step == Section::BuildStep::Failed ? "failed"
                              : section->isTableRowDegraded()    ? "table row demoted"
                              : section->isShapingDegraded()     ? "shaping degraded"
                                                                 : "incomplete",
                              /*retryIncremental=*/false);
    return;
  }

  // Done, but possibly with an image dropped to alt text because its header walk was deferred
  // (SOF behind a large metadata block; the ring could not be had mid-parse — #249). The parser
  // and its arena are gone now, so resolve the deferred headers here; if that answered any, the
  // manifest serves the dimensions with no ring at all and a rebuild comes out clean. Nothing
  // resolved means a rebuild would do nothing different, so the build stands as it is.
  // Ring storage for the walk: the borrowed arena when C holds one (idle now — the build state is
  // gone), else the heap, which on the released path still contains the freed buffer because
  // recoverSecondaryBufferIfNeeded() only restores it on the next render.
  if (secondaryBorrowed_ && buildScratch_) buildScratch_->reset();
  const bool imageHeadersResolved = epub->persistImageManifest(secondaryBorrowed_ ? buildScratch_.get() : nullptr);
  if (section->isImageHeaderDegraded() && imageHeadersResolved) {
    fallbackToReleasedRebuild("image headers resolved after build", /*retryIncremental=*/true);
    return;
  }

  // Done & clean: the on-disk LUT is written and `section` is now a complete cache. Resolve the
  // navigation target now that the final page count is known, then transition to reading.
#if DEBUG_BACKGROUND_WORK
  bgCounters_.cCompletes++;
#endif
  LOG_INF("ERS", "Background-C spine=%d complete: %u pages", currentSpineIndex, section->pageCount);
  chapterRebuilds_.settled(currentSpineIndex);
  const bool bodySizeChanged = adoptBuiltBodySize(*section);
  noteLiveLayoutBuilt();
  SerialTestApi::noteBuildDone(currentSpineIndex, section->pageCount);
  noteIfCutShort();
  readerPhase_ = ReaderPhase::READING;

  // Resolve the display position. A page counted in this build is where the reader is, through any
  // mid-build turns: clamp it, and if they ran past the end while building, cross into the next spine.
  // A saved page they have not turned from is of another layout, and is placed like any other target:
  // past the end of the new one it opened the next chapter.
  const int spineCount = epub->getSpineItemsCount();
  bool noteOwed = false;
  if (navTarget.kind == NavigationTarget::Kind::Page && !navTarget.ofAnotherLayout()) {
    if (section->currentPage >= section->pageCount) {
      auto past = BookEnd::pastLastPage(currentSpineIndex, spineCount, section->endsBeforeItsText());
      if (section->isTruncatedCache() && section->pageCount > 0) {
        past = BookEnd::PastLastPage::Stay;  // where the text stops, with the note
        noteOwed = cutChapterNote_.holdTurn(currentSpineIndex, section->pageCount - 1);
      }
      switch (past) {
        case BookEnd::PastLastPage::NextChapter:
          navTarget = NavigationTarget::makePage(0);
          currentSpineIndex++;
          section.reset();
          break;
        case BookEnd::PastLastPage::BookFinished:
          navTarget = NavigationTarget::makeLastPage();
          currentSpineIndex++;
          section.reset();
          break;
        case BookEnd::PastLastPage::Stay:
          section->currentPage = std::max(0, section->pageCount - 1);
          break;
      }
    } else if (section->currentPage < 0) {
      section->currentPage = 0;
    }
  } else {
    resolveTargetInSection();
    settleFollowedLink(section->currentPage);
  }
  anchorNavTargetToCurrentPage();
  forceLoadLargeImages = false;
  pageHasPlaceholders = false;
  buildingPopupShown_ = false;
  const bool builtPageOnScreen = section && buildDisplayedPage_ >= 0 && buildDisplayedPage_ == section->currentPage;
  buildDisplayedPage_ = -1;
  buildPageAskedFor_ = -1;
  if (bodySizeChanged) {
    // This build found the book's body size, and it is not the one the chapter was laid out at: laid out again.
    relayoutPending_ = true;
    preRenderedPage = {};
  } else if (builtPageOnScreen && !noteOwed && keepBuildPageOnScreen()) {
    return;
  }
  requestUpdate();  // -> Normal pass renders the resolved page (with AA)
}

void EpubReaderActivity::noteIfCutShort() {
  if (currentSpineIndex + 1 == epub->getSpineItemsCount()) bookGoesOn_ = section->endsBeforeItsText();
  if (secondTry_.owed(currentSpineIndex)) return;  // the note only once that has come to nothing (finishSecondTry)
  if (section->isTruncatedCache() && cutChapterNote_.arm(currentSpineIndex)) {
    LOG_INF("ERS", "Section %d is truncated; showing mitigation hint", currentSpineIndex);
  }
}

bool EpubReaderActivity::holdTurnAtCut() {
  if (!section->isTruncatedCache() || !cutChapterNote_.holdTurn(currentSpineIndex, section->currentPage)) return false;
  LOG_DBG("ERS", "Turn held at page %d of spine %d, where its pages stop", section->currentPage + 1, currentSpineIndex);
  preRenderedPage.ready = false;
  preRenderedPlanesStaged_ = false;
  pendingPreRender = false;
  lastPageTurnTime = millis();
  ReaderUtils::powerPanelForTurn();
  requestUpdate();
  return true;
}

bool EpubReaderActivity::atCutOfBook() {
  RenderLock lock(*this);
  if (heldLayout_ || secondTry_.owed(currentSpineIndex)) return false;  // the turn goes into another layout
  return epub && section && !section->hasActiveBuild() && section->endsBeforeItsText() &&
         section->currentPage + 1 >= section->pageCount && currentSpineIndex + 1 == epub->getSpineItemsCount();
}

bool EpubReaderActivity::keepBuildPageOnScreen() {
  // The page the build drew is the one the reader lands on, a page of text with nothing over it: it stays as it is, its
  // page count still the build's estimate ("~"), until the next turn (user, 2026-11-15). Drawing it again cost a
  // refresh of the same text, 0.5 s on the X3 and 0.7 s on the X4 Pro after a cold open. A page with pictures shows
  // their placeholders and is drawn again.
  const BuildPageOnScreen shown = buildPageOnScreen_;
  buildPageOnScreen_ = {};
  if (!section || shown.spine != currentSpineIndex || shown.page != section->currentPage || shown.hasImages ||
      shown.message) {
    return false;
  }
  if (previewShown()) noteWholeSection();
  if (liveBarsOpen() && previewShown()) {
    // The page laid out alone, with the bars over it: the pass that takes them off draws it with its gray and has the
    // next page pre-rendered. Whatever they painted since went out of the write buffer, which still holds it.
    recoverSecondaryBufferIfNeeded(HalDisplay::WriteBufferHolds::DisplayedFrame);
    lastRenderedSpineIndex_ = currentSpineIndex;
    lastRenderedPageIndex_ = section->currentPage;
    lastRenderedPageCount_ = section->pageCount;
    LOG_INF("ERS", "Spine %d laid out anew under the bars; the page stands for page %d of %u", currentSpineIndex,
            section->currentPage + 1, section->pageCount);
    return true;
  }
  if (uiOverPage() || liveOverlayOpen()) return false;
  if (forceRefreshModeNextRender_ >= 0) return false;  // a clean refresh asked for during the build: drawn again now
  // What the render would have done first: the build is over, so its borrowed buffer goes back (the AA pass needs it).
  // As the page on the glass where it was the last push: the deferred pass's lend and cleanup keep it, and the next
  // turn can go one-pass, where a return seeded from an unknown frame left that turn two passes.
  recoverSecondaryBufferIfNeeded(shown.frame == renderer.framesShipped() ? HalDisplay::WriteBufferHolds::DisplayedFrame
                                                                         : HalDisplay::WriteBufferHolds::Unknown);
  lastRenderedSpineIndex_ = currentSpineIndex;
  lastRenderedPageIndex_ = section->currentPage;
  lastRenderedPageCount_ = section->pageCount;
  overlayLeftOnPanel_ = false;
  // The build drew it in black and white: its AA comes as the pass a turn defers it to, over the page as it is. Unless
  // it came while the build went on (BuildPageGray).
  const bool grayOnScreen = !BuildPageGray::owedAtBuildEnd(shown.gray);
  bool aaOwed = false;
  if (!grayOnScreen && getEffectiveTextAntiAliasing() && renderer.hasSecondaryBuffer()) {
    std::unique_ptr<Page> page = loadShownPage();
    if (page) {
      armBuildPageGray(shown, std::move(page));
      aaOwed = true;
    }
  }
  // And the next page's pre-render, which the AA pass asks for once it is done (an update asked for now would read to
  // the pass as a turn away from the page, and abort it).
  if (section->currentPage + 1 < section->pageCount && !backgroundBuildThrough_) {
    pendingPreRender = true;
    markStagedForCurrentPage();
    if (!aaOwed) requestUpdate();
  }
  LOG_INF("ERS", "Page %d of spine %d kept on screen after its build (AA %s)", section->currentPage + 1,
          currentSpineIndex,
          aaOwed         ? "owed"
          : grayOnScreen ? "on screen"
                         : "off");
  return true;
}

void EpubReaderActivity::armBuildPageGray(const BuildPageOnScreen& shown, std::unique_ptr<Page> page) {
  // The page's glyphs, as a render leaves them for its deferred pass: the build's draw gave its slots back for the
  // rest of the build, and the pass without them took 1,458 ms of planes on the X3 (920 on the X4 Pro) against
  // 116-149 ms after a turn (2026-11-15). The pass releases them (releasePageGlyphArena). As in renderContents(),
  // the misses and the built-in fonts' ring take their scratch from the secondary buffer. The build's page stays on
  // the glass: the lend keeps it as the framebuffer, and the return seeds the secondary with it, the frame the pass's
  // cleanup restores (#1067).
  {
    std::optional<ScratchLend> prewarmLend;
    if (renderer.hasSecondaryBuffer()) prewarmLend.emplace(renderer, ScratchLend::Keeps::PageStaysOnGlass);
    const glyph_miss::Scope misses(prewarmLend ? prewarmLend->arena() : nullptr);
    prewarmPageFonts(*page, shown.marginLeft, shown.contentTop);
  }
  sdFontSystem.releaseTtfMissMemory();
  pendingGrayscale_.active = true;
  pendingGrayscale_.page = std::move(page);
  pendingGrayscale_.covers = {/*text=*/true, /*pictures=*/false};
  pendingGrayscale_.picturesGray = false;
  pendingGrayscale_.fontId = getEffectiveReaderFontId();
  pendingGrayscale_.marginLeft = shown.marginLeft;
  pendingGrayscale_.contentTop = shown.contentTop;
  markStagedForCurrentPage();
}

void EpubReaderActivity::noteBuildThroughPage(const Page& page, const int marginLeft, const int contentTop,
                                              const bool grayWentOut) {
  buildThroughGray_ = {};
  if (!backgroundBuildThrough_ || grayWentOut || !section || !grayPassFor(page).any() || uiOverPage()) return;
  buildThroughGray_.shown = {currentSpineIndex, section->currentPage, page.hasImages(), marginLeft, contentTop};
  buildThroughGray_.frame = renderer.framesShipped();
}

bool EpubReaderActivity::serviceBuildThroughGray() {
  // Under the render lock (serviceBackgroundWork). A build-through sent this page out in black and white: a turn landed
  // while B was still laying out the next chapter in the buffer the gray needs (see BG_BUILD_THROUGH_PAGES). It stayed
  // that way until the next turn (X4, 2.53 bench: page 71 of 74, build done 0.3 s after it went out, next press 1.3 s
  // later). Its gray comes as soon as the buffer is back, ahead of the look-ahead that would take the buffer again.
  const BuildThroughGray owed = buildThroughGray_;
  if (owed.shown.spine < 0) return false;
  BuildThroughGate::OwedGrayState state;
  // And the write buffer still holds it: the pass's glyph lend and its restore take it for the page on screen. A build-
  // through holds the pre-render off, and nothing below runs before this.
  state.stillOnScreen = section && !section->hasActiveBuild() && owed.shown.spine == currentSpineIndex &&
                        owed.shown.page == section->currentPage && owed.frame == renderer.framesShipped() &&
                        !preRenderedPage.ready && !usePreRenderedBuffer;
  state.antiAliasing = grayPassGiven(owed.shown.hasImages).any();
  state.overPage = uiOverPage() || liveOverlayOpen();
  state.bufferLent =
      backgroundBorrowActive_ || secondaryBorrowed_ || secondaryBufferDegraded_ || !renderer.hasSecondaryBuffer();
  // A render already asked for (the status refresh B held back, a relayout) draws the page again, and decides its gray.
  state.busy = renderer.isRefreshPending() || pendingGrayscale_.active || imageProcessingActive_ || pageRedrawAsked() ||
               CooperativeAbort::shouldAbortLongTask();
  state.hasImages = owed.shown.hasImages;
  state.placeholders = pageHasPlaceholders;
  switch (BuildThroughGate::owedGray(state)) {
    case BuildThroughGate::OwedGray::Drop:
      buildThroughGray_ = {};
      return false;
    case BuildThroughGate::OwedGray::Later:
      // A lent buffer comes back through the work below (B's next slice ends its build): let it run. Anything else
      // passes within a tick or two; until then nothing below may draw into the write buffer, which the pass's glyph
      // lend and its restore take for the page on screen (a pre-render would).
      return !state.bufferLent;
    case BuildThroughGate::OwedGray::Redraw:
      buildThroughGray_ = {};
      LOG_INF("ERS", "Page %d of spine %d: drawn again with its gray after the build-through", owed.shown.page + 1,
              owed.shown.spine);
      requestUpdate();  // -> Normal pass, the buffer resident: pictures and gray
      return true;
    case BuildThroughGate::OwedGray::Pass:
      break;
  }
  buildThroughGray_ = {};
  std::unique_ptr<Page> page = loadShownPage();
  if (!page) return false;
  // As keepBuildPageOnScreen(): the deferred pass over the page as it is, then the next page's pre-render, which the
  // pass asks for once it is done and which a build-through had held off.
  armBuildPageGray(owed.shown, std::move(page));
  if (section->currentPage + 1 < section->pageCount) {
    pendingPreRender = true;
    markStagedForCurrentPage();
  }
  LOG_INF("ERS", "Page %d of spine %d: AA owed after the build-through", owed.shown.page + 1, owed.shown.spine);
  return true;
}

BuildPageGray::Pass EpubReaderActivity::buildPageGrayPass() const {
  // keepsPreviousFrame(): the frame on screen is in the secondary buffer, false on an S3 only where the PSRAM arena
  // could not be had and the buffer itself was lent. The arena is the live build's: Background-B's is handed back
  // before a build of the chapter on screen starts, or adopted by it.
  return BuildPageGray::passFor(HalCapabilities::buildsInPsram(), renderer.keepsPreviousFrame(),
                                secondaryBorrowed_ && buildScratch_ && buildScratch_->valid());
}

bool EpubReaderActivity::askBuildPageGray() {
  // The hint is read without the lock, so a tick with nothing due takes none. Taking the lock on every tick made the
  // Picco's chapter build 53-66 ms slower in 2.2-2.9 s (AA off, against a build without this call, n=3, 2026-11-17);
  // with the hint it built within 8 ms of that one.
  if (!buildPageGrayDue_.load(std::memory_order_acquire) || RenderLock::peek()) {
    return false;
  }
  RenderLock lock;
  const BuildPageOnScreen shown = buildPageOnScreen_;
  const BuildPageGray::Pass pass = buildPageGrayPass();
  if (!section || !section->hasActiveBuild() || shown.spine != currentSpineIndex ||
      shown.page != section->currentPage ||
      !BuildPageGray::whileBuilding(pass, getEffectiveTextAntiAliasing(), shown.hasImages,
                                    uiOverPage() || shown.message) ||
      shown.gray != BuildPageGray::Gray::None) {
    buildPageGrayDue_.store(false, std::memory_order_release);  // the page it was set for has gone, or has its gray
    return false;
  }
  if (!BuildPageGray::asksPassNow(shown.gray, renderer.isRefreshPending(), pendingGrayscale_.active)) {
    return false;  // a later tick
  }
  buildPageGrayDue_.store(false, std::memory_order_release);
  buildPageOnScreen_.gray = BuildPageGray::Gray::Asked;
  if (pass == BuildPageGray::Pass::Redraw) return runBuildPageGrayRedraw(shown);
  std::unique_ptr<Page> page = loadShownPage();
  if (!page) return false;  // the build's end asks again
  armBuildPageGray(shown, std::move(page));
  LOG_INF("ERS", "Page %d of spine %d: AA asked for while the build goes on", shown.page + 1, currentSpineIndex);
  return true;
}

bool EpubReaderActivity::runBuildPageGrayRedraw(const BuildPageOnScreen& shown) {
  // Between two slices of the build, which holds the secondary buffer as its arena: the write buffer holds the page as
  // it was pushed, and is the only copy of it. Everything the pass needs lives in a block of the arena's free tail, as
  // displayBuildPage()'s draw does, and goes back with it before the next slice: the page (its text in the block), the
  // status bar's pixels and the glyph slots. Nothing from the heap but the page's few objects, as that draw takes.
  BuildArena& arena = *buildScratch_;
  int bezelTop = 0, bezelRight = 0, bezelBottom = 0, bezelLeft = 0;
  renderer.getOrientedViewableTRBL(&bezelTop, &bezelRight, &bezelBottom, &bezelLeft);
  const BuildPageGray::ChromeBands bands =
      BuildPageGray::chromeBands(renderer.getScreenWidth(), renderer.getScreenHeight(), bezelTop,
                                 UITheme::getStatusBarTopHeight(automaticPageTurnActive), bezelBottom,
                                 UITheme::getStatusBarBottomHeight(automaticPageTurnActive));
  const BuildPageGray::Rect& top = bands.top;
  const BuildPageGray::Rect& bottom = bands.bottom;
  const size_t topBytes = renderer.getRegionByteSize(top.x, top.y, top.width, top.height);
  const size_t bottomBytes = renderer.getRegionByteSize(bottom.x, bottom.y, bottom.width, bottom.height);
  size_t arenaFree = 0;
  arena.freeTail(&arenaFree);
  const auto heapBefore = static_cast<unsigned long>(esp_get_free_heap_size());
  HalPowerManager::Lock powerLock;  // full clock, as for the deferred pass and the build's slices

  BuildArena::Block block = arena.reserveBlock();
  std::unique_ptr<Page> page = loadShownPage(&arena);
  uint8_t* const kept = page ? arena.allocArray<uint8_t>(topBytes + bottomBytes) : nullptr;
  if (!kept) {
    LOG_ERR("ERS",
            "Page %d of spine %d: its gray waits for the build's end (arena %u B free, status bar %u B, page %s)",
            shown.page + 1, currentSpineIndex, static_cast<unsigned>(arenaFree),
            static_cast<unsigned>(topBytes + bottomBytes), page ? "loaded" : "not loaded");
    page.reset();  // its text is in the block
    arena.release(block);
    return false;
  }
  // The frame as pushed: its digest, and the status bar's pixels, which are not drawn again (BuildPageGray).
  const size_t frameBytes = renderer.getBufferSize();
  const uint32_t pushed = frameregion::digest(renderer.getWriteTarget(), frameBytes);
  if (topBytes > 0) renderer.copyRegionToBuffer(top.x, top.y, top.width, top.height, kept, topBytes);
  if (bottomBytes > 0) {
    renderer.copyRegionToBuffer(bottom.x, bottom.y, bottom.width, bottom.height, kept + topBytes, bottomBytes);
  }

  const int fontId = getEffectiveReaderFontId();
  bool planeAborted = false;
  bool frameKept = false;
  GfxRenderer::GrayOverFrame pass;
  {
    // The glyphs, as displayBuildPage() draws them: slots and misses in the arena, given back as the scope ends.
    FontCacheManager::ScopedSlotArena slotArena(*renderer.getFontCacheManager(), &arena);
    const glyph_miss::Scope misses(&arena);
    prewarmPageFonts(*page, shown.marginLeft, shown.contentTop);
    pass = renderer.beginGrayscalePlanesOverFrame(
        [&](GfxRenderer::RenderMode) {
          if (!page->renderTextOnly(renderer, fontId, shown.marginLeft, shown.contentTop, /*abortable=*/true)) {
            planeAborted = true;
          }
        },
        [&] { return planeAborted || aaPreemptedByNavigation(); },
        [&] {
          // displayBuildPage()'s draw of the page, without what is drawn over it: the status bar comes back as kept.
          renderer.clearScreen();
          {
            ImageBlock::PlaceholderOnlyScope placeholders;
            page->render(renderer, fontId, shown.marginLeft, shown.contentTop, /*forceLoadLargeImages=*/false,
                         /*monochromeOutput=*/true);
          }
          if (topBytes > 0) renderer.copyBufferToRegion(top.x, top.y, top.width, top.height, kept, topBytes);
          if (bottomBytes > 0) {
            renderer.copyBufferToRegion(bottom.x, bottom.y, bottom.width, bottom.height, kept + topBytes, bottomBytes);
          }
          frameKept = frameregion::digest(renderer.getWriteTarget(), frameBytes) == pushed;
          return frameKept;
        });
  }
  page.reset();
  if (!arena.release(block)) LOG_ERR("ERS", "Build page AA: arena block could not be released (out of order)");
  // The gray's waveform, where the panel leaves it running: the build goes on through it, as through its page's own
  // refresh (BuildDuringRefresh.h). X3, 2026-12-23: 228 ms in which the build stopped. The page and the status bar's
  // pixels have done their work and their block is back, so the slices have the arena's tail again; nothing draws
  // before the cleanup, the render lock held. A press stops them, and the cleanup waits out the rest, as before.
  bool sliced = false;
  Section::BuildStep lastStep = Section::BuildStep::More;
  unsigned slices = 0;
  const unsigned long windowStart = millis();
  if (pass.grayPending) {
    while (section && section->hasActiveBuild() && !imageProcessingActive_ && renderer.refreshBusy() &&
           !aaPreemptedByNavigation()) {
      renderer.clearFontAccumulation();  // as runCurrentSectionSlice()
      lastStep = section->stepSectionBuild(makeSectionBuildParams(), BG_BUILD_BUDGET_MS);
      checkHeapIntegrity("after_gray_slice");
      sliced = true;
      ++slices;
      if (lastStep != Section::BuildStep::More ||
          residentBuildHeapLow(esp_get_free_heap_size(),
                               heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT))) {
        break;
      }
    }
    renderer.waitRefreshOffBus();
  }
  const unsigned long windowMs = millis() - windowStart;
  renderer.endGrayscalePlanesOverFrame(pass);
  const GfxRenderer::GrayscaleTimings& gt = pass.t;
  if (!gt.aborted) buildPageOnScreen_.gray = BuildPageGray::Gray::Shown;
  if (!frameKept) {
    // Never seen; the driver was told it has no baseline, so the next push is a clean one.
    LOG_ERR("ERS", "Build page AA: the page drawn again differs from the one pushed");
  }
  LOG_INF("ERS",
          "Deferred AA%s (redraw, during the build): planes=%lums gray=%lums redraw=%lums slices=%u/%lums frame=%s "
          "arena=%u+%u heap=%lu->%lu",
          gt.aborted ? " ABORTED" : "", gt.planesMs, gt.displayMs, gt.restoreMs, slices, windowMs,
          frameKept ? "same" : "DIFFERS", static_cast<unsigned>(arenaFree),
          static_cast<unsigned>(topBytes + bottomBytes), heapBefore,
          static_cast<unsigned long>(esp_get_free_heap_size()));
  // Last: the build's end, or the page it now reaches, may draw, and may leave no section.
  if (sliced) afterCurrentSectionSlice(lastStep);
  return true;
}

// Translate an absolute percent into a spine index plus a normalized position
// within that spine so we can jump after the section is loaded.
void EpubReaderActivity::jumpToPercent(const int percent) {
  int targetSpineIndex = 0;
  ProgressPpb spineProgress;
  if (!resolvePercent(percent, targetSpineIndex, spineProgress)) {
    return;
  }

  // Reset state so render() reloads and repositions on the target spine.
  {
    RenderLock lock(*this);
    currentSpineIndex = targetSpineIndex;
    navTarget = NavigationTarget::makePercent(spineProgress);
    section.reset();
    placeWasAskedFor();
  }
}

bool EpubReaderActivity::resolvePercent(int percent, int& targetSpineIndex, ProgressPpb& spineProgress) const {
  if (!epub) {
    return false;
  }

  const size_t bookSize = epub->getBookSize();
  if (bookSize == 0) {
    return false;
  }

  // Normalize input to 0-100 to avoid invalid jumps.
  percent = clampPercent(percent);

  // Convert percent into a byte-like absolute position across the spine sizes.
  // Use an overflow-safe computation: (bookSize / 100) * percent + (bookSize % 100) * percent / 100
  size_t targetSize =
      (bookSize / 100) * static_cast<size_t>(percent) + (bookSize % 100) * static_cast<size_t>(percent) / 100;
  if (percent >= 100) {
    // Ensure the final percent lands inside the last spine item.
    targetSize = bookSize - 1;
  }

  const int spineCount = epub->getSpineItemsCount();
  if (spineCount == 0) {
    return false;
  }

  // The spine item containing the absolute position.
  targetSpineIndex =
      findSpineForSize(spineCount, targetSize, [this](const int i) { return epub->getCumulativeSpineItemSize(i); });
  const size_t prevCumulative = targetSpineIndex > 0 ? epub->getCumulativeSpineItemSize(targetSpineIndex - 1) : 0;

  const size_t cumulative = epub->getCumulativeSpineItemSize(targetSpineIndex);
  const size_t spineSize = (cumulative > prevCumulative) ? (cumulative - prevCumulative) : 0;
  spineProgress = targetSize > prevCumulative ? ProgressPpb::of(targetSize - prevCumulative, spineSize) : ProgressPpb();
  return true;
}

void EpubReaderActivity::openDictionary(const int touchX, const int touchY) {
  {
    RenderLock lock(*this);
    if (!section) return;
  }

  if (SETTINGS.dictionaryName[0] == '\0') {
    // Send the user somewhere they can act rather than showing a popup that
    // only tells them what is missing.
    suspendBackgroundWork();
    startActivityForResult(std::make_unique<DictionarySelectionActivity>(renderer, mappedInput),
                           [this](const ActivityResult&) {
                             resumeBackgroundWork();
                             requestUpdate();
                           });
    return;
  }

  std::unique_ptr<Page> page;
  {
    RenderLock lock(*this);
    if (!section) return;
    page = loadShownPage();
  }
  if (!page) {
    LOG_ERR("ERS", "Dictionary: could not load the current page");
    return;
  }

  const RenderLayout layout = computeRenderLayout();
  const int effectiveFontId = getEffectiveReaderFontId();
  // Before startActivityForResult, which only hands back the borrowed buffer:
  // the overlay wants the heap a completed look-ahead section is sitting on.
  suspendBackgroundWork();
  // The book's patterns, as its section build installs them: a styled definition hyphenates by them.
  auto overlay = makeUniqueNoThrow<DictionaryWordSelectActivity>(
      renderer, mappedInput, std::move(page), effectiveFontId, layout.marginLeft, layout.marginTop,
      TypographyProfile::forLanguage(epub->getLanguage()).hyphenator);
#if CP_TOUCH_UI
  if (overlay && touchX >= 0) overlay->lookUpWordAt(touchX, touchY);
#else
  (void)touchX;
  (void)touchY;
#endif
  startActivityForResult(std::move(overlay), [this](const ActivityResult& result) {
    resumeBackgroundWork();
    // A long Confirm on a word searches the book for it.
    const auto* word = result.isCancelled ? nullptr : std::get_if<WordSearchResult>(&result.data);
    if (word != nullptr && !word->word.empty()) {
      openBookSearch(word->word);
      return;
    }
    requestUpdate();
  });
}

void EpubReaderActivity::onReaderMenuConfirm(EpubReaderMenuActivity::MenuAction action) {
  switch (action) {
    case EpubReaderMenuActivity::MenuAction::SELECT_CHAPTER: {
      int spineIdx;
      int tocIdx;
      {
        RenderLock lock(*this);
        spineIdx = currentSpineIndex;
        tocIdx = chapterAtReader().value_or(shownTocIndex());
      }
      const std::string path = epub->getPath();
      startActivityForResult(
          std::make_unique<EpubReaderChapterSelectionActivity>(renderer, mappedInput, epub, path, spineIdx, tocIdx),
          [this](const ActivityResult& result) {
            if (result.isCancelled) return;
            // The chapter list's own paint consumed the override armed before it launched
            // (one-shot, see consumeRefreshOverride); arm a fresh one here so the resumed
            // reader page gets a clean HALF_REFRESH instead of a FAST diff against RED RAM
            // that still holds the chapter list's last frame.
            ReaderUtils::enforceExitFullRefresh(renderer);
            RenderLock lock(*this);
            const int entry = std::get<ChapterResult>(result.data).tocIndex;
            jumpToChapter(ChapterJump::toEntry(*epub, currentSpineIndex, section.get(), entry));
          });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::DICTIONARY:
      openDictionary();
      break;
    case EpubReaderMenuActivity::MenuAction::FOOTNOTES:
      openFootnoteList();
      break;
    case EpubReaderMenuActivity::MenuAction::GO_TO_PERCENT: {
      ProgressPpb bookProgress;
      {
        RenderLock lock(*this);
        if (epub && epub->getBookSize() > 0 && section && section->pageCount > 0) {
          bookProgress = BookEnd::shownProgress(
              epub->calculateProgress(currentSpineIndex, ProgressPpb::of(section->currentPage, shownPageCount())),
              section->endsBeforeItsText());
        }
      }
      const int initialPercent = clampPercent(bookProgress.percentHalfUp());
      startActivityForResult(std::make_unique<EpubReaderPercentSelectionActivity>(renderer, mappedInput, initialPercent,
                                                                                  pageProgressionRtl_.load()),
                             [this](const ActivityResult& result) {
                               if (!result.isCancelled) {
                                 jumpToPercent(std::get<PercentResult>(result.data).percent);
                               }
                             });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::GO_TO_PRINTED_PAGE: {
      if (!epub) break;
      // Integer label range for the numeric input's bounds. Streamed (not loadPrintedPageList) so
      // the whole list is never held in RAM — see Epub::hasNumericPrintedPages for why.
      int minLabel = 0;
      int maxLabel = 0;
      if (!epub->getPrintedPageLabelRange(minLabel, maxLabel)) {
        break;  // no integer labels — shouldn't happen if the menu item was shown
      }

      // Pre-fill with the printed page the reader is currently on (or the nearest one before
      // it — rendered device pages rarely carry an anchor themselves, but they sit between
      // two printed pages, so the closest prior anchor is the "you're here" hint). Falls
      // back to the lowest integer label in the book if no prior anchor exists.
      int initialValue = minLabel;
      {
        RenderLock lock(*this);
        if (section) {
          if (const auto rawLabel =
                  section->getNearestPrintedPageLabelAtOrBefore(static_cast<uint16_t>(section->currentPage))) {
            if (const auto n = parsePrintedPageLabel(*rawLabel)) {
              initialValue = *n;
            }
          }
        }
      }

      startActivityForResult(
          std::make_unique<EpubReaderPrintedPageInputActivity>(renderer, mappedInput, initialValue, minLabel, maxLabel),
          [this](const ActivityResult& result) {
            if (result.isCancelled) return;
            const auto& pick = std::get<PrintedPageResult>(result.data);
            // pick.label is always a numeric string (std::to_string of the picked value). Resolve it
            // back to a (href, anchor) by streaming the list again — no full-list vector retained.
            const auto value = parsePrintedPageLabel(pick.label);
            if (!value) return;
            const auto entry = epub->findPrintedPageByLabel(*value);
            if (!entry) {
              LOG_DBG("ERS", "printed-page jump: label '%s' not found in pagelist", pick.label.c_str());
              return;
            }
            const int spineIdx = epub->getSpineIndexForPath(entry->href);
            if (spineIdx < 0) {
              LOG_DBG("ERS", "printed-page jump: could not resolve spine for href=%s", entry->href.c_str());
              return;
            }
            {
              RenderLock lock(*this);
              placeWasAskedFor();
              currentSpineIndex = spineIdx;
              navTarget =
                  entry->anchor.empty() ? NavigationTarget::makePage(0) : NavigationTarget::makeAnchor(entry->anchor);
              section.reset();
            }
            requestUpdate();
          });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::DISPLAY_QR: {
      std::unique_ptr<Page> p;
      {
        RenderLock lock(*this);
        if (section && section->currentPage >= 0 && section->currentPage < section->pageCount) {
          p = loadShownPage();
        }
      }
      if (p) {
        std::string fullText;
        p->forEachTextLine(renderer, getEffectiveReaderFontId(), 0, 0, [&](const PageTextLine& line) {
          if (line.start != PageTextLine::Start::Follows && !fullText.empty()) fullText.push_back(' ');
          // In reading order: a right-to-left line stores its words left to right, and a token split into
          // glued pieces, or CJK text, reads without a space inside it.
          line.block.appendReadingText(fullText);
        });
        if (!fullText.empty()) {
          startActivityForResult(std::make_unique<QrDisplayActivity>(renderer, mappedInput, fullText),
                                 [this](const ActivityResult& result) {});
          break;
        }
      }
      // If no text or page loading failed, just close menu
      requestUpdate();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::STAR_PAGE: {
      {
        RenderLock lock(*this);
        toggleStarOnCurrentPage();
      }
      break;
    }
    case EpubReaderMenuActivity::MenuAction::STARRED_PAGES: {
      startActivityForResult(
          std::make_unique<StarredPagesActivity>(renderer, mappedInput, bookmarkStore, epub),
          [this](const ActivityResult& result) {
            if (!result.isCancelled) {
              const auto& starred = std::get<StarredPageResult>(result.data);
              RenderLock lock(*this);
              placeWasAskedFor();
              if (currentSpineIndex != starred.spineIndex || !section || section->currentPage != starred.pageNumber) {
                navTarget =
                    starJumpTarget(static_cast<uint16_t>(starred.spineIndex), static_cast<uint16_t>(starred.pageNumber),
                                   Section::layoutFingerprintFor(*epub, starred.spineIndex, makeSectionBuildParams()));
                currentSpineIndex = starred.spineIndex;
                section.reset();
              }
            }
          });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::GO_HOME: {
      // The bars' Exit and the menu's Home: the clean refresh a long Back arms, which onExit() arms only after an
      // anti-aliased page (#1115).
      ReaderUtils::enforceExitFullRefresh(renderer);
      if (tryAutoPushOnClose()) return;
      onGoHome();
      return;
    }
    case EpubReaderMenuActivity::MenuAction::READING_STATS_FOR_BOOK: {
      // Jump to this book's detail screen using the same filename-hash docId
      // the session was opened with. The in-flight session's time isn't
      // visible here — it lands in the store only when end() runs on reader
      // exit. For a brand-new book that's never been finished a session yet
      // the screen will show "no data"; that's accurate.
      if (!epub) break;
      startActivityForResult(std::make_unique<ReadingStatsBookDetailActivity>(
                                 renderer, mappedInput, KOReaderDocumentId::calculateFromFilename(epub->getPath())),
                             [this](const ActivityResult&) { requestUpdate(); });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::SEARCH:
      openBookSearch();
      break;
    case EpubReaderMenuActivity::MenuAction::BOOK_INFO: {
      if (!epub) break;
      startActivityForResult(std::make_unique<BookInfoActivity>(renderer, mappedInput, epub->getPath()),
                             [this](const ActivityResult&) { requestUpdate(); });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::MARK_AS_READ: {
      if (!epub) {
        break;
      }
      // As a turn past the last page: the finished-book pass writes the 100% record and opens the finished-book flow.
      // With the reader left on its page, onExit() saved that page over the record, and the book was where it had
      // been before the mark.
      {
        RenderLock lock(*this);
        placeWasAskedFor();
        navTarget = NavigationTarget::makeLastPage();
        currentSpineIndex = epub->getSpineItemsCount();
        section.reset();
      }
      requestUpdate();
      return;
    }
    case EpubReaderMenuActivity::MenuAction::DELETE_CACHE: {
      if (!epub) break;
      // The Library's question. The answer only goes Home: the folder is cleared in onExit(), once
      // the reader has saved into it for the last time, whatever state the section is in.
      auto confirmation = std::make_unique<ConfirmationActivity>(renderer, mappedInput,
                                                                 ClearCacheActivity::bookQuestion(epub->getTitle()));
      startActivityForResult(std::move(confirmation), [this](const ActivityResult& res) {
        if (res.isCancelled) {
          // Back to the page from a full-screen prompt, as from the menu itself.
          ReaderUtils::enforceExitFullRefresh(renderer);
          requestUpdate();
          return;
        }
        clearCacheOnExit_ = ClearCacheActivity::keepFor(res);
        onGoHome();
      });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::RENDER_BENCHMARK: {
#if ENABLE_BENCHMARKS
      runRenderBenchmark();
#endif  // ENABLE_BENCHMARKS
      break;
    }
    case EpubReaderMenuActivity::MenuAction::SCREENSHOT: {
      {
        RenderLock lock(*this);
        pendingScreenshot = true;
      }
      requestUpdate();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::PULL_REMOTE: {
      // One-tap pull path: run network preconditions and apply remote progress
      // directly instead of showing an intermediate chooser screen.
      if (KOREADER_STORE.hasCredentials()) {
        launchKOReaderSync(SyncLaunchMode::PULL_REMOTE);
      }
      break;
    }
    case EpubReaderMenuActivity::MenuAction::PUSH_LOCAL: {
      // One-tap push path: run network preconditions and upload local progress
      // directly for KOReader-like "sync now" behavior.
      if (KOREADER_STORE.hasCredentials()) {
        launchKOReaderSync(SyncLaunchMode::PUSH_LOCAL);
      }
      break;
    }
    case EpubReaderMenuActivity::MenuAction::COMPARE_REMOTE: {
      // The menu's third sync entry: the same compare-then-choose flow a long Confirm press starts.
      if (KOREADER_STORE.hasCredentials()) {
        launchKOReaderSync(SyncLaunchMode::COMPARE);
      }
      break;
    }
  }
}

bool EpubReaderActivity::applyPendingBookmarkJump() {
  auto& jump = APP_STATE.pendingBookmarkJump;
  if (!jump.active || !epub || jump.bookPath != epub->getPath()) {
    return false;
  }
  LOG_DBG("ERS", "Applying pending bookmark jump: spine=%u page=%u", jump.spineIndex, jump.pageNumber);
  if (jump.spineIndex >= static_cast<uint16_t>(epub->getSpineItemsCount())) {
    LOG_ERR("ERS", "Invalid bookmark jump spine index %u, resetting to 0", jump.spineIndex);
    jump.spineIndex = 0;
    jump.pageNumber = 0;
  }
  // Seed live state directly; the persistent write is for crash recovery only.
  // saveProgress() on the next render overwrites with the real percent.
  currentSpineIndex = jump.spineIndex;
  navTarget = NavigationTarget::makeSavedPage(jump.spineIndex, jump.pageNumber, /*pageCount=*/0, /*paragraph=*/0);
  const uint16_t savedPage = Bookmark::isPage(jump.pageNumber) ? jump.pageNumber : 0;
  if (!writeReaderProgressCache(epub->getCachePath(), epub->format(), jump.spineIndex, savedPage, 0,
                                epubProgressPercentByte(*epub, jump.spineIndex, savedPage, 0))) {
    LOG_ERR("ERS", "Failed to persist bookmark jump to progress.bin; live state still seeded");
  }
  placeWasAskedFor();
  jump.clear();
  APP_STATE.saveToFile();
  return true;
}

void EpubReaderActivity::toggleStarOnCurrentPage() {
  if (!section || section->currentPage < 0 || section->currentPage >= section->pageCount) return;
  const int page = section->currentPage;
  // A star on the heading file this page now holds (set before the join) is this page's: toggled off here.
  const auto carried = carriedStarHere();
  bookmarkStore.toggle(carried ? carried->first : static_cast<uint16_t>(currentSpineIndex),
                       carried ? carried->second : static_cast<uint16_t>(page),
                       carried ? StarAnchor{} : StarAnchoring::forPage(*section, page));
  tellBookmarkLost();
  starUpkeep_ = {};  // its text is to be named
  requestUpdate();
}

EpubReaderActivity::NavigationTarget EpubReaderActivity::starJumpTarget(const uint16_t spine, const uint16_t number,
                                                                        const uint32_t expectedLayout) {
  const uint16_t page = Bookmark::isPage(number) ? number : 0;
  const NavigationTarget target = NavigationTarget::makeSavedPage(spine, page, /*pageCount=*/0, /*paragraph=*/0);
  const auto star = bookmarkStore.find(spine, number);
  if (!star || star->anchor.layout == 0) return target;
  const StarAnchor& anchor = star->anchor;
  // The text's offset, counted under this section format: no parse, whatever the layout, and from Global Bookmarks too.
  std::optional<uint32_t> offset = StarAnchoring::knownOffset(anchor);
  if (!offset) {
    // Without one, the star's page while it was counted in the layout the chapter will be shown in, no parse either.
    if (expectedLayout != 0 && anchor.layout == expectedLayout) return target;
    if (anchor.xpath.empty() || anchor.isLost(Section::formatVersion())) {
      offset = StarAnchoring::textOffset(bookmarkStore, *star, epub);  // no parse: the offset it has, or none
    } else {
      // Else its XPath, in the secondary framebuffer, as stepStarredPages() parses. The page drawn next is the one
      // jumped to, not one patched over the page on screen.
      ScratchLend lend(renderer, quietLendKeeps());
      offset = StarAnchoring::textOffset(bookmarkStore, *star, epub, lend.arena());
    }
    if (!offset) return target;
  }
  starUpkeep_ = {};  // the star's text is known now: it settles without a parse
  // The page stands while it still starts on that text; otherwise the page holding it (EpubNavigationTarget). No page
  // count: the one it was counted in says nothing about the layout it lands in.
  return NavigationTarget::makeSavedPage(spine, page, /*pageCount=*/0, /*paragraph=*/0, *offset,
                                         StarAnchoring::pictureOf(anchor));
}

#if SERIAL_TEST_API
void EpubReaderActivity::applyPendingPercentJump() {
  auto& jump = APP_STATE.pendingPercentJump;
  if (!jump.active || !epub || jump.bookPath != epub->getPath()) {
    return;
  }
  int spine = 0;
  ProgressPpb progress;
  if (resolvePercent(jump.percent, spine, progress)) {
    LOG_DBG("ERS", "Applying pending percent jump: %d%% -> spine=%d at %lu ppb", jump.percent, spine,
            static_cast<unsigned long>(progress.ppb()));
    placeWasAskedFor();
    currentSpineIndex = spine;
    navTarget = NavigationTarget::makePercent(progress);
  }
  jump = {};
}
#endif  // SERIAL_TEST_API

void EpubReaderActivity::applyOrientation(const uint8_t orientation) {
  // No-op if the selected orientation matches current settings.
  if (SETTINGS.orientation == orientation) {
    return;
  }

  {
    RenderLock lock(*this);

    // Persist the selection so the reader keeps the new orientation on next launch.
    SETTINGS.orientation = orientation;
    SETTINGS.saveToFile();

    // Update renderer orientation to match the new logical coordinate system.
    ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);

    // Lay the chapter out again in the new orientation, at the text on screen.
    layoutPreview_.reset();
    resetSectionKeepingPosition();
  }
}

void EpubReaderActivity::turnByHand(const uint8_t orientation) {
  if (SETTINGS.orientation != orientation) halTiltSensor.turnedByHand(SETTINGS.orientation);
  applyOrientation(orientation);
}

void EpubReaderActivity::applyTextDarkness(const uint8_t textDarkness) {
  if (SETTINGS.textDarkness == textDarkness) {
    return;
  }
  SETTINGS.textDarkness = textDarkness;
  SETTINGS.saveToFile();
  renderer.setTextDarkness(getEffectiveTextDarkness());
  // Force a re-render so the new darkness is visible immediately.
  requestUpdate();
}

void EpubReaderActivity::stopAutomaticPageTurn() {
  if (!automaticPageTurnActive) {
    return;
  }

  automaticPageTurnActive = false;

  if (UITheme::getStatusBarHeight(true) == UITheme::getStatusBarHeight()) {
    return;
  }

  RenderLock lock(*this);
  pendingPreRender = false;
  usePreRenderedBuffer = false;
  preRenderedPage.ready = false;
  preRenderedPlanesStaged_ = false;
  pendingGrayscale_ = {};
  layoutPreview_.reset();
  resetSectionKeepingPosition();
}

void EpubReaderActivity::toggleAutoPageTurn(const uint8_t seconds) {
  if (seconds == 0) {
    stopAutomaticPageTurn();
    return;
  }

  lastPageTurnTime = millis();
  pageTurnDuration = seconds * 1000UL;
  automaticPageTurnActive = true;

  // Reset cached section when automatic page turn adds a forced status item band.
  if (UITheme::getStatusBarHeight(true) != UITheme::getStatusBarHeight()) {
    RenderLock lock(*this);
    layoutPreview_.reset();
    resetSectionKeepingPosition();
  }
}

bool EpubReaderActivity::applyBookReaderOverrides(BookReaderOverrides next, const bool profilesSaved) {
  if (!epub) {
    return false;
  }

  // Built-in and SD font overrides are mutually exclusive; explicit built-in wins.
  if (next.fontFamilyOverride >= 0) {
    next.sdFontFamilyOverride.clear();
  } else if (!next.sdFontFamilyOverride.empty()) {
    next.fontFamilyOverride = -1;
  }

  // A saved profile can change what the book is read with while its own values stay equal.
  if (next == settings_.own && !profilesSaved) {
    return false;
  }

  // An unchanged pick keeps the profile the book is read with: nothing to read from the card. Unless one was saved.
  BookReaderSettings after;
  if (next.profileOverride == settings_.own.profileOverride && !profilesSaved) {
    after = settings_;
    after.own = std::move(next);
  } else {
    after = bookReaderSettings(std::move(next), settings_.traits);
  }
  return applyBookReaderSettings(std::move(after));
}

void EpubReaderActivity::saveOwnSettings(BookReaderSettings& settings) const {
  BookReaderOverrides own = settings.own;
  if (!RECENT_BOOKS.setReaderOverrides(epub->getPath(), own)) {
    LOG_ERR("ERS", "The book's own settings could not be saved");
    return;
  }
  if (own == settings.own) return;
  LOG_INF("ERS", "The book's own settings are read now");
  if (own.profileOverride == settings.own.profileOverride) {
    settings.own = std::move(own);
  } else {
    settings = bookReaderSettings(std::move(own), settings.traits);
  }
}

bool EpubReaderActivity::applyBookReaderSettings(BookReaderSettings after) {
  if (!epub) {
    return false;
  }
  saveOwnSettings(after);

  // What is only drawn (guide dots, darkness, images in black and white) must not fall through to the section
  // relayout below.
  const bool layoutUnchanged = sameLayout(settings_, after);
  const auto textDarkness = static_cast<uint8_t>(after.value(Field::TextDarkness));
  const bool darknessChanged = textDarkness != getEffectiveTextDarkness();
  const bool stylesSwitchedOn = !getEffectiveEmbeddedStyle() && after.value(Field::EmbeddedStyle) != 0;

  {
    // The render task reads the font names in there.
    RenderLock lock(*this);
    settings_ = std::move(after);
  }
  if (darknessChanged) renderer.setTextDarkness(textDarkness);

  if (layoutUnchanged) {
    // Persisted above, and the repaint on resume picks the new value up in render(). No section relayout, no refresh
    // override.
    return false;
  }

  return relayoutWithChangedSettings(stylesSwitchedOn);
}

EpubReaderActivity::AfterReopen EpubReaderActivity::afterReopen_;

void EpubReaderActivity::takeOverFromReopened() {
  AfterReopen left = std::exchange(afterReopen_, {});
  // The screens in between: the one that loads the book, and this one. More, and something else came first.
  constexpr uint32_t kScreensToHere = 2;
  if (left.bookPath != epub->getPath() ||
      activityManager.activityChangeCount() - left.activityChanges > kScreensToHere) {
    return;
  }
  if (!left.notice.empty()) {
    ToggleNotice::showMessage(left.notice.c_str(), ToggleNotice::Stays::Briefly, /*afterFrame=*/true);
  }
  if (left.autoTurnSeconds != 0) toggleAutoPageTurn(left.autoTurnSeconds);
  onceShown_ = std::move(left.then);
}

bool EpubReaderActivity::leavesTheBook(const EpubReaderMenuActivity::MenuAction action) {
  using MenuAction = EpubReaderMenuActivity::MenuAction;
  return action == MenuAction::GO_HOME || action == MenuAction::PULL_REMOTE || action == MenuAction::PUSH_LOCAL ||
         action == MenuAction::COMPARE_REMOTE;
}

void EpubReaderActivity::pickNextProfile() {
  if (!epub) return;
  const ReadingProfiles profiles = ReadingProfiles::load();
  if (profiles.all().empty()) {
    ToggleNotice::showMessage(profiles.unreadable() ? tr(STR_READING_PROFILES_UNREADABLE) : tr(STR_NO_READING_PROFILES),
                              ToggleNotice::Stays::UntilPress, /*afterFrame=*/false);
    return;
  }
  const int8_t choice = nextChoice(settings_, profiles);
  const ReadingProfile* const picked = choice > 0 ? profiles.find(static_cast<uint8_t>(choice)) : nullptr;
  // A name has up to ReadingProfiles::kMaxNameBytes, and the label before it is translated.
  char notice[96];
  snprintf(notice, sizeof(notice), "%s: %s", tr(STR_PROFILE), picked ? picked->name.c_str() : tr(STR_NONE_OPT));
  if (applyBookReaderSettings(
          bookReaderSettings(withChoice(settings_.own, choice, profiles), profiles, settings_.traits))) {
    afterReopen_.notice = notice;
    return;
  }
  requestUpdate();
  ToggleNotice::showMessage(notice, ToggleNotice::Stays::Briefly, /*afterFrame=*/true);
}

bool EpubReaderActivity::relayoutWithChangedSettings(const bool stylesSwitchedOn,
                                                     const ReaderLayoutValues* const layoutTabBefore) {
  // Publisher Fonts that apply to the book now and have never examined it: switched on for it, or its own font family
  // or style turned off. Only an open examines them, under the indexing popup and in the lent framebuffer
  // (ReaderActivity::onEnter); loaded from here, they would wait (ensureSdFontLoadedForPath) and the book would stay
  // in its old font until it was next opened. So it is opened again, as a KOReader sync does: onExit saves the page
  // and its paragraph, which the new layout lands on. Read after the overrides were persisted above, as it reads
  // them from the book's folder (RecentBooksStore::readerOverrides). An examination that fails stays pending for only a
  // few attempts (BookFonts::prepare).
  //
  // Publisher Styles switched on for a book whose open skipped its stylesheet (ReaderActivity::loadEpub): a chapter
  // build only loads the compiled rules, and would lay out without them. The open compiles them, the same way. Asked at
  // the switch alone: a sheet that can never be cached (Epub::parseCssFiles) must not reopen the book at every change.
  const CssParser* const css = epub->getCssParser();
  const bool sheetMissing = stylesSwitchedOn && css != nullptr && !css->cacheIsCurrent();
  if (sheetMissing || bookFontsPendingForPath(epub->getPath().c_str())) {
    LOG_INF("ERS", "Reopening the book: %s",
            sheetMissing ? "its stylesheet was not compiled" : "Publisher Fonts now apply and were not examined yet");
    afterReopen_ = {};
    afterReopen_.bookPath = epub->getPath();
    afterReopen_.activityChanges = activityManager.activityChangeCount();
    if (automaticPageTurnActive) afterReopen_.autoTurnSeconds = static_cast<uint8_t>(pageTurnDuration / 1000UL);
    activityManager.openBook(epub->getPath());
    return true;
  }

  // A changed override forces a full section relayout (section.reset() below → rebuild with the
  // "Indexing…" popup). That popup FAST-refreshes against whatever is on the panel; when the change
  // arrived via the full-screen selector, the extra menu/submenu/selector redraws leave the FAST
  // baseline out of sync and the popup box ghosts. Arm a one-shot HALF so drawPopup() establishes a
  // clean baseline — the same deliberate-transition signal the chapter/percent/footnote jumps use
  // (hasRefreshOverridePending() at the popup then also arms forceHalfRefreshAfterPopup_ for the
  // first content page). Reached only when something actually changed (early-out above), so routine
  // no-op reopens of the menu don't pay for it.
  // Not under the live bars: no full-screen selector came between, and a HALF at each step would flash the page.
  if (!liveBarsOpen()) ReaderUtils::enforceExitFullRefresh(renderer);

  RenderLock lock(*this);

  // The SD font was only ever (re)loaded on BOOK OPEN: ensureSdFontLoadedForPath() was called from
  // ReaderActivity::onEnter() and nowhere else. Changing the font or the size
  // from the reader menu therefore left the previously loaded face in place, and because
  // resolveFontId() demanded an exact point-size match, a size change fell back to the built-in
  // family until the book was closed and reopened. Both symptoms, one missing call. The resolver
  // now serves any size from the loaded face through a scaled alias, but that alias is made by
  // this very call (SdCardFontManager::ensureSizeAlias), so it is still the fix.
  //
  // Safe here and not earlier: the overrides are already persisted to RECENT_BOOKS above, which is
  // what the path-based resolution reads, and the RenderLock this holds is the one the cold-load
  // popup expects its caller to own.
  if (epub) ensureSdFontLoadedForPath(epub->getPath().c_str());
  if (layoutTabBefore && previewLayoutChange(*layoutTabBefore)) return false;
  saveOwedSettings();  // the chapter is laid out at once, which leaves no heap for it
  layoutPreview_.reset();
  resetSectionKeepingPosition();
  // Owed until a pass draws it, whatever the build has come to by then: one that ended as it reached the page, at the
  // end of a chapter, left the bars over the old page and its Indexing box for good (liveOverlayPageDue; X3).
  if (liveBarsOpen()) liveOverlayPageOwed_ = liveLayoutChanged_ = true;
  return false;
}

void EpubReaderActivity::resetSectionKeepingPosition() {
  if (section) navTarget = navTarget.acrossRelayout(*section, currentSpineIndex, landedPlace(), readingOffset());
  section.reset();
}

bool EpubReaderActivity::getEffectiveEmbeddedStyle() const { return settings_.value(Field::EmbeddedStyle) != 0; }

bool EpubReaderActivity::getEffectiveBionicReading() const { return settings_.value(Field::BionicReading) != 0; }

uint8_t EpubReaderActivity::imageRenderingSetting() const {
  return static_cast<uint8_t>(settings_.value(Field::ImageRendering));
}

// Here, at the top of every render, because the Images setting changes in several places (the book's menu, a profile,
// the global setting) and each of them draws the page again. Under the render lock, as every decode is.
void EpubReaderActivity::takeOneBitRule() {
  const OneBitRule rule = ReaderImageMode::oneBitRule(imageRenderingSetting());
  if (rule == ImageBlock::oneBitRule()) return;
  ImageBlock::setOneBitRule(rule);
  imageWarmCleanSpine_ = -1;  // the image lane found this window's pictures cached under the other rule
}

uint8_t EpubReaderActivity::getEffectiveImageRendering() const {
  return ReaderImageMode::forOutput(imageRenderingSetting(), renderer.isOutputInverted(), graysPicturesInverted());
}

bool EpubReaderActivity::imagesTakeGrayPass(const Page& page) const {
  return ReaderImageMode::imagesTakeGrayPass(page.hasImages(), getEffectiveImageRendering());
}

PageGrayPass::Covers EpubReaderActivity::grayPassFor(const Page& page) const {
  // Beside text, a picture in a table's cell counts like any other, as in imagesTakeGrayPass(): the pass runs anyway.
  // Without text the pass runs for the pictures it draws, and it draws none in a table.
  return grayPassGiven(getEffectiveTextAntiAliasing() ? page.hasImages() : page.hasImagesOutsideTables());
}

PageGrayPass::Covers EpubReaderActivity::grayPassGiven(const bool pageHasPictures) const {
  return PageGrayPass::covers(getEffectiveTextAntiAliasing(), graysPicturesInverted(), pageHasPictures,
                              getEffectiveImageRendering());
}

bool EpubReaderActivity::graysPicturesInverted() const {
  return PageGrayPass::graysInverted(grayIsWanted(), renderer.graysPicturesWhileInverted());
}

bool EpubReaderActivity::grayIsWanted() const {
  // cppcheck-suppress knownConditionTrueFalse ; a compile-time constant on Murphy, live on the other boards
  if (!HalCapabilities::panelShowsGray()) return false;  // a book's stored override included
  return effectiveTextAntiAliasingMode() != CrossPointSettings::TEXT_AA_OFF;
}

bool EpubReaderActivity::getEffectiveTextAntiAliasing() const {
  return DarkMode::showsTextAntiAliasing(grayIsWanted(), renderer.isOutputInverted(), renderer.invertsGrayFrame());
}

uint8_t EpubReaderActivity::effectiveTextAntiAliasingMode() const {
  return static_cast<uint8_t>(settings_.value(Field::TextAntiAliasing));
}

bool EpubReaderActivity::getEffectiveFastTextAntiAliasing() const {
  return effectiveTextAntiAliasingMode() == CrossPointSettings::TEXT_AA_FAST && display.supportsOnePassText() &&
         getEffectiveTextAntiAliasing();
}

uint8_t EpubReaderActivity::getEffectiveMarginHorizontal() const {
  return static_cast<uint8_t>(settings_.value(Field::MarginHorizontal));
}

bool EpubReaderActivity::getEffectiveExtraParagraphSpacing() const {
  return settings_.value(Field::ExtraParagraphSpacing) != 0;
}

uint8_t EpubReaderActivity::getEffectiveTextDarkness() const {
  return static_cast<uint8_t>(settings_.value(Field::TextDarkness));
}

// The same choice where the planes are composed in the frame buffers (the X3, and the X4, X4 Pro and X4 Classic with an
// SSD1677).
bool EpubReaderActivity::onePassComposedFor(const Page& page) const {
  return getEffectiveFastTextAntiAliasing() && renderer.composesOnePassText() && !imagesTakeGrayPass(page);
}

// The page is in the write buffer. The buffer holding the page on screen becomes the old plane: it
// keeps what was white and stays white, and the page's gray is drawn into it, which only ever sets
// bits. Then page and gray go up in one refresh. False, with nothing drawn or shown, when the frame on
// screen is not known: the caller then shows the page and its gray the two-pass way.
bool EpubReaderActivity::displayComposedOnePass(const Page& page, const int marginLeft, const int contentTop,
                                                const HalDisplay::RefreshMode mode) {
  if (!renderer.beginOnePassMask()) return false;
  const auto t0 = millis();
  renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);  // MSB marks every gray pixel, light and dark
  page.renderTextOnly(renderer, getEffectiveReaderFontId(), marginLeft, contentTop);
  renderer.setRenderMode(GfxRenderer::BW);
  const auto t1 = millis();
  renderer.displayOnePassFrame(mode);
  LOG_DBG("ERS", "One-pass AA (composed): gray=%lums upload=%lums", t1 - t0, millis() - t1);
  return true;
}

// On a panel that keeps a deeper gray buffer of its own, a page with pictures goes out on that buffer
// (ReaderGrayCanvas): composed from what the page render just drew, the pictures painted over in their own grays, and
// shown with the panel's full gray refresh, which blocks until the page is up. Each picture is decoded again for it;
// no pixel cache holds 8 bits. False, with nothing shown, when the page goes out as every other one does: a panel
// without such a buffer, no picture to show (none, all boxes, the Images setting), no buffer to borrow, or not one
// picture whose gray could be painted.
bool EpubReaderActivity::displayPageOnGrayCanvas(const Page& page, const int marginLeft, const int contentTop,
                                                 const uint8_t* capLsb, const uint8_t* capMsb,
                                                 const bool picturesAreBoxes, const bool forceLoadLargeImages) {
  if constexpr (!HalDisplay::kMayLendGray8Canvas) return false;  // a build without such a panel carries none of this
  // Under the live bars the page goes out with them, in the frame drawn: the canvas holds the page alone.
  if (liveOverlayOpen()) return false;
  const bool pageHasPictures =
      page.hasImages() && !page.allImagesArePlaceholders(forceLoadLargeImages, /*monochromeOutput=*/true);
  if (!ReaderGrayCanvas::pageGoesOutOnCanvas(renderer.getGrayLevels(), pageHasPictures, picturesAreBoxes,
                                             getEffectiveImageRendering())) {
    return false;
  }
  uint16_t stride = 0;
  uint8_t* canvas = renderer.borrowGray8Canvas(&stride);
  if (!canvas) {
    LOG_DBG("ERS", "Gray canvas: none to borrow, the page goes out with its pictures dithered");
    return false;
  }
  const auto t0 = millis();
  // The decoders' scratch, as in the warm pass: on these boards a block of PSRAM, where a progressive JPEG also keeps
  // its read windows (T5S3: the index of a 1206x1525 picture took 1.85 s without them, 0.93 s with). Uninstalled
  // before the lend goes back.
  std::optional<ScratchLend> lend;
  if (renderer.hasSecondaryBuffer()) lend.emplace(renderer, ScratchLend::Keeps::FrameBeingDrawn);
  const image_scratch::ScopedArena scratch(lend ? lend->arena() : nullptr);
  const ReaderGrayCanvas::PageBuffers buffers{
      .frameBuffer = renderer.getFrameBuffer(),
      .lsbPlane = capLsb,
      .msbPlane = capMsb,
      .widthBytes = renderer.getDisplayWidthBytes(),
      .width = renderer.getDisplayWidth(),
      .height = renderer.getDisplayHeight(),
      .antiAliasing = ReaderGrayCanvas::antiAliasingGrays(HalDisplay::kGray8CanvasIsEven)};
  const Gray8Pictures pictures = ReaderGrayCanvas::composePage(canvas, stride, buffers, [&] {
    return page.renderImagesGray8(renderer, getEffectiveReaderFontId(), marginLeft, contentTop, canvas, stride);
  });
  const auto tComposed = millis();
  if (pictures.inGray == 0) {
    LOG_DBG("ERS", "Gray canvas: none of %u picture(s) decoded in gray (%lu ms), the page goes out dithered",
            static_cast<unsigned>(pictures.offered), tComposed - t0);
    return false;
  }
  renderer.displayGray8Canvas();
  LOG_DBG("ERS", "Gray canvas: %u of %u picture(s) in gray, composed in %lu ms, refresh %lu ms",
          static_cast<unsigned>(pictures.inGray), static_cast<unsigned>(pictures.offered), tComposed - t0,
          millis() - tComposed);
  return true;
}

// Text only: the planes ride the glyph blit and record no image grays, so a page whose images take the gray pass keeps
// the two-pass path, which draws them. Black & White images have no grays: their page goes one-pass like text.
bool EpubReaderActivity::onePassTextFor(const Page& page) const {
  return getEffectiveFastTextAntiAliasing() && !imagesTakeGrayPass(page);
}

bool EpubReaderActivity::getEffectiveHyphenation() const { return settings_.value(Field::Hyphenation) != 0; }

bool EpubReaderActivity::getEffectiveFontSizeNormalization() const {
  return settings_.value(Field::FontSizeNormalization) != 0;
}

bool EpubReaderActivity::getEffectiveGuideDots() const { return settings_.value(Field::GuideDots) != 0; }

bool EpubReaderActivity::getEffectiveInlineFootnotePreviews() const {
  return settings_.value(Field::InlineFootnotePreviews) != 0;
}

uint8_t EpubReaderActivity::getEffectiveParagraphAlignment() const {
  return static_cast<uint8_t>(settings_.value(Field::ParagraphAlignment));
}

// The size body font `fontId` is drawn at for a stored size, which need not be one its family offers (ReaderSizeList).
static uint8_t drawnPointSize(const int fontId, const uint8_t storedPointSize) {
  if (const uint8_t points = sdFontSystem.pointSizeOf(fontId)) return points;
  return CrossPointSettings::fontSizePoints(CrossPointSettings::builtinRungForPoints(storedPointSize));
}

LineSpacing EpubReaderActivity::lineSpacingForBook(const uint8_t step, const Epub& epub, const int fontId,
                                                   const uint8_t pointSize, const GfxRenderer& renderer) {
  LineSpacingScale scale = LineSpacingScale::Font;
  if (TypographyProfile::forLanguage(epub.getLanguage()).cjkRepertoire) {
    scale = LineSpacingScale::CjkPitch;
  } else if (fontId == CrossPointSettings::getBuiltinReaderFontIdForPoints(CrossPointSettings::NOTOSANS, pointSize)) {
    scale = LineSpacingScale::BuiltinNotoSans;
  }
  // An em of the text as drawn: the stored size's would set 10 pt text at an 11 pt pitch.
  return lineSpacingFor(step, scale, drawnPointSize(fontId, pointSize), renderer.getLineHeight(fontId));
}

uint8_t EpubReaderActivity::getEffectiveLineSpacingStep() const {
  return static_cast<uint8_t>(settings_.value(Field::LineSpacing));
}

static_assert(static_cast<uint8_t>(VerticalText::Automatic) == CrossPointSettings::VERTICAL_TEXT_AUTOMATIC &&
                  static_cast<uint8_t>(VerticalText::On) == CrossPointSettings::VERTICAL_TEXT_ON &&
                  static_cast<uint8_t>(VerticalText::Off) == CrossPointSettings::VERTICAL_TEXT_OFF,
              "CrossPointSettings::VERTICAL_TEXT is stored in VerticalText's order");

VerticalText EpubReaderActivity::getEffectiveVerticalText() const {
  const auto base = static_cast<uint8_t>(settings_.base(Field::VerticalText));
  return FlowContext::requestFor(static_cast<VerticalText>(base), settings_.own.verticalTextOverride,
                                 bookVerticalAllowed_);
}

LineSpacing EpubReaderActivity::getEffectiveLineSpacing() const {
  const uint8_t pointSize = static_cast<uint8_t>(settings_.value(Field::FontSize));
  if (!epub) return lineSpacingFor(getEffectiveLineSpacingStep(), LineSpacingScale::Font, pointSize, 0);
  return lineSpacingForBook(getEffectiveLineSpacingStep(), *epub, getEffectiveReaderFontId(), pointSize, renderer);
}

namespace {
// The font `epub` (null: no book) is drawn with, and its family (a built-in's label or an SD family name) in
// `familyOut` when given. The reader and the sleep page both ask here.
int readerFontIdFor(const BookReaderSettings& settings, const Epub* epub, std::string* familyOut) {
  // Per-book font override: when set, force a specific BUILT-IN family even if
  // the base's font is an SD card one. This makes the override predictable
  // ("override forces back to a known built-in") and avoids surprising users
  // who set the override before they had any SD fonts.
  const auto pointSize = static_cast<uint8_t>(settings.value(Field::FontSize));
  const BookReaderOverrides& own = settings.own;
  if (own.fontFamilyOverride >= 0) {
    if (familyOut) *familyOut = fontFamilyOptionLabel(static_cast<uint8_t>(own.fontFamilyOverride));
    return CrossPointSettings::getBuiltinReaderFontIdForPoints(static_cast<uint8_t>(own.fontFamilyOverride), pointSize);
  }
  // Then the book's SD family, then its embedded body family (Publisher Fonts, selected for it at book
  // open), then the base's, each only while it is loaded at this size (resolveSdCardFontId() is 0
  // for a family taken off the card); otherwise the base's built-in family. With no size override and no
  // book family this is the base's font.
  // A CJK or Indic book whose font has none of its script is drawn in a Noto family (selectLanguageFamily at book
  // open).
  const char* publisherFamily =
      (own.sdFontFamilyOverride.empty() && epub) ? sdFontSystem.bookFamilyNameFor(epub->getCachePath()) : "";
  for (const char* sdFamily : {own.sdFontFamilyOverride.c_str(), publisherFamily, sdFontSystem.languageFamily(),
                               settings.baseSdFontFamily()}) {
    if (sdFamily[0] == '\0') continue;
    const int id = resolveSdCardFontId(sdFamily, pointSize);
    if (id != 0) {
      if (familyOut) *familyOut = sdFamily;
      return id;
    }
  }
  const uint8_t family = settings.baseFontFamily();
  if (familyOut) *familyOut = fontFamilyOptionLabel(family);
  return CrossPointSettings::getBuiltinReaderFontIdForPoints(family, pointSize);
}
}  // namespace

int EpubReaderActivity::getEffectiveReaderFontId() const { return resolveReaderFont(nullptr); }

int EpubReaderActivity::resolveReaderFont(std::string* familyOut) const {
  return readerFontIdFor(settings_, epub.get(), familyOut);
}

// Every size of a built-in family, as percents of a body at bodyPt.
static FontSizeLadder builtinFontSizeLadder(const uint8_t family, const uint8_t bodyPt) {
  FontSizeLadder ladder;
  for (const auto& rung : CrossPointSettings::FONT_SIZE_RUNGS) {
    ladder.addRung(CrossPointSettings::getBuiltinReaderFontId(family, rung.size),
                   static_cast<uint16_t>(rung.points * 100 / bodyPt));
  }
  return ladder;
}

// Sibling-size ladder for a built-in body font: every size of the same family, with its
// point size expressed as a percent of the body's. Deterministic from the fontId ALONE —
// the section-cache property hash deliberately excludes the ladder on that basis, so any
// path that rebuilds a section (foreground, background, sleep) derives an identical ladder
// from the same fontId. Unknown ids (SD-card fonts, one loaded size) get an empty ladder,
// which keeps the pure-scale fallback.
//
// Glyph-cache note: an earlier taller-heading-font attempt thrashed the FontDecompressor's
// four page slots. Two things changed since: FontCacheManager now prewarms per fontId, and
// the parser caps sections at ONE auxiliary font (body R/B/I + aux R = exactly four slots).
static FontSizeLadder buildReaderFontSizeLadder(const int bodyFontId) {
  // Sizes and their point values come from CrossPointSettings::FONT_SIZE_RUNGS, the one table
  // that defines the ladder; this used to keep its own pair of arrays and went stale.
  static constexpr uint8_t kFamilies[] = {CrossPointSettings::SERIF, CrossPointSettings::NOTOSANS};
  const auto& rungs = CrossPointSettings::FONT_SIZE_RUNGS;
  constexpr int rungCount = CrossPointSettings::FONT_SIZE_RUNG_COUNT;
  // FontSizeLadder is fixed-capacity and drops extra rungs without a word, so the size that
  // would be lost is the one added last -- the largest, which is exactly the one a heading is
  // most likely to want. Caught here rather than at runtime.
  static_assert(rungCount <= FontSizeLadder::kMaxRungs,
                "FontSizeLadder::kMaxRungs is smaller than the reader ladder; raise it or headings "
                "will silently resample from a smaller face");

  FontSizeLadder ladder;
  // A TTF family draws every size with a face of its own.
  if (const auto native = sdFontSystem.ttfNativeSizes(bodyFontId)) {
    ladder.setNative(native->base, native->bodyPpem, native->minPx, native->maxPx);
    return ladder;
  }
  for (const uint8_t family : kFamilies) {
    for (int i = 0; i < rungCount; ++i) {
      if (CrossPointSettings::getBuiltinReaderFontId(family, rungs[i].size) != bodyFontId) continue;
      return builtinFontSizeLadder(family, rungs[i].points);
    }
  }
  return ladder;  // SD font or unknown id: empty ladder = scale-only fallback
}

// Publisher Fonts' Accents and All Text: the book's other families, for the blocks set in them. A generic serif or
// sans-serif goes to the built-in family of that kind, unless the body is already in it (the reader's own family, or
// the generic the book's body names: the reader's font stands for that). Monospace stays the reader's font: no
// monospace face is built in. Each of the book's accent families is in it when it is loaded beside the body: a
// built-in font, a TrueType reader font, or the book's own body family in All Text (not beside a .cpfont reader
// font); one the glyph store had no room for is not. Beside a Noto CJK font from the card its other style is among
// them, under the generic family it stands for (SdCardFontSystem::selectBookFamilies()). Deterministic from the book's
// selection and the body font, as the ladder is from the body font.
static void buildBookFontFamilies(BlockFontFamilies& families, const std::string& cachePath, const int bodyFontId,
                                  const uint8_t pointSize) {
  families = {};
  const BookFonts::Families* book = sdFontSystem.bookFontFamiliesFor(cachePath);
  if (!book) return;
  families.body = book->body;
  // The built-in families in CssFontFamily's order: kSerif (1) is Serif, kSansSerif (2) Noto Sans.
  static_assert(CrossPointSettings::SERIF + 1 == CssFontFamily::kSerif &&
                    CrossPointSettings::NOTOSANS + 1 == CssFontFamily::kSansSerif,
                "the generic families index the built-in ones");
  // A built-in body is drawn at the rung a stored size snaps to; another family's sizes are relative to its own.
  const auto rung = CrossPointSettings::builtinRungForPoints(pointSize);
  int familyBody[CrossPointSettings::BUILTIN_FONT_COUNT];
  uint8_t bodyPt = pointSize;
  bool bodyIsBuiltin = false;
  for (uint8_t family = 0; family < CrossPointSettings::BUILTIN_FONT_COUNT; ++family) {
    familyBody[family] = CrossPointSettings::getBuiltinReaderFontId(family, rung);
    if (familyBody[family] == bodyFontId) {
      bodyPt = CrossPointSettings::fontSizePoints(rung);
      bodyIsBuiltin = true;
    }
  }
  if (bodyIsBuiltin) {
    for (uint8_t family = 0; family < CrossPointSettings::BUILTIN_FONT_COUNT; ++family) {
      if ((book->body & CssFontFamily::kGenericMask) == family + 1u || familyBody[family] == bodyFontId) continue;
      families.add(family + 1u, familyBody[family], builtinFontSizeLadder(family, bodyPt));
    }
  }
  for (uint8_t n = 0; n < BookFonts::kMaxAccents; ++n) {
    const char* accent = sdFontSystem.accentFamilyNameFor(cachePath, n);
    // At the size the body is drawn at, which SdCardFontSystem::ensureLoaded() loaded them for.
    const int accentId = accent[0] != '\0' ? resolveSdCardFontId(accent, bodyPt) : 0;
    if (const auto native = accentId != 0 ? sdFontSystem.ttfNativeSizes(accentId) : std::nullopt) {
      FontSizeLadder ladder;
      ladder.setNative(native->base, native->bodyPpem, native->minPx, native->maxPx);
      families.add(book->accents[n], accentId, ladder);
    }
  }
}

// Where a chapter draws the characters its font lacks (BackupFont). First the family the reader chose for them (Backup
// Font), when it is loaded beside the body's (SdCardFontSystem::ensureLoaded()). Then, for a body from the card, the
// built-in Noto Sans, which has the most of the two built-in families, at the size nearest the body's, unscaled.
// Deterministic from the body font and the setting, as the ladders are from the body font.
static void buildBackupFonts(BackupFontSet& backups, const int bodyFontId, const uint8_t pointSize) {
  backups = {};
  const uint8_t cardPoints = sdFontSystem.pointSizeOf(bodyFontId);
  const auto rung = CrossPointSettings::builtinRungForPoints(cardPoints != 0 ? cardPoints : pointSize);
  const uint8_t builtinPoints = CrossPointSettings::fontSizePoints(rung);
  // At the size the body is drawn at, which the family was loaded for.
  const int chosen =
      SETTINGS.backupFontFamilyName[0] != '\0'
          ? resolveSdCardFontId(SETTINGS.backupFontFamilyName, cardPoints != 0 ? cardPoints : builtinPoints)
          : 0;
  // The body's own family, or a .cpfont one, has no native sizes to give beside it.
  if (const auto native = chosen != bodyFontId ? sdFontSystem.ttfNativeSizes(chosen) : std::nullopt) {
    FontSizeLadder sizes;
    sizes.setNative(native->base, native->bodyPpem, native->minPx, native->maxPx);
    backups.add(chosen, sizes);
  }
  if (cardPoints == 0) return;
  backups.add(CrossPointSettings::getBuiltinReaderFontId(CrossPointSettings::NOTOSANS, rung),
              builtinFontSizeLadder(CrossPointSettings::NOTOSANS, builtinPoints));
}

// navTarget is the anchor a section (re)build resolves into. It used to be written only when a
// section was ENTERED and then left frozen for the whole chapter, so every mid-chapter teardown
// re-seeded currentPage from the entry page — page 0 for a chapter reached by reading forward.
// The reader landed back at the top of the chapter, and the next render persisted that to
// progress.bin (issue #147). Four teardowns can fire during ordinary reading:
//
//   - fallbackToReleasedRebuild(): a Background-C build aborting mid-build on low heap, or
//     finishing truncated / CSS-degraded — the common one, since the reader is turning pages
//     through a live build the whole time it runs;
//   - renderNormalPass(): loadPageFromSectionFile() returning null (deserialize OOM, bad seek);
//   - both footnote-preview gather triggers, which drop the section to rebuild it previews-ON.
//
// None of them can be expected to remember the position individually, so keep the anchor live
// instead: after this call navTarget names what is on screen, and any teardown lands back there.
void EpubReaderActivity::noteLandedText(const NavigationTarget& target) {
  const bool offsetTarget = target.kind == NavigationTarget::Kind::VisibleOffset;
  if (!section || (!offsetTarget && !target.awaitsItsText())) return;
  uint32_t offset = offsetTarget ? target.visibleOffset : target.restoreOffset;
  // A turn can land on the page before those that start at its offset: that one has the text before it.
  const bool turned = target.turn != NavigationTarget::Turn::None && offset > 0;
  if (turned && sectionPageAt(offset - 1) == section->currentPage) offset--;
  landedText_ = {currentSpineIndex, section->currentPage, offset, target.picture, target.pictureShown};
}

std::optional<EpubNavigationTarget::TextPlace> EpubReaderActivity::landedPlace() const {
  if (!section || landedText_.spine != currentSpineIndex || landedText_.page != section->currentPage) {
    return std::nullopt;
  }
  return NavigationTarget::TextPlace{landedText_.offset, landedText_.picture, landedText_.pictureShown};
}

std::optional<uint32_t> EpubReaderActivity::readingOffset() const {
  if (!section) return std::nullopt;
  if (const auto landed = landedPlace()) return landed->offset;
  const auto page = static_cast<uint16_t>(section->currentPage);
  return section->hasActiveBuild() ? section->activeBuildVisibleOffsetForPage(page)
                                   : section->getVisibleTextOffsetForPage(page);
}

std::optional<EpubNavigationTarget::TextPlace> EpubReaderActivity::readingPlace() const {
  auto place = landedPlace();
  if (!place) {
    const auto offset = readingOffset();
    if (!offset) return std::nullopt;
    place = NavigationTarget::TextPlace{*offset, {}};
  }
  if (place->picture.number < 0) {
    place->picture = NavigationTarget::picturePageOf(*section, place->offset, section->currentPage);
  }
  return place;
}

void EpubReaderActivity::anchorNavTargetToCurrentPage() {
  if (!section) {
    return;
  }
  navTarget = NavigationTarget::makePage(section->currentPage);
  // Carrying the page count lets resolveInto() rescale proportionally when the rebuild
  // repaginates rather than landing on a raw index — the previews-ON variant does exactly
  // that (it bakes preview text into the layout). Only meaningful once the count is final:
  // during a build pageCount is "pages written so far", and rescaling a partial count
  // against the finished one would throw the position far past where the reader was.
  if (!section->hasActiveBuild() && section->pageCount > 0) {
    navTarget.cachedPageCount = section->pageCount;
    navTarget.cachedSpineIdx = currentSpineIndex;
  }
}

void EpubReaderActivity::postPlaceDuringBuild() {
  // "Unknown until completion": the loader skips rescaling for it, and the first render after the build overwrites it
  // with the real count.
  postPageSave({currentSpineIndex, section->currentPage, 0});
}

bool EpubReaderActivity::turnIntoNewLayout(const bool isForwardTurn) {
  const bool waits = heldLayout_ && heldLayout_->spine == currentSpineIndex;
  const bool pastTheCut = !waits && isForwardTurn && secondTry_.owed(currentSpineIndex) &&
                          section->isTruncatedCache() && section->currentPage + 1 >= section->pageCount;
  if (!waits && !pastTheCut) return false;
  const auto target = NavigationTarget::turnOffPage(*section, currentSpineIndex, isForwardTurn);
  if (!target) return false;  // out of the chapter
  navTarget = *target;
  if (pastTheCut) {
    chapterRebuilds_.owe(currentSpineIndex);  // built before the page: there is none to show until then
    secondTry_.drop();
  }
  LOG_INF("ERS", "Section %d: the turn off page %d of %u goes into %s", currentSpineIndex, section->currentPage + 1,
          section->pageCount, waits ? "the second try's layout" : "a layout still to be made");
  section.reset();
  return true;
}

bool EpubReaderActivity::stepPageState(const bool isForwardTurn) {
  RenderLock lock(*this);
  return stepPageStateLocked(isForwardTurn);
}

bool EpubReaderActivity::stepPageStateLocked(const bool isForwardTurn) {
  if (!epub || !section) {
    return false;
  }
  if (const auto turned = turnFromPreview(isForwardTurn)) return *turned;

  // Background-C in progress: the final page count isn't known yet, so navigate optimistically.
  // Only a page the reader has seen has a meaningful position before completion (turnsDuringBuild; other
  // targets are resolved when the build finishes); for those, swallow the turn. Forward advances the display
  // cursor (the SectionBuilding pass shows the page once C builds it, or the popup until then);
  // running past the real end is reconciled at completion (clamp / cross to the next spine). Back
  // past page 0 leaves the chapter, aborting the in-flight build via ~Section.
  if (section->hasActiveBuild()) {
    if (!navTarget.turnsDuringBuild(section->activeBuildPageCount())) return false;
    if (isForwardTurn) {
      section->currentPage++;
    } else if (section->currentPage > 0) {
      section->currentPage--;
    } else if (currentSpineIndex > 0) {
      navTarget = NavigationTarget::makeLastPage();
      currentSpineIndex--;
      section.reset();
    } else {
      return false;
    }
    // Persist mid-build turns too. Skipped when the back-cross branch reset the section (position
    // resolves when the previous spine loads).
    if (section) {
      // Mid-build turns are exactly the case the anchor was losing: a build that then falls
      // back to the released path restarts this chapter from navTarget.
      anchorNavTargetToCurrentPage();
      postPlaceDuringBuild();
    }
    lastPageTurnTime = millis();
    forceLoadLargeImages = false;
    pageHasPlaceholders = false;
    return true;
  }

  // A 0-page section (permanently unparse-able chapter) has no within-chapter navigation,
  // but the user must still be able to cross spine boundaries to escape it.
  const bool hasPages = section->pageCount > 0;

  // NOTE: section changes served from cache or a completed Background-B build never release
  // the secondary buffer, so RED RAM baseline is intact and the first page uses a normal fast refresh.
  // When the secondary buffer IS released+reallocated (indexing path, image-warm pass, OOM recovery),
  // the release site immediately calls syncRedRamFromFrameBuffer() to restore the correct baseline.
  if (hasPages && turnIntoNewLayout(isForwardTurn)) {
    // The next pass loads the chapter's other layout, and finds the page there.
  } else if (isForwardTurn) {
    if (hasPages && section->currentPage < section->pageCount - 1) {
      section->currentPage++;
    } else if (hasPages && holdTurnAtCut()) {
      return false;
    } else {
      switch (BookEnd::pastLastPage(
          currentSpineIndex, epub->getSpineItemsCount(),
          BookEnd::textStillAhead(section->pageCount, section->endsBeforeItsText(), chapterNotBuilt_))) {
        case BookEnd::PastLastPage::NextChapter:
          navTarget = NavigationTarget::makePage(0);
          currentSpineIndex++;
          section.reset();
          break;
        case BookEnd::PastLastPage::BookFinished:
          navTarget = NavigationTarget::makeLastPage();
          currentSpineIndex++;
          section.reset();
          break;
        case BookEnd::PastLastPage::Stay:
          return false;
      }
    }
  } else {
    if (hasPages && section->currentPage > 0) {
      section->currentPage--;
    } else if (currentSpineIndex > 0) {
      navTarget = NavigationTarget::makeLastPage();
      currentSpineIndex--;
      section.reset();
    } else {
      return false;
    }
  }

  // Only the within-section branches above reach here with a section still loaded; the
  // cross-spine branches set their own target and reset it, and this no-ops for them.
  anchorNavTargetToCurrentPage();
  lastPageTurnTime = millis();
  forceLoadLargeImages = false;
  pageHasPlaceholders = false;
  return true;
}

void EpubReaderActivity::pageTurn(bool isForwardTurn) {
  // One lock covers cancellation, pre-render selection, navigation, and cleanup. The
  // render task temporarily mutates section/pre-render state and publishes deferred-AA
  // shared_ptrs, so even guard-only reads must be serialized.
  //
  // The lock can be a whole AA pass away, and by now the press has been drained and the button
  // released, so nothing else says a turn is on its way (see aaPreemptedByNavigation()).
  pageTurnWaitingForLock_.store(true, std::memory_order_release);
  RenderLock lock(*this);
  pageTurnWaitingForLock_.store(false, std::memory_order_release);
  landedText_ = {};
  // The reader's pace, by which the page this turn lands on waits for a further press before its gray (AaSettle):
  // from when the turn before it was asked for to when this one was, not to when it got the lock. X4 Pro, a page
  // back every 1.2 s: the second press waited 0.67 s for the first page's pass, and read as a settled reader's.
  const unsigned long askedMs = turnAskedMs_ != 0 ? turnAskedMs_ : millis();
  turnAskedMs_ = 0;
  turnGapMs_ = static_cast<uint32_t>(askedMs - lastTurnAskedMs_);
  lastTurnAskedMs_ = askedMs;

  // The page being left, for its reading time: the turn may leave its chapter file with it.
  const uint32_t pageLeftBytes = showsTimeLeft() ? textBytesPerPage() : 0;

  // Cancel any pending deferred AA pass — it belongs to the page we're leaving.
  pendingGrayscale_ = {};

  // NOTE: Background-B's borrowed framebuffer is deliberately NOT reclaimed here. This runs on
  // the loop task without the render lock, and handing a framebuffer back from under the render
  // task is not something a flag assignment's worth of racing tolerates. The reclaim belongs to
  // recoverSecondaryBufferIfNeeded(), which render() calls before any pass draws — early enough
  // that this page turn still renders with AA, and serialised by the lock render() already holds.

  // If the "Indexing..." popup is currently on screen and the user turns the page/section now, the
  // destination page replaces a dark popup box on the X4 baseline. Whether it lands via a now-built
  // page (displayBuildPage) or by abandoning the build to an adjacent cached section (renderContents
  // Normal pass), a FAST diff against the popup frame leaves a ghost outline. Arm the post-popup HALF
  // so the replacing page establishes a clean baseline. This is a deliberate navigation away from the
  // popup — NOT the routine forward-reading crossing the cold-open/deliberate-jump gating protects —
  // so it doesn't reintroduce the "every section traversal pays a slow refresh" cost. X3's fast
  // differential reads the controller's DTM1 (drawPopup updated it correctly), so it never ghosts.
  if (renderer.fastRefreshNeedsHostFrame() && buildingPopupShown_) {
    forceHalfRefreshAfterPopup_ = true;
  }

  auto logPageTurnWindowIfReady = [this]() {
    if (pageTurnStatsWindow.turns < PAGE_TURN_STATS_WINDOW_SIZE) {
      return;
    }
    const unsigned long hitRatePct =
        (static_cast<unsigned long>(pageTurnStatsWindow.preRenderHits) * 100UL) / pageTurnStatsWindow.turns;
    const unsigned long avgPreRenderMs =
        pageTurnStatsWindow.preRenderHits > 0
            ? (pageTurnStatsWindow.totalPreRenderMs / pageTurnStatsWindow.preRenderHits)
            : 0UL;
    const unsigned long avgIdleSlackMs =
        pageTurnStatsWindow.preRenderHits > 0
            ? (pageTurnStatsWindow.totalIdleSlackMs / pageTurnStatsWindow.preRenderHits)
            : 0UL;
    const uint16_t preRenderMisses = pageTurnStatsWindow.preRenderMisses;
    LOG_DBG("ERS",
            "PageTurn agg(%u): turns=%u prerenderHits=%u prerenderMisses=%u hitRatePct=%lu avgPreRenderMs=%lu "
            "avgIdleSlackMs=%lu",
            PAGE_TURN_STATS_WINDOW_SIZE, pageTurnStatsWindow.turns, pageTurnStatsWindow.preRenderHits, preRenderMisses,
            hitRatePct, avgPreRenderMs, avgIdleSlackMs);
    pageTurnStatsWindow = {};
  };

  const bool hadPreRenderedCandidate =
      isForwardTurn && section && preRenderedPage.ready && preRenderedPage.spineIndex == currentSpineIndex;
  const int expectedNextPage = (section ? section->currentPage + 1 : -1);

  if (isForwardTurn && section && !heldLayout_ && preRenderedPage.ready && !preRenderedPage.incomplete &&
      preRenderedPage.spineIndex == currentSpineIndex && preRenderedPage.pageIndex == section->currentPage + 1) {
    // Fast path: the frame buffer already holds the next page content. Advance state here on the
    // loop task, then hand off to render() via usePreRenderedBuffer — all display work (status
    // bar, flush, AA pass) stays on the render task where it belongs.
    //
    const unsigned long nowMs = millis();
    const unsigned long idleSlackMs = (preRenderedPage.completedAtMs > 0 && nowMs >= preRenderedPage.completedAtMs)
                                          ? (nowMs - preRenderedPage.completedAtMs)
                                          : 0UL;
    LOG_DBG("ERS", "PageTurn stats: prerendered=1 preRenderMs=%lu idleSlackMs=%lu", preRenderedPage.renderDurationMs,
            idleSlackMs);
    pageTurnStatsWindow.turns++;
    pageTurnStatsWindow.preRenderHits++;
    pageTurnStatsWindow.totalPreRenderMs += preRenderedPage.renderDurationMs;
    pageTurnStatsWindow.totalIdleSlackMs += idleSlackMs;
    LOG_DBG("ERS", "PageTurn summary: hit=1 window=%u/%u nextPage=%d", pageTurnStatsWindow.preRenderHits,
            pageTurnStatsWindow.turns, preRenderedPage.pageIndex);
    logPageTurnWindowIfReady();
    section->currentPage = preRenderedPage.pageIndex;
    // This fast path advances the page without going through stepPageState(), so it owes the
    // anchor update too — otherwise every pre-rendered turn (the common case) leaves navTarget
    // behind on the page the section was entered at.
    anchorNavTargetToCurrentPage();
    // ready=false here means CONSUMED, not invalidated: usePreRenderedBuffer
    // below hands this very page to the display. So the staged planes must
    // SURVIVE — they belong to the page about to be shown, and the display is
    // what clears them. Every other site that clears ready is discarding the
    // buffer, and there the planes must go with it.
    preRenderedPage.ready = false;
    usePreRenderedBuffer = true;
    sessionPagesAdvanced++;
    globalReadingSessionTracker().onPageTurn();
    timePageLeft(isForwardTurn, pageLeftBytes);
    lastPageTurnTime = millis();
    ReaderUtils::powerPanelForTurn();
    requestUpdate();
    return;
  }

  if (!stepPageStateLocked(isForwardTurn)) {
    return;
  }

  LOG_DBG("ERS", "PageTurn stats: prerendered=0 candidate=%d expectedNext=%d cachedNext=%d pendingPreRender=%d",
          hadPreRenderedCandidate ? 1 : 0, expectedNextPage, preRenderedPage.pageIndex, pendingPreRender ? 1 : 0);
  pageTurnStatsWindow.turns++;
  pageTurnStatsWindow.preRenderMisses++;
  LOG_DBG("ERS", "PageTurn summary: hit=0 window=%u/%u expectedNext=%d", pageTurnStatsWindow.preRenderHits,
          pageTurnStatsWindow.turns, expectedNextPage);
  logPageTurnWindowIfReady();

  sessionPagesAdvanced++;
  globalReadingSessionTracker().onPageTurn();
  timePageLeft(isForwardTurn, pageLeftBytes);
  // Page state advanced without using a pre-render. Drop any pre-render that was
  // scheduled for the page we just left: otherwise the coalesced render() would
  // classify as a PreRender pass and try to pre-render the *new* current page's
  // next page instead of displaying the page we just navigated to — leaving the
  // previous (now stale) frame on screen. (This is the classic last-page case:
  // turning onto the final page would otherwise show the penultimate page.)
  preRenderedPage.ready = false;
  preRenderedPlanesStaged_ = false;
  pendingPreRender = false;
  ReaderUtils::powerPanelForTurn();
  requestUpdate();
}

void EpubReaderActivity::jumpPages(const bool isForwardTurn, const int count, const bool afterTurn) {
  // One lock for the whole jump, like pageTurn(): the render task publishes the deferred-AA page
  // and the pre-render flags, and a jump that lands in a render's unlocked waveform window must
  // not interleave with that.
  RenderLock lock(*this);
  // A jump stops at the first chapter edge it crosses: the crossing step drops the section, and the next step finds
  // none. When the turn ahead of this jump crossed one, it was the whole jump. It did when it left the reader in a
  // chapter not loaded yet, or on the edge of the one it entered, where a turn within a chapter never lands: page 0
  // going forward; going back, the last page, or while that chapter builds, the last-page target still unresolved.
  const auto turnCrossedChapter = [&] {
    if (!section) return true;
    if (isForwardTurn) return section->currentPage == 0;
    if (section->hasActiveBuild()) return navTarget.kind != NavigationTarget::Kind::Page;
    return section->currentPage == section->pageCount - 1;
  };
  // A step into another layout of the chapter leaves no section either (turnIntoNewLayout), but the reader stays in the
  // chapter: the pass that loads it goes on by the pages left.
  const auto goOnInNewLayout = [&](const int pages) {
    if (section || !navTarget.turnsWithin(currentSpineIndex)) return false;
    navTarget.thenPages += isForwardTurn ? pages : -pages;
    return true;
  };
  if (afterTurn && goOnInNewLayout(count)) return;
  if (afterTurn && turnCrossedChapter()) return;
  // The same hand-off pageTurn() makes on its non-pre-rendered path. Without it the jump's render
  // request reached render() with the old page's deferred AA still owed and that page's
  // pre-render still armed, was classified as a PreRender and shelved ("PreRender deferred: AA
  // owed"); the AA then ran on the page being left and the new page was never drawn. X3,
  // 2026-09-26: a double-click during a slow image-page render saved page 144 as the position
  // while the screen stayed on 134 until something else repainted it.
  pendingGrayscale_ = {};
  pageTimed_ = false;
  int stepped = 0;
  while (stepped < count && stepPageStateLocked(isForwardTurn)) {
    ++stepped;
  }
  if (stepped == 0) {
    return;
  }
  goOnInNewLayout(count - stepped);
  preRenderedPage.ready = false;
  preRenderedPlanesStaged_ = false;
  pendingPreRender = false;
  ReaderUtils::powerPanelForTurn();
  requestUpdate();
}

bool EpubReaderActivity::reallocSecondaryEvictingCaches() {
  // The FDC page slots are per-page state (every prewarmed render batch-clears and refills
  // them via endScanAndPrewarm), but a render done mid-released-build leaves the last page's
  // ~4 KB slot buffers allocated — frequently inside the released-framebuffer hole this
  // realloc is about to ask back as one contiguous block. Dropping them first is free (the
  // next render re-prewarms regardless) and deterministic, so do it before the first attempt.
  if (FontCacheManager* fontCache = renderer.getFontCacheManager()) {
    fontCache->clearCache();
  }
  // The same for the mapping of the TTF style used last. A TTF font maps one style's file at a time, and each change
  // between regular and italic in the build took a new 8-byte record of it wherever there was room: on the X3 that was
  // the one block left in the hole after everything below was evicted, in four of nine builds (2026-12-27). The font
  // maps its style again at the next use.
  sdFontSystem.releaseTtfStyleMapping();
  if (renderer.reallocSecondaryBuffer()) {
    return true;
  }
  // Still blocked: evict the CSS resolve caches (hot/negative caches, container bucket
  // arrays and the retained selector index all reload lazily from SD, worst case ~240 ms
  // at the next section-build start) and drop Background-B's section — an in-flight B
  // build holds a parser plus its inflate ring, and even a settled one keeps LUT/TOC
  // state; B re-probes on its own cadence, so the only cost is redoing lookahead work.
  // All far cheaper than the recovery reboot this call stands between. Retry once.
  if (epub && epub->getCssParser()) {
    epub->getCssParser()->clearCaches(/*evictEverything=*/true);
  }
  if (backgroundSection_) {
    LOG_INF("ERS", "Dropping Background-B section (spine=%d) for secondary realloc", backgroundBuildSpineIndex_);
    resetBackgroundBuild();
  }
  // The image manifest's record array and its kept resolve handle are allocated during a build
  // -- after a released one, inside the very hole this realloc needs (X3 2026-09-25: the then
  // per-image "OEBPS/images/..." path strings were found bounding the freed region; manifest v5
  // replaced them with 12-byte records, which grow in the same place). Persist and drop it, then
  // reload it from images.bin once the buffer is placed. Only with no build holding it: the
  // parser caches the manifest pointer at setup, and the reload replaces the object.
  const bool evictManifest = epub && !(section && section->hasActiveBuild());
  if (evictManifest) epub->releaseImageManifest();
  const bool restored = renderer.reallocSecondaryBuffer();
  if (evictManifest) epub->loadImageManifest();
  if (restored) {
    LOG_INF("ERS", "Secondary realloc succeeded after cache eviction");
    return true;
  }
  return false;
}

EpubReaderActivity::PageLinkInfo EpubReaderActivity::pageLinkInfoForCurrentPage() {
  PageLinkInfo info;
  // Under the render lock because resolving a cross-file note href walks the spine through
  // BookMetadataCache, which seeks and reads a book.bin handle whose position is SHARED with
  // renderStatusBar() on the render task (calculateProgress -> getSpineItem -> getSpineEntry).
  // This runs from the reader-menu result handler, which the ActivityManager dispatches with
  // the lock released, so without this the two interleave on one file position and a spine
  // entry comes back as whatever the other task had seeked to. Cheap to hold: Lookup memoises
  // the path, so a page's notes cost one spine walk, not one per note.
  //
  // Taken here rather than by the callers because all of them (the menu item, the BTN_FOOTNOTES
  // button action, the footnote sheet) reach this on the loop task with no lock held.
  RenderLock lock(*this);
  const size_t count = currentPageFootnotes.size();
  info.isNote.resize(count);
  info.textAt.resize(count, FootnotePreviews::NO_TEXT);
  if (!epub) return info;
  // Purely a read. Whatever the reader has walked through has already resolved its notes at
  // build time, so the entries for this page are in the store; a link the store does not know
  // renders as its plain marker and stays navigable. cacheExists() first: it asks without
  // opening, so a book with no store logs no failed open.
  //
  // The same lookup answers both questions, because they are the same question: the store holds
  // a note's text keyed by its caller's href, so a hit IS "this is a note" and says where the
  // text is. A miss on a spine the store HAS scanned means the link is navigation -- a contents
  // link, a cross-reference -- and the list groups it separately.
  FootnotePreviews::Lookup lookup;
  const bool storeDecides = FootnotePreviews::cacheExists(epub->getCachePath()) &&
                            FootnotePreviews::spineResolved(epub->getCachePath(), currentSpineIndex) &&
                            lookup.open(epub->getCachePath(), epub.get(), currentSpineIndex);
  for (size_t i = 0; i < count; ++i) {
    const FootnoteEntry& entry = currentPageFootnotes[i];
    if (storeDecides) info.textAt[i] = lookup.locate(entry.href);
    const bool note = storeDecides ? info.textAt[i] != FootnotePreviews::NO_TEXT
                                   : FootnoteShape::isMarkerText(entry.number, strlen(entry.number));
    info.isNote[i] = note ? 1 : 0;
  }
  return info;
}

void EpubReaderActivity::openFootnoteList() {
  PageLinkInfo links = pageLinkInfoForCurrentPage();
  startActivityForResult(std::make_unique<EpubReaderFootnotesActivity>(
                             renderer, mappedInput, currentPageFootnotes, epub ? epub->getCachePath() : std::string{},
                             std::move(links.textAt), std::move(links.isNote)),
                         [this](const ActivityResult& result) {
                           if (!result.isCancelled) followListedLink(std::get<FootnoteResult>(result.data));
                         });
}

bool EpubReaderActivity::nearChapterEndForBuildThrough() const {
  if (!BuildThroughGate::keepsFastRefresh(buildThroughPanel()) || !section || section->hasActiveBuild() ||
      section->pageCount == 0)
    return false;
  return static_cast<int>(section->pageCount) - 1 - section->currentPage <= BG_BUILD_THROUGH_PAGES;
}

BuildThroughGate::Panel EpubReaderActivity::buildThroughPanel() const {
  BuildThroughGate::Panel panel;
  panel.fastRefreshNeedsHostFrame = renderer.fastRefreshNeedsHostFrame();
  panel.lendsPsramArena = renderer.lendsPsramArena();
  return panel;
}

bool EpubReaderActivity::beginBuildThrough() {
  const BuildThroughGate::Panel panel = buildThroughPanel();
  if (!BuildThroughGate::mayBegin(panel, backgroundRedSeeded_, backgroundSeedFrame_, renderer.framesShipped())) {
    return false;
  }
  if (panel.fastRefreshNeedsHostFrame) {
    renderer.setSingleBufferFastDiff(true);
    backgroundBuildThroughFastDiff_ = true;
  }
  backgroundBuildThrough_ = true;
  return true;
}

int EpubReaderActivity::nextReadingSpine() const {
  if (nextReadingFrom_ != currentSpineIndex) {
    nextReadingFrom_ = currentSpineIndex;
    nextReadingSpine_ = CarriedSpineNav::nextReadingSpine(
        currentSpineIndex, Section::carriedAwayOf(*epub, currentSpineIndex + 1, getEffectiveVerticalText()));
  }
  return nextReadingSpine_;
}

std::optional<std::pair<uint16_t, uint16_t>> EpubReaderActivity::carriedStarHere() const {
  if (!section || section->currentPage != 0 || currentSpineIndex <= 0) return std::nullopt;
  const auto heading = static_cast<uint16_t>(currentSpineIndex - 1);
  // The answer the section's layout took, not the question asked again: the status bar asks this from the render task,
  // where a heading file not remembered was inflated on the heap, and the answer could differ from the layout's.
  if (!bookmarkStore.has(heading, 0) || !section->carriesHeadingFile()) return std::nullopt;
  return std::make_pair(heading, static_cast<uint16_t>(0));
}

bool EpubReaderActivity::pageStarred() const {
  if (!section) return false;
  return bookmarkStore.has(static_cast<uint16_t>(currentSpineIndex), static_cast<uint16_t>(section->currentPage)) ||
         carriedStarHere().has_value();
}

bool EpubReaderActivity::chapterCounterAwaits(const int spine) const {
  if (!epub || !section || spine <= currentSpineIndex || !chapterCounterShown()) return false;
  if (chapterSpanSpine_ != currentSpineIndex) {
    refreshChapterSpan();  // resolves chapterBounds_ for the spine on screen
  }
  return spine <= chapterBounds_.last;
}

void EpubReaderActivity::recoverSecondaryBufferIfNeeded(const HalDisplay::WriteBufferHolds holds) {
  // Build-through (BG_BUILD_THROUGH_PAGES): B is building the next chapter and the reader is
  // finishing this one, so the build keeps the buffer and this page draws without it. Engaged by
  // the first render that finds the reader that close, when B did not already start in that mode.
  // Also kept when the reader has just turned INTO that chapter, so buildSection() adopts the
  // live build instead of starting it over. Any other move takes the buffer back as below.
  if (backgroundBorrowActive_ && backgroundSection_ && backgroundSection_->hasActiveBuild()) {
    const bool nextChapter = backgroundBuildSpineIndex_ == nextReadingSpine();
    if (!backgroundBuildThrough_ && nextChapter && nearChapterEndForBuildThrough() && beginBuildThrough()) {
      LOG_INF("ERS", "Background-B: page %d of %u reached mid-build; building spine %d through page turns",
              section->currentPage + 1, section->pageCount, backgroundBuildSpineIndex_);
    }
    if (backgroundBuildThrough_ && (nextChapter || backgroundBuildSpineIndex_ == currentSpineIndex)) {
      backgroundDrewWhileLent_ = true;  // this render draws into the framebuffer the lend left in place
      return;
    }
  }
  // A render is about to draw page content, and AA is gated on a RESIDENT secondary buffer
  // (see renderContents). If Background-B is building inside the borrowed one, take it back
  // first — otherwise this frame silently renders BW. No-op unless B holds it, which is the
  // normal case: page turns already hand it back in pageTurn(), so what reaches here is the
  // occasional battery/clock-tick Normal render. Deliberately ahead of the Background-C guard
  // below: C's borrow serves a build the reader is watching and must survive; B's is
  // look-ahead that yields to anything the reader can see.
  endBackgroundBorrow();
  // While Background-C is building with the buffer released for headroom, leave it released —
  // reallocating now would reclaim the ~48–52 KB the build is using. The buffer is restored here
  // on the first render after the build ends (hasActiveBuild() goes false).
  if (section && section->hasActiveBuild()) {
    return;
  }
  // Borrowed-buffer path: the build ran inside the LENT secondary framebuffer, so return it
  // instead of reallocating. The region never entered the heap, so returnSecondaryBuffer()
  // cannot fail — no realloc/eviction/forensics/heap-recovery needed here. Drop the section's
  // reference to the scratch arena first, then free the (small, non-owning) arena object, then
  // hand the block back to the display.
  if (secondaryBorrowed_ && !renderer.hasSecondaryBuffer()) {
    if (section) section->setExternalBuildScratch(nullptr);
    buildScratch_.reset();
    renderer.endScratchLend(holds);
    secondaryBorrowed_ = false;
    secondaryBufferDegraded_ = false;
    renderer.setSingleBufferFastDiff(false);
    LOG_INF("ERS", "Secondary display buffer returned (borrow); re-enabling normal refresh/AA paths");
    return;
  }
  // Opportunistic recovery: after an OOM during chapter indexing, or after a Background-C
  // released build, restore the secondary buffer when heap is healthy again.
  if (secondaryBufferDegraded_ && !renderer.hasSecondaryBuffer()) {
    if (reallocSecondaryEvictingCaches()) {
      secondaryBufferDegraded_ = false;
      // Undo the IncrementalReleased opt-in (see chooseSectionBuildMode/buildSection): once the
      // secondary buffer is back, double-buffer fast-diff is correct again and this flag would
      // otherwise leave RED RAM reseeding skipped on the normal path. No-op if it was never set
      // (e.g. recovering from an indexing OOM instead of a released build).
      renderer.setSingleBufferFastDiff(false);
      noRestartSpine_ = -1;
      // Do NOT syncRedRamFromFrameBuffer() here: reallocSecondaryBuffer() whitened the new secondary,
      // and syncRedRamFromFrameBuffer() would copy that white into RED RAM, destroying the baseline.
      // RED already holds the last displayed page (kept current by the released build's FAST refreshes;
      // the controller retains it through realloc). Reseeding from white ghosted the next page.
      LOG_INF("ERS", "Secondary display buffer restored; re-enabling normal refresh/AA paths");
    } else {
      const uint32_t freeHeap = esp_get_free_heap_size();
      // Safe to walk the heap here (unlike the post-index OOM path): this is a routine
      // render-start recovery, not the aftermath of decode failures under pressure.
      const uint32_t contigHeap = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
      LOG_ERR("ERS", "Secondary display buffer realloc failed (free=%lu contig=%lu); AA stays off, will retry",
              freeHeap, contigHeap);
      // One-shot forensics so field logs identify WHAT is pinning the released hole. Once per
      // boot: the block map barely changes between failed retries.
      static bool dumpedHeapOnce = false;
      if (!dumpedHeapOnce) {
        dumpedHeapOnce = true;
        LOG_ERR("ERS", "Heap pin forensics (one-shot, free spans >= 1 KB and their neighbours):");
        logHeapPinForensics();
      }
      // Cache eviction plus opportunistic retries did not recover a framebuffer-sized
      // contiguous block, so escalate to a recovery reboot once free heap is plentiful
      // but the block still can't be found. Not in the chapter whose second try took it.
      if (noRestartSpine_ != currentSpineIndex) maybeRestartForFragmentedHeap(freeHeap, contigHeap);
    }
  } else if (secondaryBufferDegraded_ && renderer.hasSecondaryBuffer()) {
    secondaryBufferDegraded_ = false;
    renderer.setSingleBufferFastDiff(false);
  }
}

void EpubReaderActivity::clampSpineIndex(const int spineCount) {
  // edge case handling for sub-zero spine index
  if (currentSpineIndex < 0) {
    currentSpineIndex = 0;
  }
  // based bounds of book, show end of book screen (spineCount is the finished-book sentinel)
  if (currentSpineIndex > spineCount) {
    currentSpineIndex = spineCount;
  }
}

EpubReaderActivity::RenderLayout EpubReaderActivity::computeRenderLayout() const {
  // Apply screen viewable areas and additional padding
  int orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft;
  // The held frame: this also runs off the render task, and a vertical page draws in the turned one.
  const GfxRenderer::Orientation held = renderer.getHeldOrientation();
  renderer.getOrientedViewableTRBL(held, &orientedMarginTop, &orientedMarginRight, &orientedMarginBottom,
                                   &orientedMarginLeft);
  const int statusBarTopHeight = UITheme::getStatusBarTopHeight(automaticPageTurnActive);
  const int statusBarBottomHeight = UITheme::getStatusBarBottomHeight(automaticPageTurnActive);
  const int screenWidth = renderer.getScreenWidth(held);
  const int screenHeight = renderer.getScreenHeight(held);

  const int bezelLeft = orientedMarginLeft, bezelRight = orientedMarginRight;
  ReaderUtils::addReaderMargins(orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft,
                                statusBarTopHeight, statusBarBottomHeight, getEffectiveMarginHorizontal());

  // One-shot per distinct result. The bezel inset is only one of two terms here:
  // the reader's Left & Right margin is added on top, so a few pixels of inset change can be
  // invisible next to a large user margin. Logging both terms and the total says
  // which one actually governs the edge the reader sees.
  static int lastMarginKey = -1;
  const int marginKey = (orientedMarginLeft << 16) | (orientedMarginRight << 8) | getEffectiveMarginHorizontal();
  if (marginKey != lastMarginKey) {
    lastMarginKey = marginKey;
    LOG_INF("ERS", "Reader margins: bezel L%d R%d + side margin %d = L%d R%d (screen %dx%d)", bezelLeft, bezelRight,
            static_cast<int>(getEffectiveMarginHorizontal()), orientedMarginLeft, orientedMarginRight, screenWidth,
            screenHeight);
  }

  RenderLayout layout;
  layout.marginTop = orientedMarginTop;
  layout.marginRight = orientedMarginRight;
  layout.marginBottom = orientedMarginBottom;
  layout.marginLeft = orientedMarginLeft;
  layout.viewportWidth = screenWidth - orientedMarginLeft - orientedMarginRight;
  layout.viewportHeight = screenHeight - orientedMarginTop - orientedMarginBottom;
  return layout;
}

bool EpubReaderActivity::dropStagedWorkIfPositionMoved(const char* where) {
  // pageTurn()'s pre-rendered fast path moves the position on purpose and made the hand-off
  // itself; the buffer it hands over is the new page. Unless a second turn or a jump came before this render, out of
  // the same loop pass: then it is the page between, which was shown under the number of the one landed on.
  if (usePreRenderedBuffer) {
    if (section && preRenderedPage.spineIndex == currentSpineIndex &&
        preRenderedPage.pageIndex == section->currentPage) {
      return false;
    }
    LOG_DBG("ERS", "%s: the pre-rendered page %d is not the one to show", where, preRenderedPage.pageIndex);
    usePreRenderedBuffer = false;
    preRenderedPlanesStaged_ = false;
  }
  if (!pendingGrayscale_.active && !pendingPreRender) return false;
  const int page = section ? section->currentPage : -1;
  if (currentSpineIndex == stagedForSpine_ && page == stagedForPage_) return false;
  LOG_DBG("ERS", "%s: position moved (spine %d page %d -> spine %d page %d); dropping the%s%s of the page left", where,
          stagedForSpine_, stagedForPage_, currentSpineIndex, page, pendingGrayscale_.active ? " deferred AA" : "",
          pendingPreRender ? " pre-render" : "");
  pendingGrayscale_ = {};
  pendingPreRender = false;
  preRenderedPage.ready = false;
  preRenderedPlanesStaged_ = false;
  return true;
}

EpubReaderActivity::RenderPass EpubReaderActivity::classifyRenderPass() const {
  if (currentSpineIndex == epub->getSpineItemsCount()) {
    return RenderPass::FinishedBook;
  }
  // Background-C owns the screen while the current section is being built: draw the requested
  // page from the in-progress LUT, or the indexing popup. Checked ahead of the pre-render /
  // buffer-display passes (which never arm during a build) so a build can never be pre-empted.
  if (section && section->hasActiveBuild()) {
    return RenderPass::SectionBuilding;
  }
  // Whatever was staged for a section that has gone: the passes below draw from one, and Normal, where BufferDisplay
  // ends when it cannot show its page, does so without asking.
  if (!section) {
    return RenderPass::BuildSection;
  }
  // BufferDisplay is checked before PreRender to preserve the former in-line order
  // (the buffer-display block ran ahead of the pre-render block). It applies only when
  // the prior waveform + post-waveform SPI work has settled; otherwise we fall through
  // to a full render that waits for the waveform naturally. The helper may still bail to
  // Normal at runtime if the page load fails / is an image page.
  if (usePreRenderedBuffer && !renderer.isRefreshPending()) {
    return RenderPass::BufferDisplay;
  }
  if (pendingPreRender) {
    return RenderPass::PreRender;
  }
  return RenderPass::Normal;
}

void EpubReaderActivity::renderFinishedBookPass(const int spineCount) {
  // Immediately transition to finished-book flow instead of showing an end-of-book screen
  if (finishedBookActivityStarted_) {
    return;
  }
  finishedBookActivityStarted_ = true;
  pendingProgressSave.pending.store(false, std::memory_order_relaxed);  // a page drawn before
  const int lastSpineIndex = std::max(0, spineCount - 1);
  writeReaderProgressCache(epub->getCachePath(), epub->format(), lastSpineIndex, 0, 0, 100);
  finishedBookSyncSpineIndex_ = lastSpineIndex;
  finishedBookSyncPage_ = 0;
  finishedBookSyncPageCount_ = 0;
  // Arm only; loop() performs the launch on the loop task (see finishedBookLaunchPending_).
  // This pass used to drop the render lock and call launchFinishedBookFlow() from here, which
  // both mutated ActivityManager's pending-activity state from the wrong task and searched the
  // folder for the next book on the render task's stack. The lock is now simply kept: nothing
  // below it is long-running any more.
  finishedBookLaunchPending_.store(true, std::memory_order_release);
}

void EpubReaderActivity::serviceFinishedBookLaunch() {
  if (!finishedBookLaunchPending_.load(std::memory_order_acquire) || !epub) {
    return;
  }
  finishedBookLaunchPending_.store(false, std::memory_order_relaxed);
  BookFinished::launchFinishedBookFlow(
      *this, renderer, mappedInput, epub->getPath(), epub->getSeries(), epub->getSeriesIndex(), epub->getAuthor(),
      [](void* ctx) { static_cast<EpubReaderActivity*>(ctx)->finishedBookActivityStarted_ = false; }, this,
      finishedBookSync(), this);
}

bool EpubReaderActivity::renderBufferDisplayPass(RenderLock& lock, const RenderLayout& layout) {
  // Fast-display pass: frame buffer holds pre-rendered content; superimpose live status bar,
  // flush to display, and run the AA pass — all on the render task with no SD font re-read.
  if (!section) {
    return false;
  }
  // The polarity changed since the pre-render (Dark Mode's night hours began or ended at this frame, or another way
  // in): its pictures and staged grays are the other polarity's, so the page is drawn afresh.
  if (preRenderedPage.inverted != renderer.isOutputInverted()) {
    preRenderedPlanesStaged_ = false;
    return false;
  }
  auto p = section->loadPageFromSectionFile();
  if (!p) {
    // Page load failed — caller falls through to full render.
    return false;
  }
  // Same reason as in renderContents(): pin the page identity before the pass does any work.
  pinPageProgression();
  lastRenderedSpineIndex_ = currentSpineIndex;
  lastRenderedPageIndex_ = section->currentPage;
  lastRenderedPageCount_ = section->pageCount;
  overlayLeftOnPanel_ = false;
  currentPageFootnotes = std::move(p->footnotes);
  displayPreRenderedPage(*p, layout.marginTop, layout.marginRight, layout.marginBottom, layout.marginLeft);

  postPageSave({currentSpineIndex, section->currentPage, section->pageCount});

  // Not during a build-through: the frame buffer is the only one (B holds the other), and it must
  // keep the page on screen until the buffer goes back (see BG_BUILD_THROUGH_PAGES).
  if (!backgroundBuildThrough_ && section->currentPage + 1 < section->pageCount) {
    pendingPreRender = true;
    markStagedForCurrentPage();
    requestUpdate();
  }
  LOG_DBG("ERS", "Page summary: spine=%d page=%d/%d prerendered=1 refresh=%s mode=0x%02X images=%s", currentSpineIndex,
          lastRenderedPageIndex_, lastRenderedPageCount_, refreshModeName(lastPageRefreshMode_),
          lastPageDisplayModeByte_, ReaderImageMode::logLabel(p->hasImages(), getEffectiveImageRendering()));
  if (renderer.isRefreshPending()) {
    waitForBuildRefreshUnlocked(lock);
    WakeTrace::mark(WakeTrace::Phase::PageVisible);
    openBookkeeping_.notePageShown();
    WakeTrace::logSummary();
  }
  return true;
}

void EpubReaderActivity::renderPreRenderPass(const RenderLayout& layout) {
  // Pre-render pass: render next page content into the frame buffer (no status bar, no flush).
  // Not under UI drawn over the page (uiOverPage()): the page would be shown without it. Checked here, where every
  // arming of the pass ends, not at each of them.
  // Nor where the next page is not the section's (turnOnAlone).
  if (!section || preRenderedPage.ready || backgroundWorkSuspended_ || backgroundBuildThrough_ || uiOverPage() ||
      !turnsToNextPage()) {
    return;
  }
  const int nextPage = section->currentPage + 1;
  // During an active build use the in-memory LUT via loadPageFromActiveBuild; the on-disk
  // LUT is not written until finalisation so loadPageFromSectionFile would always miss.
  const bool buildActive = section->hasActiveBuild();
  const int availablePages =
      buildActive ? static_cast<int>(section->activeBuildPageCount()) : static_cast<int>(section->pageCount);
  // Both refusals below used to be silent, which cost a whole debugging session: an X3
  // sitting just under the heap floor disabled Background A for every page of a run with
  // nothing in the log to distinguish "declined" from "never scheduled". They log at DBG
  // and fire at most once per requested pass, so they cannot spam.
  if (nextPage >= availablePages) {
    LOG_DBG("ERS", "PreRender skipped: next=%d >= available=%d (buildActive=%d)", nextPage, availablePages,
            buildActive ? 1 : 0);
    return;
  }
  const uint32_t freeHeap = esp_get_free_heap_size();
  // Optimistic for a page that turns out to draw scaled text: checked again once it is loaded.
  const uint32_t preRenderFloor = preRenderMinFreeHeap(inkOnlyPrerenderAvailable());
  if (freeHeap < preRenderFloor) {
    LOG_DBG("ERS", "PreRender skipped: free=%lu < floor=%lu", static_cast<unsigned long>(freeHeap),
            static_cast<unsigned long>(preRenderFloor));
    return;
  }
#if DEBUG_BACKGROUND_WORK
  bgCounters_.aRuns++;
#endif
  // Heap telemetry for the floor above. The three snapshots bracket the only two consumers:
  //   begin -> after_load  = Page::deserialize (elements + TextBlock arenas), the one cost
  //                          the floor was never set from any measurement of;
  //   after_load -> end    = the prewarm buffers, whose own sizes the FDC "[prewarm] mem:"
  //                          line already reports (pageBuf / pageGlyphs / peakTemp).
  // The Page dies with `p` at the end of this function, so `end` also shows what is retained
  // (nothing but the pixels in the framebuffer).
  logReaderMemSnapshot("prerender_begin");
  // What the pass really costs: the heap's low point between here and the end of the draw, the
  // number the floor above has to be derived from. The allocator tracks it from here, the same
  // way endBackgroundBorrow() reads Background B's. B is never live here (render() returns its
  // buffer first), but if the monitor is somehow already running it is left alone.
  const bool trackLow = heap_caps_monitor_local_minimum_free_size_start() == ESP_OK;
  const uint32_t missesBefore = glyph_miss::drawnCount();
  const int savedPage = section->currentPage;
  section->currentPage = nextPage;
  auto p = buildActive ? section->loadPageFromActiveBuild(static_cast<uint16_t>(nextPage))
                       : section->loadPageFromSectionFile();
  section->currentPage = savedPage;
  logReaderMemSnapshot("prerender_after_load");
  const ReaderUtils::OnePassTextScope onePassText(p && onePassTextFor(*p));
  // An image page qualifies once every image on it replays from its pixel caches, which the image
  // lane has usually written pages ahead. Never with a decode: this pass holds the render lock and
  // cannot abort, so a 1-4 s decode would stall the next turn behind it. The greyscale cache is
  // required wherever the display replays it (the lane's warmGrayscale rule), or the images would
  // come up without their grey levels. Not on a single-push panel: its capture rides the glyph
  // blit and records no image greys, so the two-push fallback would show such a page differently
  // from the same page rendered fresh. Black & White images have no greys to record or replay, so
  // there only their 1-bit caches count, on every panel.
  const bool imagesGray = p && imagesTakeGrayPass(*p);
  const bool drawn =
      p && (!p->hasImages() ||
            ((!imagesGray || !renderer.supportsGrayFrame()) &&
             !p->hasUncachedImages(/*forceLoadLargeImages=*/true, /*monochromeOutput=*/true,
                                   /*alsoWarmGrayscale=*/grayPassFor(*p).pictures && !secondaryBufferDegraded_)));
  const bool skippedForImages = p && !drawn;
  const bool inkOnly = drawn && inkOnlyPrerenderAvailable() && pageDrawsUnscaled(*p);
  // The floor above assumed ink masks where they were possible; a page that needs its 2-bit glyphs
  // costs twice that arena, and has to fit on its own terms.
  const bool fullArenaFits = inkOnly || freeHeap >= preRenderMinFreeHeap(false);
  uint16_t glyphsDropped = 0;
  uint16_t imagesMissed = 0;
  const unsigned long preRenderStart = millis();
  if (drawn && fullArenaFits) {
    section->currentPage = nextPage;
    {
      // Belt and braces for the check above: a cache that exists can still fail to replay, and
      // the draw would then fall through to the decode this pass must never run.
      ImageBlock::PlaceholderOnlyScope cacheOnly;
      renderer.getFontCacheManager()->setInkOnlyPrewarm(inkOnly);
      glyphsDropped =
          renderPageContentOnly(*p, layout.marginTop, layout.marginRight, layout.marginBottom, layout.marginLeft);
      renderer.getFontCacheManager()->setInkOnlyPrewarm(false);
      imagesMissed = cacheOnly.placeholdersDrawn();
    }
    section->currentPage = savedPage;
    logReaderMemSnapshot("prerender_end");
  }
  const unsigned long preRenderDuration = millis() - preRenderStart;
  p.reset();  // inside the tracked window: the page is part of the pass's cost
  uint32_t lowest = 0;
  if (trackLow) {
    lowest = static_cast<uint32_t>(esp_get_minimum_free_heap_size());
    heap_caps_monitor_local_minimum_free_size_stop();
  }
  if (drawn && !fullArenaFits) {
    LOG_DBG("ERS",
            "PreRender skipped: page %d is not plain unscaled text, and its 2-bit arena would not fit (free=%lu < %lu)",
            nextPage, static_cast<unsigned long>(freeHeap), static_cast<unsigned long>(preRenderMinFreeHeap(false)));
    // Loading it again would find the same: no re-arm for the page on screen.
    preRenderRearmSpine_ = currentSpineIndex;
    preRenderRearmPage_ = savedPage;
  } else if (drawn) {
    // What the floor is derived from (PreRenderGate), a pass that drew glyphs the store did not hold yet apart: it paid
    // for their memory too.
    lastPageDrewMisses_ = glyph_miss::drawnCount() != missesBefore;
    if (lowest != 0 && freeHeap > lowest) {
      uint32_t& costMax = lastPageDrewMisses_ ? preRenderMissCostMax_ : preRenderCostMax_;
      costMax = std::max(costMax, freeHeap - lowest);
    }
    // An incomplete draw keeps `ready` (the framebuffer does hold that page now; the sleep
    // overlay and screenshots restore the current one from it) but is never shown: the turn
    // renders afresh, without this pass's Page in the heap.
    const bool incomplete = glyphsDropped > 0 || imagesMissed > 0;
    preRenderedPage = {true,       currentSpineIndex,          nextPage, preRenderDuration, millis(),
                       incomplete, renderer.isOutputInverted()};
    // Drawn whole, the page that had a gap for lack of memory (renderContents) is shown without the sign.
    if (!incomplete && glyphStarvedPage(currentSpineIndex, nextPage)) glyphStarvedSpine_ = glyphStarvedPage_ = -1;
#if DEBUG_BACKGROUND_WORK
    if (!incomplete) bgCounters_.aCompletes++;
#endif
    LOG_DBG("ERS", "Pre-rendered page %d/%d in %lums (heap %lu at start, %lu lowest, cost %lu, floor %lu)%s", nextPage,
            section->pageCount - 1, preRenderDuration, static_cast<unsigned long>(freeHeap),
            static_cast<unsigned long>(lowest),
            static_cast<unsigned long>(lowest && freeHeap > lowest ? freeHeap - lowest : 0),
            static_cast<unsigned long>(preRenderMinFreeHeap(inkOnly)),
            incomplete ? "; incomplete, will not be shown" : "");
    if (glyphsDropped > 0) {
      LOG_ERR("ERS", "Pre-render of page %d dropped %u glyphs for lack of memory", nextPage, glyphsDropped);
    }
    if (imagesMissed > 0) {
      LOG_INF("ERS", "Pre-render of page %d: %u image(s) did not replay from cache", nextPage, imagesMissed);
    }
  } else if (skippedForImages) {
    LOG_DBG("ERS", "PreRender skipped: page %d has images that would need a decode (or a single-push panel)", nextPage);
  }
  // The next page waits in the framebuffer; displayPreRenderedPage() re-warms its glyphs before
  // the AA replay, so the arena need not wait with it.
  if (drawn && fullArenaFits && inkOnly) {
    // Ink masks must not outlive the pass, whatever their size: the next draw may need the grey
    // levels. Recorded as the 2-bit arena they stand for, which is what the floor reasons in.
    FontCacheManager* fontCache = renderer.getFontCacheManager();
    const size_t freed = fontCache->releaseLargeSdPageArenas(1);
    fontCache->clearCache();
    // Nothing freed (every glyph came through the miss ring) says nothing about the next page.
    if (freed > 0) releasedPageArenaBytes_ = static_cast<uint32_t>(freed * 2);
    LOG_DBG("ERS", "Released the %u B ink-only page glyph arena after the pre-render", static_cast<unsigned>(freed));
  } else if (drawn && fullArenaFits) {
    releasePageGlyphArena("the pre-render");
  }
  checkHeapIntegrity("after_prerender");
}

bool EpubReaderActivity::heapAllowsInPlaceBuild(const bool embeddedStyle, const size_t inflatedSize) const {
  // Mirror the gate Background-B uses to build with the secondary buffer resident: if a CSS
  // book's selector index won't fit alongside the buffer, don't even attempt the in-place
  // build. Then require a free/contig floor pinned above B's idle gate — the foreground build
  // runs at page-turn time with the secondary buffer (and possibly a pre-rendered page) live.
  if (embeddedStyle) {
    const CssParser* css = epub->getCssParser();
    if (!Section::heapAllowsEmbeddedStyle(css ? css->ownRuleCount() : 0)) {
      return false;
    }
  }
  InPlaceBuildGate::Request request;
  request.embeddedStyle = embeddedStyle;
  request.inflatedSize = inflatedSize;
  const TypographyProfile profile = TypographyProfile::forLanguage(epub->getLanguage());
  request.cjkRepertoire = profile.cjkRepertoire;
  request.shapedScript = profile.shapedScript;
  request.trueTypeSet = sdFontSystem.ttfLoaded();
  request.freeHeap = esp_get_free_heap_size();
  request.contigHeap = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  const InPlaceBuildGate::Admission admission = InPlaceBuildGate::admitsResident(request);
  // One line per gate evaluation: the resident/released choice and the exact heap-vs-floor
  // arithmetic behind it. This is the first thing to check when a section build takes the wrong
  // path (a resident build starving on the inflate ring cascades into the released rebuild).
  LOG_INF("ERS",
          "heapAllowsInPlaceBuild=%d css=%d cjkTtf=%d shapedTtf=%d ring=%lu free=%lu(floor=%lu) contig=%lu(floor=%lu)",
          admission.resident ? 1 : 0, embeddedStyle ? 1 : 0, admission.cjkTrueType ? 1 : 0,
          admission.shapedTrueType ? 1 : 0, static_cast<unsigned long>(admission.ringBytes),
          static_cast<unsigned long>(request.freeHeap), static_cast<unsigned long>(admission.freeFloor),
          static_cast<unsigned long>(request.contigHeap), static_cast<unsigned long>(admission.contigFloor));
  // Also emit in the shared gate format so one `grep HEAP` collects every gate decision in a run.
  HEAP_GATE(embeddedStyle ? "inPlace_css" : "inPlace", admission.resident, request.freeHeap, admission.freeFloor,
            request.contigHeap, admission.contigFloor);
  return admission.resident;
}

EpubReaderActivity::SectionBuildMode EpubReaderActivity::chooseSectionBuildMode(const bool embeddedStyle,
                                                                                const size_t inflatedSize) const {
  // A failed Background-C attempt latches the old blocking path for this spine.
  if (forceBlockingBuildSpine_ == currentSpineIndex) return SectionBuildMode::Blocking;
  // The secondary buffer is already LENT to a build arena — either Background-B's, just adopted
  // with its build still live, or a prior C borrow. hasSecondaryBuffer() is false in that state,
  // so this must be tested first: falling through would pick Blocking and index the whole section
  // behind the popup while a perfectly good partial build sits in the arena. Released is what the
  // borrow already implements (single-buffer display semantics, headroom in the lent block).
  if (secondaryBorrowed_) return SectionBuildMode::IncrementalReleased;
  // No secondary buffer to keep or release (already degraded): blocking path reallocs it at the end.
  if (!renderer.hasSecondaryBuffer()) return SectionBuildMode::Blocking;
  // A resident build that aborted on the low-heap guard retries released but still INCREMENTAL:
  // the heapAllowsInPlaceBuild floors below already proved optimistic for this spine (they gate on
  // heap at entry, not on what a big spine's ring + parser actually consume), so don't consult
  // them again — and don't collapse to Blocking, which would index the whole section before the
  // first page appears. Checked after the buffer guard: with the buffer already gone the released
  // headroom exists anyway and the blocking path handles the realloc at the end.
  if (forceReleasedBuildSpine_ == currentSpineIndex) return SectionBuildMode::IncrementalReleased;

  // A controller that keeps its own baseline → always build released: the X3 (DTM1), and an X4 whose RAM ping-pong
  // reads on (RED). Keeping the ~48-52 KB RAM buffer resident buys no display benefit there (fast refresh works
  // without it) and only starves the build — exactly the foreground policy (inPlace is for the other X4s). Releasing
  // also keeps CSS parses above the runtime resolve floor (the resident build css-degraded on-device, then had to be
  // rebuilt blocking). Mid-build BW draws still work off the controller's plane.
  if (!renderer.fastRefreshNeedsHostFrame()) return SectionBuildMode::IncrementalReleased;

  // An X4 whose RED the host loads → keep the secondary buffer resident when the in-place floors fit (fast-refresh
  // baseline re-seeds from it, AA stays live during the build); otherwise release for headroom. This now applies to CSS
  // books too: every build is two-phase, so the inflate ring is released BEFORE the CSS-resolving parse, keeping the
  // resolve clear of the ~40 KB floor when the (higher) CSS in-place floor is met. A resident CSS build that still
  // degrades is caught by isCssLowHeapDegraded() and rebuilt with the buffer released — so this gates "try in place"
  // rather than guaranteeing it. (Historically CSS books always released, from before the build
  // was two-phase, when the ring + parser + resolver were all live at once.)
  return heapAllowsInPlaceBuild(embeddedStyle, inflatedSize) ? SectionBuildMode::IncrementalResident
                                                             : SectionBuildMode::IncrementalReleased;
}

EpubReaderActivity::BuildOutcome EpubReaderActivity::compileSectionCache(const RenderLayout& layout,
                                                                         const bool embeddedStyle,
                                                                         const uint8_t imageRendering) {
  // A standing lend's holder gives the block back before anything below asks whether there is one to build in or to
  // release: without it a build on the C3 has neither (docs/future_work/ble-keyboards.md, E3).
  renderer.reclaimSecondaryBuffer();
  // Use a cleaner waveform for the indexing popup right after image pages; a FAST popup refresh
  // can leave visible bleed on X3 transitioning image -> text.
  if (pendingHalfRefreshAfterImagePage && SETTINGS.halfRefreshAfterImagePage) {
    renderer.setNextDisplayRefreshMode(HalDisplay::HALF_REFRESH);
    pendingHalfRefreshAfterImagePage = false;
    pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
  }
  // Draw the popup BEFORE any secondary-buffer release: drawPopup() → displayBuffer() →
  // swapBuffers(), and with the buffer released frameBufferActive is null, so swapBuffers()
  // would set frameBuffer = null and crash subsequent rendering. Drawing it here also makes the
  // popup the fast-refresh baseline on the in-place path — the panel shows the popup, and the
  // first page diffs popup → page cleanly with no ghosting.
  dropPageLinks();
  GUI.drawPopup(renderer, tr(STR_INDEXING));

  // Reset cumulative SD font metadata cache so this section starts fresh.
  renderer.clearFontAccumulation();
  readerPhase_ = ReaderPhase::PRECOMPILING;
  // Heap for the build. The font's other tables stay: the build looks up every letter in them.
  renderer.releaseFontKernClasses();

  // Build params from the current reader state. embeddedStyle and imageRendering come from
  // the caller (may differ from lastRenderStats on the CSS-retry path); viewport comes from
  // the layout already resolved by the caller.
  Section::BuildParams buildParams = makeSectionBuildParams();
  buildParams.embeddedStyle = embeddedStyle;
  buildParams.imageRendering = imageRendering;
  buildParams.viewportWidth = layout.viewportWidth;
  buildParams.viewportHeight = layout.viewportHeight;

  // Image headers an earlier build could not size (a walk short of memory keeps its image queued
  // in the manifest) are resolved now, from the framebuffer, before this build carves up the
  // heap: whatever it lays out from here on is answered from the manifest with no ring at all.
  if (!secondaryBorrowed_) resolvePendingImageHeadersFromFramebuffer();

  // Prefer to build WITHOUT releasing the secondary buffer when heap is ample, so the chapter's
  // first page keeps a valid fast-refresh baseline. The in-place attempt defers image decode to
  // the lazy per-page path, so a failure here is a graceful parser abort (not a corruption-prone
  // decode under pressure). In-place is only for an X4 whose RED the host loads: where the controller keeps its own
  // baseline (the X3, an X4 with RAM ping-pong on) the RAM buffer resident buys no display benefit, only less headroom.
  //
  // Otherwise the buffer is LENT to the build as its arena, not released (memory audit 2026-09,
  // R1). The lent block never enters the heap, so nothing can pin the hole it would have left
  // and the hand-back at the end cannot fail -- the realloc-failure / heap-recovery-restart
  // class of outcome does not exist on this path. The build gets the Background-C allocation
  // pattern (CSS ruleset, SAX state, feed chunk and inflate ring in the region). Measured on the
  // X3 (Strange Pictures): the reader sits at ~27 KB contig after a borrowed build against
  // 11.8 KB flat after a released one.
  //
  // Release stays for two cases. (1) The Background-C failure latch: C already ran borrowed and
  // failed on the heap, so borrowing again would repeat exactly that; its escalation is the
  // +52 KB of a released build, and it must not be re-decided here (observed on-device: a
  // low-heap abort whose "blocking" retry rebuilt in place ground through the whole spine at
  // <8 KB min free). (2) Nothing to lend: no secondary buffer, or one already lent elsewhere.
  // A borrowed build that fails escalates to a released rebuild the same way (below).
  bool released = false;
  bool borrowedHere = false;  // lent by THIS call, handed back before it returns
  const size_t inflatedSize = epub->bytesToInflate(currentSpineIndex);
  const bool escalated = forceBlockingBuildSpine_ == currentSpineIndex;
  const bool inPlace = renderer.fastRefreshNeedsHostFrame() && renderer.hasSecondaryBuffer() && !escalated &&
                       heapAllowsInPlaceBuild(embeddedStyle, inflatedSize);
  const auto lendSecondaryBuffer = [&]() {
    size_t borrowedSize = 0;
    uint8_t* borrowed = renderer.borrowSecondaryBuffer(&borrowedSize);
    if (!borrowed) return false;
    buildScratch_ = makeUniqueNoThrow<BuildArena>(borrowed, borrowedSize);
    if (!buildScratch_ || !buildScratch_->valid()) {
      buildScratch_.reset();
      renderer.returnSecondaryBuffer();
      return false;
    }
    section->setExternalBuildScratch(buildScratch_.get());
    secondaryBorrowed_ = true;
    secondaryBufferDegraded_ = true;  // AA needs a resident buffer; nothing renders until it is back
    borrowedHere = true;
    return true;
  };
  // Hand a borrow taken above back to the display. The return cannot fail; it re-seeds the
  // baseline exactly like a realloc does.
  const auto handBackBorrow = [&]() {
    section->setExternalBuildScratch(nullptr);
    buildScratch_.reset();
    renderer.returnSecondaryBuffer();
    secondaryBorrowed_ = false;
    secondaryBufferDegraded_ = false;
    borrowedHere = false;
  };
  // It may already have been gone, and the restore below owes it back either way. An S3 board
  // refuses and keeps it, so there is nothing to restore.
  const auto releaseForBuild = [&]() {
    renderer.releaseSecondaryBuffer();
    released = !renderer.hasSecondaryBuffer();
  };
  if (inPlace) {
    LOG_INF("ERS", "Building section in place (secondary buffer kept): free=%lu contig=%lu", esp_get_free_heap_size(),
            heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT));
  } else if (!escalated && !secondaryBorrowed_ && renderer.hasSecondaryBuffer() && lendSecondaryBuffer()) {
    LOG_INF("ERS", "Index start mem (secondary buffer BORROWED as the build arena, %u bytes): free=%lu contig=%lu",
            static_cast<unsigned>(buildScratch_->capacity()), esp_get_free_heap_size(),
            static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
  } else {
    LOG_INF("ERS", "Index start mem (before fb release%s): free=%lu contig=%lu", escalated ? ", C-failure latch" : "",
            esp_get_free_heap_size(),
            static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
    releaseForBuild();  // frees ~52 KB for CSS parser + image decoder
    LOG_INF("ERS", "Index start mem (after fb release): free=%lu contig=%lu", esp_get_free_heap_size(),
            static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
  }

  // Blocking build (the fallback path: X3, tight heap, a failed Background-C attempt, or a
  // CSS-fallback rebuild). Background-C owns the responsive, build-while-you-read case; here we
  // just build to completion. A resumed partial build continues via the same stepSectionBuild
  // state inside createSectionFile.
  const auto runCreate = [&]() { return section->createSectionFile(buildParams, nullptr, /*skipEviction=*/false); };

  // A layout that had to go without the book's style is no more kept than a failed one while there is memory to gain.
  const auto fellShort = [&](const bool ok) { return !ok || section->isEmbeddedStyleFallback(); };

  const uint32_t createStart = millis();
  bool createOk = runCreate();
  LOG_INF("ERS", "createSectionFile returned %d in %ums (free=%lu contig=%lu)", createOk ? 1 : 0,
          millis() - createStart, esp_get_free_heap_size(),
          static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
  checkHeapIntegrity("after_createSectionFile");

  if (inPlace && fellShort(createOk)) {
    // The conservative in-place gate was too optimistic. createSectionFile already reset its
    // build state on failure, so the retry starts clean; free the buffer for the headroom the
    // blocking foreground path has always relied on.
    LOG_INF("ERS", "In-place section build %s; retrying with secondary buffer released (free=%lu)",
            createOk ? "went without the book's style" : "failed", esp_get_free_heap_size());
    releaseForBuild();
    const uint32_t retryStart = millis();
    createOk = runCreate();
    LOG_INF("ERS", "createSectionFile retry returned %d in %ums (free=%lu)", createOk ? 1 : 0, millis() - retryStart,
            esp_get_free_heap_size());
    checkHeapIntegrity("after_createSectionFile_retry");
  }
  if (borrowedHere && fellShort(createOk)) {
    // The borrowed build failed. Say whether the REGION or the heap ran out (failedAllocSize is
    // the last refused arena size; highWater only counts successes), then escalate exactly as
    // Background-C does: hand the block back and rebuild released, with the heap 52 KB bigger.
    LOG_ERR("ERS",
            "Borrowed blocking build spine=%d %s: arena highWater=%u/%u failedAlloc=%u releaseFails=%lu "
            "free=%lu -- retrying released",
            currentSpineIndex, createOk ? "went without the book's style" : "failed",
            static_cast<uint32_t>(buildScratch_->highWater()), static_cast<uint32_t>(buildScratch_->capacity()),
            static_cast<uint32_t>(buildScratch_->failedAllocSize()),
            static_cast<unsigned long>(buildScratch_->releaseFailures()),
            static_cast<unsigned long>(esp_get_free_heap_size()));
    handBackBorrow();
    releaseForBuild();
    const uint32_t retryStart = millis();
    createOk = runCreate();
    LOG_INF("ERS", "createSectionFile released retry returned %d in %ums (free=%lu)", createOk ? 1 : 0,
            millis() - retryStart, esp_get_free_heap_size());
    checkHeapIntegrity("after_createSectionFile_released_retry");
  }

  // An image dropped to alt text because its header walk was deferred (#249) is resolved now.
  // First from the heap, where the staged walk (16 KB ring) mostly fits with the buffer released;
  // what is still short of memory then comes from the framebuffer itself: reclaim the freed hole
  // as the one 52 KB block, borrow it for the walk, and free it again so the restore below
  // runs exactly as before. That is the region an X3 heap can never offer
  // otherwise -- after a fragmented build not even released (2026-09-25: 28,660 contig against a
  // 33,280 walk left a chapter cached with none of its 27 images). Only a resolve earns the one
  // rebuild -- the manifest then answers with no ring at all -- so a walk that finds nothing
  // leaves the build as it is.
  // The released build is the path with the most heap this session can offer; a result it
  // still had to degrade is worth one loud line (the status byte carries it to the next entry,
  // which rebuilds once -- see the cache-hit policy in buildSection).
  if (createOk && (section->isCssLowHeapDegraded() || section->isTableRowDegraded() || section->isShapingDegraded())) {
    LOG_ERR(
        "ERS", "Blocking build spine=%d came out degraded (%s%s%s%s%s); cached with the status bit set",
        currentSpineIndex, section->isCssLowHeapDegraded() ? "css-skips" : "",
        section->isCssLowHeapDegraded() && section->isTableRowDegraded() ? " " : "",
        section->isTableRowDegraded() ? "table-row-demoted" : "",
        (section->isCssLowHeapDegraded() || section->isTableRowDegraded()) && section->isShapingDegraded() ? " " : "",
        section->isShapingDegraded() ? "shaping-unshaped" : "");
  }
  if (createOk && section->isImageHeaderDegraded()) {
    // A borrowed build's region is idle now (its build state is gone): walk from it directly,
    // as Background-C does at its end. Nothing below can offer more room than that.
    if (borrowedHere) buildScratch_->reset();
    bool imagesResolved = epub->persistImageManifest(borrowedHere ? buildScratch_.get() : nullptr);
    const EpubImageManifest* manifest = epub->getImageManifest();
    if (manifest && manifest->hasPending() && !borrowedHere) {
      if (released) {
        // As for the restore below: one small block the build left in the hole refuses a plain realloc, and the chapter
        // would be stored without these pictures. `manifest` may be another object after this.
        if (reallocSecondaryEvictingCaches()) {
          imagesResolved = resolvePendingImageHeadersFromFramebuffer() || imagesResolved;
          renderer.releaseSecondaryBuffer();
        } else {
          LOG_ERR("ERS", "Section %d: no block for the image header walk; images stay deferred", currentSpineIndex);
        }
      } else {
        imagesResolved = resolvePendingImageHeadersFromFramebuffer() || imagesResolved;
      }
    }
    if (imagesResolved) {
      LOG_INF("ERS", "Section %d: image headers resolved after the build; rebuilding once", currentSpineIndex);
      section->dropLayout();
      const uint32_t rebuildStart = millis();
      createOk = runCreate();
      LOG_INF("ERS", "createSectionFile image rebuild returned %d in %ums (free=%lu)", createOk ? 1 : 0,
              millis() - rebuildStart, esp_get_free_heap_size());
      checkHeapIntegrity("after_createSectionFile_image_rebuild");
    }
  }
  // The build found the book's body size, another than the one it laid the chapter out at: the next render lays it out
  // again.
  if (createOk && adoptBuiltBodySize(*section)) {
    relayoutPending_ = true;
    preRenderedPage = {};
    requestUpdate();
  }

  // No eager image pre-decode here. Only the dimensions are needed to lay a section out, and
  // those come from the ZIP entry header at parse time (ImageDecoderFactory::getDimensions-
  // FromZipEntry) — nothing about building the section requires an image to be extracted.
  //
  // This pass used to decode EVERY image in the section while the framebuffer was released, on
  // the theory that this is the point of maximum contiguous heap and renderContents' own warm
  // pass would have less headroom. That premise is stale: the per-page warm now BORROWS the
  // secondary framebuffer as a decode arena rather than competing for contiguous heap
  // (docs/memory-allocation-strategy.md §9.3, device-measured on both panels), and it applies
  // exactly the same force-load / monochrome / grayscale policy this pass did.
  //
  // What it cost was time to first page: measured on X4, 72 s before anything appeared — 11
  // pages of images, each decoded twice (1-bit plane plus the AA grayscale plane) at ~0.6-3.2 s
  // per decode, whether or not the reader ever turned to those pages. Per-image cost is
  // unchanged and still amortised by the .pxc; it is now paid by the page that needs it.
  // In-place builds have always behaved this way.

  // Restore the secondary buffer only if we released it. The realloc gives a white baseline that
  // no longer matches the panel, so arm a one-shot half-refresh (X4 only). The in-place path
  // leaves the buffer — and the baseline — untouched, so the first page uses a normal fast
  // refresh.
  const BuildOutcome outcome = createOk ? BuildOutcome::Built : BuildOutcome::Failed;
  if (borrowedHere) {
    handBackBorrow();
    // Symmetric with the released path below: a prior IncrementalReleased build may have left
    // single-buffer fast-diff opted in; clear it now that the double buffer is back. No RED-RAM
    // sync here either -- the return re-seeded the baseline exactly as a realloc does.
    renderer.setSingleBufferFastDiff(false);
    LOG_INF("ERS", "Index end mem (after fb return): free=%lu contig=%lu", esp_get_free_heap_size(),
            static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
  }
  if (released) {
    if (!reallocSecondaryEvictingCaches()) {
      LOG_ERR("ERS", "Failed to reallocate secondary display buffer — display quality degraded");
      secondaryBufferDegraded_ = true;
      const uint32_t freeAfterIndex = esp_get_free_heap_size();
      // Do NOT call heap_caps_get_largest_free_block here: the heap may be corrupt after image
      // decode failures under pressure, and walking the TLSF free-block list on a corrupt heap
      // causes an interrupt WDT crash. Pass 0 for contigHeap — the restart heuristic treats 0 as
      // "contiguous block definitely too small", which is correct: malloc for ~52 KB just failed.
      LOG_ERR("ERS", "Heap after index: free=%lu", freeAfterIndex);
      // Same one-shot forensics as the AA-path failure: run 13 lost the buffer here (53 236
      // free after the release, 34 804 / 40 948 largest after the build) with nothing to say
      // what the build had left in the hole.
      {
        static bool dumpedHeapOnce = false;
        if (!dumpedHeapOnce) {
          dumpedHeapOnce = true;
          LOG_ERR("ERS", "Heap pin forensics (one-shot, free spans >= 1 KB and their neighbours):");
          logHeapPinForensics();
        }
      }
      if (maybeRestartForFragmentedHeap(freeAfterIndex, 0)) {
        return BuildOutcome::Restarting;
      }
    } else {
      secondaryBufferDegraded_ = false;
      // Symmetric with recoverSecondaryBufferIfNeeded(): a prior IncrementalReleased build may have
      // left single-buffer fast-diff opted in, and a failed opportunistic realloc could route the
      // re-render here instead. Clear it now that the double buffer is back so the next FAST refresh
      // uses the normal host-reseeded baseline, not a stale controller-retained one. No-op if it was
      // never set.
      renderer.setSingleBufferFastDiff(false);
      // Do NOT syncRedRamFromFrameBuffer() here: reallocSecondaryBuffer() whitened the new secondary,
      // and syncRedRamFromFrameBuffer() would copy that white into RED RAM, destroying the baseline.
      // RED already holds the frame displayed before the build (the popup); reseeding from white made
      // the first page after the build diff against white and ghost.
      LOG_DBG("ERS", "Index end mem (after fb realloc): free=%lu", esp_get_free_heap_size());
    }
  }
  checkHeapIntegrity("after_fb_realloc");
  return outcome;
}

void EpubReaderActivity::loadImageManifestIfShown(const uint8_t imageRendering) {
  // Just loads images.bin (or starts an empty cache) — no whole-ZIP scan. Image
  // dimensions are resolved + cached lazily as section indexing first hits each image.
  if (imageRendering != CrossPointSettings::IMAGES_SUPPRESS) epub->loadImageManifest();
}

bool EpubReaderActivity::resolvePendingImageHeadersFromFramebuffer() {
  EpubImageManifest* manifest = epub ? epub->getImageManifest() : nullptr;
  if (!manifest || !manifest->hasPending() || secondaryBorrowed_ || !renderer.hasSecondaryBuffer()) return false;
  size_t size = 0;
  uint8_t* borrowed = renderer.borrowSecondaryBuffer(&size);
  if (!borrowed) return false;
  bool resolved = false;
  {
    // Scoped so the arena is gone before the buffer goes back (see the warm pass for the
    // use-after-free this ordering prevents). The walk's ring is a scoped block inside it.
    BuildArena arena(borrowed, size);
    if (arena.valid()) {
      resolved = epub->persistImageManifest(&arena);
      LOG_INF("ERS", "Image header walk from the framebuffer: resolved=%d, still pending=%d", resolved ? 1 : 0,
              manifest->hasPending() ? 1 : 0);
    }
  }
  renderer.returnSecondaryBuffer();  // cannot fail: the region never entered the heap
  return resolved;
}

bool EpubReaderActivity::buildSection(const RenderLayout& layout) {
  const int spineCount = epub->getSpineItemsCount();
  if (currentSpineIndex < 0 || currentSpineIndex >= spineCount) {
    LOG_ERR("ERS", "Render rejected invalid spine index %d (valid 0..%d)", currentSpineIndex, spineCount - 1);
    currentSpineIndex = 0;
    navTarget = NavigationTarget::makePage(0);
    automaticPageTurnActive = false;
    requestUpdate();
    return false;
  }
  // A file holding only its chapter's heading has no page: the next file's first page shows it (HeadingCarry). Every
  // way onto it passes here first (a turn, a saved position, a bookmark, the TOC, a link, a search hit, a sync).
  if (Section::carriedAwayOf(*epub, currentSpineIndex, getEffectiveVerticalText())) {
    const CarriedSpineNav::Landing landing =
        CarriedSpineNav::land(currentSpineIndex, navTarget.kind == NavigationTarget::Kind::LastPage);
    LOG_DBG("ERS", "spine=%d carried; landing on %d", currentSpineIndex, landing.spine);
    currentSpineIndex = landing.spine;
    navTarget = landing.lastPage ? NavigationTarget::makeLastPage() : NavigationTarget::makePage(0);
  }

  // The render pass holds RenderLock here, before the chapter is laid out or drawn, so no record of the glyph store's
  // log is in use: a segment can be reclaimed or the index rebuilt now.
  bool roomPopupDrawn = false;
  sdFontSystem.makeTtfRoom(FlashGlyphStore::Budget::Open, [this, &roomPopupDrawn] {
    GUI.drawPopup(renderer, tr(STR_LOADING_FONT));
    roomPopupDrawn = true;
  });
  // The popup's displayBuffer() consumed any pending HALF override, so on a panel that diffs against a host frame the
  // first content page would FAST-refresh over the popup and ghost it: it is forced to HALF, as after any popup.
  if (roomPopupDrawn && renderer.fastRefreshNeedsHostFrame()) forceHalfRefreshAfterPopup_ = true;

  const uint16_t viewportWidth = layout.viewportWidth;
  const uint16_t viewportHeight = layout.viewportHeight;
  const bool embeddedStyle = lastRenderStats.embeddedStyle;
  const uint8_t imageRendering = lastRenderStats.imageRendering;
  loadImageManifestIfShown(imageRendering);  // the book may show its images only since it is open
  const auto filepath = epub->getSpineItem(currentSpineIndex).href;
  LOG_DBG("ERS", "Loading file: %s, index: %d", filepath.c_str(), currentSpineIndex);
  // A second try is not adopted below: it goes with the entry, and what it is for is asked again.
  if (backgroundSecondTry_) resetBackgroundBuild();
  if (secondTry_.spine() >= 0 && secondTry_.spine() != currentSpineIndex) {
    chapterRebuilds_.forget(secondTry_.spine());  // left before it had its try
    secondTry_.drop();
  }
  if (noRestartSpine_ != currentSpineIndex) noRestartSpine_ = -1;
  if (heldLayout_) {
    // A place by its page's number is one in the layout that goes: its text while that one is there.
    if (heldLayout_->spine == currentSpineIndex && navTarget.kind == NavigationTarget::Kind::Page) {
      const auto before = makeUniqueNoThrow<Section>(epub, currentSpineIndex, renderer);
      if (before && before->loadSectionFile(makeSectionBuildParams())) {
        navTarget.pinToText(*before, currentSpineIndex);
      }
    }
    section.reset();
    settleHeldLayout();
  }
  // Adopt the Background-B Section when entering exactly the spine it was working on: a
  // completed background build turns into a plain cache hit below, and a partial build
  // resumes in the indexing path instead of restarting from scratch. On any other
  // navigation the B state is stale — drop it (aborting a partial build). While a build
  // is live, loadSectionFile must be skipped: it would clobber the live write handle.
  bool resumeBackgroundBuild = false;
  if (backgroundSection_ && backgroundBuildSpineIndex_ == currentSpineIndex) {
    resumeBackgroundBuild = backgroundSection_->hasActiveBuild();
    // Distinguish the three adopt cases for an accurate log: a live partial build (resume), a
    // B-completed section with pages (cache hit follows), or a section B only probed and parked
    // in WaitHeap (no pages — loadSectionFile will miss and a foreground/C build follows).
    const char* adoptKind = resumeBackgroundBuild                 ? "resuming partial build"
                            : (backgroundSection_->pageCount > 0) ? "build complete"
                                                                  : "probed only, will build";
    section = std::move(backgroundSection_);
    // Transfer, don't return: if B was building inside the borrowed secondary framebuffer, the
    // adopted build is still live inside that arena and Background-C wants exactly the same
    // borrow for exactly the same reason. Clearing the B-owns-it flag (leaving secondaryBorrowed_
    // and buildScratch_ intact, now reachable through `section`) hands ownership to C, whose
    // existing return sites — recoverSecondaryBufferIfNeeded, the C fallback paths, onExit —
    // take it from here. Must happen BEFORE resetBackgroundBuild(), which would otherwise call
    // endBackgroundBorrow() and yank the arena out from under the build we just adopted.
    if (backgroundBorrowActive_) {
      backgroundBorrowActive_ = false;
      backgroundBuildThrough_ = false;
      // A build-through's single-buffer fast differential stays on: C's build draws its pages the same way and turns it
      // off when it gives the buffer back (recoverSecondaryBufferIfNeeded).
      backgroundBuildThroughFastDiff_ = false;
      backgroundRedSeeded_ = false;
      backgroundLendKeptPage_ = false;
      backgroundDrewWhileLent_ = false;
      // B's part of the build ends here: read its heap low now, or the monitor stays on for good
      // (endBackgroundBorrow() never runs for a transferred borrow).
      uint32_t lowWhileLent = 0;
      if (backgroundHeapLowTracked_) {
        lowWhileLent = static_cast<uint32_t>(esp_get_minimum_free_heap_size());
        heap_caps_monitor_local_minimum_free_size_stop();
        backgroundHeapLowTracked_ = false;
      }
      LOG_INF("ERS", "Background-B borrow transferred to Background-C for spine %d (heap %lu at start, %lu lowest)",
              currentSpineIndex, static_cast<unsigned long>(backgroundBorrowFreeAtStart_),
              static_cast<unsigned long>(lowWhileLent));
    }
    LOG_INF("ERS", "Adopting background section for spine %d (%s)", currentSpineIndex, adoptKind);
  } else {
    section = std::make_unique<Section>(epub, currentSpineIndex, renderer);
  }
  if (layoutPreview_) {
    if (layoutPreview_->sectionStale()) aimAtPreviewedPlace();
    layoutPreview_->sectionValues = layoutPreview_->wanted;
  }
  // A page laid out alone is up, or goes up with the next pass: no popup over it. Where it is on the glass already, it
  // stays as it is, as the page a build drew does once the build is done (keepBuildPageOnScreen).
  const bool previewStays = previewShown();
  if (previewStays && std::exchange(layoutPreview_->onGlass, false)) {
    section->currentPage = navTarget.fallbackPage;
    buildDisplayedPage_ = section->currentPage;
    buildPageOnScreen_ = {};
    buildPageOnScreen_.spine = currentSpineIndex;
    buildPageOnScreen_.page = section->currentPage;
    buildPageOnScreen_.gray = BuildPageGray::Gray::Shown;
    buildPageOnScreen_.frame = renderer.framesShipped();
  } else {
    buildDisplayedPage_ = -1;
    buildPageOnScreen_ = {};
  }
  chapterSpanSpine_ = -1;  // new spine or new settings: the siblings' caches must be looked up again
  resetBackgroundBuild();
  // Its cursor went with that. Entered again in the same chapter, as after a change of the font, the look-ahead stood
  // still until the next chapter.
  backgroundBuildBaseSpine_ = -1;
  const unsigned long sectionStart = millis();

  // The gather is NOT run here any more. It is a whole-book two-pass scan (measured 2822 ms on
  // X3 for alice-illustrated, which has no footnotes at all) and running it before every first
  // section build charged every reader open for it, whether or not the book has notes. It now
  // runs on the first page that actually contains a footnote -- see render(). Sections built
  // before that are cached honestly as previews-off.

  // A resumed partial Background-B build has no on-disk LUT yet, so skip loadSectionFile (it
  // would clobber the live write handle); it always needs building. Otherwise probe the cache.
  Section::BuildParams probeParams = makeSectionBuildParams();
  probeParams.viewportWidth = viewportWidth;
  probeParams.viewportHeight = viewportHeight;
  probeParams.embeddedStyle = embeddedStyle;
  probeParams.imageRendering = imageRendering;
  chapterNotBuilt_ = false;
  bool cacheHit = !resumeBackgroundBuild && section->loadSectionFile(probeParams);

  // A cache written by an interrupted build is marked truncated (parseComplete was
  // false when it was persisted). With at least one page that is still readable and
  // the mitigation hint tells the user. With ZERO pages it is unusable AND
  // unrecoverable: loadSectionFile() returns true, so this counts as a hit, nothing
  // rebuilds it, and the chapter renders "No pages to render" on every open for as
  // long as the file exists. Seen on the T5S3, where Background-B builds are
  // preempted often enough to leave one behind:
  //   Deserialization succeeded: 0 pages
  //   Cache found, skipping build...
  //   Section 6 is truncated; showing mitigation hint
  //   No pages to render
  // Both in-session build paths already discard a truncated result and rebuild
  // (see fallbackToReleasedRebuild and the Background-B branch); only a cache read
  // from disk on a cold open lacked the same treatment. Drop the file so the miss
  // is permanent rather than repeated on the next open.
  if (cacheHit && section->isTruncatedCache() && section->pageCount == 0) {
    LOG_INF("ERS", "Section %d: cached file is truncated with 0 pages; discarding and rebuilding", currentSpineIndex);
    section->clearCache();
    cacheHit = false;
  }

  // The network test port's Wi-Fi has the memory a chapter takes: it goes first, and asks for this pass again.
  if (!cacheHit && !resumeBackgroundBuild && NetworkTestPort::stepAside()) {
    section.reset();
    return false;
  }

  // A cache that is less than the book's chapter, because its build ran short of memory:
  //   - the chapter ends where the heap ran out, or where its text could not be read on;
  //   - images are left out that the heap could not size right then (the header walk needs ~33 KB
  //     contiguous; X3 2026-09-25: a rebuild on a fragmented heap left all 27 images of a chapter
  //     out, and the heap-recovery reboot that followed would have had room for every one);
  //   - a table row was written as paragraphs, or elements were cached without their styles
  //     (memory audit 2026-09, F3);
  //   - a shaped-script run was laid out unshaped (no memory for it, or the font could not shape it), or for want of
  //     memory a word was not split or words were left without Bionic Reading's bold starts;
  //   - the notes that stand in the text are missing, because memory or the card did not give them.
  // All were once baked in for good. One rebuild per spine per session (ChapterRebuilds): if that
  // one comes out no better, reading on beats rebuilding on every entry.
  //
  // The file stays on the card until the new one is done and is no worse (Section::createSectionFile):
  // should that build fail, the pages there were are still there to read.
  //
  // The page the reader comes for is shown first where the file has it, and the build runs behind it (SecondTry): it
  // took 4 s before the page was there. Where the file has not, or nothing is to be shown of it, the reader waits for
  // the build. A chapter cut off is built with the buffer released, the most memory there is. That build can crash or
  // come to nothing each time, so the card remembers the try, and later sessions open what there is at once.
  const bool owedNow = chapterRebuilds_.isOwed(currentSpineIndex);
  bool rebuildDue = cacheHit && chapterRebuilds_.due(*section, currentSpineIndex);
  // Entered again, as by a link inside the chapter, before the try behind the page was made.
  const bool tryWaits = secondTry_.owed(currentSpineIndex) && cacheHit && ChapterRebuilds::lacksOf(*section) != 0;
  if ((rebuildDue || tryWaits) && !owedNow && !ChapterRebuilds::wantsStyle(*section, /*isDue=*/false) &&
      navTarget.isIn(*section, currentSpineIndex)) {
    if (!tryWaits) secondTry_.owe(currentSpineIndex, *section, !HalCapabilities::keepsSecondaryBuffer());
    rebuildDue = false;
    LOG_INF("ERS", "Section %d: has less than the book (cut=%d styled=%d); its page first, the second try behind it",
            currentSpineIndex, section->isTruncatedCache() ? 1 : 0, section->isEmbeddedStyleFallback() ? 0 : 1);
  } else {
    rebuildDue = rebuildDue || tryWaits;
    secondTry_.drop();
  }
  const bool cssFallbackRebuild = cacheHit && ChapterRebuilds::wantsStyle(*section, rebuildDue);
  // Laid out again, the chapter has other pages: a place saved by its page number alone is its text from here on, asked
  // for while the layout it was saved in is there.
  if ((rebuildDue || cssFallbackRebuild) && navTarget.pinToText(*section, currentSpineIndex)) {
    pendingProgressSave.pending.store(false, std::memory_order_relaxed);  // no more recent than this page
    saveProgress(currentSpineIndex, navTarget.page, navTarget.cachedPageCount, std::nullopt, std::nullopt,
                 NavigationTarget::TextPlace{navTarget.restoreOffset, navTarget.picture});
  }
  if (rebuildDue) {
    LOG_INF("ERS", "Section %d: cached %s; rebuilding once", currentSpineIndex,
            section->isCutForHeap()              ? "cut off where the heap or a read failed"
            : section->isEmbeddedStyleFallback() ? "without the book's style"
            : section->isImageHeaderDegraded()   ? "without images the heap could not size"
            : section->isTableRowDegraded()      ? "with a table row demoted to paragraphs"
            : section->isShapingDegraded() ? "with a run laid out unshaped, words not split or not bolded, or notes "
                                             "missing"
                                           : "with CSS lookups skipped");
    if (section->isCutForHeap()) {
      cacheHit = !section->noteCutTry();
      if (!cacheHit) forceBlockingBuildSpine_ = currentSpineIndex;
    } else if (!section->isEmbeddedStyleFallback()) {  // its pages stay up until the build with style is there
      cacheHit = false;
    }
    if (!cacheHit) {
      section->dropLayout();
      chapterRebuilds_.owe(currentSpineIndex);  // until the build has come to its end
    }
  }

  // Deterministic: a fixed-capacity limit (footnotes per page, anchors per chapter, nesting
  // depth, ...) changed what this chapter shows. Nothing to rebuild; worth a line in the log.
  if (cacheHit && section->isSimplified()) {
    LOG_INF("ERS", "Section %d: cached simplified (a fixed-capacity limit was exceeded at build time)",
            currentSpineIndex);
  }

  if (cssFallbackRebuild) {
    section->noteStyleTry();
    // There was no memory for the style: with the buffer released, as a chapter cut off is, for the most there is.
    if (rebuildDue) forceBlockingBuildSpine_ = currentSpineIndex;
  }
  const bool needBuild = resumeBackgroundBuild || !cacheHit || cssFallbackRebuild;
  // The decisive fact for wake-latency work: a probe that hits means the section cost is a
  // LUT read, a miss means a full rebuild sits between the wake and the page. Recorded as
  // "was a build needed", not the raw probe result, so a CSS-fallback rebuild counts as a miss.
  WakeTrace::setSectionCacheHit(!needBuild);

  // One grep-able line per section entry tying the cache decision to the effective
  // preview inputs — discriminates "stale variant loaded" from "effective value not
  // what the UI shows" from "parser gate leak" in field logs.
  // `previews` is the SETTING; `variant` is what actually keys the cache — they differ before the
  // deferred gather has run, which is precisely the state this line exists to make visible.
  LOG_INF("ERS", "Section probe spine=%d: cacheHit=%d previews=%d variant=%d (override=%d global=%u)",
          currentSpineIndex, cacheHit ? 1 : 0, getEffectiveInlineFootnotePreviews() ? 1 : 0,
          probeParams.inlineFootnotePreviews ? 1 : 0, static_cast<int>(settings_.own.inlineFootnotePreviewsOverride),
          static_cast<unsigned>(SETTINGS.inlineFootnotePreviews));

  if (needBuild) {
    lastRenderStats.cacheRebuilt = true;

    // Background-C: build the current section incrementally on the loop task so input stays
    // responsive and pages appear as they are written. Used for the clean cases — a cache miss
    // or a resumed partial B build. The CSS-fallback rebuild keeps the blocking path: the section
    // already shows usable fallback content.
    // The spine's uncompressed size sizes the extraction inflate ring, so the resident/released
    // choice needs it (one central-dir scan; ~zero next to the ~1.4 s a doomed resident attempt
    // wastes). A lookup failure leaves 0 = unknown -> static floors only, the old behaviour.
    const size_t inflatedSize = epub->bytesToInflate(currentSpineIndex);
    // A standing lend's holder gives the secondary back before the mode is chosen: Background-C needs it home, and
    // without it the chapter would build blocking behind its popup (seen on the X3).
    if (resumeBackgroundBuild || !cacheHit) renderer.reclaimSecondaryBuffer();
    SectionBuildMode mode = (resumeBackgroundBuild || !cacheHit) && !cssFallbackRebuild
                                ? chooseSectionBuildMode(embeddedStyle, inflatedSize)
                                : SectionBuildMode::Blocking;
#ifdef EHP_FORCE_BLOCKING_BUILD
    // Experiment harness only (see docs/memory-allocation-strategy.md 8.4a). Pins every section to
    // the blocking path so two instrumented runs are comparable: the Background-C decision depends
    // on live heap, which is the very thing under measurement, and a run that takes a different
    // path -- or aborts before reaching the construct being measured -- produces numbers that
    // cannot be read against the other arm. Never defined in a shipped build.
    mode = SectionBuildMode::Blocking;
#endif
    const bool incremental = mode != SectionBuildMode::Blocking;
    bool runBlocking = !incremental;

    // Single grep-able marker for the build mode actually taken for this spine — pairs with the
    // heapAllowsInPlaceBuild line above to explain every section-entry build decision from the log.
    LOG_INF("ERS", "Section build mode spine=%d: %s (cacheHit=%d cssFallback=%d resumeB=%d)", currentSpineIndex,
            mode == SectionBuildMode::Blocking              ? "BLOCKING"
            : mode == SectionBuildMode::IncrementalResident ? "INCR_RESIDENT"
                                                            : "INCR_RELEASED",
            cacheHit ? 1 : 0, cssFallbackRebuild ? 1 : 0, resumeBackgroundBuild ? 1 : 0);

    // The HALF the reader was launched with, still pending at its first section: armed by the book's
    // open (ActivityManager::armBookOpenRefresh) or after a boot (main.cpp). It is meant for the book's
    // first page, on every board. The popups below are drawn over the frame on screen (drawPopup()
    // syncs from it), which is still the screen the book was opened from, so a HALF spent on one cleans
    // that screen up only for the page to land on it FAST.
    const bool launchHalf = coldOpenHalfRefreshArmed_ && renderer.hasRefreshOverridePending();

    if (incremental) {
      // Capture the "dramatic transition" signal before anything can display, because a popup's
      // refresh would otherwise consume the pending exit-full-refresh override:
      //   - cold open of this book (coldOpenHalfRefreshArmed_), or
      //   - a pending exit-full-refresh override left by a deliberate jump (chapter/percent/footnote)
      //     to a possibly-uncached section. Capture it now (a peek, not a consume) so the content
      //     page below can be forced to HALF; without capturing it the content page would fall back
      //     to a FAST diff against the popup frame and ghost its outline.
      const bool dramaticTransition = coldOpenHalfRefreshArmed_ || renderer.hasRefreshOverridePending();
      coldOpenHalfRefreshArmed_ = false;
      // Whether that HALF goes on the first CONTENT page (forceHalfRefreshAfterPopup_), with the popup
      // painted FAST: on the X4 family for every dramatic transition, on the X3 for the launch HALF.
      // The X3 leaves a jump's HALF on its popup (below).
      const bool halfOnContentPage = dramaticTransition && (renderer.fastRefreshNeedsHostFrame() || launchHalf);

      // Whether the popup has to be painted before the build starts, or can wait until the first
      // slice proves the build is actually long enough to need one.
      //
      // A RELEASED build has no choice: drawPopup() composites via syncWriteBufferFromDisplayed(),
      // which reads frameBufferActive, and the release below takes that copy away — and the
      // released path then seeds RED RAM *from the popup frame* so its mid-build FAST refreshes
      // have a baseline to diff against. Both depend on the popup already being on screen.
      //
      // A RESIDENT build keeps the buffer, so neither applies and the popup can be deferred. That
      // matters because the kickoff slice below frequently finishes the whole section: a one-page
      // cover measured 309 ms start-to-finish on X4, and every millisecond of the popup it painted
      // first (a ~540 ms FAST refresh) was spent on a frame the very next render replaced. Worse,
      // the popup is what makes the replacing page expensive — it is a dark box the content page
      // must then diff against, which is the entire reason for the ~1.7 s HALF armed below.
      const bool popupBeforeBuild = (mode == SectionBuildMode::IncrementalReleased);
      // The first open's Indexing popup is still the frame on the panel, as in the resident case below: painting the
      // same box again held the X4's borrowed first-open build behind a FAST refresh (548 ms, 2026-11-16). The write
      // buffer takes the frame on screen instead, which is what drawPopup() leaves there, for the seed and the lend.
      const bool keepFirstOpenPopup = popupBeforeBuild && !secondaryBorrowed_ && indexingPopupStillShown();
      const bool keepFrame = keepFirstOpenPopup || (popupBeforeBuild && previewStays);
      // Where the lend below need not wait for the popup's waveform, the build starts while the popup paints: the
      // popup ships async, and the kickoff below slices on until the waveform ends (IndexingPopupGate::chapterLend). A
      // build B handed over holds its block already and needs no lend (IndexingPopupGate::adoptedLend).
      using IndexingPopupGate::Lend;
      Lend lend = Lend::Blocking;
      if (popupBeforeBuild && !keepFrame) {
        const IndexingPopupGate::Panel panel = ReaderUtils::indexingPopupPanel(renderer);
        lend = secondaryBorrowed_ ? IndexingPopupGate::adoptedLend(panel) : IndexingPopupGate::chapterLend(panel);
      }
      if (popupBeforeBuild) {
        // X4: the dramatic-transition HALF belongs on the first CONTENT page
        // (forceHalfRefreshAfterPopup_ below), not the popup. The popup is a transient box over the
        // already-correct current page, so a FAST overlay is clean and instant — drop the pending
        // HALF override here so drawPopup() doesn't spend a second ~1.7s HALF on the popup itself.
        // X3: a jump's HALF is left for drawPopup(), as it always was. Not for the baseline: the
        // driver re-syncs DTM1 from the frame after every refresh, FAST included
        // (Uc8253X3Driver::displayFinish), so the content page diffs against the popup either way.
        // The launch HALF moves to the page there too (launchHalf above).
        if (halfOnContentPage) {
          renderer.clearRefreshOverride();  // discard the armed HALF -> popup paints FAST
        }
        if (keepFrame) {
          renderer.syncWriteBufferFromDisplayed();
          LOG_INF("ERS", "Background-C: spine %d keeps %s", currentSpineIndex,
                  previewStays ? "the page laid out alone" : "the first open's Indexing popup");
        } else {
          // Immediate feedback before the first page lands.
          dropPageLinks();
          GUI.drawPopup(renderer, tr(STR_INDEXING), /*overlayDisplayedFrame=*/true,
                        lend != Lend::Blocking ? PopupShip::Async : PopupShip::Blocking);
        }

        // Tight heap: free the secondary buffer (~48–52 KB) for the build. AA is off until the
        // build ends and recoverSecondaryBufferIfNeeded() reallocates it (marked via
        // secondaryBufferDegraded_); mid-build draws are BW. No display downside on X3 (baseline
        // in controller).
        //
        // X4: a long chapter can keep this build running for many page turns (10s of seconds),
        // and displayBuildPage() requests FAST refreshes via the normal cadence the whole time —
        // without the opt-in below, EInkDisplay::triggerDisplay() silently downgrades every one
        // of those to HALF (no host-side previous-frame copy to diff against), so every mid-build
        // page turn pays the slow waveform. Seed RED RAM from the popup frame now on screen (drawn
        // just above, while the buffer was still resident) BEFORE releasing, then opt in to
        // single-buffer fast differential so FAST refreshes keep diffing against the controller's
        // retained RED RAM copy. Symmetric setSingleBufferFastDiff(false) lives in
        // recoverSecondaryBufferIfNeeded(), the one place this released state gets cleanly restored.
        const uint32_t freeBefore = esp_get_free_heap_size();
        // Already holding the borrow (transferred from Background-B with its build live): the
        // block is lent, buildScratch_ points at it and `section` is already wired to that arena.
        // Re-running the sequence below would re-seed RED RAM from a frame that is no longer the
        // one on screen, and — since borrowSecondaryBuffer() returns null when already lent —
        // fall into releaseSecondaryBuffer() on a buffer the display no longer owns. Just keep
        // the single-buffer display flags asserted and let the adopted build carry on.
        if (secondaryBorrowed_) {
          // Still seed RED RAM and opt in to single-buffer fast differential: unlike B (which
          // never refreshes while borrowing) C drives FAST refreshes for every mid-build page.
          // drawPopup() above just painted frameBuffer with what is now on screen, so this is
          // the correct baseline — the same frame the non-transferred branch below syncs from.
          // The seed waits out a refresh in flight: with the popup still painting it comes after the kickoff (below).
          if (lend == Lend::Blocking) renderer.syncRedRamFromFrameBuffer();
          renderer.setSingleBufferFastDiff(true);
          secondaryBufferDegraded_ = true;
          LOG_INF("ERS", "Background-C: building spine %d incrementally, secondary buffer already BORROWED (free=%lu)",
                  currentSpineIndex, static_cast<unsigned long>(freeBefore));
        } else {
          // The seed waits out a refresh in flight: with the popup still painting it comes after the kickoff (below).
          if (lend == Lend::Blocking) renderer.syncRedRamFromFrameBuffer();
          // Prefer BORROWING the secondary buffer over freeing it: the lent block never enters
          // the heap, so a survivor can't split it into a fragmented hole and the return cannot
          // fail (the realloc-failure / heap-recovery-restart class of bugs is impossible). The
          // build's arena bump-allocates inside the lent region instead of the heap. Fall back to
          // the legacy release only when there is no secondary buffer to lend.
          size_t borrowedSize = 0;
          uint8_t* borrowed = lend == Lend::DuringRefresh ? renderer.borrowSecondaryBufferDuringRefresh(&borrowedSize)
                                                          : renderer.borrowSecondaryBuffer(&borrowedSize);
          if (borrowed) {
            buildScratch_ = makeUniqueNoThrow<BuildArena>(borrowed, borrowedSize);
            section->setExternalBuildScratch(buildScratch_ && buildScratch_->valid() ? buildScratch_.get() : nullptr);
            secondaryBorrowed_ = true;
          } else {
            if (lend != Lend::Blocking) {
              // The release does not drain a refresh in flight everywhere (PopupShip::Async), and the blocking
              // order seeded RED from the popup before it.
              renderer.finishDisplayAsync();
              renderer.syncRedRamFromFrameBuffer();
              lend = Lend::Blocking;
            }
            renderer.releaseSecondaryBuffer();
          }
          // Display semantics are identical to a released buffer (single-buffer mode either way).
          renderer.setSingleBufferFastDiff(true);
          secondaryBufferDegraded_ = true;
          LOG_INF("ERS", "Background-C: building spine %d incrementally, secondary buffer %s (free %lu->%lu)",
                  currentSpineIndex, borrowed ? "BORROWED" : "RELEASED", freeBefore, esp_get_free_heap_size());
        }
      } else {
        LOG_INF("ERS", "Background-C: building spine %d incrementally, buffer resident (free=%lu contig=%lu)",
                currentSpineIndex, esp_get_free_heap_size(),
                heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT));
      }
      // Force the first REAL page that replaces the popup — whether shown by displayBuildPage()
      // (multi-slice build) or directly by renderContents() (build finishes in one slice, e.g. a
      // one-page cover) — to HALF, so a dramatic content change (text popup -> photo) doesn't leave
      // a ghost outline of the popup box, and so released-buffer builds don't compound that ghosting
      // across many subsequent FAST mid-build pages before the periodic full-resync cadence cleans
      // it up. X4: its FAST refresh needs a host-side previous-frame copy (or the single-buffer-
      // fast-diff opt-in above) to diff against, so a dramatic frame change can under-drive pixels.
      // X3's fast differential reads the controller's own DTM1 RAM, which drawPopup()'s displayBuffer()
      // call already updated correctly — no host-side baseline gap to paper over, so a jump's HALF
      // stays on the popup there. The launch HALF does not: what it clears is the screen the book was
      // opened from, which the popup still shows. A routine forward-reading crossing into a still-building
      // Background-B section is NOT dramatic (neither signal is set), so it keeps the fast cadence.
      if (halfOnContentPage && popupBeforeBuild) {
        forceHalfRefreshAfterPopup_ = true;
      }
      renderer.clearFontAccumulation();
      readerPhase_ = ReaderPhase::PRECOMPILING;
      // Seed the display cursor so the SectionBuilding pass knows which page to show first. For a
      // Page target it's the requested page (usually 0); other targets show the popup until the
      // build completes and the position is resolved, so the exact value doesn't matter there.
      section->currentPage = navTarget.kind == NavigationTarget::Kind::Page ? navTarget.page
                             : previewStays                                 ? navTarget.fallbackPage
                                                                            : 0;
      buildPageAskedFor_ = -1;
      buildingPopupShown_ = popupBeforeBuild && !previewStays;
      // The first open's Indexing popup is still the frame on the panel: the deferred popup would paint the same box
      // over it, a FAST refresh the build waits out (X4 Pro, 2026-11-15: 1,061 ms, the first page that much later).
      // The popup on screen is then this build's, with the HALF owed to the first content page as for one it drew.
      if (!popupBeforeBuild && indexingPopupStillShown()) {
        buildingPopupShown_ = true;
        LOG_INF("ERS", "Background-C: spine %d keeps the first open's Indexing popup", currentSpineIndex);
      }
      indexingPopupOnScreen_.set = false;
      // Kick the build off so hasActiveBuild() is true (a resumed B build already is). One slice
      // may already finish a tiny section, in which case we fall through to a normal render.
      Section::BuildStep step = Section::BuildStep::More;
      const unsigned long kickoffMs = millis();
      uint16_t slices = 0;
      const auto buildSlice = [&] {
        step = section->stepSectionBuild(makeSectionBuildParams(), BG_BUILD_BUDGET_MS);
        ++slices;
        // No memory for the book's style: not kept, as in afterCurrentSectionSlice(). A short chapter has its end here
        // and never gets there.
        if (section->activeBuildLeavesStyleOut() ||
            (step == Section::BuildStep::Done && section->isEmbeddedStyleFallback())) {
          LOG_INF("ERS", "Background-C: spine %d goes without the book's style", currentSpineIndex);
          section->abortSectionBuild();
          step = Section::BuildStep::Failed;
        }
      };
      if (!section->hasActiveBuild()) buildSlice();
      if (lend != Lend::Blocking) {
        // The popup is still painting: build on through its waveform, then finish its refresh, which nothing may
        // draw before. Here and not on the loop task, whose C step waits out a pending refresh on most boards; the
        // render lock held here keeps every other draw out until the finish. Full clock, as the loop's C slice takes.
        {
          HalPowerManager::Lock powerLock;
          while (step == Section::BuildStep::More && renderer.refreshBusy()) buildSlice();
        }
        const unsigned long builtMs = millis() - kickoffMs;
        renderer.finishDisplayAsync();
        // The seed the blocking order takes before the lend: RED from the popup now on screen (no-op on the X3). On the
        // X4 the popup's start loaded RED with the frame before it, and the first page the build draws,
        // single-buffered, diffs against RED.
        renderer.syncRedRamFromFrameBuffer();
        checkHeapIntegrity("after_popup_slices");
        LOG_INF("ERS",
                "Background-C: spine %d built %u slices (%lu ms) while the popup painted (lend %u), %u pages; finish "
                "%lu ms",
                currentSpineIndex, slices, builtMs, static_cast<unsigned>(lend),
                static_cast<unsigned>(section->activeBuildPageCount()), millis() - kickoffMs - builtMs);
      }
      if (step == Section::BuildStep::More) {
        // A saved place waits for its text from here on, not for a page of its number, which is of the layout before.
        // Done by the loop's first slice, it came after a press of Next that was waiting: the turn counted from that
        // number, dropped the text and saved the result, up to tens of pages off.
        if (navTarget.awaitsItsText()) navTarget = navTarget.atItsText();
        // The deferred case, now resolved: the build needs more slices, so a popup IS warranted.
        // renderSectionBuildingPass() paints it on the next pass (its `if (!buildingPopupShown_)`
        // branch), which is also where the reader would otherwise sit with no feedback. Arm the
        // same transition handling the up-front path arms, so a popup drawn late is followed by
        // the same clean content refresh as one drawn early.
        if (!popupBeforeBuild && halfOnContentPage) {
          renderer.clearRefreshOverride();
          forceHalfRefreshAfterPopup_ = true;
        }
        requestUpdate();  // SectionBuilding pass + stepCurrentSectionBuild() take over
        return false;
      }
      // Fell through: the kickoff finished the section. On the deferred path no popup was ever
      // painted, so there is no box for the content page to ghost against and no armed HALF --
      // the page lands on the normal refresh cadence, or on the launch HALF, still pending.
      readerPhase_ = ReaderPhase::READING;
      if (step == Section::BuildStep::Failed) {
        // The build that follows blocks: not under the bars, as in afterCurrentSectionSlice().
        if (previewStays && liveBarsOpen()) {
          if (goBackToWholeSection()) {
            LOG_INF("ERS", "Background-C kickoff failed for spine %d; waiting for the bars to close",
                    currentSpineIndex);
            chapterRebuilds_.owe(currentSpineIndex);
            layoutPreview_->waitsForBars = true;
            return false;
          }
          if (!section) section = std::make_unique<Section>(epub, currentSpineIndex, renderer);  // it was given up
        }
        LOG_ERR("ERS", "Background-C kickoff failed for spine %d; using blocking path", currentSpineIndex);
        // The failed kickoff tore its build state down (releasing into the arena). If we borrowed
        // the secondary buffer above, hand it back before the blocking path: compileSectionCache
        // manages a resident buffer (releases it for real heap), so it must start with the block
        // back on the display. The return cannot fail — the region never entered the heap.
        if (secondaryBorrowed_) {
          section->setExternalBuildScratch(nullptr);
          buildScratch_.reset();
          renderer.returnSecondaryBuffer();
          secondaryBorrowed_ = false;
          secondaryBufferDegraded_ = false;
          renderer.setSingleBufferFastDiff(false);
        }
        forceBlockingBuildSpine_ = currentSpineIndex;
        runBlocking = true;
      }
      // step == Done: tiny section finished in one slice — fall through to resolveInto/return true.
    }

    if (runBlocking) {
      // Its popup goes over whatever page is up.
      buildDisplayedPage_ = -1;
      buildPageOnScreen_ = {};
      if (!incremental) {
        // Background-C was not chosen (CSS-fallback rebuild, no secondary buffer, or the
        // blocking-fallback latch is set for this spine) — log so the mode is visible in traces.
        LOG_INF("ERS", "Background-C declined for spine %d (cssFallback=%d hasBuf=%d latched=%d); blocking build",
                currentSpineIndex, cssFallbackRebuild ? 1 : 0, renderer.hasSecondaryBuffer() ? 1 : 0,
                forceBlockingBuildSpine_ == currentSpineIndex ? 1 : 0);
      }
      // compileSectionCache() paints its popup over the frame on screen as well: the launch HALF goes
      // on the page that replaces it (renderContents()), as on the incremental paths above.
      if (launchHalf) {
        renderer.clearRefreshOverride();
        forceHalfRefreshAfterPopup_ = true;
      }
      const BuildOutcome outcome = compileSectionCache(layout, embeddedStyle, imageRendering);
      if (outcome == BuildOutcome::Restarting) {
        return false;  // fragmented-heap recovery reboot in progress
      }
      readerPhase_ = ReaderPhase::READING;
      if (outcome == BuildOutcome::Failed) {
        // The file it had, or one a try before the last left: the last was not better.
        if (section->loadSectionFile(probeParams) && section->pageCount > 0) {
          LOG_INF("ERS", "Section %d: not built; reading on with the %u pages there are (cut=%d styled=%d)",
                  currentSpineIndex, section->pageCount, section->isTruncatedCache() ? 1 : 0,
                  section->isEmbeddedStyleFallback() ? 0 : 1);
        } else {
          LOG_ERR("ERS", "Failed to build section, and there is no file of it; saying so");
          // Do NOT reset section: leave it alive with pageCount=0 so getRenderPass()
          // returns Normal on the next cycle (not BuildSection), breaking the retry loop.
          // renderNormalPass says that the chapter could not be laid out; a page turn leaves it, and it is
          // built again when the reader comes back.
          section->dropLayout();  // a failed build may have counted pages
          chapterNotBuilt_ = !section->hasNoText();
          requestUpdate();
          return false;
        }
      }
    }
  } else {
    LOG_DBG("ERS", "Cache found, skipping build...");
  }
  // Any section entry that resolved here without an ongoing incremental build (cache hit, blocking
  // build, or a tiny incremental build that finished in one slice) spends the cold-open arm: it is
  // valid for the FIRST section entry only, so a cached re-open's later forward crossings into
  // still-building sections are not mistaken for the dramatic cold-open transition. A multi-slice
  // incremental build returns earlier and has already consumed the arm in its popup branch.
  coldOpenHalfRefreshArmed_ = false;
  lastRenderStats.sectionLoadMs = millis() - sectionStart;

  chapterRebuilds_.settled(currentSpineIndex);
  // Built just now with what memory there is: coming back to it this session would only cost the same build again.
  if (section->isCutForHeap() || section->isEmbeddedStyleFallback()) chapterRebuilds_.note(currentSpineIndex);

  noteIfCutShort();

  // Section is ready (cache hit, blocking build, or a tiny C build that finished in one slice):
  // the Background-C fallback latches for this spine have served their purpose.
  // A cache hit can follow a build dropped half-way (the orientation turned and turned back, a jump, a turn back into
  // the chapter before): left in its phase, the reader took itself for building until another chapter was built, with
  // no look-ahead, no background sync and no links or words under a finger.
  readerPhase_ = ReaderPhase::READING;
  if (needBuild) SerialTestApi::noteBuildDone(currentSpineIndex, section->pageCount);
  forceBlockingBuildSpine_ = -1;
  forceReleasedBuildSpine_ = -1;

  LOG_DBG("ERS", "resolveInto: navTarget.kind=%d pageCount=%d", (int)navTarget.kind, (int)section->pageCount);
  resolveTargetInSection();
  LOG_DBG("ERS", "resolveInto result: currentPage=%d", (int)section->currentPage);
  settleFollowedLink(section->currentPage);
  anchorNavTargetToCurrentPage();
  forceLoadLargeImages = false;
  pageHasPlaceholders = false;
  return true;
}

// A message or the Indexing popup takes the page's place. A tap still opened the links of the page before, and the
// Footnotes key and the menu still had its notes, to be looked for in the chapter that comes.
void EpubReaderActivity::dropPageLinks() {
  currentPageFootnotes.clear();
  TapTargets::readerLinks().invalidate();
}

void EpubReaderActivity::drawChapterMessage(const char* text) {
  dropPageLinks();
  GUI.drawBodyText(renderer, UITheme::getContentRect(renderer, /*hasBottomHints=*/false, /*hasSideHints=*/false),
                   ReaderUtils::messageY(renderer), text, {.fontId = UI_12_FONT_ID, .bold = true});
}

void EpubReaderActivity::renderNormalPass(RenderLock& lock, const RenderLayout& layout) {
  const int orientedMarginTop = layout.marginTop;
  const int orientedMarginRight = layout.marginRight;
  const int orientedMarginBottom = layout.marginBottom;
  const int orientedMarginLeft = layout.marginLeft;
  std::string().swap(messageForPage_);  // the build whose page it was for has ended

  renderer.clearScreen();

  if (section->pageCount == 0) {
    LOG_DBG("ERS", "No pages to render");
    drawChapterMessage(section->cardRefused()           ? tr(STR_SD_CARD_ERROR)
                       : chapterNotBuilt_               ? tr(STR_DICT_LOW_MEMORY)
                       : section->breaksBeforeItsText() ? tr(STR_CHAPTER_UNREADABLE)
                                                        : tr(STR_EMPTY_CHAPTER));
    renderStatusBar();
    renderer.displayBuffer();
    automaticPageTurnActive = false;
    return;
  }

  if (section->currentPage < 0 || section->currentPage >= section->pageCount) {
    LOG_DBG("ERS", "Page out of bounds: %d (max %d)", section->currentPage, section->pageCount);
    drawChapterMessage(tr(STR_OUT_OF_BOUNDS));
    renderStatusBar();
    renderer.displayBuffer();
    automaticPageTurnActive = false;
    return;
  }

  {
    const unsigned long pageLoadStart = millis();
    auto p = loadShownPage();
    lastRenderStats.pageLoadMs = millis() - pageLoadStart;
    if (!p && previewShown()) {
      LOG_ERR("ERS", "The page laid out alone could not be read; laying the chapter out");
      dropPreview();
      requestUpdate();
      return;
    }
    if (!p) {
      // Escalate in two steps instead of assuming the cache is damaged. The dominant reason
      // this returns null is Page::deserialize failing to allocate under pressure — the file
      // on disk is fine, and clearing it charges a full chapter re-index for one failed malloc.
      // See the pageLoadFail* latch for the state machine.
      if (pageLoadFailSpine_ != currentSpineIndex || pageLoadFailPage_ != section->currentPage) {
        pageLoadFailSpine_ = currentSpineIndex;
        pageLoadFailPage_ = section->currentPage;
        pageLoadFailStage_ = 1;
      } else if (pageLoadFailStage_ < 2) {
        pageLoadFailStage_ = 2;
      } else {
        pageLoadFailStage_ = 3;
      }
      automaticPageTurnActive = false;
      if (pageLoadFailStage_ == 1) {
        // Transient hypothesis: hand back everything the reader is holding that nobody is
        // waiting on, then reload the section from the SAME cache file. The evictions are the
        // ones reallocSecondaryEvictingCaches() already trusts for the harder case (a 48 KB
        // contiguous request): font page slots are rebuilt by the next prewarm regardless, the
        // CSS caches reload lazily from SD, and Background-B's lookahead section is pure
        // speculation that re-probes on its own cadence. navTarget carries the position, so the
        // re-entry costs a LUT re-read, not a rebuild.
        LOG_ERR("ERS", "Page %d load failed (spine %d, free=%lu); evicting caches and reloading section",
                section->currentPage, currentSpineIndex, static_cast<unsigned long>(esp_get_free_heap_size()));
        if (FontCacheManager* fontCache = renderer.getFontCacheManager()) {
          fontCache->clearCache();
        }
        if (epub && epub->getCssParser()) {
          epub->getCssParser()->clearCaches(/*evictEverything=*/true);
        }
        resetBackgroundBuild();
        section.reset();
        requestUpdate();
        return;
      }
      if (pageLoadFailStage_ == 2) {
        // Failed again at the same page after a cache eviction and a fresh LUT read. That does
        // not prove the file is damaged — the heap may simply still be short — but the transient
        // hypothesis has had its chance, so fall through to what this site always did. The free
        // figure in both log lines is what tells the two apart after the fact.
        LOG_ERR("ERS", "Page %d load failed again (spine %d, free=%lu); laying the chapter out again",
                section->currentPage, currentSpineIndex, static_cast<unsigned long>(esp_get_free_heap_size()));
        // The file stays until there is a new one: its other pages can be read.
        section->noteUnreadablePage();
        chapterRebuilds_.owe(currentSpineIndex);
        section.reset();
        requestUpdate();
        return;
      }
      // Stage 3: a freshly rebuilt cache cannot serve this page either, or there was no memory for one. Re-entering
      // would loop forever (the old TODO at this call site), so stop and say so — the reader can still turn to the
      // pages around it, with the section left intact.
      LOG_ERR("ERS", "Page %d unreadable after rebuild (spine %d); giving up on this page", section->currentPage,
              currentSpineIndex);
      drawChapterMessage(tr(STR_DICT_LOW_MEMORY));
      renderStatusBar();
      renderer.displayBuffer();
      return;
    }
    // Loaded: retire any escalation recorded against this page.
    if (pageLoadFailStage_ != 0) {
      pageLoadFailSpine_ = -1;
      pageLoadFailPage_ = -1;
      pageLoadFailStage_ = 0;
    }

    // Collect footnotes from the loaded page
    currentPageFootnotes = std::move(p->footnotes);

    lastRenderStats.hadImages = p->hasImages();
    lastRenderStats.footnoteCount = static_cast<int>(currentPageFootnotes.size());
    lastRenderStats.spineIndex = currentSpineIndex;
    lastRenderStats.pageIndex = section->currentPage;
    lastRenderStats.pageCount = section->pageCount;
    showTruncatedSectionHintThisRender = cutChapterNote_.take(currentSpineIndex, section->currentPage);

    const auto start = millis();
    renderContents(lock, std::move(p), orientedMarginTop, orientedMarginRight, orientedMarginBottom,
                   orientedMarginLeft);
    lastRenderStats.requestRenderMs = millis() - start;
    // A page is now on screen, however it got there. Background-B's quiet period runs from here.
    lastPageOnScreenMs_ = millis();
    LOG_DBG("ERS", "Rendered page in %dms", lastRenderStats.requestRenderMs);
    checkHeapIntegrity("after_page_render");
  }
  // Re-acquire the render lock before any further state mutation.
  // renderContents() released it early (after triggerDisplay) to free the loop
  // task during the waveform. Everything below touches shared reader state and
  // must be serialised against loop()-side mutations.
  {
    RenderLock relock;

    // The loop task had the lock during the waveform, and a page turn taken then has moved the position on; one that
    // crossed into another spine has reset the section. So everything below describes the page this pass drew, from
    // the identity renderContents() pinned under the lock, not the live position (DisplayedPage.h).
    const DisplayedPage::Identity drawn{lastRenderedSpineIndex_, lastRenderedPageIndex_, lastRenderedPageCount_};
    const DisplayedPage::Settlement settled = DisplayedPage::settle(
        drawn, {section != nullptr, currentSpineIndex, section ? section->currentPage : 0}, epub->getSpineItemsCount());
    if (settled.superseded) {
      LOG_DBG("ERS", "Page spine=%d page=%d superseded during its display: now spine=%d page=%d", drawn.spine,
              drawn.page, currentSpineIndex, section ? section->currentPage : -1);
    }
    if (settled.recordProgress) {
      // A page laid out alone is up over the chapter as it was before the change: its number says nothing in the layout
      // the book is opened with next, so the text goes with it.
      postPageSave({settled.progress.spine, settled.progress.page, settled.progress.pageCount,
                    !settled.superseded && sectionStale() ? readingPlace() : std::nullopt});
    }
    lastRenderStats.freeHeapAfter = esp_get_free_heap_size();
    // Avoid heap walk in the hot render path; largest free block is sampled in index lifecycle logs.
    lastRenderStats.largestFreeBlockAfter = 0;
    lastRenderStats.valid = true;
    const uint32_t totalFontLookups = lastRenderStats.fontCacheHits + lastRenderStats.fontCacheMisses;
    const uint32_t fontHitRatePct =
        totalFontLookups > 0 ? (lastRenderStats.fontCacheHits * 100UL) / totalFontLookups : 0UL;
    LOG_DBG(
        "ERS",
        "Page summary: spine=%d page=%d/%d prerendered=0 refresh=%s mode=0x%02X images=%s renderMs=%lu "
        "prewarmMs=%lu bwMs=%lu displayMs=%lu fontHits=%lu fontMisses=%lu fontHitPct=%lu glyphCalls=%lu glyphUs=%lu",
        drawn.spine, drawn.page, drawn.pageCount, refreshModeName(lastPageRefreshMode_), lastPageDisplayModeByte_,
        ReaderImageMode::logLabel(lastRenderStats.hadImages, getEffectiveImageRendering()),
        lastRenderStats.requestRenderMs, lastRenderStats.phases.prewarmMs, lastRenderStats.phases.bwRenderMs,
        lastRenderStats.phases.displayMs, lastRenderStats.fontCacheHits, lastRenderStats.fontCacheMisses,
        fontHitRatePct, lastRenderStats.fontGetBitmapCalls, lastRenderStats.fontGetBitmapTimeUs);

    if (pendingScreenshot) {
      // The page has just been redrawn without the menu. Ask for the screenshot rather than take it
      // here: the refresh is still running and a pre-render may start during it, so the capture
      // waits until the panel holds this page and nothing uses the buffers (ScreenshotUtil::service).
      // This is the render task: the loop task takes the request in (request() is its alone).
      pendingScreenshot = false;
      ScreenshotUtil::requestCardFromAnyTask();
    }

    // Pre-render was already scheduled in renderContents() before the lock was
    // released, so the loop task could start it during the waveform wait.
  }
}

void EpubReaderActivity::pinPageProgression() {
  pageProgressionRtl_.store(section ? section->flowContext().pageProgressionRtl : false);
}

bool EpubReaderActivity::indexingPopupStillShown() const {
  return indexingPopupOnScreen_.set && indexingPopupOnScreen_.frame == renderer.framesShipped() &&
         indexingPopupOnScreen_.orientation == renderer.getHeldOrientation();
}

void EpubReaderActivity::renderSectionBuildingPass(RenderLock& lock, const RenderLayout& layout) {
  if (!section || !section->hasActiveBuild()) {
    // Build finished or was aborted between classifyRenderPass() and here — re-dispatch so the
    // correct pass (Normal, or a fresh BuildSection after a cross/fallback) runs.
    requestUpdate();
    return;
  }
  // A cold section is drawn and turned through here before renderContents() has stored the direction.
  pinPageProgression();

  // Draw the requested page if Background-C has already written it. Only for an explicit Page
  // target (other targets resolve at completion). buildDisplayedPage_ records the target we've
  // already acted on so we neither redraw it every tick nor (via the C step's nudge gate) get
  // pinged every slice.
  const int target = section->currentPage;
  const int built = static_cast<int>(section->activeBuildPageCount());
  // Or the page laid out alone, where that is the one on screen: it needs nothing of the build.
  const bool preview = previewShown();
  bool notDrawn = false;
  if (preview || (navTarget.kind == NavigationTarget::Kind::Page && target >= 0 && target < built)) {
    if (target == buildDisplayedPage_) {
      if (liveOverlayOpen())
        paintLiveOverlay(lock);  // a pass for the bars, or a page owed that the build has not redrawn
      return;                    // already handled this target (drawn, or an image page we're waiting out)
    }
    // Text-only pages render cleanly without the image decode / secondary-buffer dance that the
    // lock-light build path avoids; an image target waits for the final Normal render but is
    // still marked handled so the C step stops nudging us about it.
    // The page's TextBlock bytes come from a block on the build's lent region, opened here and
    // closed by displayBuildPage before it releases the lock. ~7 KB of the ~10.5 KB a mid-build
    // draw used to put on the heap, at the one moment the X3's minimum free heap is set: the
    // draw lands next to the parse's own state (device run 8: 7,340 B). Declared before `page`
    // so the page dies first on every path.
    BuildArena* drawArena =
        (secondaryBorrowed_ && buildScratch_ && buildScratch_->valid()) ? buildScratch_.get() : nullptr;
    BuildArena::Block drawBlock;
    if (drawArena != nullptr) drawBlock = drawArena->reserveBlock();
    auto page = loadShownPage(drawArena);
    buildDisplayedPage_ = target;
    // Image pages are drawn too, their undecoded images as "indexing" placeholders (see
    // ImageBlock::PlaceholderOnlyScope in displayBuildPage). They used to be skipped -- and the
    // target marked handled -- so a page with an ornament sat behind the popup for the whole
    // build. The normal render redraws the page with its images once the build completes.
    if (page) {
      buildingPopupShown_ = false;
      // This page is now the one on screen, so it owns the footnote state too. Without this the
      // footnote list and the menu's "has footnotes" flag kept describing whatever page was
      // displayed BEFORE the build started — the reader can open both while a build runs.
      currentPageFootnotes = std::move(page->footnotes);
      displayBuildPage(lock, std::move(page), layout, drawBlock.valid() ? &drawBlock : nullptr);
      return;  // the lock is already released, and the page freed before that
    }
    // Image page or load failure: fall through to the popup until the build completes. The
    // page (and its bytes in the block) go first, then the block.
    if (drawBlock.valid()) drawArena->release(drawBlock);
    notDrawn = true;
  }

  // Under the live bars the page they cover stays until the build reaches the text: the popup would land on them, and
  // the Layout sheet already shows the change.
  if (liveOverlayOpen()) {
    paintLiveOverlay(lock);
    return;
  }

  // Requested page not built yet (or it's an image page / non-Page target): show the indexing
  // popup once, leaving any already-displayed page underneath it.
  if (!buildingPopupShown_) {
    dropPageLinks();
    // And the page is to be drawn again should the reader turn back to it, unless it is the one that could not be.
    if (!notDrawn) buildDisplayedPage_ = -1;
    // A jump within the file leaves its HALF to the page that replaces the popup, as one into another file does
    // (buildSection's halfOnContentPage).
    if (renderer.fastRefreshNeedsHostFrame() && renderer.hasRefreshOverridePending()) {
      renderer.clearRefreshOverride();
      forceHalfRefreshAfterPopup_ = true;
    }
    // Where the loop task's slices can run through the popup's refresh, it ships async and is waited for as a page the
    // build drew is (IndexingPopupGate::buildsThroughPopup): the build used to sit out its waveform behind the lock.
    const bool buildThrough = IndexingPopupGate::buildsThroughPopup(ReaderUtils::indexingPopupPanel(renderer));
    GUI.drawPopup(renderer, tr(STR_INDEXING), /*overlayDisplayedFrame=*/true,
                  buildThrough ? PopupShip::Async : PopupShip::Blocking);
    buildingPopupShown_ = true;
    buildPageOnScreen_ = {};
    if (buildThrough) {
      // With the secondary away the popup went out single-buffered, and a deferred FAST resyncs no plane: RED is seeded
      // from the popup, as the blocking refresh's own resync left it (the X4's next build page diffs against RED).
      const bool seedRed = renderer.fastRefreshNeedsHostFrame() && !renderer.keepsPreviousFrame();
      waitForBuildRefreshUnlocked(lock);
      if (seedRed) renderer.syncRedRamFromFrameBuffer();
    }
  }
}

// TODO: Failure handling
void EpubReaderActivity::render(RenderLock&& lock) {
  if (!epub) {
    return;
  }

  takeOneBitRule();

  // A Dark Mode change since the last pass (ActivityManager::applyOutputPolarity() sets it just before this one) owes
  // the page under the live bars or the footnote sheet, and the overlay over it. A pass with no page due paints only
  // the overlay, and only when its input marked it stale, so Toggle Dark Mode with either open changed nothing on the
  // panel. The page is drawn again rather than its frame inverted: its pictures keep their polarity by being drawn
  // inverted (GfxRenderer::keepsImagePolarity()).
  const bool inverted = renderer.isOutputInverted();
  if (inverted != renderedInverted_) {
    renderedInverted_ = inverted;
    if (liveOverlayOpen()) liveOverlayPageOwed_ = true;
  }

  // So does a message still on the panel's frame (ToggleNotice): the bars or the sheet opened over it, or a toggle put
  // it up over them and a press on them brings this pass before it is taken down (owePanelFrame()). They cover only a
  // part of it, and the rest stayed until they closed.
  if (liveOverlayOpen() && ToggleNotice::onFrame()) {
    liveOverlayPageOwed_ = true;
    oweBuildPageAfterOverlay();
  }

  // Every render pass redraws the status bar, so a refresh held back for Background-B is paid by
  // this one (cleared before recoverSecondaryBufferIfNeeded, which may end B's borrow).
  statusRefreshDeferred_ = false;
  recoverSecondaryBufferIfNeeded();
  if (relayoutPending_) {
    // The memory ladder changed the book's fonts (finishLadder), or a build found the book's body size
    // (adoptBuiltBodySize): the chapter is laid out again with them.
    relayoutPending_ = false;
    layoutPreview_.reset();
    resetSectionKeepingPosition();
  }
  settlePreview();

  const int spineCount = epub->getSpineItemsCount();
  if (spineCount <= 0) {
    LOG_ERR("ERS", "EPUB has no spine items, aborting render");
    automaticPageTurnActive = false;
    return;
  }

  clampSpineIndex(spineCount);

  // The finished-book pass needs no layout/stats setup, and only arms a flag — the lock stays
  // held for the rest of this call and is released by the render task as usual.
  if (currentSpineIndex == spineCount) {
    renderFinishedBookPass(spineCount);
    return;
  }

  // Under the live bars a pass with no page to draw would draw the page on the panel again: it paints only the bars.
  if (liveOverlayOpen() && !liveOverlayPageDue()) {
    paintLiveOverlay(lock);
    return;
  }

  // Push the render-time guide-dots option before any page draws (the scheduled
  // pre-render also picks it up: it only runs after this). Unlike bionic reading
  // this is not part of the section cache key, so toggling needs no rebuild.
  TextBlock::setGuideDots(getEffectiveGuideDots());

  const RenderLayout layout = computeRenderLayout();
  lastRenderStats = {};
  lastRenderStats.orientation = static_cast<uint8_t>(renderer.getOrientation());
  lastRenderStats.marginTop = layout.marginTop;
  lastRenderStats.marginRight = layout.marginRight;
  lastRenderStats.marginBottom = layout.marginBottom;
  lastRenderStats.marginLeft = layout.marginLeft;
  lastRenderStats.viewportWidth = layout.viewportWidth;
  lastRenderStats.viewportHeight = layout.viewportHeight;
  lastRenderStats.embeddedStyle = getEffectiveEmbeddedStyle();
  lastRenderStats.imageRendering = ReaderImageMode::forLayout(getEffectiveImageRendering());
  lastRenderStats.effectiveFontId = getEffectiveReaderFontId();
  lastRenderStats.textAntiAliasing = getEffectiveTextAntiAliasing();
  lastRenderStats.freeHeapBefore = esp_get_free_heap_size();
  // Avoid heap walk in the hot render path; largest free block is sampled in index lifecycle logs.
  lastRenderStats.largestFreeBlockBefore = 0;
  showTruncatedSectionHintThisRender = false;
  layOutPreviewPage();

  // Hold off a pure pre-render while a deferred AA pass is still owed for the
  // CURRENT page. The pre-render writes the next page into frameBuffer, but the
  // deferred AA's cleanup (cleanupGrayscaleWithPreviousBuffer) ends by copying
  // frameBufferActive — the current page — back over frameBuffer. If the pre-render
  // ran first, that copy would clobber the pre-rendered next page, and the next
  // page turn (BufferDisplay) would then flush the stale current page with only a
  // fresh status bar drawn over it (observed on X3 as "every second page doesn't
  // change"). Keep pendingPreRender armed and bail; runDeferredGrayscalePass()
  // re-requests an update once the AA pass has run, at which point the pre-render
  // proceeds against the correct buffer state. Guard only the pre-render: a real
  // page turn (usePreRenderedBuffer / Normal) must still render immediately.
  //
  // On the X3 the hazard is that it keeps _refreshPending asserted for the whole multi-second
  // waveform, which blocks runDeferredGrayscalePass() (it self-gates on !isRefreshPending()) and
  // lets the pre-render slip in ahead of the AA. On the T5S3, while it deferred, the queued
  // pre-render preempted the AA of EVERY page ("Deferred AA ABORTED: planes=35ms gray=0ms").
  //
  // Keyed on the pass owed, not on the panel: one that draws AA inline owes a deferred pass too,
  // for the page a chapter build drew and for the first page after Dark Mode.
  //
  // A navigation that skipped pageTurn()'s hand-off leaves the AA and pre-render of the page it
  // left: drop them first, so the guard below cannot shelve this pass as that page's pre-render.
  dropStagedWorkIfPositionMoved("render");
  if (pendingGrayscale_.active && pendingPreRender && !usePreRenderedBuffer &&
      classifyRenderPass() == RenderPass::PreRender) {
    // Logged so the pre-render chain has no silent link left: a deferred pass that is
    // held here and then never re-kicked is otherwise indistinguishable from one that was
    // never armed. Fires at most once or twice per page.
    LOG_DBG("ERS", "PreRender deferred: AA owed");
    return;
  }

  // Classify the pass, then consume the pre-render flags.
  const RenderPass pass = classifyRenderPass();
  // First render() to get this far after a book open. Re-marking on later renders is harmless:
  // the summary is emitted at the first visible page and ignores everything after it.
  WakeTrace::mark(WakeTrace::Phase::RenderStart);
  pendingPreRender = false;
  usePreRenderedBuffer = false;
  // The pass that answers a page turn takes its pace; any other pass was not asked for by one.
  passTurnGapMs_ = std::exchange(turnGapMs_, AaSettle::kNoTurn);
  // Any other pass redraws the write framebuffer and flushes/swaps, destroying pre-rendered
  // pixels — so a completed pre-render must be discarded here even when its (spineIndex,
  // pageIndex) still matches the current page. Keeping ready=true across an intervening
  // Normal render (periodic status-bar/battery/clock update) let the next page turn take the
  // BufferDisplay path and flush the STALE current page with only a fresh status bar drawn
  // over it (observed as "page counter advances but content doesn't, every 30-40 pages" —
  // the battery-percent tick cadence). This does not cost the hit: renderContents() re-arms
  // pendingPreRender when ready is false, and the re-render runs during the same render's
  // waveform wait. The BufferDisplay/PreRender passes manage ready themselves.
  if (pass != RenderPass::PreRender && pass != RenderPass::BufferDisplay && preRenderedPage.ready) {
    preRenderedPage.ready = false;
    preRenderedPlanesStaged_ = false;
  }

  switch (pass) {
    case RenderPass::FinishedBook:
      // Handled above before layout setup; unreachable here.
      return;
    case RenderPass::PreRender:
      renderPreRenderPass(layout);
      return;
    case RenderPass::BufferDisplay:
      if (renderBufferDisplayPass(lock, layout)) {
        return;
      }
      // Fast path could not be taken (load failed / image page) — fall through to Normal.
      renderNormalPass(lock, layout);
      return;
    case RenderPass::BuildSection:
      if (!buildSection(layout)) {
        return;
      }
      // Cached already, or built within this pass, behind a page laid out alone: that one stays.
      if (previewShown() && buildDisplayedPage_ >= 0 && buildDisplayedPage_ == section->currentPage &&
          keepBuildPageOnScreen()) {
        buildDisplayedPage_ = -1;
        epub->persistImageManifest();
        return;
      }
      buildDisplayedPage_ = -1;
      // A build that ended inside this pass -- a short chapter whose kickoff slices finished it while the Indexing
      // popup painted -- still holds the secondary buffer, which the call at the top of render() ran too early to take
      // back. Without it the page drew BW (no AA) and its pictures were cached without their grey companion, which a
      // later AA pass then decoded again (X3, 2026-12-01).
      recoverSecondaryBufferIfNeeded();
      WakeTrace::mark(WakeTrace::Phase::SectionReady);
      // Flush any image dimensions this build just resolved (foreground path).
      epub->persistImageManifest();
      renderNormalPass(lock, layout);
      return;
    case RenderPass::SectionBuilding:
      renderSectionBuildingPass(lock, layout);
      return;
    case RenderPass::Normal:
      renderNormalPass(lock, layout);
      return;
  }
}

bool EpubReaderActivity::maybeRestartForFragmentedHeap(const uint32_t freeHeap, const uint32_t contigHeap) {
  // The block the realloc needs: one framebuffer (52,272 B on the X3, 48,000 B on the X4). A
  // constant 52 KB here used to sit 976 B under the X3's real size, so a heap with a block just
  // too small for the buffer could read as "not fragmented" and stay degraded.
  const uint32_t secondaryBufferBytes =
      static_cast<uint32_t>(renderer.getDisplayWidthBytes()) * static_cast<uint32_t>(renderer.getDisplayHeight());
  // Reboot-based defrag should only run when the failure clearly looks like fragmentation:
  // the buffer plus a reading session's working set is free, yet no block holds the buffer.
  // Stated relative to the buffer, not as a fixed 96 KB: the X3 sat at 96.3 KB free with a
  // 40.9 KB largest block for the rest of a session (device run 10) -- 1.8x the buffer free,
  // every refresh degraded, and the old absolute floor 2 KB out of reach.
  constexpr uint32_t RESTART_READING_MARGIN_BYTES = 32 * 1024;
  const uint32_t restartMinFreeHeap = secondaryBufferBytes + RESTART_READING_MARGIN_BYTES;

  if (fragmentationRecoveryRestartAttempted_) {
    return false;
  }
  if (freeHeap < restartMinFreeHeap || contigHeap >= secondaryBufferBytes) {
    return false;
  }

  fragmentationRecoveryRestartAttempted_ = true;
  // Asked before anything below is given up: only the reboot gives the framebuffers back. A second
  // episode since the last cold boot used to release them and run the warm pass before finding the
  // restart latched, and the reader went on drawing into the scratch with no display buffer behind
  // it. Refused here, it stays as it is: degraded, but on screen.
  if (!heapRecoveryRestartAvailable()) {
    LOG_ERR("ERS", "Heap recovery restart refused (free=%lu contig=%lu); staying in degraded mode", freeHeap,
            contigHeap);
    return false;
  }
  saveStateForRestart();
  const int page = (section ? section->currentPage : 0);
  const int pageCount = (section ? section->pageCount : 0);

  // Release both framebuffers (primary + secondary already gone) to free ~48 KB
  // more contiguous heap, then do a pre-reboot warm pass for any images that
  // couldn't be decoded with only the secondary released. Pixel writes land in a
  // small scratch buffer (discarded on reboot); we only care about the .pxc files
  // that get written to SD so the next boot can render images without a decoder.
  if (section) {
    const size_t scratchSize = static_cast<size_t>(renderer.getDisplayWidthBytes()) * renderer.getDisplayHeight();
    auto* scratch = static_cast<uint8_t*>(malloc(scratchSize));
    if (scratch && renderer.releaseFrameBuffersWithScratch(scratch, scratchSize)) {
      LOG_ERR("ERS", "Pre-reboot image warm pass: freed primary fb, scratch=%u bytes", scratchSize);
      const bool preRebootForceLoad = forceLoadLargeImages || !SETTINGS.largeImagePlaceholder;
      // Every framebuffer is released here, so this is the one pass with room for the full
      // progressive workspace: a .pxc written at a coarser scale (down to 1/8, resized) because
      // the heap was short at the time is decoded again now, not replayed as it is.
      section->warmAllImageCaches(0, 0, preRebootForceLoad, /*monochromeOutput=*/true, /*alsoWarmGrayscale=*/false,
                                  /*redecodeCoarse=*/true);
      // scratch is leaked intentionally — reboot follows immediately
    } else {
      free(scratch);
    }
  }

  LOG_ERR("ERS", "Fragmented heap recovery: free=%lu contig=%lu, restarting directly to reader (spine=%d page=%d/%d)",
          freeHeap, contigHeap, currentSpineIndex, page, pageCount);
  if (trySilentRestartToReaderForHeapRecovery()) {
    return true;
  }
  // Only a sleep that began during the warm pass gets here now (the latch was asked above).
  LOG_ERR("ERS", "Heap recovery restart refused after the framebuffers were released");
  return false;
}

void EpubReaderActivity::writeOwedPageSave() {
  // render() posts each page's save for loop(), and loop() does not run while an overlay is on top, nor before a
  // restart to the reader that comes first. X3, 2026-10-21: page 2 of 19 was drawn 11 ms before Confirm opened the
  // reader menu, a layout change there dropped the section, Go Home skipped onExit()'s save of the live position, and
  // the book reopened on page 1. Written as loop() would have written it, a mid-build turn's unknown page count
  // included (issue #75); past the last spine the finished-book record stands.
  //
  // Settled under the RenderLock: every post is made under it, every caller holds it (onExit() the exclusive one), and
  // loop() takes it to write a post, so each post is written once, never through two handles on progress.bin at once.
  if (!epub || currentSpineIndex >= epub->getSpineItemsCount() ||
      !pendingProgressSave.pending.exchange(false, std::memory_order_acquire)) {
    return;
  }
  writePostedPageSave();
}

void EpubReaderActivity::postPageSave(const PageSave& save) {
  pendingProgressSave.save = save;
  pendingProgressSave.pending.store(true, std::memory_order_release);
}

void EpubReaderActivity::writePostedPageSave() {
  const PageSave& save = pendingProgressSave.save;
  saveProgress(save.spineIndex, save.page, save.pageCount, std::nullopt, std::nullopt, save.text);
}

bool EpubReaderActivity::savePlaceInText() {
  // A chapter being laid out anew: its pages so far are of the new layout, the record on the card names one of the
  // layout given up, and a book opened on that number is pages off. EEGO A4, 2026-12-16: left at page 181 of 323 right
  // after a change from 17 to 15 pt, opened at page 181 of 256, some 40 pages on. The text is the same in both.
  if (!epub || currentSpineIndex >= epub->getSpineItemsCount()) return false;
  if (NavigationTarget::isLaidOut(section.get())) return false;
  // And a jump whose chapter is not laid out yet is on no card: the book opened again at the place before it. So it did
  // from a chapter that could not be laid out, and from an empty one.
  std::optional<NavigationTarget::PlaceToSave> place = navTarget.placeToSave(currentSpineIndex, section.get());
  if (navTarget.kind == NavigationTarget::Kind::Page && section && section->pageCount > 0 && landedPlace()) {
    place = {section->currentPage, shownPageCount(), std::nullopt, readingPlace()};  // the build has come to it
  }
  if (!place) return false;
  pendingProgressSave.pending.store(false, std::memory_order_relaxed);  // a page drawn before
  saveProgress(currentSpineIndex, place->page, place->pageCount, place->paragraph, std::nullopt, place->text);
  return true;
}

void EpubReaderActivity::saveStateForRestart() {
  // Persist the live position only when it is authoritative. During a section (re)build
  // (readerPhase_ != READING, or section already reset for one) the saved navTarget has not
  // been applied yet — a fresh Section still sits at currentPage 0 — and saving that would
  // clobber the user's real position in progress.bin, which already holds the correct value
  // (issue #75: progress reset to the chapter start after a heap-recovery reboot). Nor in a chapter that could not be
  // laid out for want of memory, which is READING, on page 0 of no pages: a restart to get that memory saved this page.
  if (NavigationTarget::isLaidOut(section.get()) && readerPhase_ == ReaderPhase::READING) {
    // A post is a page drawn before the live one, or a mid-build turn saved without its page count: never more recent,
    // so it goes. A refused restart lets the reader carry on, and loop() would write it over this save; up to the
    // reboot, the RenderLock held here keeps loop() from writing it at all.
    pendingProgressSave.pending.store(false, std::memory_order_relaxed);
    // A page laid out alone is up over a section of the layout before: the reader comes back to the new one.
    saveProgress(currentSpineIndex, section->currentPage, section->pageCount, std::nullopt, std::nullopt,
                 sectionStale() ? readingPlace() : std::nullopt);
  } else if (!savePlaceInText()) {
    // progress.bin holds the correct value only once loop() has written the save posted for the page drawn last. A
    // turn across a spine boundary taken while that page went out comes here without that: the pass that drew it
    // posts its save after the waveform, the pass for the turn starts at once with no section, and its
    // recoverSecondaryBufferIfNeeded() can restart before the loop task (same priority) has run. What was posted is a
    // page the reader drew, or a mid-build turn saved for this very case (issue #75), never a fresh Section's page 0,
    // so writing it keeps the guard above.
    writeOwedPageSave();
  }
  if (section) section->takeBackTry();  // no destructor runs before the reboot
  // The reboot skips onExit, which is where the stack is otherwise saved. Unlike the position it
  // does not depend on the build phase: every entry was recorded when its link was followed.
  saveLinkBackStack();
  bookmarkStore.save();  // a star made since the reader was last idle
  // The reboot reopens the book state.json names: a restart before the first page is up has not written it yet.
  openBookkeeping_.writeIfOwed();
  saveOwedSettings();
}

bool EpubReaderActivity::writeReaderProgressCache(const std::string& cachePath, const BookFormat format,
                                                  const int spineIndex, const int currentPage, const int pageCount,
                                                  const uint8_t percent, const std::optional<uint16_t> paragraphIndex,
                                                  const std::optional<EpubProgressRecord::Shown>& shown,
                                                  const std::optional<NavigationTarget::TextPlace>& text) {
  EpubProgressRecord record;
  record.spineIndex = spineIndex;
  record.page = currentPage;
  record.pageCount = pageCount;
  record.percent = percent;
  record.paragraph = paragraphIndex;
  record.shown = shown;
  if (text) {
    record.visibleOffset = text->offset;
    record.picture = text->picture;
  }
  uint8_t data[EpubProgressRecord::kMaxSize] = {};
  const size_t size = record.encode(data, format);
  return RecordFile::write("ERS", cachePath + "/progress.bin", data, size);
}

void EpubReaderActivity::goToSavedPlace(const EpubProgressRecord& record) {
  currentSpineIndex = record.spineIndex;
  // A Page target even when the text is known: it stands while the layout has not moved, and
  // only a rebuilt chapter needs the offset or the paragraph.
  navTarget = NavigationTarget::makeFromRecord(record);
  navTarget.asOpened = true;
  if (record.pageCount > 0) savedPercent_.note(record.spineIndex, record.percent);
  LOG_DBG("ERS", "Loaded cache: %d, %d (paragraph %d)", currentSpineIndex, record.page,
          record.paragraph ? *record.paragraph : -1);
}

// The start of a book whose place is lost is not one the reader went back to: known as our last push, the server's
// record would be overwritten with it (keptPlace). A place only waited for is not lost: come back without the record,
// the reader would be thrown forward to an old push of theirs.
void EpubReaderActivity::forgetLastPush() { LastPushFile::save(epub->getCachePath(), std::nullopt); }

bool EpubReaderActivity::maySavePlace() {
  if (savedPlaceFound_.load(std::memory_order_acquire)) return false;  // loop() is about to go there
  uint8_t data[EpubProgressRecord::kMaxSize];
  size_t size = 0;
  switch (unreadPlace_.beforeSave("ERS", epub->getCachePath() + "/progress.bin", data, sizeof(data), size)) {
    case UnreadPlace::Save::Write:
      return true;
    case UnreadPlace::Save::Lost:
      forgetLastPush();
      return true;
    case UnreadPlace::Save::PutOff:
      return false;
    case UnreadPlace::Save::GoBack:
      break;
  }
  savedPlace_ = savedPlaceIn(data, size);
  // No place, as at the open. A text's may be of the old form, which loop() moves first: the move needs that task's
  // stack.
  if (!savedPlace_ && !isTextFile(epub->format())) {
    forgetLastPush();
    return true;
  }
  savedPlaceFound_.store(true, std::memory_order_release);
  return false;
}

std::optional<EpubProgressRecord> EpubReaderActivity::savedPlaceIn(const uint8_t* const data, const size_t size) const {
  auto record = EpubProgressRecord::decode(data, size, epub->format());
  if (record && record->spineIndex >= epub->getSpineItemsCount()) record.reset();
  return record;
}

bool EpubReaderActivity::moveOldTextState(TxtStateMigration::Jump* const jump) {
  // The list of all books' bookmarks has them at their old places. A power cut after the move and before the list is
  // written: the note stands for it.
  bool isListStale = false;
  const bool isDone = TxtStateMigration::run(*epub, jump, [&] {
    GLOBAL_BOOKMARKS.noteChange(listedBook());
    isListStale = true;
  });
  if (isListStale) GLOBAL_BOOKMARKS.listOpenBook(listedBook());
  return isDone;
}

void EpubReaderActivity::moveOldTextStateLate() {
  saveStarsOfOpenBook();  // the bookmarks made since the open go along
  if (moveOldTextState(nullptr)) {
    loadBookmarks();
    uint8_t data[EpubProgressRecord::kMaxSize];
    size_t size = 0;
    if (RecordFile::read("ERS", epub->getCachePath() + "/progress.bin", data, sizeof(data), size) ==
        RecordFile::Read::Whole) {
      savedPlace_ = savedPlaceIn(data, size);
    }
  }
  if (!savedPlace_) unreadPlace_.again();
}

bool EpubReaderActivity::writeSyncedPlace() const {
  const auto place = navTarget.placeToSave(currentSpineIndex, /*building=*/nullptr);
  return place && writeReaderProgressCache(epub->getCachePath(), epub->format(), currentSpineIndex, place->page,
                                           place->pageCount, navTarget.percentToSave(*epub, currentSpineIndex, *place),
                                           place->paragraph, std::nullopt, place->text);
}

void EpubReaderActivity::saveProgress(int spineIndex, int currentPage, int pageCount,
                                      const std::optional<uint16_t> paragraphIndex,
                                      const std::optional<EpubProgressRecord::Shown>& shown,
                                      const std::optional<NavigationTarget::TextPlace>& text) {
  if (!maySavePlace()) return;
  uint8_t percent = epubProgressPercentByte(*epub, spineIndex, currentPage, pageCount, bookGoesOn_);
  if (pageCount > 0) {
    savedPercent_.note(spineIndex, percent);
  } else {
    percent = static_cast<uint8_t>(savedPercent_.withoutCount(spineIndex, percent));
  }
  if (!writeReaderProgressCache(epub->getCachePath(), epub->format(), spineIndex, currentPage, pageCount, percent,
                                paragraphIndex, shown, text)) {
    LOG_ERR("ERS", "Could not save progress!");
    return;
  }
  // Without a pageCount the percent is only near (SavedPercent), e.g. of a mid-build page turn. Don't push it into the
  // session tracker: recordSession() overwrites the stored per-book progress, so it could regress that at session end.
  if (pageCount > 0) {
    globalReadingSessionTracker().updateProgress(percent);
    // The plugin events' view of the page: byte-weighted whole-book progress at its top and its bottom (100 only on the
    // last page), read only while a plugin subscribes.
    if (plugin_events::reader::tracking()) {
      const ProgressPpb top = epub->calculateProgress(spineIndex, ProgressPpb::of(currentPage, pageCount));
      const ProgressPpb bottom = epub->calculateProgress(spineIndex, ProgressPpb::of(currentPage + 1, pageCount));
      plugin_events::reader::shown((static_cast<uint32_t>(spineIndex) << 16) | static_cast<uint16_t>(currentPage),
                                   static_cast<int>(top.basisPoints()),
                                   BookEnd::pagePercent(bottom.percentFloor(), spineIndex, epub->getSpineItemsCount(),
                                                        currentPage, pageCount, bookGoesOn_));
    }
  }
  LOG_DBG("ERS", "Progress saved: Chapter %d, Page %d (%d%%)", spineIndex, currentPage, percent);
}

void EpubReaderActivity::renderContents(RenderLock& lock, std::unique_ptr<Page> page, const int orientedMarginTop,
                                        const int orientedMarginRight, const int orientedMarginBottom,
                                        const int orientedMarginLeft) {
  const ReaderUtils::ReaderRefreshScope readerRefresh;
  // Under the live bars or a search's strip the page goes out in black and white (aaEnabledForThisRender below).
  const ReaderUtils::OnePassTextScope onePassText(onePassTextFor(*page) && !uiOverPage());
  const auto t0 = millis();
  logReaderMemSnapshot("render_start");
  // Read before the pin below overwrites it: this pass redraws the page already on the panel (a
  // clock or battery tick, an overlay closing) rather than showing a new one.
  const bool redrawOfPageOnScreen =
      section && lastRenderedSpineIndex_ == currentSpineIndex && lastRenderedPageIndex_ == section->currentPage;
  // Pin the page identity now, while it still describes what this pass is about to draw.
  if (section) {
    lastRenderedSpineIndex_ = currentSpineIndex;
    lastRenderedPageIndex_ = section->currentPage;
    lastRenderedPageCount_ = section->pageCount;
    overlayLeftOnPanel_ = false;
  }
  pinPageProgression();
  auto* fcm = renderer.getFontCacheManager();
  fcm->resetStats();

  const int viewportHeight = std::max(0, renderer.getScreenHeight() - orientedMarginTop - orientedMarginBottom);
  const int contentTop = orientedMarginTop + ReaderPageLayout::imageOnlyPageYOffset(*page, viewportHeight);

  // Building through a chapter's last pages, Background-B kept the secondary buffer for its build of the next one
  // (recoverSecondaryBufferIfNeeded). A decode now would run on the heap beside that build (LaneBeforeBuild): B gives
  // the buffer back first, and the page renders as if B had never held it. Past B's yields the images wait for it as
  // placeholders, and the image lane decodes them and redraws the page once B is done.
  bool imagesWaitForBuild = false;
  if (backgroundBorrowActive_ && section && !memoryDegradedPage(currentSpineIndex, section->currentPage) &&
      page->hasUncachedImages(forceLoadLargeImages || !SETTINGS.largeImagePlaceholder, /*monochromeOutput=*/true)) {
    switch (LaneBeforeBuild::decodeWhileBuilding(backgroundImageYields_)) {
      case LaneBeforeBuild::Decode::TakeFromBuild:
        yieldBackgroundBorrowToImages("the page render");
        break;
      case LaneBeforeBuild::Decode::AfterBuild:
        imagesWaitForBuild = true;
        LOG_INF("ERS", "Page %d: images drawn as placeholders until Background-B's build is done (%u yields spent)",
                section->currentPage, static_cast<unsigned>(backgroundImageYields_));
        break;
    }
  }

  // Not under the live bars or a search's strip: the page goes out in black and white with them in the same frame, and
  // gets its gray once they close. The gray planes hold the page's text, under them too.
  const PageGrayPass::Covers grayPass = grayPassFor(*page);
  const bool aaEnabledForThisRender =
      grayPass.any() && renderer.hasSecondaryBuffer() && !secondaryBufferDegraded_ && !uiOverPage();
  if (grayPass.any() && !aaEnabledForThisRender && !uiOverPage()) {
    LOG_DBG("ERS", "AA skipped: secondary display buffer unavailable/degraded");
  }
  lastRenderStats.textAntiAliasing = aaEnabledForThisRender && grayPass.text;

  // The BW plane always uses 1-bit Atkinson dither. 4-level Bayer values would collapse
  // to black here (DirectPixelWriter draws BW for any value < 3), which is what made the
  // earlier "always Bayer" attempt look wrong.
  const bool imageMonochrome = true;
  // With AA on, the grayscale planes replay a 4-level Bayer cache on top of that BW frame
  // to lift levels 1 and 2 back to real greys. That replay needs its own .bayer.pxc, so
  // warm both variants. If the grayscale pass is preempted or aborted (decided later, at
  // aaPreempted below), the 1-bit BW frame is what stays on the panel — the same output
  // as with AA off, never a crushed-to-black image. Black & White stops there on purpose:
  // no replay, so no .bayer.pxc either.
  // On a panel with its own gray canvas the gray variant is the pictures' 8-bit cache, which the page composes from.
  bool warmGrayscaleImageCache = aaEnabledForThisRender && grayPass.pictures;
  if constexpr (HalDisplay::kMayLendGray8Canvas) {
    if (ImageBlock::grayVariant() == ImageBlock::GrayVariant::Gray8) warmGrayscaleImageCache = picturesGoOutInGray();
  }

  // Warm any missing image pixel caches BEFORE font prewarm and BW backup chunks
  // reduce heap contig below the ~49 KB the PNG decoder needs. The decode
  // writes pixels into the framebuffer as a side effect, so we reclear before
  // the real BW render begins. Skips when no decode is needed (all images cached
  // or the page is text-only). Mirrors the effectiveForceLoad rule used by the
  // BW render below so placeholder logic is identical.
  //
  // If the secondary frame buffer is allocated (~52 KB on X3, ~48 KB on X4) and
  // the page has images that still need decoding, release it before the warm pass
  // so the PNG/JPEG decoder can use that contiguous block. The secondary buffer
  // is safe to release here because no waveform is pending: displayBuffer() has
  // not been called yet this render cycle. We reallocate after warm completes.
  // This mirrors the same technique used during section indexing (createSectionFile).
  const bool warmForceLoad = forceLoadLargeImages || !SETTINGS.largeImagePlaceholder;
  bool releasedSecondaryForWarm = false;
  // Set for the whole warm pass (decode included, not just the release/realloc bracket):
  // stepBackgroundSectionBuild()/stepCurrentSectionBuild() check this and refuse to start
  // heap-hungry work while it's true. RenderLock already excludes them structurally (both
  // bail on RenderLock::peek(), and this whole pass runs under the lock the render task took
  // before calling renderContents()) — this flag is a second, explicit guard against that
  // invariant silently breaking if a future change adds a yield point in here.
  // A page the memory ladder gave up on draws its undecoded images as low-memory boxes at once (see the BW render):
  // every decode was refused a moment ago, and a clock tick that redraws the page must not climb the ladder again.
  const bool ladderGaveUp = section && memoryDegradedPage(currentSpineIndex, section->currentPage);
  imageProcessingActive_ = !ladderGaveUp && !imagesWaitForBuild &&
                           page->hasUncachedImages(warmForceLoad, imageMonochrome, warmGrayscaleImageCache);
  // BORROW the secondary buffer as the decode scratch rather than releasing it. Both give the
  // decoders the same ~52 KB, but the borrowed block never enters the heap:
  //   - it cannot be carved up by the decode's own churn (rule 4 — this pass was the documented
  //     violation: 32 KB ring + 12 KB pool + band + ditherer cycling inside the freed hole);
  //   - returning it cannot fail, so the reallocSecondaryEvictingCaches() below — which evicts
  //     font caches and can escalate to a fragmented-heap RESTART — never runs.
  // The decoders bump-allocate inside it via image_scratch instead of malloc'ing per decode.
  //
  // Release stays as the fallback for when there is nothing to lend (already released for a C
  // build, or no secondary buffer at all), so the previous behaviour is intact on those paths.
  // See docs/memory-allocation-strategy.md §9.3.
  //
  // The decode writes the image caches alone (ScopedCacheOnlyImageWrites, as the image lane's), and the page is drawn
  // from them below: the lend keeps the page on the glass, as the prewarm's does, and the secondary comes back as that
  // frame. A decode that drew into the framebuffer too had it cleared before the block went back, and the secondary
  // came back unknown on every page with a picture to decode.
  std::optional<ScratchLend> warmLend;
  if (imageProcessingActive_ && renderer.hasSecondaryBuffer()) {
    warmLend.emplace(renderer, quietLendKeeps());
    if (!warmLend->arena()) {
      warmLend.reset();
      releasedSecondaryForWarm = renderer.releaseSecondaryBuffer();
      LOG_DBG("ERS", "Released secondary buffer for image warm pass (nothing to lend)");
    }
  }
  BuildArena* const warmScratch = warmLend ? warmLend->arena() : nullptr;
  ImageMemoryLadder::Action ladder = ImageMemoryLadder::Action::Done;
  if (imageProcessingActive_) {
    // Scoped so the arena is uninstalled before the borrow is returned below — a stale
    // image_scratch pointer into a region the display owns again would be a use-after-free.
    image_scratch::ScopedArena warmScratchScope(warmScratch);
    GfxRenderer::ScopedCacheOnlyImageWrites cacheOnly(renderer);
    ladder = warmImagesClimbingLadder(*page, orientedMarginLeft, contentTop, warmForceLoad, warmGrayscaleImageCache,
                                      warmScratch, /*drawsPage=*/true);
  }
  // Image decode (JPEG/PNG) is the deepest, most heap-hungry work in a render pass
  // and the prime suspect for the lazy multi_heap poisoning assert. Check here, right
  // after the warm/decode pass, so corruption is attributed to the decode rather than
  // to whatever frees next. Mirrors the after_createSectionFile tripwire.
  checkHeapIntegrity("after_image_warm_pass");
  if (releasedSecondaryForWarm) {
    // Safe to evict here: the font prewarm for this page runs AFTER this realloc (image
    // warm is deliberately ordered before it), so cleared glyph slots are rebuilt anyway.
    if (!reallocSecondaryEvictingCaches()) {
      LOG_ERR("ERS", "Failed to reallocate secondary buffer after image warm — display quality degraded");
      secondaryBufferDegraded_ = true;
      const uint32_t freeAfterWarm = esp_get_free_heap_size();
      // See the matching comment in compileSectionCache: do not walk the TLSF free-block
      // list here either, for the same post-decode-failure corruption risk.
      if (maybeRestartForFragmentedHeap(freeAfterWarm, 0)) {
        imageProcessingActive_ = false;
        return;  // fragmented-heap recovery reboot in progress
      }
    }
    // NOTE: do NOT syncRedRamFromFrameBuffer() here. reallocSecondaryBuffer() fills the new
    // secondary with WHITE, and syncRedRamFromFrameBuffer() copies frameBufferActive (that white
    // buffer) into RED RAM — which DESTROYS the correct baseline: RED already holds the previously
    // displayed frame (the page under this one) from its own post-display sync, and _redRamSynced
    // survives release/realloc. Reseeding from the white buffer made the next FAST differential diff
    // the new page against white, so the previous page (e.g. the cover) bled through ("next page
    // overloaded over the cover"). The displayed frame is gone from both host buffers after the
    // release, so the controller's retained RED RAM is the only correct baseline — leave it intact.
  }
  // Unlike the release path the return cannot fail: no eviction, no restart branch.
  imageProcessingActive_ = false;
  warmLend.reset();
  if (finishLadder(ladder)) {
    lock.unlock();  // renderNormalPass takes it again; the page is drawn once the chapter is laid out again
    return;
  }

  // Single push beats both older strategies wherever the panel offers it: the
  // page arrives complete in one waveform, with no intermediate B/W state and no
  // second refresh. It also has to be chosen HERE rather than at display time,
  // because it changes what happens before the page is even drawn.
  //
  // Nothing here is preemptible any more, and nothing needs to be: the planes
  // are a by-product of the page render rather than ~1 s of extra work, so
  // there is no pass for a page turn to abort. The capture rides the glyph blit: without text there is nothing to
  // capture.
  const bool singlePushAaThisRender = aaEnabledForThisRender && grayPass.text && renderer.supportsGrayFrame();

  // The image-page half refresh is owed to the page AFTER an image page. A redraw of the image page
  // itself must leave it pending: consuming it here flashed a HALF on every clock minute while an
  // image page was on screen (X3, 2026-10-08), and the page re-armed it each time since it still has
  // images. Keyed on the page last drawn, spine included, not on the status-bar tick test below: a
  // one-page chapter followed by the next chapter's page 0 has the same page number, and that turn,
  // from a full-page illustration, is the one this refresh exists for.
  bool forceHalfRefreshThisPage =
      !redrawOfPageOnScreen && pendingHalfRefreshAfterImagePage && SETTINGS.halfRefreshAfterImagePage;
  if (!redrawOfPageOnScreen) pendingHalfRefreshAfterImagePage = false;
  lastRenderStats.imagePageWithAA = false;
  lastRenderStats.forcedHalfRefresh = forceHalfRefreshThisPage;

  // Read before renderStatusBar() overwrites it: the only way left to tell a page turn from a clock or battery tick
  // that redrew the page already on the panel, including one first shown mid-build (displayBuildPage(), which pins no
  // lastRendered* identity).
  // Nor one laid out anew alone, which keeps its number while the chapter is not (layOutPreviewPage): it is as much of
  // a change on the glass as a turn, and counts towards the next clean refresh as one.
  const bool previewIsNew = std::exchange(previewIsNew_, false);
  const bool statusBarTick = section && !previewIsNew &&
                             DisplayedPage::redrawsStatusBarPage({lastStatusBarSpine_, lastStatusBarPage},
                                                                 currentSpineIndex, section->currentPage + 1);
  // Resolve this page's refresh mode (consuming any force flags) before the BW render: whether the page goes out
  // composed one-pass (composedOnePassPlanned) is decided from it. Fired after the BW render.
  HalDisplay::RefreshMode pageRefreshMode;
  // A buffer lent for a build-through is not a degraded one: the X3 diffs against its own copy of
  // the frame on screen, the X4 against the RED its borrow seeded, so it keeps the normal cadence
  // (see BG_BUILD_THROUGH_PAGES).
  if (secondaryBufferDegraded_ && !backgroundBuildThrough_) {
    // FULL_REFRESH already gives a clean baseline, same goal as forceHalfRefreshAfterPopup_;
    // consume it here too so it doesn't carry over and force an unrelated later page to HALF. A
    // forced mode the same: it is paid, and it holds the pre-render off while it stands.
    forceHalfRefreshAfterPopup_ = false;
    forceRefreshModeNextRender_ = -1;
    pageRefreshMode = HalDisplay::FULL_REFRESH;
    pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
  } else if (forceRefreshModeNextRender_ >= 0) {
    // Manual force-refresh button: apply the requested mode for this one render. A manual refresh
    // gives its own clean baseline, so consume any armed post-popup HALF too rather than letting it
    // carry over and force an unrelated later page to HALF.
    forceHalfRefreshAfterPopup_ = false;
    pageRefreshMode = static_cast<HalDisplay::RefreshMode>(forceRefreshModeNextRender_);
    pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
    forceRefreshModeNextRender_ = -1;
  } else if (forceHalfRefreshAfterPopup_) {
    // First real page after the indexing popup, shown directly here because the build finished
    // in a single slice (e.g. a one-page cover) and never went through displayBuildPage(). See
    // forceHalfRefreshAfterPopup_.
    forceHalfRefreshAfterPopup_ = false;
    pageRefreshMode = HalDisplay::HALF_REFRESH;
    pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
  } else if (forceHalfRefreshThisPage) {
    pageRefreshMode = HalDisplay::HALF_REFRESH;
    pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
  } else if (statusBarTick) {
    // Same page as the one already on the panel, spine included: this render was a status-bar
    // tick (clock minute or battery step), not a page turn.
    //
    // refreshFrequencyPages is a GHOSTING BUDGET DENOMINATED IN PAGES -- the
    // setting, its label and the counter all say pages. Letting a tick spend
    // from it drains the budget once a minute whether or not anyone is reading,
    // so on an idle reader the ghost-clearing HALF fires on a schedule set by
    // the clock rather than by page turns: ~2s of full-screen flash caused by a
    // digit changing. Device-traced on an X4 2026-09-16, counter 10 -> 9 -> 8
    // across three consecutive minutes with no page turns.
    //
    // The tick still costs a FAST refresh of the whole frame, which is not
    // free -- a no-diff FAST accumulates speckle on X3 (see the
    // lastStatusBar* field comment). What it must not do is bill that to the
    // page budget.
    pageRefreshMode = HalDisplay::FAST_REFRESH;
  } else {
    pageRefreshMode = ReaderUtils::nextRefreshCycleMode(pagesUntilFullRefresh);
  }
  // Not for a clock or battery tick on the page on screen; a refresh the reader forced there is not FAST.
  if (!statusBarTick || pageRefreshMode != HalDisplay::FAST_REFRESH) {
    pageRefreshMode = pictureRefreshMode(pageRefreshMode, *page);
  }
  // The page drawn with the bars, the footnote sheet or a search's strip over it, the first time over a picture's gray.
  if (uiOverPage() && overlayRefreshMode(pageRefreshMode) != pageRefreshMode) {
    pageRefreshMode = overlayRefreshMode(pageRefreshMode);
    pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
  }

  // The composed one-pass turns the buffer holding the frame on screen into the page's old plane
  // (displayComposedOnePass()), so it needs the display to know that buffer as the frame on the glass. The prewarm's
  // lend below keeps it so. An armed override (a book open's HALF) makes the refresh something other than FAST, which
  // the drivers show B/W without the gray, so that page is not bound for it.
  const bool composedOnePassPlanned = aaEnabledForThisRender && !singlePushAaThisRender &&
                                      pageRefreshMode == HalDisplay::FAST_REFRESH &&
                                      !renderer.hasRefreshOverridePending() && onePassComposedFor(*page);

  logReaderMemSnapshot("prewarm_begin");

  // Font prewarm: scan pass accumulates text, then prewarm, then real render
  const uint32_t heapBefore = esp_get_free_heap_size();
  const uint32_t starvedBefore = glyph_miss::starvedCount();
  const uint32_t missesBefore = glyph_miss::drawnCount();
  {
    // The prewarm puts the page's TrueType glyphs into the glyph store, and each one the store does not hold yet (the
    // store installed again, a new size or style) is a miss: a 10 KB scratch block, in SD mode a 4.2 KB page
    // cache too. Made on the heap, that stayed until the pass gave RenderLock back (X3, the first page after the store
    // was installed again: free fell from 50.3 to 38.7 KB in the prewarm and was still 39.9 KB at the BW render). The
    // built-in fonts' prewarm streams each glyph group through a ring of up to 4 KB on the heap beside the page slots
    // it fills. The image warm is over and nothing reads the secondary buffer before the page is displayed, so it is
    // lent to both, as to a decode above: a miss and a ring each take their block from it and give it back before
    // they return (glyph_miss, FontDecompressor's ringArena()). The page slots stay on the heap: the BW render and the
    // AA pass read them after the lend. Not when Background-B holds the buffer.
    //
    // The page on the glass stays there, and the framebuffer is cleared for the BW render only once the lend is over:
    // the lend then keeps that page as the framebuffer and lends the older frame, and its return seeds the secondary
    // with the page and says so. The composed one-pass takes it as the old plane, and the next FAST diffs against it.
    // Lent from a cleared framebuffer instead, the secondary came back unknown, beginOnePassMask() refused, and a page
    // bound for one-pass had to take its misses from the heap to keep the frame (Witch Reader #1067).
    std::optional<ScratchLend> prewarmLend;
    if (renderer.hasSecondaryBuffer()) prewarmLend.emplace(renderer, ScratchLend::Keeps::PageStaysOnGlass);
    const glyph_miss::Scope misses(prewarmLend ? prewarmLend->arena() : nullptr);
    prewarmPageFonts(*page, orientedMarginLeft, contentTop);
  }
  renderer.clearScreen();
  // What a miss made on the heap anyway goes back now, not with RenderLock: the BW render draws from the store, and a
  // miss there makes it again (TtfFontSet::releaseMissMemory, which keeps the starved-glyph count).
  const uint32_t missMemoryFreed = sdFontSystem.releaseTtfMissMemory();
  if (missMemoryFreed > 0) {
    LOG_DBG("ERS", "Freed %lu B of TrueType miss memory after the prewarm",
            static_cast<unsigned long>(missMemoryFreed));
  }
  const uint32_t heapAfter = esp_get_free_heap_size();
  fcm->logStats("prewarm");
  const auto tPrewarm = millis();

  LOG_DBG("ERS", "Heap: before=%lu after=%lu delta=%ld", heapBefore, heapAfter,
          (int32_t)heapAfter - (int32_t)heapBefore);
  logReaderMemSnapshot("prewarm_end");

  const bool effectiveForceLoad = forceLoadLargeImages || !SETTINGS.largeImagePlaceholder;
  pageHasPlaceholders = page->hasPlaceholderImages(effectiveForceLoad, imageMonochrome);

  // Single-push AA: the planes are captured BY the page render below, not by two
  // extra renders of their own. Idea from jetaudio's crosspoint-aurora; see
  // GfxRenderer::beginGrayCapture for how it is done here.
  //
  // The buffers are panel-native full-page planes, allocated per render and
  // freed with this scope — together ~130 KB on this panel, which is the whole
  // cost of the approach and why it is gated on supportsGrayFrame(). A board
  // that cannot use them keeps the staged path and never allocates; an
  // allocation failure falls back the same way.
  std::unique_ptr<uint8_t[]> capLsb, capMsb;
  if (singlePushAaThisRender) beginGrayCapturePlanes(renderer, capLsb, capMsb);  // OOM: the staged path runs unchanged

  logReaderMemSnapshot("before_bw_render");
  ImageBlock::takeLowMemoryPlaceholders();  // the warm pass's boxes were cleared with the screen
  {
    // The ladder found no decode fits: the images are boxes, and no decode is tried again on the heap. Or they wait
    // for Background-B's build (above).
    std::optional<ImageBlock::PlaceholderOnlyScope> boxes;
    if (ladderGaveUp || ladder == ImageMemoryLadder::Action::Emergency) {
      boxes.emplace(ImageBlock::Placeholder::LowMemory);
    } else if (imagesWaitForBuild) {
      boxes.emplace(ImageBlock::Placeholder::Loading);
    }
    page->render(renderer, getEffectiveReaderFontId(), orientedMarginLeft, contentTop, effectiveForceLoad,
                 imageMonochrome);
  }
  // An image drawn as a low-memory box: the status bar says so while the page is on screen, and its redraws skip
  // the decodes. Cleared once the page draws without one.
  if (ImageBlock::takeLowMemoryPlaceholders() > 0 && section) {
    memoryDegradedSpine_ = currentSpineIndex;
    memoryDegradedPage_ = section->currentPage;
  } else if (section && memoryDegradedPage(currentSpineIndex, section->currentPage)) {
    memoryDegradedSpine_ = memoryDegradedPage_ = -1;
  }
  lastPageDrewMisses_ = glyph_miss::drawnCount() != missesBefore;  // the next page's likely do too (PreRenderGate)
  // A TrueType glyph that found no memory to be drawn in, not even with the built-in font caches freed for it
  // (glyph_miss), left a gap: the status bar says so while the page is on screen, and the page is drawn once more as
  // soon as this pass has given its memory back. A gap in that redraw too is left until the page draws whole.
  if (section && glyph_miss::starvedCount() != starvedBefore) {
    const bool again = glyphStarvedPage(currentSpineIndex, section->currentPage);
    glyphStarvedSpine_ = currentSpineIndex;
    glyphStarvedPage_ = section->currentPage;
    if (!again) {
      LOG_ERR("ERS", "Page %d drawn with glyphs missing for lack of memory; drawing it again", section->currentPage);
      glyphStarvedRedraw_ = true;  // asked for where the pre-render would be, below
    }
  } else if (section && glyphStarvedPage(currentSpineIndex, section->currentPage)) {
    glyphStarvedSpine_ = glyphStarvedPage_ = -1;
  }
  // The BW render also touches images (placeholder/cache draws) and runs the full
  // glyph pipeline; check here too so a clean after_image_warm_pass followed by a
  // corrupt reading convicts the BW render rather than the decode.
  checkHeapIntegrity("after_bw_render");
#if DEBUG_BACKGROUND_WORK
  // This page was rendered fresh on the render task (not served from a Background-A
  // pre-render). Mark the overlay as a miss before the status bar draws it.
  backgroundAGlyph_ = '-';
#endif
  publishPageLinkTargets(*page, orientedMarginLeft, contentTop);
  renderStatusBar();
  if (showTruncatedSectionHintThisRender) {
    const int hintX = orientedMarginLeft + 4;
    const int hintY = contentTop + 4;
    const int maxWidth = std::max(0, renderer.getScreenWidth() - orientedMarginLeft - orientedMarginRight - 8);
    char reason[160];
    char advice[192] = "";  // no setting mends the book's own markup, and for a long chapter the text says it all
    switch (section ? section->cut() : Section::Cut::None) {
      case Section::Cut::PageLimit:
        snprintf(reason, sizeof(reason), tr(STR_CHAPTER_CUT_BY_LENGTH), static_cast<unsigned>(section->pageCount));
        break;
      case Section::Cut::Markup:
        snprintf(reason, sizeof(reason), "%s", tr(STR_CHAPTER_CUT_BY_ERROR));
        break;
      case Section::Cut::Memory:
      case Section::Cut::None:
        snprintf(reason, sizeof(reason), "%s", tr(STR_CHAPTER_CUT_SHORT));
        // The settings by the names their rows have, so they can be found.
        snprintf(advice, sizeof(advice), tr(STR_TURN_OFF_HINT), tr(STR_EMBEDDED_STYLE), tr(STR_IMAGES),
                 tr(STR_TEXT_AA));
        break;
    }
    const auto what = renderer.wrappedText(UI_10_FONT_ID, reason, maxWidth, 3, EpdFontFamily::BOLD);
    const auto remedy =
        advice[0] == '\0' ? std::vector<std::string>{} : renderer.wrappedText(UI_10_FONT_ID, advice, maxWidth, 2);
    const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
    // Clear a dedicated band so the hint stays readable over any page content.
    const int boxX = hintX - 2;
    const int boxY = hintY - 2;
    const int boxW = maxWidth + 4;
    const int boxH = static_cast<int>(what.size() + remedy.size()) * lineHeight + 4;
    renderer.fillRect(boxX, boxY, boxW, boxH, false);
    renderer.drawRect(boxX, boxY, boxW, boxH, true);
    int y = hintY;
    for (const auto& line : what) {
      renderer.drawText(UI_10_FONT_ID, hintX, y, line.c_str(), true, EpdFontFamily::BOLD);
      y += lineHeight;
    }
    for (const auto& line : remedy) {
      renderer.drawText(UI_10_FONT_ID, hintX, y, line.c_str(), true);
      y += lineHeight;
    }
  }
  drawBookSearchOverlay(*page, orientedMarginLeft, contentTop);
  drawLiveOverlayOverPage(*page, contentTop, /*redrawWhenBuilt=*/false);
  // Everything the capture was meant to see is drawn. The status bar is inside
  // the window on purpose and costs nothing: UI chrome is 1-bit, so it produces
  // no anti-aliased pixels for the capture to record.
  renderer.endGrayCapture();
  fcm->logStats("bw_render");
  const auto tBwRender = millis();
  // A page with pictures on a panel that keeps a deeper gray buffer of its own goes out there, now, its pictures in
  // their own grays (the T5S3). Every other page, and this one when it cannot, goes out below.
  const bool picturesAreBoxes = ladderGaveUp || ladder == ImageMemoryLadder::Action::Emergency || imagesWaitForBuild;
  const bool pageOnGrayCanvas = displayPageOnGrayCanvas(*page, orientedMarginLeft, contentTop, capLsb.get(),
                                                        capMsb.get(), picturesAreBoxes, effectiveForceLoad);
  logReaderMemSnapshot("after_bw_render");
  // Fire the refresh resolved above. With inline AA, triggerDisplayAsync() starts the waveform and returns, and the
  // grayscale planes render while it runs. Otherwise triggerDisplay(): on a panel with an async display (such as the
  // X4 and the X3; not in Dark Mode) it too returns while the waveform runs and completeDisplay() collects it;
  // elsewhere it blocks.
  //
  // Inline AA needs an async refresh that leaves the frame buffer free while it runs (usesDeferredAa()). The X4's
  // does, and the plane renders fill the waveform's window. The X3's holds the frame buffer until it completes, so
  // the X3 keeps the deferred loop-task pass.
  //
  // The inline pass runs under the render lock with no cancellation point, and it is not
  // cheap: only its LSB plane render overlaps the waveform, while the plane SPI writes, the
  // gray flush and the restore write are all additive. So drop it outright when the page is
  // already on its way out — otherwise a burst of turns pays that in full for every
  // intermediate page it immediately discards. Evaluated here, as late as possible, so a
  // gesture that begins during the (long) BW render still counts.
  //
  // X3's deferred pass needs no equivalent gate and keeps its original arming: it is only
  // ever run from the idle loop (which a pending turn makes unreachable) and pageTurn()
  // clears it, so it is already cancellable by design.
  // Inline AA only makes sense on a panel that can actually overlap: its whole
  // premise is that the LSB plane render happens *inside* a running waveform. Ask
  // the driver, not the board.
  //
  // This was `!renderer.isX3()`, i.e. "everything that is not an X3 is an X4".
  // On the T5S3 that was false twice over: LgfxEpdDriver did not then override
  // PanelDriver::supportsAsyncDisplay() and so could not overlap at all, yet the
  // board took the inline path and paid the plane / gray flush / restore writes
  // additively, with a blocking refresh underneath. A suspected contributor to the
  // ghosting seen there.
  //
  // The X3 is left out by a predicate now, not by name: usesDeferredAa() asks
  // asyncRefreshHoldsFrameBuffer(), which is true for its refresh (the
  // _refreshPending guards above).
  const bool inlineAaAvailable = !usesDeferredAa();
  const bool aaPreempted = aaEnabledForThisRender && inlineAaAvailable && aaPreemptedByNavigation();
  if (aaPreempted) {
    LOG_DBG("ERS", "Inline AA skipped: page preempted by navigation");
  }
  // One-pass where the planes are composed in the frame buffers (onePassComposedFor()). Not while the reader is
  // flipping: the gray render comes before the refresh, so it would hold the turn back.
  const bool composedOnePassThisRender = composedOnePassPlanned && !aaPreempted &&
                                         displayComposedOnePass(*page, orientedMarginLeft, contentTop, pageRefreshMode);
  const bool inlineAaThisRender = aaEnabledForThisRender && !singlePushAaThisRender && inlineAaAvailable &&
                                  !aaPreempted && !composedOnePassThisRender;
  // Anything that cannot run AA inline defers it, rather than only the X3 doing so.
  const bool deferredAaThisRender =
      aaEnabledForThisRender && !singlePushAaThisRender && !inlineAaAvailable && !composedOnePassThisRender;
  lastRenderStats.textAntiAliasing =
      grayPass.text && (inlineAaThisRender || deferredAaThisRender || composedOnePassThisRender);
  grayCanvasOnScreen_ = pageOnGrayCanvas;
  if (pageOnGrayCanvas) {
    // On the panel already: displayGray8Canvas() blocked through its refresh.
    lastRenderStats.usedGrayscale = true;
    lastRenderStats.textAntiAliasing = capLsb != nullptr;
  } else if (capLsb) {
    // Hand the captured planes to the controller, then base + greys go out as
    // one waveform. Cheap: the planes were filled by the page render that just
    // ran, so nothing is walked twice.
    renderer.copyGrayscaleLsbBuffers(capLsb.get());
    renderer.copyGrayscaleMsbBuffers(capMsb.get());
    // Base and greys as ONE waveform. Deferred, not blocking: there is no AA work left to
    // overlap -- the planes went out with the page -- but there is plenty of OTHER work, and it
    // was all sitting behind this call. The pre-render scheduling and lock.unlock() below exist
    // precisely to hand the waveform window to the loop task, and a blocking display here meant
    // the waveform was already over by the time they ran. completeDisplay() after the unlock
    // collects it, exactly as the trigger paths do.
    //
    // Measured on a T5S3, where this is the only path that advertises supportsGrayFrame():
    // 1.4-2.7 s per page turn during which stepCurrentSectionBuild() could not run at all.
    renderer.triggerGrayscaleFrame(pageRefreshMode);
    lastRenderStats.usedGrayscale = true;
    lastRenderStats.textAntiAliasing = true;
  } else if (composedOnePassThisRender) {
    lastRenderStats.usedGrayscale = true;  // in flight since displayComposedOnePass(); completeDisplay() collects it
  } else if (inlineAaThisRender) {
    renderer.triggerDisplayAsync(pageRefreshMode);
  } else {
    renderer.triggerDisplay(pageRefreshMode);
  }
  // Real content is now on screen; any indexing popup it replaced is gone. Clear the flag for the
  // abandon-to-adjacent-section path, which reaches this Normal pass without going through
  // renderSectionBuildingPass()/displayBuildPage() where buildingPopupShown_ is otherwise reset.
  buildingPopupShown_ = false;
  noteBuildThroughPage(*page, orientedMarginLeft, contentTop,
                       lastRenderStats.textAntiAliasing || inlineAaThisRender || deferredAaThisRender);
  // Capture this page's refresh mode/byte NOW, before the lock is released and the deferred-AA
  // grayscale display overwrites the renderer's last-mode (which would otherwise mislabel the
  // page summary logged afterwards).
  lastPageRefreshMode_ = renderer.getLastRefreshMode();
  lastPageDisplayModeByte_ = renderer.getLastDisplayModeByte();
  notePageRefreshSent();
  const auto tDisplay = millis();

  // Schedule a half-refresh on the next page turn after an image page to reduce ghosting. A redraw of the page on
  // screen kept the debt its earlier draw left (above); a redraw in Black & White replaces that draw's gray and drops
  // it. The placeholder test stats each image's cache, so only where the mode owes the refresh at all.
  // Must be checked BEFORE page is moved into pendingGrayscale_ below.
  // The setting, not the mode drawn: where Dark Mode draws a Display picture B/W, its light areas on the black page
  // leave more behind than the gray it would have had.
  const uint8_t imageMode = imageRenderingSetting();
  const bool drewImages = ReaderImageMode::imagePageOwesRefresh(imageMode) && page->hasImages() &&
                          !page->allImagesArePlaceholders(effectiveForceLoad, imageMonochrome);
  pendingHalfRefreshAfterImagePage =
      ReaderImageMode::refreshOwedAfterDraw(pendingHalfRefreshAfterImagePage, drewImages, imageMode);
  // A picture drawn, in a mode whose gray pass replays it (that mode implies the setting owes the refresh above).
  const bool picturesTakeGray = grayPass.pictures && drewImages;

  if (pageOnGrayCanvas) {
    pictureGrayOnGlass_ = true;  // the pictures went out in their own grays
    // As the single push below: nothing to schedule or restore, the page went out whole in one refresh.
    lastRenderStats.phases = {tPrewarm - t0, tBwRender - tPrewarm, tDisplay - tBwRender, 0, 0, 0, 0, 0, millis() - t0};
  } else if (singlePushAaThisRender) {
    // Nothing to schedule and nothing to restore: the planes were staged before
    // the page render and went out with it in one waveform. No deferred pass, so
    // no second refresh for the idle loop to run and nothing for a page turn to
    // preempt half-way.
    LOG_DBG("ERS", "Single-push AA (captured): render=%lums display=%lums", tBwRender - tPrewarm, tDisplay - tBwRender);
    lastRenderStats.usedGrayscale = true;
    lastRenderStats.textAntiAliasing = true;
    lastRenderStats.phases = {tPrewarm - t0, tBwRender - tPrewarm, tDisplay - tBwRender, 0, 0, 0, 0, 0, millis() - t0};
  } else if (inlineAaThisRender) {
    // Inline AA (X4): the BW waveform is still running from triggerDisplayAsync().
    // Render the grayscale planes now — the LSB plane lands inside the waveform
    // window, so after the wait only the LSB SPI write, the MSB plane and the
    // short gray flush remain. The AA touch-up then reads as the tail of the
    // page refresh instead of a separate later update (issue #71).
    const int aaFontId = getEffectiveReaderFontId();
    const Page* pagePtr = page.get();
    // The per-element abort buys no wall-clock here — this plane render is overlapped with the
    // BW waveform, so bailing early just idles in finishDisplayAsync() for the remainder. It is
    // still worth setting: latching planeAborted means the pass aborts even if the input signal
    // has been drained by the loop task before the predicate below is evaluated.
    bool planeAborted = false;
    // Only a reader who is flipping is waited for, and no longer than the pass can still be stopped (AaSettle).
    const uint32_t settleMs = AaSettle::waitMs(passTurnGapMs_, BG_BUILD_BORROW_QUIET_MS, inlineGrayTailMs_);
    const OverlayFullToneScope fullTone(grayPass.pictures);
    const auto gt = renderer.renderGrayscalePlanesInterleaved(
        [&](GfxRenderer::RenderMode) {
          if (!PageGrayPass::drawPlane(*pagePtr, renderer, aaFontId, orientedMarginLeft, contentTop, grayPass)) {
            planeAborted = true;
          }
        },
        // Re-checked here because the up-front gate can only see the gesture as it stands when
        // the render begins; the pass itself is ~1 s long, so most presses during a burst land
        // after that decision and would otherwise be unstoppable.
        [&] { return planeAborted || aaPreemptedByNavigation(); },
        [&] {
          const unsigned long settleStart = millis();
          while (millis() - settleStart < settleMs && !aaPreemptedByNavigation()) {
            delay(AA_SETTLE_POLL_MS);
          }
        });
    if (!gt.aborted) inlineGrayTailMs_ = static_cast<uint32_t>(gt.displayMs + gt.restoreMs);
    if (!gt.aborted && picturesTakeGray) pictureGrayOnGlass_ = true;
    LOG_DBG("ERS", "Inline AA%s: planes=%lums gray=%lums restore=%lums settle=%lums", gt.aborted ? " ABORTED" : "",
            gt.planesMs, gt.displayMs, gt.restoreMs, static_cast<unsigned long>(settleMs));
    checkHeapIntegrity("after_inline_aa");
    lastRenderStats.usedGrayscale = !gt.aborted;
    lastRenderStats.textAntiAliasing = !gt.aborted && grayPass.text;
    lastRenderStats.phases = {tPrewarm - t0, tBwRender - tPrewarm, tDisplay - tBwRender, 0, gt.planesMs, 0,
                              gt.displayMs,  gt.restoreMs,         millis() - t0};
  } else if (deferredAaThisRender && PageGrayPass::worthRunning(grayPass, picturesTakeGray && !picturesAreBoxes)) {
    // Deferred grayscale: store context before releasing the lock, so loop() can
    // run the AA pass once the waveform ends. The page is kept alive via
    // shared_ptr. Used by the X3 and by any panel that cannot overlap the plane
    // work with the waveform (see inlineAaAvailable above) -- the machinery here
    // is board-agnostic; only the choice to use it was ever board-specific.
    pendingGrayscale_.active = true;
    pendingGrayscale_.page = std::move(page);
    pendingGrayscale_.covers = grayPass;
    pendingGrayscale_.picturesGray = picturesTakeGray;
    markStagedForCurrentPage();
    pendingGrayscale_.fontId = getEffectiveReaderFontId();
    pendingGrayscale_.marginLeft = orientedMarginLeft;
    pendingGrayscale_.contentTop = contentTop;
    lastRenderStats.usedGrayscale = true;
    lastRenderStats.phases = {tPrewarm - t0, tBwRender - tPrewarm, tDisplay - tBwRender, 0, 0, 0, 0, 0, tDisplay - t0};
  }

  // Collect font stats before releasing the lock (these read renderer state).
  if (const auto* cacheManager = renderer.getFontCacheManager()) {
    if (const auto* decompressor = cacheManager->getDecompressor()) {
      const auto& stats = decompressor->getStats();
      lastRenderStats.fontCacheHits = stats.cacheHits;
      lastRenderStats.fontCacheMisses = stats.cacheMisses;
      lastRenderStats.fontDecompressMs = stats.decompressTimeMs;
      lastRenderStats.fontUniqueGroups = stats.uniqueGroupsAccessed;
      lastRenderStats.fontPageBufferBytes = stats.pageBufferBytes;
      lastRenderStats.fontPageGlyphsBytes = stats.pageGlyphsBytes;
      lastRenderStats.fontPeakTempBytes = stats.peakTempBytes;
      lastRenderStats.fontGetBitmapTimeUs = stats.getBitmapTimeUs;
      lastRenderStats.fontGetBitmapCalls = stats.getBitmapCalls;
    }
  }

  // Without a deferred AA pass owed, the page is complete here (inline AA ran above, or none was
  // wanted). Freed before the pre-render is scheduled, so it can start.
  if (!pendingGrayscale_.active) releasePageGlyphArena("the page render");

  // Schedule the pre-render BEFORE releasing the lock so the loop task can
  // execute it during the waveform wait (~2-4s on X3). frameBuffer is already
  // swapped — the loop task writes into the new (inactive) buffer while the
  // display controller scans the old one. If a page turn fires during the
  // waveform it will clear preRenderedPage.ready and the stale pre-render
  // result is discarded — no correctness issue.
  // Not during a build-through: with no second buffer the post-waveform frame sync reads this very
  // buffer, the X3's into its DTM1 and the X4's into RED, which the next FAST diffs against (see
  // BG_BUILD_THROUGH_PAGES).
  if (glyphStarvedRedraw_) {
    // The page drew with gaps (above): the next pass draws it again, once this one has given its memory back, and not
    // as a pre-render, which would find no more memory than this pass did. Its AA is not worth waiting for.
    // If a standing lend (C3 BLE remote) still holds the secondary framebuffer, reclaim it before retrying.
    if (!renderer.hasSecondaryBuffer()) renderer.reclaimSecondaryBuffer();
    glyphStarvedRedraw_ = false;
    requestUpdate();
  } else if (!preRenderedPage.ready && !backgroundBuildThrough_ && !uiOverPage() && section && !sectionStale() &&
             section->currentPage + 1 < section->pageCount) {
    // Not under the live bars (the next change lays the chapter out again) or a search's strip (the next page is drawn
    // with it, and its hits outlined), nor from a section about to be laid out anew.
    pendingPreRender = true;
    markStagedForCurrentPage();
    // Do NOT request the update while a deferred AA is owed: isUpdateSuperseded()
    // is true from the moment requestUpdate() sets its flag, and
    // aaPreemptedByNavigation() reads that as "this page is on its way out", so
    // the AA armed a few lines above would abort before rendering anything
    // useful. The post-AA hook in runDeferredGrayscalePass() re-requests it once
    // the pass has finished, which is what pendingPreRender is carried for.
    //
    // The X3 only survived this by timing: it holds _refreshPending for its
    // multi-second waveform, so the render task consumed this request and the
    // "PreRender deferred: AA owed" guard shelved it before the pass could start.
    // A panel whose refresh completes promptly (T5S3) starts the AA while the
    // flag is still set and kills it -- every page, "gray=0ms", ~90 ms of plane
    // work discarded and no anti-aliasing on screen at all.
    if (!pendingGrayscale_.active) {
      requestUpdate();
    }
  }

  // Release the render lock NOW — the waveform is running in hardware and
  // frameBuffer is already swapped. The loop task gets full CPU during the
  // waveform for input handling and pre-render scheduling.
  lock.unlock();

#ifdef ERS_TEST_WIDEN_RENDER_WINDOW_MS
  // TEST HOOK — never defined by any environment in platformio.ini. Holds the mid-render
  // unlocked window open so a transition requested during it deterministically overlaps a live
  // render pass, which is otherwise a ~1-2 s target that has to be hit by hand. Validates
  // RenderLock(ExclusiveActivityAccess): with the guard, the transition logs
  // "Transition waited Nms" and proceeds safely; swap the two ExclusiveActivityAccess call
  // sites in ActivityManager::loop() back to the plain constructor and the same gesture runs
  // the activity's destructor while this pass is still using `this`.
  // Build with: PLATFORMIO_BUILD_FLAGS=-DERS_TEST_WIDEN_RENDER_WINDOW_MS=4000 pio run
  LOG_INF("ERS", "TEST: holding the mid-render unlocked window open for %d ms", ERS_TEST_WIDEN_RENDER_WINDOW_MS);
  delay(ERS_TEST_WIDEN_RENDER_WINDOW_MS);
#endif

  // Sleep until BUSY deasserts, then do post-waveform SPI work (DTM1 resync
  // on X3, conditioning passes, flag updates). SPI ownership transfers back
  // to this task only after completeDisplay() returns.
  renderer.completeDisplay();
  // Close the wake trace only now. triggerDisplay() returns once the content is COMMITTED, not
  // once the pixels have settled — on X3 the first post-wake refresh is a mandatory full sync
  // whose three waveform passes run after it returns. Stamping at the trigger understated the
  // measured wake by ~2.1 s (trace said 858 ms while the page landed at ~2.4 s), which is
  // exactly the number this trace exists to get right.
  WakeTrace::mark(WakeTrace::Phase::PageVisible);
  openBookkeeping_.notePageShown();
  WakeTrace::logSummary();
}

void EpubReaderActivity::displayBuildPage(RenderLock& lock, std::unique_ptr<Page> ownedPage, const RenderLayout& layout,
                                          BuildArena::Block* drawBlock) {
  const Page& page = *ownedPage;  // freed below, before the lock is released: not read past that point
  previewIsNew_ = false;          // a page drawn here counts as a turn anyway (renderContents)
  cutChapterNote_.drawnWithout();
  const ReaderUtils::ReaderRefreshScope readerRefresh;
  pinPageProgression();
  grayCanvasOnScreen_ = false;
  // Draws one page from an in-progress Background-C build: a plain BW render + status bar, no
  // pre-render arming (that belongs to the steady reading state set up by
  // renderNormalPass() once the build completes). Images come from their pixel cache when they
  // have one and are drawn as "indexing" placeholders otherwise (ImageBlock::PlaceholderOnlyScope
  // below), so no decode runs on the build's heap and no secondary-buffer release is needed. The lock is released
  // before the waveform wait — exactly like renderContents() — so a C build slice can run on the loop task during the
  // refresh.
  const int viewportHeight =
      std::max(0, renderer.getScreenHeight(renderer.getHeldOrientation()) - layout.marginTop - layout.marginBottom);
  const int contentTop = layout.marginTop + ReaderPageLayout::imageOnlyPageYOffset(page, viewportHeight);
  // A page of text gets its gray while the build goes on (BuildPageGray). Where the build leaves the frame buffers
  // alone (Restore) and the panel puts a page and its gray up in one push (one-pass text, the T5S3), it goes up with
  // this push, its planes captured by the render below as a turn's page has them (renderContents()); the planes live
  // until the push is collected. Where the planes are composed in the frame buffers it goes up with this push too, its
  // gray drawn after the page (displayComposedOnePass()). Elsewhere it comes from a pass once this refresh is over
  // (askBuildPageGray()): the deferred one, or the Redraw pass where the build holds the secondary buffer (the C3s),
  // whose page goes out in black and white.
  const BuildPageGray::Pass grayPass = buildPageGrayPass();
  const bool message = !messageForPage_.empty();
  // The page as it is on the panel, with a message over it now, or to take one off: no turn for the ghosting budget.
  const bool drawnForMessage =
      message || (buildPageOnScreen_.message && buildPageOnScreen_.spine == currentSpineIndex &&
                  buildPageOnScreen_.page == section->currentPage);
  const bool grayWhileBuilding =
      BuildPageGray::whileBuilding(grayPass, getEffectiveTextAntiAliasing(), page.hasImages(), uiOverPage() || message);
  const bool grayWithPush = grayWhileBuilding && grayPass == BuildPageGray::Pass::Restore;
  std::optional<ReaderUtils::OnePassTextScope> onePassText;
  if (grayWithPush) onePassText.emplace(onePassTextFor(page));
  std::unique_ptr<uint8_t[]> capLsb, capMsb;

  // Everything that touches the build's arena -- the font-slot scope below and the caller's
  // page block -- ends inside this brace, BEFORE lock.unlock(): a build slice runs on the loop
  // task during the waveform wait, and with per-line arena allocation in the parser its lines
  // would land above a still-open block and be rewound with it. (The slot scope used to close at
  // function exit, after the unlock; harmless while the parser made no arena allocations in
  // phase (b), a corruption once it did -- memory audit 2026-09, R2 step 2b.)
  {
    auto* fcm = renderer.getFontCacheManager();
    // Draw this page's font slots from the build's own arena rather than the heap. Measured X3
    // 2026-08-11: the prewarm's six blocks (~9 KB) cost contig 36852 -> 27636 here, and releasing
    // them afterwards returned every byte and every block while contig did not move at all — the
    // bytes were never the problem, their placement was (§9.2.4). The borrowed region they come
    // from is the one the build already holds and is barely using (highWater 12864-28656 of
    // 52272), and nothing else can allocate inside it.
    //
    // Only while the buffer is actually lent; otherwise buildScratch_ is null and the scope
    // self-disables, leaving the heap path exactly as it was.
    FontCacheManager::ScopedSlotArena slotArena(*fcm, secondaryBorrowed_ ? buildScratch_.get() : nullptr);
    // And a TrueType miss draws in it too, for the lookup alone (glyph_miss): the build stored the page's glyphs as it
    // laid them out, so there are few.
    const glyph_miss::Scope misses(secondaryBorrowed_ ? buildScratch_.get() : nullptr);
    prewarmPageFonts(page, layout.marginLeft, contentTop);

    if (grayWithPush && renderer.supportsGrayFrame()) beginGrayCapturePlanes(renderer, capLsb, capMsb);
    renderer.clearScreen();
    {
      ImageBlock::PlaceholderOnlyScope placeholders;
      page.render(renderer, getEffectiveReaderFontId(), layout.marginLeft, contentTop,
                  /*forceLoadLargeImages=*/false, /*monochromeOutput=*/true);
    }
    publishPageLinkTargets(page, layout.marginLeft, contentTop);
    renderStatusBar();
    drawBookSearchOverlay(page, layout.marginLeft, contentTop);
    // A page with pictures is drawn again once the build is done, with them; a page of text would come out the same.
    drawLiveOverlayOverPage(page, contentTop, /*redrawWhenBuilt=*/page.hasImages());
    if (capLsb) renderer.endGrayCapture();
    if (message) {
      GUI.drawPopup(renderer, messageForPage_.c_str(), /*overlayDisplayedFrame=*/false, PopupShip::Caller);
      std::string().swap(messageForPage_);
    }
    buildPageOnScreen_ = {currentSpineIndex, section->currentPage, page.hasImages(), layout.marginLeft, contentTop};
    buildPageOnScreen_.start = section->activeBuildVisibleOffsetForPage(static_cast<uint16_t>(section->currentPage));
    buildPageOnScreen_.message = message;
    HalDisplay::RefreshMode refreshMode;
    if (drawnForMessage && !forceHalfRefreshAfterPopup_) {
      refreshMode = HalDisplay::FAST_REFRESH;
    } else if (forceHalfRefreshAfterPopup_) {
      // First real page after the indexing popup: establish a clean baseline (see
      // forceHalfRefreshAfterPopup_) instead of compounding onto the popup's FAST refresh.
      forceHalfRefreshAfterPopup_ = false;
      refreshMode = HalDisplay::HALF_REFRESH;
      pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
    } else {
      refreshMode = ReaderUtils::nextRefreshCycleMode(pagesUntilFullRefresh);
    }
    if (!drawnForMessage) refreshMode = pictureRefreshMode(refreshMode, page);
    // As in renderContents(): the bars or a search's strip over a picture's gray.
    if (uiOverPage() && overlayRefreshMode(refreshMode) != refreshMode) {
      refreshMode = overlayRefreshMode(refreshMode);
      pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
    }
    // The composed one-pass, under renderContents()'s conditions: the gray is drawn into the buffer that holds the
    // frame on screen, which such a build leaves alone, with the glyphs prewarmed above.
    const bool composedOnePass = grayWithPush && !capLsb && refreshMode == HalDisplay::FAST_REFRESH &&
                                 !renderer.hasRefreshOverridePending() && onePassComposedFor(page) &&
                                 !aaPreemptedByNavigation() &&
                                 displayComposedOnePass(page, layout.marginLeft, contentTop, refreshMode);
    if (capLsb) {
      renderer.copyGrayscaleLsbBuffers(capLsb.get());
      renderer.copyGrayscaleMsbBuffers(capMsb.get());
      renderer.triggerGrayscaleFrame(refreshMode);
      LOG_DBG("ERS", "Single-push AA (build page)");
    } else if (!composedOnePass) {
      renderer.triggerDisplay(refreshMode);
    }
    notePageRefreshSent();
    if (capLsb || composedOnePass) {
      buildPageOnScreen_.gray = BuildPageGray::Gray::Shown;
    } else if (grayWhileBuilding) {
      buildPageGrayDue_.store(true, std::memory_order_release);
    }
    buildPageOnScreen_.frame = renderer.framesShipped();
    // Hand the font page slots back before the build resumes. This is THE allocation that makes a
    // mid-build draw expensive, and it is expensive because of where it lands, not what it costs:
    // prewarm takes ~8.9 KB of page buffer + glyph table (pageBuf 7635 + pageGlyphs 1264 measured,
    // across the 3 style slots a page uses) out of the middle of the largest free block, while the
    // build's working set already occupies the rest of the heap. Device-measured X3 2026-08-11:
    // contig 40948 -> 23540 across this one draw, never recovering for the remainder of the parse,
    // which then ran in "continuing in degraded mode" throughout and left contig 1036 bytes short
    // of Background-B's floor afterwards.
    //
    // Normally the slots live on until the next prewarm replaces them, which is free — but here
    // "until the next prewarm" spans the rest of a multi-second build. Releasing now lets the block
    // coalesce before stepCurrentSectionBuild() resumes; nothing else allocates in between, because
    // the lock is still held.
    //
    // When the slots came from the arena instead (the normal case now — see ScopedSlotArena above)
    // this returns nothing to the heap, because they never came from it; the arena scope rewinds
    // them on the way out of this function. Kept unconditional because it is still the right thing
    // on the heap path, which is what runs whenever the buffer is not lent.
    //
    // Costs nothing: prewarmCache() frees and rebuilds a slot's buffer on every call anyway
    // (FontDecompressor.cpp, "Roll back this slot only"), so no work is thrown away that the next
    // page would not have redone. Safe here because every glyph consumer for this page has already
    // run — the scan pass, page.render() and renderStatusBar() are all above, and the page's gray
    // pass, where one comes during the build, loads and warms its glyphs itself (askBuildPageGray).
    renderer.getFontCacheManager()->clearCache();
  }  // slot scope closed
  // The page itself goes back before the build resumes, as the font slots above do: the build's slices run during the
  // waveform wait below, and a page left alive through it is heap the build had while it still sat that wait out.
  // X4, 2026-11-17, with the page kept: the lowest free heap of a resident build 2.3 KB down (37.4 -> 35.0 KB), of a
  // borrowed one 0.7 KB (the page's text is in the arena block there).
  ownedPage.reset();
  if (drawBlock != nullptr && drawBlock->valid() && buildScratch_) {
    // The page's bytes are no longer read (render and link targets are done above), and its destructor, run just
    // above, did not touch them.
    if (!buildScratch_->release(*drawBlock)) {
      LOG_ERR("ERS", "Mid-build draw block could not be released (out of order)");
    }
  }

  waitForBuildRefreshUnlocked(lock);
  // On a cache miss this mid-build page is what the user actually sees first, well before the
  // build completes and renderNormalPass() runs — so the trace has to close here or a miss
  // would report a wake latency that includes the whole rest of the build. After
  // completeDisplay() for the same reason as renderContents(): the pixels are settled here.
  WakeTrace::mark(WakeTrace::Phase::PageVisible);
  openBookkeeping_.notePageShown();
  WakeTrace::logSummary();
}

void EpubReaderActivity::waitForBuildRefreshUnlocked(RenderLock& lock) {
  // Release the lock before the (blocking) waveform wait so stepCurrentSectionBuild() can run a
  // build slice on the loop task while the panel refreshes — the same hand-off renderContents()
  // uses for Background-A.
  //
  // With the card on the panel's bus that takes one thing more: completeDisplay() holds the bus lock for the whole
  // waveform, and the build reads the chapter from the card. So the waveform is waited for without the lock, where
  // the panel needs the bus only for the finish (BuildDuringRefresh.h). The flag tells the loop task's slice that
  // this pending refresh, and no other, may be built through; set under the render lock, so no slice sees it early.
  const bool waitOffBus =
      BuildDuringRefresh::waitsOffBus(renderer.isRefreshPending(), renderer.refreshLeavesBusToCard());
  buildPageWaitOffBus_.store(waitOffBus, std::memory_order_release);
  lock.unlock();
  if (waitOffBus) renderer.waitRefreshOffBus();
  renderer.completeDisplay();
  buildPageWaitOffBus_.store(false, std::memory_order_release);
}

uint16_t EpubReaderActivity::renderPageContentOnly(const Page& page, const int orientedMarginTop,
                                                   const int orientedMarginRight, const int orientedMarginBottom,
                                                   const int orientedMarginLeft) {
  auto* fcm = renderer.getFontCacheManager();
  fcm->resetStats();

  const int viewportHeight = std::max(0, renderer.getScreenHeight() - orientedMarginTop - orientedMarginBottom);
  const int contentTop = orientedMarginTop + ReaderPageLayout::imageOnlyPageYOffset(page, viewportHeight);

  const uint32_t starvedBefore = glyph_miss::starvedCount();
  prewarmPageFonts(page, orientedMarginLeft, contentTop);

  // On a single-push panel the pre-render owes the SAME thing a fresh render
  // produces, or a pre-rendered page would look different from one rendered on
  // the spot — and page turns hit the pre-render almost every time, so that
  // difference would be the normal case rather than the exception.
  //
  // The planes have to be staged HERE and not at display time: both they and the
  // page use the framebuffer as scratch, so whichever runs last owns it, and the
  // page has to be the survivor. At display time the pre-rendered page is already
  // in that buffer and staging would destroy it.
  // Same capture the foreground render uses, so a pre-rendered page and a fresh
  // one are produced identically — see the single-push block in render().
  // Buffers live only for this function; the planes are handed to the controller
  // before it returns and the display consumes them at the page turn.
  preRenderedPlanesStaged_ = false;
  std::unique_ptr<uint8_t[]> capLsb, capMsb;
  const bool wantCapture = renderer.supportsGrayFrame() && getEffectiveTextAntiAliasing() && !imagesTakeGrayPass(page);
  if (wantCapture) beginGrayCapturePlanes(renderer, capLsb, capMsb);

  renderer.clearScreen();
  page.render(renderer, getEffectiveReaderFontId(), orientedMarginLeft, contentTop);
  renderer.endGrayCapture();
  if (capLsb) {
    renderer.copyGrayscaleLsbBuffers(capLsb.get());
    renderer.copyGrayscaleMsbBuffers(capMsb.get());
    preRenderedPlanesStaged_ = true;
  }
  // Status bar intentionally omitted — superimposed at display time with live
  // values, and so outside the capture. It carries no anti-aliasing either way:
  // UI chrome is 1-bit and produces no AA pixels at all.
  const FontDecompressor* fdc = fcm->getDecompressor();
  // A TrueType glyph that found no memory to be drawn in (glyph_miss) left a gap as well.
  return static_cast<uint16_t>((fdc ? fdc->getStats().fallbackOomGlyphs : 0) + glyph_miss::starvedCount() -
                               starvedBefore);
}

bool EpubReaderActivity::usesDeferredAa() const {
  // Inline AA hides its LSB plane render inside a running waveform, so it needs a
  // panel that can actually overlap. The X3 can, but defers anyway: its async refresh
  // holds the frame buffer, and stays pending, for the whole waveform (see the header
  // and the pre-render guards). So do the panels that keep the deferred pass they were checked with
  // (GfxRenderer::keepsDeferredGrayPass).
  return !(renderer.supportsAsyncRefresh() && !renderer.asyncRefreshHoldsFrameBuffer()) ||
         renderer.keepsDeferredGrayPass();
}

bool EpubReaderActivity::aaPreemptedByNavigation() const {
  // 0) A turn is parked on the render lock this pass holds. It has been read and released, so the
  //    three checks below see nothing, and it only runs once the pass lets go. X4 Pro, 2026-11-06:
  //    a tap as the page came up waited out the whole pass, 12 passes of 12, none aborted.
  if (pageTurnWaitingForLock_.load(std::memory_order_acquire)) {
    return true;
  }
  // 1) An update is already queued — a turn has completed and its render is waiting.
  if (isUpdateSuperseded()) {
    return true;
  }
  // 2) The sampler has seen a press the loop task has not drained yet. Covers the first
  //    ~10 ms of a gesture, before the press reaches the live-state snapshot below. Not a tap: it may
  //    do nothing, and nothing asks for a pass again that was given up.
  if (mappedInput.hasPendingKey()) {
    return true;
  }
  // 3) A navigation button is down. This is the window the queued-update signal alone
  //    misses: a page turn is only classified on RELEASE, so between press and release
  //    nothing else indicates that the page on screen is about to be replaced — which is
  //    exactly when the AA pass would start and then be unstoppable.
  //
  //    Bounded by LONG_PRESS_MS: past that threshold the Long event has already fired and
  //    been acted on (chapter skip, or whatever the button is mapped to), so continuing to
  //    hold no longer predicts a further turn. Without the bound, a chapter skip performed
  //    with the button still held would suppress the AA of the page it lands on and nothing
  //    would render it again.
  using B = MappedInputManager::Button;
  const bool navigationHeld = mappedInput.isPressed(B::PageForward) || mappedInput.isPressed(B::PageBack) ||
                              mappedInput.isPressed(B::Left) || mappedInput.isPressed(B::Right);
  return navigationHeld && mappedInput.getHeldTime() < ButtonEventManager::LONG_PRESS_MS;
}

void EpubReaderActivity::displayPreRenderedPage(const Page& page, const int orientedMarginTop,
                                                const int orientedMarginRight, const int orientedMarginBottom,
                                                const int orientedMarginLeft) {
  const ReaderUtils::ReaderRefreshScope readerRefresh;
  const int viewportHeight = std::max(0, renderer.getScreenHeight() - orientedMarginTop - orientedMarginBottom);
  const int contentTop = orientedMarginTop + ReaderPageLayout::imageOnlyPageYOffset(page, viewportHeight);

#if DEBUG_BACKGROUND_WORK
  // This page is being served from the Background-A pre-render buffer (a hit) — set the
  // overlay glyph BEFORE renderStatusBar() draws it, so the status bar reflects that
  // background rendering produced this page.
  backgroundAGlyph_ = 'x';
#endif
  // The pixels came from the pre-render, but the Page is in hand here and the links have to
  // describe what is going on screen NOW — the pre-render measured the page AFTER this one.
  publishPageLinkTargets(page, orientedMarginLeft, contentTop);
  renderStatusBar();

  grayCanvasOnScreen_ = false;
  // The image-page follow-up half-refresh can carry over if the previous page had images; honour
  // and clear it here so the pre-render path doesn't skip it.
  const bool forceHalfRefreshThisPage = pendingHalfRefreshAfterImagePage && SETTINGS.halfRefreshAfterImagePage;
  pendingHalfRefreshAfterImagePage = false;
  // Single push when the pre-render staged this page's planes: base and greys go
  // out as one waveform, exactly as a freshly rendered page does. Anything else
  // falls through to the B/W display plus the two-push AA replay below.
  const bool singlePushThisPage = preRenderedPlanesStaged_ && !secondaryBufferDegraded_;
  preRenderedPlanesStaged_ = false;
  bool composedOnePassThisPage = false;
  // Planes that were staged go out: the page they belong to was decided when they were captured.
  const ReaderUtils::OnePassTextScope onePassText(singlePushThisPage);
  // Lent for a build-through rather than lost to an OOM: the X3 diffs against its own copy of
  // the frame on screen, the X4 against the RED its borrow seeded, so the normal cadence stays
  // correct (and AA stays off below).
  if (secondaryBufferDegraded_ && !backgroundBuildThrough_) {
    renderer.displayBuffer(HalDisplay::FULL_REFRESH);
    pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
  } else if (singlePushThisPage) {
    HalDisplay::RefreshMode mode;
    if (forceHalfRefreshThisPage) {
      mode = HalDisplay::HALF_REFRESH;
      pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
    } else {
      mode = ReaderUtils::nextRefreshCycleMode(pagesUntilFullRefresh);
    }
    renderer.triggerGrayscaleFrame(pictureRefreshMode(mode, page));
    LOG_DBG("ERS", "Single-push AA (pre-rendered)");
  } else if (forceHalfRefreshThisPage) {
    renderer.displayBuffer(pictureRefreshMode(HalDisplay::HALF_REFRESH, page));
    pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
  } else {
    // The composed one-pass, as in renderContents(): the pre-render drew the page, its gray is
    // drawn here. Not in a fast-forward burst, which this path mostly serves.
    const HalDisplay::RefreshMode mode =
        pictureRefreshMode(ReaderUtils::nextRefreshCycleMode(pagesUntilFullRefresh), page);
    if (mode == HalDisplay::FAST_REFRESH && getEffectiveTextAntiAliasing() && renderer.hasSecondaryBuffer() &&
        !secondaryBufferDegraded_ && onePassComposedFor(page) && !aaPreemptedByNavigation()) {
      prewarmPageFonts(page, orientedMarginLeft, contentTop);
      composedOnePassThisPage = displayComposedOnePass(page, orientedMarginLeft, contentTop, mode);
    }
    if (!composedOnePassThisPage) {
      renderer.displayBuffer(mode);
    }
  }
  // A pre-rendered page can be the first one a book open puts on screen (Background-A having
  // won the race), so this path closes the trace too. When a single-push or composed one-pass
  // refresh is still in flight, renderBufferDisplayPass() unlocks and collects it first.
  if (!renderer.isRefreshPending()) {
    WakeTrace::mark(WakeTrace::Phase::PageVisible);
    openBookkeeping_.notePageShown();
    WakeTrace::logSummary();
  }
  // Capture before the AA replay below overwrites the renderer's last-mode (see renderContents).
  lastPageRefreshMode_ = renderer.getLastRefreshMode();
  lastPageDisplayModeByte_ = renderer.getLastDisplayModeByte();
  notePageRefreshSent();

  // The image-page bookkeeping renderContents() does, in the form it takes for a pre-rendered
  // page: the pre-render shows a page only when every image on it replayed from its cache, so
  // none is a placeholder, and the half refresh that clears an image's grey particles is armed
  // for the page after it whenever it has images at all.
  pageHasPlaceholders = false;
  if (page.hasImages() && ReaderImageMode::imagePageOwesRefresh(imageRenderingSetting())) {  // as renderContents()
    pendingHalfRefreshAfterImagePage = true;
  }

  // Same gate as renderContents(), and this is the path that matters most for it: a fast
  // forward burst is exactly what hits the pre-render cache, and the replay below costs a
  // glyph re-warm scan, two plane renders, the plane SPI writes and a gray flush — all on a
  // page the next turn is about to replace. It is inline and uncancellable on both devices,
  // so unlike renderContents() this gate applies to X3 too. The BW refresh above has already
  // completed, so checking here also catches a gesture that began during it. Skipping leaves
  // precisely the state the AA-disabled path leaves (no plane render means nothing for the
  // grayscale cleanup to undo), so no buffer or RED-RAM baseline is disturbed.
  const bool aaPreempted = aaPreemptedByNavigation();
  if (aaPreempted) {
    LOG_DBG("ERS", "AA replay skipped: page preempted by navigation");
  }
  const PageGrayPass::Covers grayPass = grayPassFor(page);
  const bool replayGray = !singlePushThisPage && !composedOnePassThisPage && !aaPreempted && grayPass.any() &&
                          renderer.hasSecondaryBuffer() && !secondaryBufferDegraded_;
  noteBuildThroughPage(page, orientedMarginLeft, contentTop,
                       singlePushThisPage || composedOnePassThisPage || replayGray);
  if (replayGray) {
    const int fontId = getEffectiveReaderFontId();
    // Re-warm the page's glyph BITMAPS before the AA replay. The pre-render pass warmed
    // them, but background work since may have dropped or re-wired the cache (B's
    // build slices reset the font accumulation to the metadata-only flash tables) —
    // and replaying against a metadata-only table dereferences a null bitmap base
    // (observed: Load access fault at glyph->dataOffset + heap corruption). When the
    // cache is still warm this is nearly free via the prewarm coverage fast-path. A pass of
    // the pictures alone draws no glyph.
    if (grayPass.text) prewarmPageFonts(page, orientedMarginLeft, contentTop);
    // No waveform to hide behind on this path (displayBuffer() above already returned), so the
    // per-element abort translates directly into saved wall-clock on both devices.
    bool planeAborted = false;
    const OverlayFullToneScope fullTone(grayPass.pictures);
    const auto gt = renderer.renderGrayscalePlanesSequential(
        [&](GfxRenderer::RenderMode) {
          if (!PageGrayPass::drawPlane(page, renderer, fontId, orientedMarginLeft, contentTop, grayPass)) {
            planeAborted = true;
          }
        },
        [&] { return planeAborted || aaPreemptedByNavigation(); });
    // A finished replay logs its timings too, as the inline pass does: without a line, a pre-rendered
    // page's gray pass was invisible in the log and read as a page that had none (X4, 2026-11-11).
    if (gt.aborted) {
      LOG_DBG("ERS", "AA replay aborted mid-pass: page preempted by navigation");
    } else {
      LOG_DBG("ERS", "AA replay%s: planes=%lums gray=%lums restore=%lums", grayPass.text ? "" : " (pictures only)",
              gt.planesMs, gt.displayMs, gt.restoreMs);
      // A pre-rendered page shows only once every picture on it replayed from its cache (above): none is a placeholder.
      if (grayPass.pictures) pictureGrayOnGlass_ = true;
    }
    // The replay re-warmed the page's glyphs; the page is complete now, and the next pre-render
    // scheduled after this call rebuilds its own. Only here: a skipped replay warmed nothing, and a
    // release that frees nothing would reset the pre-render floor (preRenderMinFreeHeap) to its
    // base although the pre-render's own arena was freed and the next one allocates a whole arena.
    if (grayPass.text) releasePageGlyphArena("the AA replay");
  }
  checkHeapIntegrity("after_bufferdisplay_aa");
}

void EpubReaderActivity::appendDebugState(std::string& out) const {
  using SerialCommandGrammar::appendField;
  // 1-based throughout, as the screen counts: spine item n of the book, page n of that item.
  char number[24];
  appendField(out, "book", epub ? epub->getPath() : std::string("none"));
  snprintf(number, sizeof(number), "%d/%d", currentSpineIndex + 1, epub ? epub->getSpineItemsCount() : 0);
  appendField(out, "spine", number);
  snprintf(number, sizeof(number), "%d/%d", section ? section->currentPage + 1 : 0, section ? section->pageCount : 0);
  appendField(out, "page", number);
  std::string profile = std::to_string(settings_.profileId);
  if (settings_.profileId != 0) profile += ":" + settings_.profileName;
  appendField(out, "profile", profile);
  if (liveBarsOpen()) {
    appendField(out, "bars", "live");
    liveBars_->appendDebugState(out);
  }
#if SERIAL_TEST_API
  if (liveNote_) liveNote_->appendDebugState(out);
#endif
#if SERIAL_TEST_API
  std::string family;
  resolveReaderFont(&family);
  appendField(out, "font", family);
  appendField(out, "font_pt", static_cast<long>(static_cast<uint8_t>(settings_.value(Field::FontSize))));
  if (!epub || !section) return;
  // What the status bar shows, whichever parts of it the settings turn on: the chapter title, the
  // page within the whole TOC chapter (which can span several spine items, so it can differ from
  // page=), and the book percentage.
  appendField(out, "chapter", chapterTitle());
  const ChapterPageSpan::Display chapter = chapterPageDisplay();
  snprintf(number, sizeof(number), "%d/%d%s", chapter.page, chapter.total, chapter.approximate ? "~" : "");
  appendField(out, "chapter_page", number);
  snprintf(number, sizeof(number), "%d", statusBarBookPercent());
  appendField(out, "percent", number);
  const FlowContext flow = section->flowContext();
  appendField(out, "flow", flow.vertical ? "vertical-rl" : "horizontal");
  appendField(out, "progression", flow.pageProgressionRtl ? "rtl" : "ltr");
  appendField(out, "input_progression", pageProgressionRtl_.load() ? "rtl" : "ltr");
#endif
}

bool EpubReaderActivity::hasPendingScreenWork(const bool withPictures) {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return true;  // a render pass or a build slice has it: busy by definition
  // The page asked for not on the panel yet, a page turn handed to the render task, the page's gray still to come. A
  // chapter build whose page is complete is background work (PageComplete).
  PageComplete::Reader reader;
  reader.sectionLoaded = section != nullptr;
  reader.buildLive = section && section->hasActiveBuild();
  reader.reading = readerPhase_ == ReaderPhase::READING;
  reader.turnHandedToRender = usePreRenderedBuffer;
  reader.grayPassOwed = pendingGrayscale_.active;
  if (reader.buildLive) {
    const BuildPageOnScreen& shown = buildPageOnScreen_;
    reader.buildPage.shown = shown.spine == currentSpineIndex && shown.page == section->currentPage;
    reader.buildPage.hasImages = shown.hasImages && withPictures;
    // As keepBuildPageOnScreen() decides at the build's end; under the bars, a search's strip or a message the page
    // stays B/W.
    reader.buildPage.grayOwed = getEffectiveTextAntiAliasing() && !uiOverPage() && !shown.message && !shown.hasImages &&
                                BuildPageGray::owedAtBuildEnd(shown.gray);
  }
  return PageComplete::screenWorkPending(reader);
}

#if SERIAL_TEST_API
bool EpubReaderActivity::hasPendingBackgroundWork() {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return true;  // a render pass or a build slice has it: busy by definition
  if (pendingPreRender || usePreRenderedBuffer || pendingGrayscale_.active || imageProcessingActive_) return true;
  if (section && section->hasActiveBuild()) return true;
  if (backgroundBuildState_ == BackgroundBuildState::Building) return true;
  if (layoutPreview_ && layoutPreview_->state == LayoutPreview::Place::Looking) return true;
  if (sectionStale() && relayoutMayStart()) return true;  // the chapter is about to be laid out anew
  if (settingsSaveOwed_) return true;
  // The look-ahead and the glyph store's room wait while the live bars are open (lookAheadMayRun).
  if (!epub || !section || readerPhase_ != ReaderPhase::READING || backgroundWorkSuspended_ || liveOverlayOpen())
    return false;
  if (bookmarkStore.isSaveDue()) return true;
  if (sdFontSystem.ttfNeedsIdleRoom()) return true;  // a glyph-store step is due in idle time (room, or use counts)
  // Work that has not started yet but will on its own. Background-B waits out its quiet period
  // after a page appears (and rechecks its gates once a second) before it borrows the buffer; past
  // that, a WaitHeap the heap keeps refusing is starved, not pending.
  const unsigned long sinceActivity = millis() - std::max(lastPageTurnTime, lastPageOnScreenMs_);
  if (backgroundBuildState_ == BackgroundBuildState::WaitHeap &&
      (!backgroundBuildStarved_ || sinceActivity < BG_BUILD_BORROW_QUIET_MS + 1100UL)) {
    return true;
  }
  if (secondTryDue() && !backgroundBuildStarved_) return true;
  // The image lane looks at the pages around the reader once after each move and marks the window
  // clean when nothing is left to decode; until then it has its scan (and maybe a decode) to do.
  // The same preconditions as stepImageWarmLocked(), without which it never runs.
  const bool imageLaneCanRun =
      section->pageCount > 0 &&
      (backgroundBorrowActive_
           ? LaneBeforeBuild::decodeWhileBuilding(backgroundImageYields_) == LaneBeforeBuild::Decode::TakeFromBuild
           : !secondaryBorrowed_ && renderer.hasSecondaryBuffer());
  return imageLaneCanRun && (imageWarmCleanSpine_ != currentSpineIndex || imageWarmCleanPage_ != section->currentPage ||
                             imageWarmCleanDuringBuild_);
}

const char* EpubReaderActivity::sendPageOnScreen() {
  if (!epub || !section) return "no page";
  // A section still being built, or a page turn on its way to the panel: what is on screen is about to change.
  if (readerPhase_ != ReaderPhase::READING || section->hasActiveBuild() || usePreRenderedBuffer) return "busy";
  if (section->currentPage < 0 || section->currentPage >= section->pageCount) return "no page";
  // The reader keeps no page in memory between draws: loaded as a redraw of the page on screen loads it
  // (restoreCurrentPageToBufferIfPreRendered), for the length of the dump.
  const std::unique_ptr<Page> page = loadShownPage();
  if (!page) return "no page";
  // Where renderPageContentOnly() draws it and publishPageLinkTargets() boxes its words.
  const RenderLayout layout = computeRenderLayout();
  const int contentTop = layout.marginTop + ReaderPageLayout::imageOnlyPageYOffset(*page, layout.viewportHeight);
  const int screenW = renderer.getScreenWidth(renderer.getHeldOrientation());
  const turnedframe::Offsets origin =
      page->isVertical()
          ? turnedframe::contentOffsets(screenW, layout.marginLeft, contentTop, page->verticalBlockExtent)
          : turnedframe::Offsets{layout.marginLeft, contentTop};
  SerialTestApi::PageOnScreen onScreen;
  onScreen.page = page.get();
  onScreen.fontId = getEffectiveReaderFontId();
  onScreen.originX = origin.x;
  onScreen.originY = origin.y;
  onScreen.spine = currentSpineIndex + 1;
  onScreen.spineCount = epub->getSpineItemsCount();
  onScreen.pageNumber = section->currentPage + 1;
  onScreen.pageCount = section->pageCount;
  onScreen.verticalFlow = section->flowContext().vertical;
  return SerialTestApi::sendPage(onScreen) ? nullptr : "no memory";
}
#endif  // SERIAL_TEST_API

bool EpubReaderActivity::canDrawMessage() const {
  return section && section->hasActiveBuild() && !uiOverPage() && buildPageOnScreen_.spine == currentSpineIndex &&
         buildPageOnScreen_.page == section->currentPage;
}

bool EpubReaderActivity::drawMessageInNextFrame(const char* text) {
  if (!canDrawMessage()) return false;
  messageForPage_ = text;
  owePanelFrame();
  requestUpdate();
  return true;
}

void EpubReaderActivity::owePanelFrame() {
  // Not oweBuildPageAfterOverlay(): the caller asks for the pass, which the build's next slice need not do again, and
  // where the page is still to come its Indexing popup stays as it is.
  buildDisplayedPage_ = -1;
  // A pass under the bars or the sheet draws the page only where one is owed.
  if (liveOverlayOpen()) liveOverlayPageOwed_ = true;
}

bool EpubReaderActivity::redrawVisibleFrame() {
  // The display's own copy, where it knows the frame on the panel: no page to lay out and no picture to decode. It
  // overwrote a pre-render staged in the write buffer, which is given up: left ready, the next forward turn showed the
  // page already on the panel. The forward turn then draws its page afresh.
  if (renderer.restoreDisplayedFrame()) {
    if (preRenderedPage.ready || usePreRenderedBuffer) LOG_DBG("ERS", "Displayed frame restored over the pre-render");
    preRenderedPage.ready = false;
    preRenderedPlanesStaged_ = false;
    pendingPreRender = false;
    usePreRenderedBuffer = false;
    return true;
  }
  // Where the display does not know it (the secondary lent to a build or the radio), the write buffer still holds the
  // page on the panel, as every borrow syncs before it lends, unless the next page was pre-rendered there: then the
  // page is drawn again. Not otherwise: during a build of the current section the panel shows the build's page or the
  // Indexing popup, which a page drawn from the section is not, so the caller hears that the frame is not known.
  return restoreCurrentPageToBufferIfPreRendered();
}

bool EpubReaderActivity::restoreCurrentPageToBufferIfPreRendered() {
  if (!preRenderedPage.ready || !section || !epub) {
    return false;
  }

  int orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft;
  renderer.getOrientedViewableTRBL(&orientedMarginTop, &orientedMarginRight, &orientedMarginBottom,
                                   &orientedMarginLeft);
  ReaderUtils::addReaderMargins(orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft,
                                UITheme::getStatusBarTopHeight(automaticPageTurnActive),
                                UITheme::getStatusBarBottomHeight(automaticPageTurnActive),
                                getEffectiveMarginHorizontal());

  auto p = loadShownPage();
  if (!p) {
    return false;
  }
  renderPageContentOnly(*p, orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft);
  // The page on the panel has its status bar; without it a screenshot, the sleep overlay and the
  // light drawer all showed the page bare.
  renderStatusBar();
  preRenderedPage.ready = false;
  preRenderedPlanesStaged_ = false;
  pendingPreRender = false;
  usePreRenderedBuffer = false;
  return true;
}

ScreenshotInfo EpubReaderActivity::screenshotInfo() const {
  ScreenshotInfo info;
  if (!epub) return info;
  info.title = epub->getTitle();
  // The spine item, as upstream names it: a book's chapters and its spine items differ only where the TOC is coarser.
  info.chapter = currentSpineIndex + 1;
  if (section) {
    info.page = section->currentPage + 1;
    // The percent the status bar shows, so the name agrees with the capture.
    info.percent = static_cast<uint8_t>(statusBarBookPercent());
  }
  return info;
}

ProgressPpb EpubReaderActivity::statusBarBookProgress() const {
  // While the chapter is laid out its pageCount is the pages so far, so the count is an estimate then ("page X of ~Y").
  // With no page yet it is 0, and the book's progress is where the chapter starts.
  return BookEnd::atPageEnd(*epub, currentSpineIndex, section->currentPage, shownPageCount(),
                            section->endsBeforeItsText());
}

int EpubReaderActivity::shownTocIndex() const {
  if (!section) return epub->getTocIndexForSpineIndex(currentSpineIndex);
  // The page's number is the old layout's until the build has come to its text (shownPageCount).
  if (section->hasActiveBuild() && layoutPreview_ && layoutPreview_->awaitsPage() && layoutPreview_->tocIndex >= 0) {
    return layoutPreview_->tocIndex;
  }
  return section->getTocIndexForPage(section->currentPage);
}

std::optional<int> EpubReaderActivity::chapterAtReader() const {
  // Laid out again for another size: noted from the page the reader is at, in the layout before (aimAtPreviewedPlace).
  if (atPreviewedPlace() && layoutPreview_->awaitsPage() && layoutPreview_->tocIndex >= 0) {
    return layoutPreview_->tocIndex;
  }
  return ChapterJump::entryAt(*epub, currentSpineIndex, section.get(), navTarget);
}

void EpubReaderActivity::jumpToChapter(const ChapterJump& jump) {
  placeWasAskedFor();
  navTarget = jump.target;
  if (!jump.staysInSection) {
    currentSpineIndex = jump.spine;
    section.reset();
    return;
  }
  // Without a page the build goes on to it (stepCurrentSectionBuild): begun again, it had to lay out the file up to
  // there a second time.
  if (!jump.page) return;
  section->currentPage = *jump.page;
  anchorNavTargetToCurrentPage();
  if (section->hasActiveBuild()) postPlaceDuringBuild();
  forceLoadLargeImages = false;
  pageHasPlaceholders = false;
}

std::string EpubReaderActivity::chapterTitle() const {
  const int tocIndex = shownTocIndex();
  if (tocIndex == -1) return tr(STR_UNNAMED);
  return epub->getTocItem(tocIndex).title;
}

void EpubReaderActivity::renderStatusBar() const {
  const int currentPage = section->currentPage + 1;
  const ProgressPpb bookProgress = statusBarBookProgress();
  // The page counter and the chapter progress bar count the whole TOC chapter, which can span
  // several spine items (#325). The book percentage above stays per spine.
  const ChapterPageSpan::Display chapter = chapterPageDisplay();
  lastStatusBarChapterTotal_ = chapter.total;
  lastStatusBarChapterApprox_ = chapter.approximate;

  std::string title;

  if (automaticPageTurnActive) {
    title = tr(STR_AUTO_TURN_ENABLED) + std::to_string(pageTurnDuration / 1000) + tr(STR_SECONDS_SUFFIX);
  } else if (SETTINGS.statusBarTitle == CrossPointSettings::STATUS_BAR_TITLE::CHAPTER_TITLE) {
    title = chapterTitle();
  } else if (SETTINGS.statusBarTitle == CrossPointSettings::STATUS_BAR_TITLE::BOOK_TITLE) {
    title = epub->getTitle();
  }

  const bool isStarred = pageStarred();
  const std::string printedPageLabel = section && SETTINGS.statusBarPrintedPage
                                           ? printedPageLabelFor(static_cast<uint16_t>(section->currentPage))
                                           : std::string();
#if CROSSPOINT_KOREADER_AUTOSYNC
  const SyncIndicator syncIndicator = autoSyncIndicator;
#else
  const SyncIndicator syncIndicator = SyncIndicator::None;
#endif
  GUI.drawStatusBar(renderer, bookProgress, chapter.page, chapter.total, title, 0, isStarred, printedPageLabel,
                    /*fillMargin=*/true, /*pageCountApproximate=*/chapter.approximate, syncIndicator,
                    /*lowMemory=*/memoryDegradedPage(currentSpineIndex, section->currentPage) ||
                        glyphStarvedPage(currentSpineIndex, section->currentPage),
                    /*fillFromRight=*/pageProgressionRtl_.load(), timeLeft(bookProgress, chapter).c_str());

#if DEBUG_BACKGROUND_WORK
  renderBackgroundDebugOverlay();
#endif

  lastStatusBarPage = currentPage;
  lastStatusBarSpine_ = currentSpineIndex;
  lastStatusBarSyncIndicator_ = syncIndicator;
  lastStatusBarBattery = SETTINGS.statusBarBattery ? static_cast<int>(powerManager.getBatteryPercentage()) : -1;
  if (SETTINGS.useClock && SETTINGS.statusBarClock && HalClock::isSynced()) {
    const time_t now = HalClock::now();
    lastStatusBarClockMinute = now > 0 ? static_cast<int>(now / 60) : -1;
  } else {
    lastStatusBarClockMinute = -1;
  }
}

bool EpubReaderActivity::showsTimeLeft() {
  return SETTINGS.statusBarTimeLeft == CrossPointSettings::STATUS_BAR_TIME_LEFT::CHAPTER_TIME_LEFT ||
         SETTINGS.statusBarTimeLeft == CrossPointSettings::STATUS_BAR_TIME_LEFT::BOOK_TIME_LEFT;
}

void EpubReaderActivity::askReadingPace() {
  if (paceAsked_ || !showsTimeLeft()) return;
  paceAsked_ = true;
  ReadingStatsStore::BookQuery query;
  const std::string docId = KOReaderDocumentId::calculateFromFilename(epub->getPath());
  if (READING_STATS.queryBook(docId, query) != ReadingStatsStore::ReadResult::Ok || !query.found) return;
  // The book's own pace alone: another book's seconds per percent say nothing of one of another length.
  const auto own = ReadingStatsStore::ownSecondsPerPercent(query.book.totalSeconds, query.book.progress);
  if (!own.known()) return;
  RenderLock lock(*this);
  pace_.startFrom(own.seconds, static_cast<uint64_t>(epub->getBookSize()) * own.percents / 100);
}

uint32_t EpubReaderActivity::textBytesPerPage() const {
  if (!section) return 0;
  const int pages = shownPageCount();
  if (pages <= 0 || currentSpineIndex >= epub->getSpineItemsCount()) return 0;
  const size_t start = currentSpineIndex > 0 ? epub->getCumulativeSpineItemSize(currentSpineIndex - 1) : 0;
  return static_cast<uint32_t>((epub->getCumulativeSpineItemSize(currentSpineIndex) - start) / pages);
}

void EpubReaderActivity::timePageLeft(const bool isForwardTurn, const uint32_t pageBytes) {
  // Only a page the turn before this one showed has been on screen since then. One gone back to is read again, and was
  // counted the first time.
  if (pageTimed_ && isForwardTurn) {
    pace_.pageRead(turnGapMs_, pageBytes, ReadingSessionTracker::limits().idleTimeThresholdSeconds * 1000);
  }
  pageTimed_ = true;
}

std::string EpubReaderActivity::timeLeft(const ProgressPpb bookProgress,
                                         const ChapterPageSpan::Display& chapter) const {
  if (!showsTimeLeft()) return {};
  const uint32_t pageBytes = textBytesPerPage();
  uint64_t bytes = 0;
  if (SETTINGS.statusBarTimeLeft == CrossPointSettings::STATUS_BAR_TIME_LEFT::CHAPTER_TIME_LEFT) {
    // The page on screen is still to be read, in both.
    const uint64_t pagesLeft = std::max(1, chapter.total - chapter.page + 1);
    const uint64_t chapterBytes = chapterSpan_.chapterBytes();
    bytes = chapterBytes > 0 && chapter.total > 0 ? pagesLeft * chapterBytes / chapter.total : pagesLeft * pageBytes;
  } else {
    const auto bookBytes = static_cast<uint32_t>(epub->getBookSize());
    bytes = static_cast<uint64_t>(bookBytes - bookProgress.partOf(bookBytes)) + pageBytes;
  }
  const uint32_t seconds = pace_.secondsFor(bytes);
  return seconds > 0 ? BookProgressPresentation::formatTimeLeft(seconds) : std::string();
}

std::string EpubReaderActivity::printedPageLabelFor(const uint16_t page) const {
  if (const auto label = section->getPrintedPageLabelForPage(page)) {
    // Exact-match label (already parenthesised, may be "7/8" when multiple anchors collapse).
    return *label;
  }
  if (const auto nearest = section->getNearestPrintedPageLabelAtOrBefore(page)) {
    // No pagebreak on this device page: the last printed-page label passed within this section
    // still tells the reader which printed page they're on.
    return std::string("(") + *nearest + ")";
  }
  return {};
}

EpubProgressRecord::Shown EpubReaderActivity::shownProgress() const {
  const ChapterPageSpan::Display chapter = chapterPageDisplay();
  EpubProgressRecord::Shown shown;
  shown.chapterPage = static_cast<uint16_t>(std::clamp(chapter.page, 0, 0xFFFF));
  shown.chapterTotal = static_cast<uint16_t>(std::clamp(chapter.total, 0, 0xFFFF));
  shown.printedPage = printedPageLabelFor(static_cast<uint16_t>(section->currentPage));
  return shown;
}

ChapterPageSpan::Display EpubReaderActivity::chapterPageDisplay() const {
  if (chapterSpanSpine_ != currentSpineIndex) {
    refreshChapterSpan();
  }
  ChapterPageSpan::Display chapter = chapterSpan_.apply(section->currentPage + 1, shownPageCount());
  chapter.approximate = chapter.approximate || section->hasActiveBuild() || sectionStale();
  return chapter;
}

int EpubReaderActivity::shownPageCount() const {
  // The page's number is the old layout's until the new one has come to its text, and so is the count beside it.
  if (layoutPreview_ && layoutPreview_->awaitsPage() && navTarget.cachedPageCount > 0) return navTarget.cachedPageCount;
  return section->hasActiveBuild() ? section->estimatedTotalPages() : section->pageCount;
}

void EpubReaderActivity::refreshChapterSpan() const {
  chapterSpanSpine_ = currentSpineIndex;
  chapterSpan_ = {};
  const int toc = epub->getTocIndexForSpineIndex(currentSpineIndex);
  if (toc != chapterBounds_.toc) {
    chapterBounds_ = ChapterBounds::of(*epub, toc, currentSpineIndex);
  }
  const int first = chapterBounds_.first;
  const int last = chapterBounds_.last;
  if (first >= last || currentSpineIndex < first || currentSpineIndex > last) return;

  // Nothing per spine is held here (books with 1700+ spine items exist): the siblings' page counts
  // come from the book's SpinePageIndex on SD in one open and one sequential read, and their byte
  // sizes from four lookups in the cumulative spine table, whatever the chapter's length.
  const SpinePageIndex::Totals indexed = Section::indexedPageTotals(
      epub->getCachePath(), makeSectionBuildParams(), epub->getSpineItemsCount(), first, last, currentSpineIndex);
  const size_t chapterStart = first > 0 ? epub->getCumulativeSpineItemSize(first - 1) : 0;
  const size_t currentStart = currentSpineIndex > 0 ? epub->getCumulativeSpineItemSize(currentSpineIndex - 1) : 0;
  const size_t currentEnd = epub->getCumulativeSpineItemSize(currentSpineIndex);
  const size_t chapterEnd = epub->getCumulativeSpineItemSize(last);
  const auto bytesBefore = static_cast<uint32_t>(currentStart - chapterStart);
  const auto bytesAfter = static_cast<uint32_t>(chapterEnd - currentEnd);

  ChapterPageSpan span;
  span.pagesBefore = indexed.pagesBefore;
  span.pagesAfter = indexed.pagesAfter;
  span.knownBytes = indexed.bytesBefore + indexed.bytesAfter;
  span.currentBytes = static_cast<uint32_t>(currentEnd - currentStart);
  span.unknownBefore = static_cast<uint16_t>(currentSpineIndex - first - indexed.filesBefore);
  span.unknownAfter = static_cast<uint16_t>(last - currentSpineIndex - indexed.filesAfter);
  span.unknownBytesBefore = bytesBefore - std::min(bytesBefore, indexed.bytesBefore);
  span.unknownBytesAfter = bytesAfter - std::min(bytesAfter, indexed.bytesAfter);
  chapterSpan_ = span;
  LOG_DBG("ERS", "Chapter span: toc=%d spines %d-%d, recorded %u+%u pages, %u+%u files estimated", toc, first, last,
          static_cast<unsigned>(span.pagesBefore), static_cast<unsigned>(span.pagesAfter),
          static_cast<unsigned>(span.unknownBefore), static_cast<unsigned>(span.unknownAfter));
}

void EpubReaderActivity::renderBackgroundDebugOverlay() const {
#if DEBUG_BACKGROUND_WORK && DEBUG_BACKGROUND_OVERLAY
  // Background A state is latched per displayed page into backgroundAGlyph_ (see the
  // field comment), set just before renderStatusBar() draws it. The live scheduling
  // flags are cleared at the top of render() before this draws, so they always read
  // idle; latching at display time gives a glyph that is correct and visible:
  //   'x' hit  — this page was served from the Background-A pre-render buffer
  //   '-' miss — this page was rendered fresh (first page, heap-gated, or no pre-render)
  const char aGlyph = backgroundAGlyph_;

  // B is sampled from its state machine rather than the live percent alone: the overlay
  // only draws when a page renders, and B works precisely while the reader is idle — a
  // build usually finishes between two page turns, so a percent-only chip was almost
  // never visible (percent resets to -1 on completion). States:
  //   Bp      — probing whether the next section is already cached
  //   Bw      — waiting for the heap gates
  //   B<nn>%  — build in flight (percent of the chapter consumed)
  //   B+      — build complete, Section held for adoption on the next chapter cross
  //   B.      — settled with nothing held (already cached, refused, or failed)
  // Render task holds the render lock here and B mutates only under it, so the reads
  // are consistent.
  char bBuf[8];
  switch (backgroundBuildState_) {
    case BackgroundBuildState::Probe:
      snprintf(bBuf, sizeof(bBuf), "p");
      break;
    case BackgroundBuildState::WaitHeap:
      snprintf(bBuf, sizeof(bBuf), "w");
      break;
    case BackgroundBuildState::Building:
      snprintf(bBuf, sizeof(bBuf), "%d%%", backgroundBuildPercent_ >= 0 ? backgroundBuildPercent_ : 0);
      break;
    case BackgroundBuildState::Settled:
      snprintf(bBuf, sizeof(bBuf), "%s", backgroundSection_ ? "+" : ".");
      break;
  }

  // Build a compact "A<x|-> B<state>" string and draw it at the top-left of the content
  // area, over whatever the status bar drew. Intentionally crude — a diagnostic aid.
  char buf[24];
  snprintf(buf, sizeof(buf), "A%c B%s", aGlyph, bBuf);
  // Draw near the top-left corner; UI_10_FONT_ID is the small status font used elsewhere.
  renderer.drawText(UI_10_FONT_ID, 4, 2, buf, true, EpdFontFamily::BOLD);
#endif
}

// main.cpp polls skipLoopDelay() and preventAutoSleep() on the loop task, outside
// activityManager.loop() and with no render lock held. `section` belongs to whichever task holds
// the lock, and the render task replaces it: renderNormalPass's page-load recovery resets it, and
// buildSection assigns it. An unlocked `section->hasActiveBuild()` could therefore read a Section
// the render task had just freed. Diagnosis by Sung-jin Brian Hong in crosspoint-reader PR #3652,
// which fixed it there by reading the hint under a try-lock in main.cpp.
//
// Try, never block: a blocking lock would stall the loop, and with it input, behind a whole
// render pass. While a pass holds the lock the hints keep their last locked reading, because
// neither fixed answer is safe:
//  - preventAutoSleep() true counts every render pass as user activity, and the status-bar clock
//    renders once a minute, so the sleep timeout would never run out.
//  - skipLoopDelay() true would busy-yield through every render, build or no build. False would
//    sleep 10 ms per tick through renders during a build. That is upstream's scheduling change in
//    the same PR, and it needs its own device measurement here.
// The last reading is what the unlocked read used to return, minus the freed-Section case. It is
// stale for at most one locked stretch of a pass (renderContents drops the lock before its
// waveform wait), and staleness costs no build progress: the slices need this same lock, so none
// could run in that stretch anyway. The one long stretch is a Blocking (fallback) build, which runs
// whole inside a single pass while the hints still say "no current-section build". So that build
// no longer holds off auto-sleep, which matters only if it outlasts the sleep timeout (1 minute at
// the lowest setting). And the loop no longer busy-yields against it, unless Background-B was
// building when the pass began.
void EpubReaderActivity::refreshLoopHints() {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) {
    return;
  }
  loopHintCurrentBuild_ = section && section->hasActiveBuild();
  loopHintAskedPageDrawn_ =
      loopHintCurrentBuild_ && buildDisplayedPage_ >= 0 && buildDisplayedPage_ == section->currentPage;
  loopHintBackgroundBuild_ = backgroundBuildState_ == BackgroundBuildState::Building;
}

bool EpubReaderActivity::preventAutoSleep() {
  refreshLoopHints();
  return loopHintCurrentBuild_;
}

bool EpubReaderActivity::skipLoopDelay() {
  refreshLoopHints();
  // No build slice runs while a render pass holds the lock (stepCurrentSectionBuild returns at once), so the loop
  // would only spin on yield(). Where the loop and render tasks share a core at the same priority, that spin halves
  // the render: the X4 Pro streamed the first page's planes in 183-212 ms each, against 52 ms with the loop idle
  // (2026-11-16). The loop's short sleep instead costs the build at most one sleep once the pass is done.
  // Nor while a press holds the slices back (InputFirst): every pass would find the gate shut. X3, 2026-11-17, a
  // press during the chapter's build: about three passes a millisecond until the key was let go. The loop's short
  // sleep is also the pace a key is read at with nothing building. ReaderBuildSlice::sliceWouldRun asks both.
  const InputFirst::Press press = pressInFlight();
  if (loopHintCurrentBuild_) {
    return ReaderBuildSlice::sliceWouldRun(InputFirst::chapterWork(loopHintAskedPageDrawn_), press);
  }
  return loopHintBackgroundBuild_ && ReaderBuildSlice::sliceWouldRun(InputFirst::Work::LookAhead, press);
}

bool EpubReaderActivity::shouldSkipPeriodicUpdate() const {
  // The status bar is under the live bars. Loop task, which alone opens and closes them.
  if (liveOverlayOpen()) return true;
  // Polled once a minute by ActivityManager::loop() on the loop task with no lock held, so it
  // had the same unlocked read of `section` as the hints above (and raced render() on
  // statusRefreshDeferred_). A pass holding the lock means "cannot tell" -- and it is usually a
  // page turn: its display, its AA replay, the next page's pre-render. Requesting the update then
  // queued a full redraw of the same page behind the turn, and the queued request made the turn's
  // AA skip as if the page were on its way out (aaPreemptedByNavigation): on the X3 such a turn
  // took 2.5-3.7 s instead of 1.8 s. Skipping outright could leave the clock a minute behind, as
  // the pass in flight may have drawn its status bar before the minute turned. So the refresh is
  // owed, and loop() asks again once the reader has settled (serviceOwedPeriodicRefresh) -- by
  // when a page turn has drawn the new minute anyway, or the checks below find it still missing.
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) {
    periodicRefreshOwed_ = true;
    return true;
  }
  // Between a turn's pass and its deferred AA: a request now would cost the page its AA the same
  // way.
  if (pendingGrayscale_.active) {
    periodicRefreshOwed_ = true;
    return true;
  }
  // A page on the gray canvas (displayPageOnGrayCanvas): its redraw decodes every picture again and flashes the whole
  // screen, seconds of it for a clock minute or a battery step (T5S3, a progressive JPEG: 5.8 s and a 2.8 s refresh).
  // Its status bar waits for the next page.
  if (grayCanvasOnScreen_) return true;
  // Background-B holds the secondary buffer: any render takes it back, and taking it back
  // discards B's live build (endBackgroundBorrow). A clock-minute or battery tick would do that
  // once a minute, and a build takes ~7-15 s of slices -- so a status refresh waits for B to hand
  // the buffer back (endBackgroundBorrow asks for it then). A page turn still renders at once.
  if (backgroundBorrowActive_) {
    statusRefreshDeferred_ = true;
    return true;
  }
  if (lastStatusBarPage < 0) return false;  // no baseline yet — let the first render happen
  const int currentPage = section ? section->currentPage + 1 : -1;
  if (currentPage != lastStatusBarPage) return false;
  if (SETTINGS.statusBarBattery) {
    if (static_cast<int>(powerManager.getBatteryPercentage()) != lastStatusBarBattery) return false;
  }
  if (SETTINGS.useClock && SETTINGS.statusBarClock && HalClock::isSynced()) {
    const time_t now = HalClock::now();
    const int minute = now > 0 ? static_cast<int>(now / 60) : -1;
    if (minute != lastStatusBarClockMinute) return false;
  }
#if CROSSPOINT_KOREADER_AUTOSYNC
  if (autoSyncIndicator != lastStatusBarSyncIndicator_) return false;
#endif
  return true;
}

namespace {
// Grown a little around the glyphs, and floored, because a footnote marker is often a single
// superscript digit a few pixels wide -- an exact box would be a target no finger can hit. Kept
// modest on purpose: these rects are tested BEFORE the page-turn zones, so an over-generous
// marker would eat page turns from the text around it.
constexpr int kLinkTargetPad = 6;
constexpr int kLinkTargetMin = 30;
}  // namespace

void EpubReaderActivity::publishPageLinkTargets(const Page& page, const int marginLeft, const int contentTop) const {
#if !CP_TOUCH_UI
  // Without a digitiser the recorder is a stub that keeps nothing: walking the page for it cost a page walk a render
  // and the code to do it. The walk itself stays, for the footnote sheet's placement.
  (void)page;
  (void)marginLeft;
  (void)contentTop;
#else
  static_assert(TapTargets::LinkRecorder::kMaxLinks >= Page::MAX_FOOTNOTES_PER_PAGE,
                "every link a page lists can be tapped");
  if (currentPageFootnotes.empty()) {
    TapTargets::readerLinks().invalidate();
    return;
  }
  TapTargets::readerLinks().begin();
  const GfxRenderer::Orientation held = renderer.getHeldOrientation();
  struct Publish {
    int screenW;
    int screenH;
  } publish{renderer.getScreenWidth(held), renderer.getScreenHeight(held)};
  // A link's target over [left, right) x [top, bottom) in the reader's frame: grown by the pad, floored, kept on the
  // panel.
  visitPageLinkBoxes(
      renderer, page, currentPageFootnotes, getEffectiveReaderFontId(), marginLeft, contentTop,
      [](void* ctx, const int left, const int top, const int right, const int bottom, const size_t link) {
        const auto& p = *static_cast<Publish*>(ctx);
        int x = left - kLinkTargetPad;
        int y = top - kLinkTargetPad;
        int w = std::max(right - left + 2 * kLinkTargetPad, kLinkTargetMin);
        int h = std::max(bottom - top + 2 * kLinkTargetPad, kLinkTargetMin);
        // Centre the floor on the glyphs rather than growing right/down only, and keep the rect on
        // the panel so a marker in a margin is still reachable.
        x -= std::max(0, (w - (right - left + 2 * kLinkTargetPad)) / 2);
        y -= std::max(0, (h - (bottom - top + 2 * kLinkTargetPad)) / 2);
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x + w > p.screenW) w = p.screenW - x;
        if (y + h > p.screenH) h = p.screenH - y;
        if (w > 0 && h > 0) TapTargets::readerLinks().add(x, y, w, h, static_cast<int>(link));
      },
      &publish);
  TapTargets::readerLinks().publish();
#endif  // CP_TOUCH_UI
}

// A tap on a footnote marker or cross-reference follows it, exactly as picking it out of the
// footnote list does -- navigateToHref with savePosition, so page-back returns to where the
// reader was.
//
// Single tap, not point-then-confirm. Two taps would need somewhere to show the highlight, which
// on a full page of text there is not; and the jump is the cheapest action in the reader to undo,
// because coming back is already a first-class gesture.
bool EpubReaderActivity::handleLinkTouch() {
#if !CP_TOUCH_UI
  // Unreachable without a digitiser, and cppcheck proves it: readerLinks().hitTest() is a
  // literal -1 in the stub, so it reads the guarded currentPageFootnotes[link] below as an
  // index of -1 and reports it at HIGH severity. The guard is correct -- the path is simply
  // dead -- so the honest answer is to not compile it.
  return false;
#else
  if (!mappedInput.hasTouch() || !SETTINGS.touchReaderControls) return false;
  if (!TapTargets::readerLinks().hasTargets()) return false;

  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  const int link = TapTargets::readerLinks().hitTest(x, y);
  // Bounds-checked against the CURRENT list, not the one the render saw: the targets are
  // published on the render task and the page can turn under a tap.
  if (link < 0 || link >= static_cast<int>(currentPageFootnotes.size())) return false;

  mappedInput.suppressTouchContact();
  LOG_DBG("ERS", "Link tap at (%d,%d) -> %s", x, y, currentPageFootnotes[link].href);
  followLink(static_cast<size_t>(link));
  return true;
#endif  // CP_TOUCH_UI
}

#if CP_TOUCH_UI
LongPressSpot EpubReaderActivity::longPressSpotAt(const int x, const int y) {
  // The bars, the footnote sheet and the search strip take their own input; a page still on its way has no words yet.
  if (!mappedInput.hasTouch() || uiOverPage() || readerPhase_ != ReaderPhase::READING) return LongPressSpot::Zone;
  if (pageLinkAt(x, y) >= 0) return LongPressSpot::Screen;
  return pageHasWordAt(x, y) ? LongPressSpot::Text : LongPressSpot::Zone;
}

void EpubReaderActivity::onButtonActionAt(const CrossPointSettings::BUTTON_ACTION action, const int x, const int y) {
  // The sheet open takes its page turns only (onButtonAction); no long press reaches the page under it anyway.
  if (action == CrossPointSettings::BTN_DICTIONARY && !liveNote_) {
    LOG_DBG("ERS", "Word long press at (%d,%d)", x, y);
    openDictionary(x, y);
    return;
  }
  onButtonAction(action, 0);
}

int EpubReaderActivity::pageLinkAt(const int x, const int y) {
  // The bars, the footnote sheet and the search strip take their own input; a page still on its way has no links yet.
  if (!mappedInput.hasTouch() || uiOverPage() || readerPhase_ != ReaderPhase::READING) return -1;
  // Bounds-checked against the current list, as handleLinkTouch does: the targets are published on the render task.
  const int hit = TapTargets::readerLinks().hitTest(x, y);
  return hit >= 0 && hit < static_cast<int>(currentPageFootnotes.size()) ? hit : -1;
}

bool EpubReaderActivity::handleLinkLongPress() {
  int x = 0;
  int y = 0;
  // The held orientation, as the gesture layer reads the press it left to us.
  const auto held = static_cast<touchtransform::Orientation>(renderer.getHeldOrientation());
  if (!mappedInput.peekScreenLongPressIn(held, x, y)) return false;
  const int link = pageLinkAt(x, y);
  if (link < 0) return false;
  // The lift that ends the contact would otherwise come back as a tap on the page.
  mappedInput.suppressTouchContact();
  LOG_DBG("ERS", "Link long press at (%d,%d) -> %s", x, y, currentPageFootnotes[link].href);
  followLink(static_cast<size_t>(link));
  return true;
}

bool EpubReaderActivity::pageHasWordAt(const int x, const int y) {
  // Under the render lock throughout: the section is the render task's too, and measuring a word reads its font, which
  // may be a TrueType face the render task is drawing with.
  RenderLock lock(*this);
  if (!section) return false;
  const std::unique_ptr<Page> page = loadShownPage();
  if (!page) return false;
  // Where the page is drawn, as sendPageOnScreen and the overlay place it.
  const RenderLayout layout = computeRenderLayout();
  const int contentTop = layout.marginTop + ReaderPageLayout::imageOnlyPageYOffset(*page, layout.viewportHeight);
  const int fontId = getEffectiveReaderFontId();
  const int screenW = renderer.getScreenWidth(renderer.getHeldOrientation());
  const bool vertical = page->isVertical();
  const turnedframe::Offsets origin =
      vertical ? turnedframe::contentOffsets(screenW, layout.marginLeft, contentTop, page->verticalBlockExtent)
               : turnedframe::Offsets{layout.marginLeft, contentTop};
  constexpr int slop = DictionaryWordSelectActivity::kPointSlop;
  const auto near = [&](const turnedframe::Rect& r) {
    return x >= r.x - slop && x < r.x + r.width + slop && y >= r.y - slop && y < r.y + r.height + slop;
  };
  bool found = false;
  page->forEachTextLine(renderer, fontId, origin.x, origin.y, [&](const PageTextLine& line) {
    for (uint16_t i = 0; !found && i < line.block.wordCount(); i++) {
      const TextBlock::WordBox box = line.block.wordBox(renderer, i, fontId, line.x, line.y);
      if (box.width <= 0 || box.height <= 0) continue;
      turnedframe::Rect r{box.x, box.y, box.width, box.height};
      if (vertical) r = turnedframe::toReader(screenW, r);
      // Every word is measured: a raised marker or a larger inline size gives a word a band of its own, so no one word
      // speaks for its line.
      found = near(r);
    }
  });
  return found;
}
#endif  // CP_TOUCH_UI

void EpubReaderActivity::followLink(const size_t link, const bool pageOnPanel) {
  if (!openFootnoteSheet(link, /*atLastPage=*/false, pageOnPanel)) followLinkDirectly(link);
}

void EpubReaderActivity::followLinkDirectly(const size_t link) {
  std::string href;
  {
    RenderLock lock(*this);
    if (link >= currentPageFootnotes.size()) return;
    href = currentPageFootnotes[link].href;
  }
  navigateToHref(href, true);
}

void EpubReaderActivity::followListedLink(const FootnoteResult& picked) {
  if (picked.link >= 0) {
    followLink(static_cast<size_t>(picked.link), /*pageOnPanel=*/false);
  } else {
    navigateToHref(picked.href, true);
  }
}

EpubReaderActivity::PageNotes EpubReaderActivity::pageNotes() {
  static_assert(PageNotes::kMaxLinks == Page::MAX_FOOTNOTES_PER_PAGE,
                "PageNotes holds one entry for each link a page can carry");
  static_assert(Page::MAX_FOOTNOTES_PER_PAGE <= 256, "PageNotes indexes links in a uint8_t");
  PageNotes notes;
  const PageLinkInfo info = pageLinkInfoForCurrentPage();
  for (size_t i = 0; i < info.isNote.size() && notes.count < PageNotes::kMaxLinks; ++i) {
    if (info.isNote[i]) notes.link[notes.count++] = static_cast<uint8_t>(i);
  }
  return notes;
}

bool EpubReaderActivity::openFootnoteSheet(const size_t link, const bool atLastPage, const bool pageOnPanel) {
  if (!epub) return false;
  FootnoteEntry entry;
  FootnoteSheet::Place place;
  const PageNotes notes = pageNotes();
  {
    RenderLock lock(*this);
    if (!section || link >= currentPageFootnotes.size()) return false;
    entry = currentPageFootnotes[link];
    int position = -1;
    for (uint8_t i = 0; i < notes.count; ++i) {
      if (notes.link[i] == link) position = i;
    }
    if (position < 0) return false;
    place.position = static_cast<uint8_t>(position);
    place.count = notes.count;
    place.startAtLastPage = atLastPage;
  }

  // Before the note is read: a look-ahead build holds the heap and the frame buffer the capture and the layout want.
  // Back on once the sheet is laid out: the look-ahead and the pre-render wait for the overlay anyway
  // (lookAheadMayRun).
  suspendBackgroundWork();
  std::string markup;
  std::unique_ptr<Page> page;
  bool captured = false;
  {
    // Under the lock: resolving a cross-file href reads book.bin through a handle the status bar shares.
    RenderLock lock(*this);
    if (section) {
      // A note in a chapter not yet opened comes out of the archive, through a 32 KB inflate ring: more than a C3's
      // reading heap has in one block (X3, The Anarchy's 163 KB notes chapter: OOM, and the link was followed instead).
      // So the secondary framebuffer is lent for it, as for a build. The staged page work goes first, and the lend
      // keeps the page on the glass: the buffer comes back as that frame, which the sheet is painted over
      // (paintLiveOverlay). Where the display no longer knows the frame the secondary is lent instead, and the write
      // buffer keeps the copy the sync put there.
      prepareForOverlay("FootnoteSheet");
      renderer.syncWriteBufferFromDisplayed();
      ScratchLend lend(renderer, quietLendKeeps(), arenaOfBuildHoldingBuffer());
      captured = FootnotePreviews::captureNote(*epub, currentSpineIndex, entry.href, markup, lend.arena());
      lend.giveBack();
      // The page under the sheet, for where its marker stands and which of its lines an edge would cut.
      if (captured) page = loadShownPage();
    }
  }
  if (!captured || !page) {
    if (captured) LOG_ERR("ERS", "Footnote sheet: could not load the current page");
    resumeBackgroundWork();
    return false;
  }

  const RenderLayout layout = computeRenderLayout();
  const int contentTop = layout.marginTop + ReaderPageLayout::imageOnlyPageYOffset(*page, layout.viewportHeight);
  std::unique_ptr<FootnoteSheet> sheet;
  bool laidOut = false;
  {
    RenderLock lock(*this);
    // Where the marker stands, for the sheet to take the other half of the area it is laid out in
    // (FootnoteSheet::layOut). A marker the walk does not find (one the page has no word for) leaves it at the bottom.
    struct Find {
      size_t link;
      int centre;
    } find{link, -1};
    visitPageLinkBoxes(
        renderer, *page, currentPageFootnotes, getEffectiveReaderFontId(), layout.marginLeft, contentTop,
        [](void* ctx, int, const int top, int, const int bottom, const size_t found) {
          auto& f = *static_cast<Find*>(ctx);
          if (found == f.link && f.centre < 0) f.centre = (top + bottom) / 2;
        },
        &find);
    place.markerY = find.centre;
    sheet = makeUniqueNoThrow<FootnoteSheet>(renderer, mappedInput, getEffectiveReaderFontId(), entry.number,
                                             TypographyProfile::forLanguage(epub->getLanguage()).hyphenator, place);
    // The reader's font may be a TrueType face, measured only under the lock.
    laidOut = sheet && sheet->layOut(std::move(markup), *page, contentTop);
  }
  resumeBackgroundWork();
  if (!laidOut) return false;
  LOG_DBG("ERS", "Footnote sheet for %s: note %u of %u, at the %s", entry.href, place.position + 1u,
          static_cast<unsigned>(place.count), sheet->atTop() ? "top" : "bottom");
  {
    RenderLock lock(*this);
    // Painted over the frame on the panel when that is the page, or an earlier sheet this one covers all of; the page
    // is drawn again under it otherwise (the footnote list on the panel, a sheet that moved or shrank).
    const bool paintOver = pageOnPanel && (!liveNote_ || sheet->covers(*liveNote_));
    liveNote_ = std::move(sheet);
    liveNoteLink_ = link;
    liveOverlayStale_ = true;
    liveOverlayPageOwed_ = !paintOver;
    liveOverlayRedrawWhenBuilt_ = false;
  }
  requestUpdate();
  return true;
}

void EpubReaderActivity::stepFootnoteSheet(const size_t link, const int delta) {
  const PageNotes notes = pageNotes();
  int at = -1;
  for (uint8_t i = 0; i < notes.count; ++i) {
    if (notes.link[i] == link) at = i;
  }
  // A note that cannot be read is stepped over, not followed: the reader is going through the notes, not leaving.
  for (int i = at + delta; at >= 0 && delta != 0 && i >= 0 && i < notes.count; i += delta) {
    if (openFootnoteSheet(notes.link[i], /*atLastPage=*/delta < 0)) return;
    LOG_INF("ERS", "Footnote sheet: note %d of %u could not be shown; stepping past it", i + 1,
            static_cast<unsigned>(notes.count));
  }
  closeLiveNote();
}

void EpubReaderActivity::serviceLiveNote(const CrossPointSettings::BUTTON_ACTION action) {
  const FootnoteSheet::Event event =
      action != CrossPointSettings::BTN_DEFAULT ? liveNote_->takeAction(action) : liveNote_->loop(buttonEvents);
  switch (event) {
    case FootnoteSheet::Event::None:
      return;
    case FootnoteSheet::Event::Redraw: {
      // Another page of the same note: the same rectangle, painted over the frame on the panel.
      RenderLock lock(*this);
      liveOverlayStale_ = true;
    }
      requestUpdate();
      return;
    case FootnoteSheet::Event::Next:
    case FootnoteSheet::Event::Previous:
      stepFootnoteSheet(liveNoteLink_, event == FootnoteSheet::Event::Next ? 1 : -1);
      return;
    case FootnoteSheet::Event::Follow: {
      const size_t link = liveNoteLink_;
      closeLiveNote();
      followLinkDirectly(link);
      return;
    }
    case FootnoteSheet::Event::Close:
      closeLiveNote();
      return;
  }
}

void EpubReaderActivity::closeLiveNote() {
  {
    RenderLock lock(*this);
    dismissLiveNote();
    // Anything staged under the sheet: the pass that takes it off is a Normal one, and draws the page again.
    dropStagedPageWork("Footnote sheet closing");
    oweBuildPageAfterOverlay();
  }
  // The key or the tap that closed it is not the page's, and its hint strip is gone with it.
  buttonEvents.drain();
  ButtonHintStrip::invalidate();
  requestUpdate();
}

void EpubReaderActivity::oweBuildPageAfterOverlay() {
  buildDisplayedPage_ = -1;
  buildPageAskedFor_ = -1;
  buildingPopupShown_ = false;
}

void EpubReaderActivity::dismissLiveNote() {
  if (!liveNote_) return;
  liveNote_.reset();
  liveOverlayPageOwed_ = false;
  liveOverlayRedrawWhenBuilt_ = false;
  liveOverlayStale_ = false;
  overlayLeftOnPanel_ = true;
}

void EpubReaderActivity::navigateToHref(const std::string& hrefStr, const bool savePosition) {
  if (!epub) return;

  int sourceSpineIndex;
  {
    RenderLock lock(*this);
    sourceSpineIndex = currentSpineIndex;
  }

  // The link is relative to the chapter that holds it: every href reaching here is one on the current page.
  const int targetSpineIndex = epub->resolveLinkToSpineIndex(hrefStr, sourceSpineIndex);

  if (targetSpineIndex < 0) {
    LOG_DBG("ERS", "Could not resolve href: %s", hrefStr.c_str());
    return;
  }

  // The origin is pushed only once the jump is certain. Pushing first and popping it again on an
  // unresolvable href popped a DIFFERENT entry whenever the push itself had not happened (stack
  // full, or no section), and with a full stack now dropping its oldest entry the pop could not
  // bring that entry back anyway.
  {
    RenderLock lock(*this);
    const bool pushed = savePosition && pushLinkOrigin();
    pageTimed_ = false;
    navTarget = NavigationTarget::makeOfLink(hrefStr);
    // Only a fragment can lead back to an origin: a note's return link names the marker's id.
    navTarget.followedLink = pushed && navTarget.kind == NavigationTarget::Kind::Anchor;
    currentSpineIndex = targetSpineIndex;
    section.reset();
  }
  requestUpdate();
  LOG_DBG("ERS", "Navigated to spine %d for href: %s", targetSpineIndex, hrefStr.c_str());
}

EpubReaderActivity::NavigationTarget EpubReaderActivity::savedPositionTarget(const SavedPosition& saved) {
  return NavigationTarget::makeSavedPage(saved.spineIndex, saved.pageNumber, saved.pageCount,
                                         saved.hasParagraph ? saved.paragraphIndex : 0,
                                         saved.visibleOffset.value_or(NavigationTarget::kNoOffset), saved.picture);
}

bool EpubReaderActivity::pushLinkOrigin() {
  if (!section) return false;
  SavedPosition saved;
  saved.spineIndex = currentSpineIndex;
  saved.pageNumber = section->currentPage;
  // Mid-build pageCount is "pages so far", which would rescale the fallback against the wrong
  // total; the paragraph anchor below is unaffected either way.
  if (!section->hasActiveBuild()) {
    saved.pageCount = section->pageCount;
    if (const auto paragraphIndex = section->getParagraphIndexForPage(section->currentPage)) {
      saved.paragraphIndex = *paragraphIndex;
      saved.hasParagraph = true;
    }
  }
  if (const auto place = readingPlace()) {
    saved.visibleOffset = place->offset;
    saved.picture = place->picture;
  }
  EpubLinkBackStack::push(savedPositions, footnoteDepth, sessionLinkDepth_, saved);
  noteLinkBackStackChanged();
  LOG_DBG("ERS", "Saved position [%d]: spine %d, page %d, paragraph %d", footnoteDepth, saved.spineIndex,
          saved.pageNumber, saved.hasParagraph ? saved.paragraphIndex : -1);
  return true;
}

// Following a note's "Return" link pushed the note as one more Back entry, so Back from the reader's
// own page went to the note again, and the KOSync push on sleep kept waiting for a return that had
// happened (sessionLinkDepth_ stayed above 0). Now a link that lands where an earlier one was
// followed from unwinds the stack to below that entry, the same entries Back would have popped.
// Checked where the page is known rather than when the link is tapped: a link into another spine
// has no page until that spine's section is open.
void EpubReaderActivity::settleFollowedLink(const int page) {
  if (!navTarget.followedLink) return;
  navTarget.followedLink = false;
  // An origin from before the chapter was laid out anew has a page of that layout: the one its text is on now.
  for (int i = 0; i < footnoteDepth; i++) {
    SavedPosition& origin = savedPositions[i];
    if (origin.spineIndex != currentSpineIndex || !origin.visibleOffset) continue;
    const auto now = savedPositionTarget(origin).atItsText().placeIn(*section);
    if (!now || *now == origin.pageNumber) continue;
    origin.pageNumber = *now;
    origin.pageCount = section->hasActiveBuild() ? 0 : section->pageCount;
  }
  const int depth = EpubLinkBackStack::returnDepth(savedPositions, footnoteDepth, currentSpineIndex, page);
  if (depth < 0) return;
  LOG_DBG("ERS", "Link returned to saved position [%d] (spine %d, page %d); Back stack %d -> %d", depth,
          currentSpineIndex, page, footnoteDepth, depth);
  while (footnoteDepth > depth) EpubLinkBackStack::pop(footnoteDepth, sessionLinkDepth_);
  noteLinkBackStackChanged();
}

void EpubReaderActivity::restoreSavedPosition() {
  if (footnoteDepth <= 0) return;
  {
    // The pop and the file's removal happen together under the lock, as the push and its removal
    // do: a heap-recovery reboot saves the stack from the render task (maybeRestartForFragmentedHeap),
    // and between the two it could write back the entry just popped.
    RenderLock lock(*this);
    EpubLinkBackStack::pop(footnoteDepth, sessionLinkDepth_);
    noteLinkBackStackChanged();
    const auto& pos = savedPositions[footnoteDepth];
    LOG_DBG("ERS", "Restoring position [%d]: spine %d, page %d, paragraph %d", footnoteDepth, pos.spineIndex,
            pos.pageNumber, pos.hasParagraph ? pos.paragraphIndex : -1);
    pageTimed_ = false;
    currentSpineIndex = pos.spineIndex;
    // The saved page, not its paragraph: the chapter is normally still laid out as it was when the
    // link was followed, and then the page is exact (makeSavedPage, issue #604).
    navTarget = savedPositionTarget(pos);
    section.reset();
  }
  requestUpdate();
}

void EpubReaderActivity::loadLinkBackStack() {
  const std::string path = epub->getCachePath() + LINK_STACK_FILE;
  // One byte more than the largest stack, so an over-long file reads as over-long, not as a stack.
  uint8_t data[EpubLinkBackStack::kMaxSize + 1];
  size_t size = 0;
  // Absent is the normal case. One that could not be read is no torn one: it stays for the next open.
  if (RecordFile::read("ERS", path, data, sizeof(data), size) != RecordFile::Read::Whole) return;
  const int depth = EpubLinkBackStack::decode(data, size, epub->getSpineItemsCount(), savedPositions);
  if (depth == 0) {
    // Torn, from another version, or for a spine the book no longer has: no Back stack at all is
    // the safe reading, and removing the file stops it being read again on every open.
    LOG_ERR("ERS", "Ignoring unusable link stack (%u bytes)", static_cast<unsigned>(size));
    Storage.remove(path.c_str());
    return;
  }
  // sessionLinkDepth_ stays 0: none of these links was followed in this session.
  footnoteDepth = depth;
  linkStackOnDisk_ = true;
  LOG_DBG("ERS", "Loaded link stack, depth %d", depth);
}

void EpubReaderActivity::saveLinkBackStack() {
  if (!epub || footnoteDepth <= 0 || linkStackOnDisk_) return;
  uint8_t data[EpubLinkBackStack::kMaxSize];
  const size_t size = EpubLinkBackStack::encode(savedPositions, footnoteDepth, data);
  FsFile f;
  if (!Storage.openFileForWrite("ERS", epub->getCachePath() + LINK_STACK_FILE, f)) {
    LOG_ERR("ERS", "Failed to open the link stack for writing");
    return;
  }
  // A short write leaves a file whose size does not match its depth, which the next open rejects.
  const bool written = f.write(data, size) == size;
  f.close();
  if (!written) {
    LOG_ERR("ERS", "Failed to write the link stack");
    return;
  }
  linkStackOnDisk_ = true;
  LOG_DBG("ERS", "Saved link stack, depth %d", footnoteDepth);
}

void EpubReaderActivity::noteLinkBackStackChanged() {
  if (!linkStackOnDisk_ || !epub) return;
  linkStackOnDisk_ = false;
  if (!Storage.remove((epub->getCachePath() + LINK_STACK_FILE).c_str())) {
    LOG_ERR("ERS", "Failed to remove the outdated link stack");
  }
}

bool EpubReaderActivity::drawCurrentPageToBuffer(const std::string& filePath, GfxRenderer& renderer) {
  // Resolve per-book overrides FIRST: every layout input below must be the EFFECTIVE value
  // (global setting resolved against the book override), mirroring the reader's
  // getEffective*() helpers. Passing raw SETTINGS values here diverges the section property
  // hash from the reader's whenever an override is set, and this path then silently rebuilds
  // a duplicate section variant during sleep preparation. The language comes before them, as at
  // the book's open: it may give the book another profile.
  auto epub = std::make_shared<Epub>(filePath, "/.crosspoint");
  std::string cachedLanguage;
  bool cachedRightToLeft = false;
  setReaderLanguageBeforeLoad(*epub, cachedLanguage, cachedRightToLeft);
  BookReaderSettings settings = bookReaderSettings(filePath);

  // Load CSS when embeddedStyle is effectively enabled, as createSectionFile may need it to
  // rebuild the cache, and while the language could still give the book a profile that enables it.
  // A text not opened since it became one of these books is not scanned on the way to sleep.
  const bool skipCss = settings.value(Field::EmbeddedStyle) == 0 && !settings.profileAwaitsLanguage;
  if (!epub->load(!isTextFile(epub->format()), skipCss)) {
    LOG_DBG("SLP", "EPUB: failed to load %s", filePath.c_str());
    return false;
  }

  epub->setupCacheDir();

  sdFontSystem.setReaderLanguage(epub->getLanguage(), epub->pageProgression() == PageProgression::Rtl);
  if (bookTraits(filePath) != settings.traits) settings = bookReaderSettings(filePath);
  const bool effectiveEmbeddedStyle = settings.value(Field::EmbeddedStyle) != 0;
  const bool effectiveHyphenation = settings.value(Field::Hyphenation) != 0;
  const bool effectiveFontSizeNormalization = settings.value(Field::FontSizeNormalization) != 0;
  const bool effectiveBionicReading = settings.value(Field::BionicReading) != 0;
  const bool effectiveInlineFootnotePreviews = settings.value(Field::InlineFootnotePreviews) != 0;
  const auto effectiveParagraphAlignment = static_cast<uint8_t>(settings.value(Field::ParagraphAlignment));
  const auto effectiveImageRendering = static_cast<uint8_t>(settings.value(Field::ImageRendering));

  // The book's fonts went when its reader closed, and every font ID below asks for one that is loaded: without them the
  // page came out in a built-in face, a replacement mark for each Chinese character, and its chapter was laid out anew
  // in that face.
  ensureSdFontLoadedForPath(filePath.c_str(), /*waitForBookFonts=*/false);

  // The saved place. Not its page number alone: a change of the layout made just before the sleep is stored after the
  // place is, and the chapter laid out anew below.
  int spineIndex = 0;
  NavigationTarget place;
  uint8_t data[EpubProgressRecord::kMaxSize];
  size_t size = 0;
  switch (RecordFile::read("SLP", epub->getCachePath() + "/progress.bin", data, sizeof(data), size)) {
    case RecordFile::Read::Whole:
      if (const auto record = EpubProgressRecord::decode(data, size, epub->format())) {
        spineIndex = record->spineIndex;
        place = NavigationTarget::makeFromRecord(*record);
      } else if (isTextFile(epub->format())) {
        return false;  // the old reader's
      }
      break;
    case RecordFile::Read::None:
      break;
    case RecordFile::Read::Unread:
      return false;
  }
  if (spineIndex < 0 || spineIndex >= epub->getSpineItemsCount()) spineIndex = 0;

  // Apply the reader orientation so margins match what the reader would produce
  ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);

  // Compute margins exactly as render() does
  int marginTop, marginRight, marginBottom, marginLeft;
  renderer.getOrientedViewableTRBL(&marginTop, &marginRight, &marginBottom, &marginLeft);
  ReaderUtils::addReaderMargins(marginTop, marginRight, marginBottom, marginLeft, UITheme::getStatusBarTopHeight(),
                                UITheme::getStatusBarBottomHeight(),
                                static_cast<uint8_t>(settings.value(Field::MarginHorizontal)));

  const uint16_t viewportWidth = renderer.getScreenWidth() - marginLeft - marginRight;
  const uint16_t viewportHeight = renderer.getScreenHeight() - marginTop - marginBottom;

  // Load or rebuild the section cache. Rebuilding is needed when the cache is missing or stale
  // (e.g. after a firmware update). A no-op popup callback avoids any UI during sleep preparation.
  const auto effectiveFontSize = static_cast<uint8_t>(settings.value(Field::FontSize));
  const int effectiveFontId = readerFontIdFor(settings, epub.get(), nullptr);
  const auto effectiveLineSpacingStep = static_cast<uint8_t>(settings.value(Field::LineSpacing));
  const LineSpacing lineSpacing =
      lineSpacingForBook(effectiveLineSpacingStep, *epub, effectiveFontId, effectiveFontSize, renderer);
  auto section = std::make_unique<Section>(epub, spineIndex, renderer);
  Section::BuildParams p;
  p.fontId = effectiveFontId;
  p.lineCompression = lineSpacing.compression;
  p.bookLineHeightFloor = lineSpacing.bookFloor;
  p.lineHeightEmPx = lineSpacing.emPx;
  p.extraParagraphSpacing = settings.value(Field::ExtraParagraphSpacing) != 0;
  p.paragraphIndent = SETTINGS.paragraphIndent;
  p.textSpacing = textSpacingOf(settings);
  p.paragraphAlignment = effectiveParagraphAlignment;
  p.viewportWidth = viewportWidth;
  p.viewportHeight = viewportHeight;
  p.hyphenationEnabled = effectiveHyphenation;
  p.hyphenationLayoutKey = Hyphenator::layoutKey(epub->getLanguage(), p.hyphenationEnabled);
  p.widowOrphanControl = SETTINGS.widowOrphanControl != 0;
  p.pageFill = SETTINGS.pageFill != 0;
  p.fontSizeNormalization = effectiveFontSizeNormalization;
  p.embeddedStyle = effectiveEmbeddedStyle;
  // As makeSectionBuildParams() takes it: without it the chapter was laid out again on the way to sleep, in other sizes
  // than the page the reader left. Not decided yet (0), nothing is measured here.
  if (p.fontSizeNormalization && p.embeddedStyle) {
    if (const uint8_t bodySize = BodySize::read(epub->getCachePath())) p.bodySizePct = bodySize;
  }
  p.bionicReadingEnabled = effectiveBionicReading;
  p.inlineFootnotePreviews = effectiveInlineFootnotePreviews;
  const auto baseVerticalText = static_cast<uint8_t>(settings.base(Field::VerticalText));
  p.verticalText =
      FlowContext::requestFor(static_cast<VerticalText>(baseVerticalText), settings.own.verticalTextOverride,
                              TypographyProfile::forLanguage(epub->getLanguage()).verticalAllowed);
  p.codeStyle = epub->format() == BookFormat::Markdown;
  p.imageRendering = ReaderImageMode::forLayout(effectiveImageRendering);
  p.fontSizeLadder = buildReaderFontSizeLadder(effectiveFontId);
  // On the heap: about 0.5 KB with the book's accent families, too much for this frame under a section build. So are
  // the backup fonts and their sizes, about 0.2 KB.
  const auto fontFamilies = makeUniqueNoThrow<BlockFontFamilies>();
  if (fontFamilies) {
    buildBookFontFamilies(*fontFamilies, epub->getCachePath(), effectiveFontId, effectiveFontSize);
    p.fontFamilies = fontFamilies.get();
  }
  const auto backupFonts = makeUniqueNoThrow<BackupFontSet>();
  if (backupFonts) {
    buildBackupFonts(*backupFonts, effectiveFontId, effectiveFontSize);
    p.backupFonts = backupFonts.get();
  }
  if (!section->loadSectionFile(p)) {
    LOG_DBG("SLP", "EPUB: section cache not found for spine %d, rebuilding", spineIndex);
    if (!section->createSectionFile(p, nullptr, /*skipEviction=*/false)) {
      LOG_ERR("SLP", "EPUB: failed to rebuild section cache for spine %d", spineIndex);
      return false;
    }
  }

  place.resolveInto(*section, spineIndex);

  // During an active build the on-disk LUT is not yet written; load from the in-memory LUT.
  auto page = section->hasActiveBuild() ? section->loadPageFromActiveBuild(static_cast<uint16_t>(section->currentPage))
                                        : section->loadPageFromSectionFile();
  if (!page) {
    LOG_DBG("SLP", "EPUB: failed to load page %d", section->currentPage);
    return false;
  }

  const int imageOnlyOffset = ReaderPageLayout::imageOnlyPageYOffset(*page, viewportHeight);
  const int renderMarginTop = marginTop + imageOnlyOffset;
  renderer.clearScreen();
  page->render(renderer, effectiveFontId, marginLeft, renderMarginTop);
  // No displayBuffer call — caller (SleepActivity) handles that after compositing the overlay
  return true;
}

void EpubReaderActivity::openQuickOverrides() {
  // Before the screen takes its copy of the settings: a change the Layout sheet still owes belongs in it.
  if (settleForScreen("QuickOverrides")) return;
  ReaderUtils::enforceExitFullRefresh(renderer);
  startActivityForResult(
      std::make_unique<QuickOverridesActivity>(renderer, mappedInput, settings_, bookVerticalAllowed_),
      [this](const ActivityResult& result) {
        // Nothing to apply from a screen that did not open (Activity::startActivityForResult()).
        if (const auto* menu = std::get_if<MenuResult>(&result.data)) applyBookReaderOverrides(menu->overrides);
      });
}

void EpubReaderActivity::openReaderMenu() {
  if (!epub) {
    return;
  }

  int currentPage = 0;
  int totalPages = 0;
  int bookProgressPercent = 0;
  bool isCurrentPageStarred = false;
  // The header names the chapter when the table of contents does.
  std::string menuChapter;
  {
    RenderLock lock(*this);
    menuChapter = chapterTitle();
    currentPage = section ? section->currentPage + 1 : 0;
    totalPages = section ? shownPageCount() : 0;
    if (epub->getBookSize() > 0 && section && section->pageCount > 0) {
      bookProgressPercent = statusBarBookPercent();
    }
    isCurrentPageStarred = pageStarred();
  }

  // Show the "Go to printed page" item only when this book has at least one integer-labelled
  // entry in pagelist.bin. Roman-only or empty page lists are excluded — the numeric input
  // dialog can't address them anyway. Streamed (not loadPrintedPageList) so opening the menu never
  // reserves the whole list: that ~200 KB contiguous allocation aborts the firmware via uncaught
  // bad_alloc when the menu is opened mid section-build on a long book (heap fragmented to tens of
  // KB) — the tag 2.05 "Confirm reboots" crash.
  const bool hasPrintedPages = epub->hasNumericPrintedPages();
  if (menuChapter == tr(STR_UNNAMED)) menuChapter.clear();

  // Before the menu takes its copy of the settings: a change the Layout sheet still owes belongs in it. After the page
  // numbers above, which a new layout drops.
  if (settleForScreen("EpubReaderMenu")) return;

  ReaderUtils::enforceExitFullRefresh(renderer);
  startActivityForResult(
      std::make_unique<EpubReaderMenuActivity>(
          renderer, mappedInput, epub->getTitle(), menuChapter, currentPage, totalPages, bookProgressPercent,
          SETTINGS.orientation, !currentPageFootnotes.empty(), settings_, SETTINGS.textDarkness, bookVerticalAllowed_,
          !bookmarkStore.isEmpty(), isCurrentPageStarred, hasPrintedPages, epub->hasSyncPositions(), epub->getPath()),
      [this](const ActivityResult& result) {
        if (!std::holds_alternative<MenuResult>(result.data)) return;  // it did not open
        const auto& menu = std::get<MenuResult>(result.data);
        turnByHand(menu.orientation);
        applyTextDarkness(menu.textDarkness);
        toggleAutoPageTurn(menu.autoTurnSeconds);
        const auto action = static_cast<EpubReaderMenuActivity::MenuAction>(menu.action);
        if (applyBookReaderOverrides(menu.overrides, menu.profilesSaved)) {
          if (result.isCancelled) return;
          if (leavesTheBook(action)) {
            onReaderMenuConfirm(action);
          } else {
            afterReopen_.then = [action](EpubReaderActivity& reader) { reader.onReaderMenuConfirm(action); };
          }
          return;
        }
        if (!result.isCancelled) {
          onReaderMenuConfirm(action);
        }

        // A deferred AA armed before the menu opened belongs to a frame that is no
        // longer on screen. Running it now would composite this page's text planes
        // over whatever the menu left behind: on LGFX panels displayGray() overlays
        // the live canvas rather than rebuilding from a base buffer, so a stale pass
        // corrupts the current image outright. Observed as an unreadable screen on
        // leaving the menu, with the AA landing ~14 s and nine menu refreshes after
        // the page it was computed for.
        {
          RenderLock lock(*this);
          pendingGrayscale_ = {};
        }

        // Arm a HALF for the resumed page, then repaint. Every other sub-activity handler
        // here already requests an update (book info, reading stats, chapter selection);
        // the menu's did not, so a plain Back left the menu on screen until something
        // else happened to trigger a render.
        //
        // The enforceExitFullRefresh() before the launch does NOT cover this: the override
        // is one-shot and the menu's own first paint consumes it on the way IN, which is
        // what it is there for. So the return repaint went out on the normal cycle, usually
        // FAST -- and a full-screen menu back to text is the worst case for a differential
        // bank, which cannot drive every changed pixel in one fast pass.
        //
        // This was left out on the argument that a HALF costs ~1.5 s and no ghosting had
        // been reported here. It has now: on the T5 S3 the transition shows the menu and the
        // page superimposed, then settles a refresh later. That is not even a saving -- the
        // reader was paying for a bad differential plus whatever repaired it. The chapter
        // selection handler below arms exactly this, for exactly this reason.
        ReaderUtils::enforceExitFullRefresh(renderer);
        requestUpdate();
      });
}

bool EpubReaderActivity::statusBarTapped() const {
  if (!mappedInput.hasTouch() || !section) return false;
  const int topBar = UITheme::getStatusBarTopHeight(automaticPageTurnActive);
  const int bottomBar = UITheme::getStatusBarBottomHeight(automaticPageTurnActive);
  if (topBar == 0 && bottomBar == 0) return false;
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  // The margins as the page is drawn with them: the status bars sit between the screen edges and the text.
  int marginTop = 0;
  int marginRight = 0;
  int marginBottom = 0;
  int marginLeft = 0;
  renderer.getOrientedViewableTRBL(&marginTop, &marginRight, &marginBottom, &marginLeft);
  ReaderUtils::addReaderMargins(marginTop, marginRight, marginBottom, marginLeft, topBar, bottomBar,
                                getEffectiveMarginHorizontal());
  // A thin line to aim at: at least this tall wherever the margin is narrower.
  constexpr int kMinBand = PanelMetrics::capped(64, 40);
  return TapZones::statusBandFor(y, renderer.getScreenHeight(), topBar > 0 ? marginTop : 0,
                                 bottomBar > 0 ? marginBottom : 0, kMinBand) != TapZones::StatusBand::None;
}

void EpubReaderActivity::openReaderBars() {
  if (!epub) {
    return;
  }

  ReaderBarsController::Info info;
  info.title = epub->getTitle();
  {
    RenderLock lock(*this);
    if (section) {
      info.starred = pageStarred();
      // What the status bar counts: the TOC chapter, which can span several spine items (#325).
      const ChapterPageSpan::Display chapter = chapterPageDisplay();
      if (chapter.total > 0) {
        info.chapterValue =
            std::to_string(chapter.page) + (chapter.approximate ? " / ~" : " / ") + std::to_string(chapter.total);
      }
      info.bookValue = std::to_string(statusBarBookPercent()) + "%";
    }
  }
  offeredProfile_.settings = settings_;
  offeredProfile_.settings.own = {};
  offeredProfile_.choice = settings_.own.profileOverride;
  info.scope = firstScope(settings_);
  info.bookValues = effectiveLayoutValues();
  info.globalValues = globalLayoutValues();
  info.profileValues = layoutValuesOf(offeredProfile_.settings);
  info.hasProfile = settings_.profileId != 0;
  info.profileName = settings_.profileName;
  info.sizes = layoutSheetSizes();
  info.hasPrintedPages = epub->hasNumericPrintedPages();
  info.hasSync = syncAvailable();
  info.hasAutoRotate = HalCapabilities::hasTiltSensor();
  info.autoRotate = SETTINGS.autoRotate != 0;
  // The light drawer is part of the touch layer; every board with a reading light has it.
  info.hasLight = CP_TOUCH_UI && HalCapabilities::hasFrontlight();
  info.orientation = SETTINGS.orientation;
  // The time spent in the book: what the history holds, and the session under way, which lands there only when the
  // reader closes.
  {
    const std::string docId = KOReaderDocumentId::calculateFromFilename(epub->getPath());
    uint32_t seconds = 0;
    ReadingStatsStore::BookQuery query;
    if (READING_STATS.queryBook(docId, query) == ReadingStatsStore::ReadResult::Ok && query.found) {
      seconds = query.book.totalSeconds;
    }
    const ReadingSessionTracker& session = globalReadingSessionTracker();
    if (session.isActive() && session.getDocId() == docId) seconds += session.getLiveSeconds();
    if (seconds > 0) info.timeValue = BookProgressPresentation::formatReadingDuration(seconds);
  }

  // Drawn by the reader, which keeps running under them. The first pass paints them over the frame on the panel
  // (paintLiveOverlay): the page under them stays as it is until a change asks for it again.
  auto bars = makeUniqueNoThrow<ReaderBarsController>(renderer, std::move(info), offeredProfile_);
  if (!bars) {
    LOG_ERR("ERS", "Reader bars: no memory for them");
    return;
  }
  bars->begin(mappedInput.hasTouch(), HalCapabilities::defersLiveFontChange(), settings_.own);
  {
    RenderLock lock(*this);
    // The page back in the write buffer, if the next one was pre-rendered there: after a build that borrowed the
    // secondary the display has no copy of the frame on the panel (paintLiveOverlay), and the bars stood on the next
    // page (X3, after a chapter's first open and after each change of its layout).
    if (preRenderedPage.ready) redrawVisibleFrame();
    prepareForOverlay("ReaderBars");
    liveBars_ = std::move(bars);
    liveOverlayPageOwed_ = false;
    liveOverlayRedrawWhenBuilt_ = section && section->hasActiveBuild();
    liveOverlayStale_ = true;
    noteLiveLayoutBuilt();
  }
  requestUpdate();
}

ReaderSizeList EpubReaderActivity::layoutSheetSizes() const {
  return sdFontSystem.sizeListFor(bookSdFontFamily(settings_));
}

void EpubReaderActivity::serviceLiveBars() {
  ReaderBarsController::Event event = liveBars_->loop(mappedInput);
  if (event == ReaderBarsController::Event::ScopePressed) {
    if (liveLayoutOwed_ && liveBars_->appliesBeforeNextScope()) {
      liveLayoutOwed_ = false;
      if (applyLiveLayout()) return;
    }
    event = liveBars_->enterNextScope();
  }
  // The keys' events are the bars': left queued, the page turns would replay them once the bars close. Not drain():
  // that also drops the edges and touches the bars read.
  ButtonEventManager::ButtonEvent ev;
  while (buttonEvents.consumeEvent(ev)) {
  }
  if (liveBars_->takePageOwed()) {
    // The bars shrank: the page they uncovered comes back with them, in one refresh (liveOverlayPageDue).
    RenderLock lock(*this);
    liveOverlayPageOwed_ = true;
    // A chapter being built has its pass draw the page once (renderSectionBuildingPass): the one under the bars is
    // drawn again from the build, or what the bars left there stayed until the build was done.
    if (section && section->hasActiveBuild()) {
      buildDisplayedPage_ = -1;
      buildPageAskedFor_ = -1;
    }
  }
  switch (event) {
    case ReaderBarsController::Event::None:
      // The change the bars show goes in once their repaint is on its way (below), during its refresh.
      if (liveLayoutOwed_) {
        bool painted = false;
        {
          RenderLock lock(*this);
          painted = !liveOverlayStale_;
        }
        if (painted) {
          liveLayoutOwed_ = false;
          applyLiveLayout();
          return;
        }
      }
      // Idle: the build of a chapter laid out anew runs on under the bars. Not while a render pass holds the lock: the
      // loop would wait for it and take no input meanwhile. The look-ahead and the pre-render wait for the bars to
      // close (lookAheadMayRun, renderContents): the next change would throw their work away.
      if (!RenderLock::peek()) {
        stepPreviewPlace();
        serviceBackgroundWork();
      }
      return;
    case ReaderBarsController::Event::Redraw:
    case ReaderBarsController::Event::LayoutChanged: {
      RenderLock lock(*this);
      liveOverlayStale_ = true;
    }
      // A layout this chapter already has on the card goes in at once: its page loads in a moment and comes with the
      // bars in one refresh. Painting the bars first held that page behind their own refresh, 0.3 s (X4 Pro). Where the
      // chapter is laid out anew after all, for what the tab does not show, the build's pass paints them.
      if (event == ReaderBarsController::Event::LayoutChanged && liveLayoutChangeIsBuilt()) {
        liveLayoutOwed_ = false;
        applyLiveLayout();
        return;
      }
      // A change is applied after the bars showing it are painted: the new value is on the panel at once, and the
      // rebuild follows. Presses in between go in as one change.
      if (event == ReaderBarsController::Event::LayoutChanged) liveLayoutOwed_ = true;
      requestUpdate();
      return;
    case ReaderBarsController::Event::ScopePressed:  // became the scope's own event above
      return;
    case ReaderBarsController::Event::Closed:
      closeLiveBars();
      return;
  }
}

bool EpubReaderActivity::applyLiveLayout() {
  // No page owed for it here. Every value but the darkness lays the chapter out again, and that pass draws the page
  // (liveOverlayPageDue); the darkness only picks the gray levels, which the black and white page under the bars does
  // not draw (GfxRenderer's drawMaskFor2BitMode): it shows once they close. When the book opens again this reader is on
  // its way out, the bars with it (onExit).
  const LayoutApplied applied = applyReaderLayout(liveBars_->liveLayoutChange(), liveBars_->fontAtEntry());
  if (applied == LayoutApplied::BookReopens) return true;
  const bool stored = applied != LayoutApplied::NotStored;
  liveBars_->resync(effectiveLayoutValues().font, layoutSheetSizes(), globalLayoutValues(),
                    layoutValuesOf(offeredProfile_.settings), stored);
  if (!stored) {
    {
      RenderLock lock(*this);
      liveOverlayStale_ = true;
      liveMessageShown_ = true;
    }
    requestUpdate();
  }
  return false;
}

void EpubReaderActivity::closeLiveBars() {
  // A change still waiting for its bars to be painted goes in now, unless a font that waited carries every value in
  // the result (onReaderBarsClosed). True: the book opens again, the bars with it.
  if (liveLayoutOwed_) {
    liveLayoutOwed_ = false;
    if (!liveBars_->result().layoutChanged &&
        applyReaderLayout(liveBars_->liveLayoutChange(), liveBars_->fontAtEntry()) == LayoutApplied::BookReopens) {
      return;
    }
  }
  const ReaderBarsResult result = liveBars_->result();
  {
    RenderLock lock(*this);
    dismissLiveBars();
    // Anything staged under the bars (an image lane may arm a pre-render): the pass that takes them off is a Normal
    // one.
    dropStagedPageWork("Reader bars closing");
  }
  // The key or the tap that closed them is not the page's.
  buttonEvents.drain();
  onReaderBarsClosed(ActivityResult(result));
}

std::optional<ReaderLayout::TabState> EpubReaderActivity::owedLiveLayout() const {
  if (!liveBarsOpen() || !(liveLayoutOwed_ || liveBars_->layoutOwedAtClose())) return std::nullopt;
  return liveBars_->layoutTab();
}

void EpubReaderActivity::applyLiveBarsToggles() {
  if (!liveBarsOpen()) return;
  if (liveBars_->starOwed()) toggleStarOnCurrentPage();
  if (liveBars_->autoRotateOwed()) {
    SETTINGS.autoRotate = SETTINGS.autoRotate ? 0 : 1;
    settingsSaveOwed_ = true;
  }
}

void EpubReaderActivity::dismissLiveBars() {
  if (!liveBarsOpen()) return;
  liveBars_->end();
  liveBars_.reset();
  // Each change on the Layout sheet drew a whole page FAST, over the bars' black tab and button, and the page stays up
  // now for as long as it is read (X3, 2026-12-16: the sizes tried before showed through).
  if (std::exchange(liveLayoutChanged_, false) && HalCapabilities::halfRefreshIsGentle()) {
    forceHalfRefreshAfterPopup_ = true;
  }
  liveOverlayPageOwed_ = false;
  overlayLeftOnPanel_ = true;
  liveOverlayRedrawWhenBuilt_ = false;
  liveOverlayStale_ = false;
  liveMessageShown_ = false;
  liveLayoutOwed_ = false;
  builtLiveLayouts_ = {};
  builtLiveLayoutsNext_ = 0;
}

void EpubReaderActivity::noteLiveLayoutBuilt() {
  if (!liveBarsOpen() || !section || section->hasActiveBuild() || section->pageCount == 0 || sectionStale()) return;
  const ReaderLayoutValues values = effectiveLayoutValues();
  for (const BuiltLiveLayout& built : builtLiveLayouts_) {
    if (built.spine == currentSpineIndex && !ReaderLayout::laysOutDifferently(built.values, values)) return;
  }
  builtLiveLayouts_[builtLiveLayoutsNext_] = {values, currentSpineIndex};
  builtLiveLayoutsNext_ = static_cast<uint8_t>((builtLiveLayoutsNext_ + 1) % builtLiveLayouts_.size());
}

bool EpubReaderActivity::liveLayoutChangeIsBuilt() {
  const ReaderLayoutValues wanted = liveBars_->liveLayoutChange().values;
  // A change the page shows without a new layout (the darkness, most changes of scope) is not one: its bars repaint
  // alone.
  if (!ReaderLayout::laysOutDifferently(effectiveLayoutValues(), wanted)) return false;
  RenderLock lock(*this);
  if (previewTakesChanges()) return true;
  for (const BuiltLiveLayout& built : builtLiveLayouts_) {
    if (built.spine == currentSpineIndex && !ReaderLayout::laysOutDifferently(built.values, wanted)) return true;
  }
  return false;
}

bool EpubReaderActivity::liveBarsOpen() const { return liveBars_ != nullptr; }

bool EpubReaderActivity::liveOverlayOpen() const { return liveBarsOpen() || liveNote_ != nullptr; }

void EpubReaderActivity::drawLiveOverlay() {
  if (liveBarsOpen()) {
    liveBars_->draw();
  } else if (liveNote_) {
    liveNote_->draw();
  }
}

bool EpubReaderActivity::takesReaderControls() const { return !liveOverlayOpen(); }

bool EpubReaderActivity::takesButtonAction(const CrossPointSettings::BUTTON_ACTION action,
                                           MappedInputManager::Button /*button*/) const {
  // Only while the sheet takes the input: the live bars, when open, take it ahead of the sheet (loop()).
  return liveNote_ != nullptr && !liveBarsOpen() && FootnoteSheet::takesAction(action);
}

bool EpubReaderActivity::liveOverlayPageDue() const {
  if (liveOverlayPageOwed_ || liveMessageShown_) return true;
  switch (classifyRenderPass()) {
    case RenderPass::BuildSection:
      return true;
    case RenderPass::SectionBuilding: {
      // The page the build's pass would draw (renderSectionBuildingPass): the reader's, written and not drawn yet.
      const int target = section->currentPage;
      const bool built = navTarget.kind == NavigationTarget::Kind::Page && target >= 0 &&
                         target < static_cast<int>(section->activeBuildPageCount());
      return (built || previewShown()) && target != buildDisplayedPage_;
    }
    case RenderPass::Normal:
      return liveOverlayRedrawWhenBuilt_;
    case RenderPass::FinishedBook:
    case RenderPass::PreRender:
    case RenderPass::BufferDisplay:
      // A pre-render armed under the bars waits for them to close (closeLiveBars drops it).
      return false;
  }
  return false;
}

void EpubReaderActivity::paintLiveOverlay(RenderLock& lock) {
  // Nothing new to show: the pass came for the page (the build's end, a picture landing) and found none to draw.
  if (!liveOverlayStale_) return;
  liveOverlayStale_ = false;
  // The frame on the panel under them: displayBuffer() ends in a swap, so the write buffer is two frames behind. The
  // bars only grow over the page in a pass that paints them alone (a panel closing closes them, a switch to a shorter
  // one owes the page), so the rest of it is the page.
  // Where the display does not know that frame (its secondary lent to a build or the radio) the last push left it in
  // the write buffer, with no swap: a pre-render from before the overlay gave way to it there (openLiveBars,
  // suspendBackgroundWork), and one armed since waits for the bars to close (closeLiveBars drops it).
  renderer.restoreDisplayedFrame();
  drawLiveOverlay();
  // Started, then waited for without the lock, as a page is (renderContents): the loop task takes the bars' input and
  // applies the change they show (serviceLiveBars), and the build slices on where it can run through a refresh
  // (stepCurrentSectionBuild). Held through it, the lock kept the loop out for the whole refresh: 0.95 s on the X4 Pro.
  const HalDisplay::RefreshMode mode = overlayRefreshMode(HalDisplay::FAST_REFRESH);
  if (mode != HalDisplay::FAST_REFRESH) LOG_INF("ERS", "Live overlay: HALF, a picture's gray is on the glass under it");
  renderer.triggerDisplay(mode);
  notePageRefreshSent();
  lock.unlock();
  renderer.completeDisplay();
}

HalDisplay::RefreshMode EpubReaderActivity::overlayRefreshMode(const HalDisplay::RefreshMode mode) const {
  // The page's own HALF clears the gray a picture leaves for the page after it ("Refresh after image pages"); the bars
  // and the sheet are the same white over the same gray, and off, that setting leaves it there for both. Once the HALF
  // has gone out the gray is gone (notePageRefreshSent()), and the overlay's later passes are FAST: under it the page
  // goes out in black and white (uiOverPage()), so no gray comes back until it closes.
  return mode == HalDisplay::FAST_REFRESH && pictureGrayOnGlass_ && SETTINGS.halfRefreshAfterImagePage
             ? HalDisplay::HALF_REFRESH
             : mode;
}

HalDisplay::RefreshMode EpubReaderActivity::pictureRefreshMode(const HalDisplay::RefreshMode mode, const Page& page) {
  // The placeholder test stats each picture's cache, so only on a panel that asks.
  if (!renderer.picturesWantFullRefresh() || !page.hasImages() || uiOverPage()) return mode;
  const bool forceLoad = forceLoadLargeImages || !SETTINGS.largeImagePlaceholder;
  const bool showsPicture = !page.allImagesArePlaceholders(forceLoad, /*monochromeOutput=*/true);
  return ReaderUtils::pictureRefreshMode(renderer, mode, showsPicture, pagesUntilFullRefresh);
}

void EpubReaderActivity::notePageRefreshSent() {
  if (renderer.getLastRefreshMode() != HalDisplay::FAST_REFRESH) pictureGrayOnGlass_ = false;
}

void EpubReaderActivity::drawLiveOverlayOverPage(const Page& page, const int pageY, const bool redrawWhenBuilt) {
  if (!liveOverlayOpen()) return;
  if (liveBarsOpen()) liveBars_->fitToPage(page, getEffectiveReaderFontId(), pageY);
  drawLiveOverlay();
  liveOverlayStale_ = false;
  liveOverlayPageOwed_ = false;
  liveOverlayRedrawWhenBuilt_ = redrawWhenBuilt;
  noteLiveLayoutBuilt();
}

void EpubReaderActivity::onReaderBarsClosed(const ActivityResult& result) {
  using MenuAction = EpubReaderMenuActivity::MenuAction;
  {
    RenderLock lock(*this);
    oweBuildPageAfterOverlay();
  }
  const auto* bars = std::get_if<ReaderBarsResult>(&result.data);
  if (bars && bars->starToggled) onReaderMenuConfirm(MenuAction::STAR_PAGE);
  if (bars && bars->autoRotateToggled) {
    SETTINGS.autoRotate = SETTINGS.autoRotate ? 0 : 1;
    SETTINGS.saveToFile();
  }
  // The Layout sheet's values before anything else: the book may be laid out again with them, or opened again. They
  // come only with a font that waited, and that one is stored once: there is no font of the entry to go back to.
  if (bars && bars->layoutChanged && applyReaderLayout(bars->layout, nullptr) == LayoutApplied::BookReopens) {
    using Action = ReaderBarsResult::Action;
    if (bars->action == Action::Exit) {
      onReaderMenuConfirm(MenuAction::GO_HOME);
    } else if (bars->action != Action::None) {
      ReaderBarsResult rest;
      rest.action = bars->action;
      rest.orientation = bars->orientation;
      afterReopen_.then = [rest](EpubReaderActivity& reader) { reader.onReaderBarsClosed(ActivityResult(rest)); };
    }
    return;
  }
  // Every path below draws the page afresh, or puts another screen up: the bars covered parts of it and kept no copy.
  if (!bars) {
    requestUpdate();
    return;
  }
  switch (bars->action) {
    case ReaderBarsResult::Action::None:
      requestUpdate();
      return;
    case ReaderBarsResult::Action::Contents:
      onReaderMenuConfirm(MenuAction::SELECT_CHAPTER);
      return;
    case ReaderBarsResult::Action::More:
      openReaderMenu();
      return;
    case ReaderBarsResult::Action::PrevChapter:
      onButtonAction(CrossPointSettings::BTN_PREV_SECTION, 0);
      requestUpdate();
      return;
    case ReaderBarsResult::Action::NextChapter:
      onButtonAction(CrossPointSettings::BTN_NEXT_SECTION, 0);
      requestUpdate();
      return;
    case ReaderBarsResult::Action::GoToPercent:
      onReaderMenuConfirm(MenuAction::GO_TO_PERCENT);
      return;
    case ReaderBarsResult::Action::Exit:
      onReaderMenuConfirm(MenuAction::GO_HOME);
      return;
    case ReaderBarsResult::Action::BookInfo:
      onReaderMenuConfirm(MenuAction::BOOK_INFO);
      return;
    case ReaderBarsResult::Action::StarredPages:
      onReaderMenuConfirm(MenuAction::STARRED_PAGES);
      return;
    case ReaderBarsResult::Action::PrintedPage:
      onReaderMenuConfirm(MenuAction::GO_TO_PRINTED_PAGE);
      return;
    case ReaderBarsResult::Action::Search:
      openBookSearch();
      return;
    case ReaderBarsResult::Action::Orientation:
      turnByHand(bars->orientation);
      requestUpdate();
      return;
    case ReaderBarsResult::Action::SyncPull:
      onReaderMenuConfirm(MenuAction::PULL_REMOTE);
      return;
    case ReaderBarsResult::Action::SyncPush:
      onReaderMenuConfirm(MenuAction::PUSH_LOCAL);
      return;
    case ReaderBarsResult::Action::Light:
#if CP_TOUCH_UI
      // The page first: the drawer composites over the frame on the panel
      // (ActivityManager::dispatchLightPanelGesture()), which still holds the bars, and redrawVisibleFrame() gives
      // back that frame, bars and all. Without this the tab bar stayed under the drawer (T5S3).
      requestUpdateAndWait();
      activityManager.requestLightPanel();
#else
      requestUpdate();
#endif
      return;
  }
}

void EpubReaderActivity::openBookSearch(std::string startQuery) {
  if (!epub) return;
  {
    RenderLock lock(*this);
    // A new search starts at this page; the list of one still open (its hint strip's Confirm) keeps its own start.
    if (!search_ || !startQuery.empty()) {
      if (!search_) search_ = makeUniqueNoThrow<BookSearchSession>();
      if (!search_) {
        LOG_ERR("ERS", "Book search: no memory for its session");
        return;
      }
      search_->hitsPath = epub->getCachePath() + "/search.bin";
      search_->originSpine = static_cast<uint16_t>(std::max(0, currentSpineIndex));
      search_->originOffset = readingOffset().value_or(0);
      search_->current = -1;
      search_->originSaved = false;
    }
  }
  // As for the dictionary: the search reads the book chapter by chapter and wants the heap a look-ahead section holds.
  suspendBackgroundWork();
  startActivityForResult(
      std::make_unique<BookSearchActivity>(renderer, mappedInput, epub, *search_, std::move(startQuery)),
      [this](const ActivityResult& result) { onBookSearchClosed(result); });
}

void EpubReaderActivity::onBookSearchClosed(const ActivityResult& result) {
  resumeBackgroundWork();
  const auto* chosen = result.isCancelled ? nullptr : std::get_if<BookSearchResult>(&result.data);
  if (chosen != nullptr && search_ && chosen->hit >= 0 && static_cast<size_t>(chosen->hit) < search_->count) {
    showSearchHit(chosen->hit);
    return;
  }
  // Back from the list: a hit still shown keeps its strip; with none, the search is over.
  if (search_ && search_->current < 0) {
    closeBookSearch();
    return;
  }
  requestUpdate();
}

void EpubReaderActivity::showSearchHit(const int index) {
  if (!search_ || index < 0) return;
  BookSearch::Hit hit;
  if (!search_->hit(static_cast<size_t>(index), hit)) {
    LOG_ERR("ERS", "Search hit %d could not be read from %s", index + 1, search_->hitsPath.c_str());
    return;
  }
  {
    RenderLock lock(*this);
    // Back from the search returns to where the reader was before its first hit.
    if (!search_->originSaved) search_->originSaved = pushLinkOrigin();
    search_->current = index;
    placeWasAskedFor();
    navTarget = NavigationTarget::makeVisibleOffset(hit.offset, 0);
    currentSpineIndex = hit.spine;
    section.reset();
  }
  LOG_DBG("ERS", "Search hit %d/%u: spine %u, offset %u", index + 1, static_cast<unsigned>(search_->count), hit.spine,
          static_cast<unsigned>(hit.offset));
  requestUpdate();
}

void EpubReaderActivity::closeBookSearch() {
  if (!search_) return;
  // The hits' file goes with the search.
  Storage.remove(search_->hitsPath.c_str());
  {
    RenderLock lock(*this);
    search_.reset();
  }
  // The strip goes with the search: a tap where it was is the page's again.
  ButtonHintStrip::invalidate();
  requestUpdate();
}

bool EpubReaderActivity::handleBookSearchKey(const ButtonEventManager::ButtonEvent& ev) {
  if (!bookSearchShown() || ev.type != ButtonEventManager::PressType::Short) return false;
  switch (ev.button) {
    case MappedInputManager::Button::Back:
      closeBookSearch();
      return true;
    case MappedInputManager::Button::Confirm:
      openBookSearch();
      return true;
    case MappedInputManager::Button::Left:
      if (search_->current > 0) showSearchHit(search_->current - 1);
      return true;
    case MappedInputManager::Button::Right:
      if (static_cast<size_t>(search_->current) + 1 < search_->count) showSearchHit(search_->current + 1);
      return true;
    default:
      return false;
  }
}

void EpubReaderActivity::drawBookSearchOverlay(const Page& page, const int marginLeft, const int contentTop) const {
  if (!bookSearchShown()) return;
  const int fontId = getEffectiveReaderFontId();
  const GfxRenderer::Orientation held = renderer.getHeldOrientation();
  const int screenW = renderer.getScreenWidth(held);
  const int screenH = renderer.getScreenHeight(held);
  const bool vertical = page.isVertical();
  const turnedframe::Offsets origin =
      vertical ? turnedframe::contentOffsets(screenW, marginLeft, contentTop, page.verticalBlockExtent)
               : turnedframe::Offsets{marginLeft, contentTop};
  // The page's words in reading order, each numbered: fn(line, word index in its block, its place on the line, number).
  constexpr uint16_t kMaxWords = 1024;
  const auto forEachWord = [&](auto&& fn) {
    uint16_t number = 0;
    page.forEachTextLine(renderer, fontId, origin.x, origin.y, [&](const PageTextLine& line) {
      const TextBlock& block = line.block;
      uint16_t order[TextBlock::kMaxOrderedWords];
      const bool ordered = block.hasLogicalOrder() && block.wordCount() <= TextBlock::kMaxOrderedWords;
      if (ordered) block.readingOrder(order);
      for (uint16_t k = 0; k < block.wordCount() && number < kMaxWords; ++k) {
        fn(line, ordered ? order[k] : k, k, number++);
      }
    });
  };
  // Which of them a match covers. The words are folded as the search folds the book, a space between two that are not
  // glued, so a match runs over several words as it did in the book. A line ending in a hyphen runs on into the next
  // one, the hyphen dropped: a hyphenated word was found whole. Not into the next cell of a table.
  uint8_t outlined[kMaxWords / 8] = {};
  const BookSearch::Pattern pattern(search_->query);
  if (!pattern.empty()) {
    BookSearch::Matcher matcher(pattern, search_->wholeWords);
    const auto found = [&outlined](const uint32_t first, const uint32_t last) {
      for (uint32_t w = first; w <= last && w < kMaxWords; ++w) outlined[w / 8] |= static_cast<uint8_t>(1u << (w % 8));
    };
    bool joinNext = false;
    forEachWord([&](const PageTextLine& line, const uint16_t i, const uint16_t place, const uint16_t number) {
      const TextBlock& block = line.block;
      if (place == 0 && line.start != PageTextLine::Start::Follows) joinNext = false;
      if (number > 0 && !joinNext && !block.wordContinues(i)) matcher.push(' ', number - 1u, found);
      joinNext = false;
      const char* text = block.wordText(i);
      size_t length = block.wordTextLen(i);
      if (place + 1 == block.wordCount() && length > 1 && text[length - 1] == '-') {
        --length;
        joinNext = true;
      }
      const auto* p = reinterpret_cast<const unsigned char*>(text);
      const auto* const end = p + length;
      while (p < end) {
        uint32_t folded[2];
        const size_t n = utf8BookSearchFold(utf8NextCodepoint(&p), folded);
        for (size_t f = 0; f < n; ++f) matcher.push(folded[f], number, found);
      }
    });
    matcher.end(found);
  }
  // One outline round each run of covered words on a line, in the reader's frame.
  const TextBlock* runLine = nullptr;
  int left = INT_MAX;
  int top = INT_MAX;
  int right = INT_MIN;
  int bottom = INT_MIN;
  const auto closeRun = [&] {
    WordOutlineBox outline;
    if (runLine != nullptr && left < right &&
        wordOutlineBox(left, top, right - left, bottom - top, screenW, screenH, outline)) {
      renderer.drawRect(outline.x, outline.y, outline.width, outline.height, true);
    }
    runLine = nullptr;
    left = top = INT_MAX;
    right = bottom = INT_MIN;
  };
  forEachWord([&](const PageTextLine& line, const uint16_t i, uint16_t, const uint16_t number) {
    if ((outlined[number / 8] & (1u << (number % 8))) == 0) {
      closeRun();
      return;
    }
    if (runLine != &line.block) closeRun();
    runLine = &line.block;
    const TextBlock::WordBox content = line.block.wordBox(renderer, i, fontId, line.x, line.y);
    if (content.width <= 0 || content.height <= 0) return;
    turnedframe::Rect box{content.x, content.y, content.width, content.height};
    if (vertical) box = turnedframe::toReader(screenW, box);
    left = std::min(left, static_cast<int>(box.x));
    top = std::min(top, static_cast<int>(box.y));
    right = std::max(right, static_cast<int>(box.x + box.width));
    bottom = std::max(bottom, static_cast<int>(box.y + box.height));
  });
  closeRun();
  // The strip: the previous and the next hit, the list (this hit's place in it), and Back, which ends the search.
  char place[24];
  snprintf(place, sizeof(place), "%d/%u%s", search_->current + 1, static_cast<unsigned>(search_->count),
           search_->full() ? "+" : "");
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), place, tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

ReaderLayoutValues EpubReaderActivity::layoutValuesOf(const BookReaderSettings& settings) {
  ReaderLayoutValues values;
  // The book's own fonts while Publisher Fonts apply to it and no family was chosen for it; else its family's option.
  const bool bookFonts = settings.publisherFonts() != CrossPointSettings::PUBLISHER_FONTS_OFF && !settings.hasOwnFont();
  const int option = fontFamilyOptionForOverrides(settings.own.fontFamilyOverride, settings.own.sdFontFamilyOverride);
  values.font = bookFonts ? 0 : static_cast<uint16_t>(1 + (option >= 0 ? option : fontFamilyOptionForBase(settings)));
  values.fontSize = static_cast<uint8_t>(settings.value(Field::FontSize));
  values.lineSpacing = static_cast<uint8_t>(settings.value(Field::LineSpacing));
  values.marginHorizontal = static_cast<uint8_t>(settings.value(Field::MarginHorizontal));
  values.extraParagraphSpacing = settings.value(Field::ExtraParagraphSpacing) != 0;
  values.paragraphAlignment = static_cast<uint8_t>(settings.value(Field::ParagraphAlignment));
  values.hyphenation = settings.value(Field::Hyphenation) != 0;
  values.textDarkness = static_cast<uint8_t>(settings.value(Field::TextDarkness));
  values.fontWeight = static_cast<uint8_t>(settings.value(Field::FontWeight));
  values.wordSpacing = static_cast<uint8_t>(settings.value(Field::WordSpacing));
  values.letterSpacing = static_cast<uint8_t>(settings.value(Field::CharacterSpacing));
  values.embeddedStyle = settings.value(Field::EmbeddedStyle) != 0;
  return values;
}

namespace {
// The open book is drawn in a Noto family, as its font has none of its script (SdCardFontSystem::selectLanguageFamily).
bool languageFontStandsIn() { return sdFontSystem.languageFamily()[0] != '\0'; }
}  // namespace

EpubReaderActivity::LayoutApplied EpubReaderActivity::applyReaderLayout(const ReaderLayoutChange& change,
                                                                        std::optional<ScopeFont>* const fontAtEntry) {
  if (!epub) return LayoutApplied::Done;
  const LaidOutWith before{settings_, effectiveLayoutValues(), settings_.publisherFonts(), languageFontStandsIn()};
  const bool stored = storeReaderLayout(change, fontAtEntry);
  const ReaderLayoutValues after = effectiveLayoutValues();
  if (after.textDarkness != before.values.textDarkness) renderer.setTextDarkness(after.textDarkness);
  const Relayout relayout = relayoutAfter(before, settings_, after);
  // Only a page laid out alone under the bars goes up before its settings are saved (relayoutWithChangedSettings).
  if (relayout == Relayout::None || !liveBarsOpen()) saveOwedSettings();
  const bool reopens = relayout != Relayout::None &&
                       relayoutWithChangedSettings(!before.values.embeddedStyle && after.embeddedStyle,
                                                   relayout == Relayout::PageFirst ? &before.values : nullptr);
  if (!reopens) requestUpdate();
  // Over whatever comes next: the bars may be closing to open another screen, or the book again.
  if (!stored) {
    ToggleNotice::showMessage(tr(STR_PROFILE_SAVE_FAILED), ToggleNotice::Stays::MustBeSeen, /*afterFrame=*/true);
  }
  if (reopens) return LayoutApplied::BookReopens;
  return stored ? LayoutApplied::Done : LayoutApplied::NotStored;
}

bool EpubReaderActivity::storeReaderLayout(ReaderLayoutChange change, std::optional<ScopeFont>* const fontAtEntry) {
  LayoutFont font;
  if (change.values.font > 0) {
    fontFamilyOverridesForOption(static_cast<uint16_t>(change.values.font - 1), font.family, font.card);
  }
  BookReaderSettings& profiled = offeredProfile_.settings;
  const bool standsIn = change.takesFontOfBase() ? sdFontSystem.languageFamilyStandsInFor(profiled.baseSdFontFamily())
                                                 : languageFontStandsIn();
  const auto storesWith = [&](const ReadingProfile* const onCard) {
    return storesFor(change, font, settings_, offeredProfile_, onCard, standsIn, fontAtEntry);
  };
  LayoutStores stores;
  bool profileKept = true;
  if (change.scope == LayoutScope::Profile && change.toStore() != 0) {
    // Into the values the card has: `profiled` has lost the name of a font that is not there.
    ReadingProfiles profiles = ReadingProfiles::load();
    const ReadingProfile* const onCard = profiles.find(profiled.profileId);
    profileKept = onCard != nullptr;
    if (profileKept) {
      stores = storesWith(onCard);
      ReadingProfile changed = *onCard;
      changed.values = stores.profile;
      profileKept = !stores.writeProfile || profiles.update(changed) == ReadingProfiles::Change::Ok;
    }
    if (profileKept) {
      BookReaderOverrides pick;
      pick.profileOverride = static_cast<int8_t>(profiled.profileId);
      profiled = bookReaderSettings(std::move(pick), profiles, profiled.traits);
      profiled.own = {};
    } else {
      LOG_ERR("ERS", "Layout tab: profile %u could not be written", static_cast<unsigned>(profiled.profileId));
      change.pressed = 0;  // the scope is entered all the same: the page shows the profile as it is
      stores = storesWith(nullptr);
    }
  } else {
    stores = storesWith(nullptr);
  }

  BookReaderSettings next = change.scope == LayoutScope::AllBooks ? withoutProfile(settings_) : profiled;
  next.own = std::move(stores.own);
  saveOwnSettings(next);
  static constexpr const char* kScope[] = {"this book", "all books", "profile"};
  LOG_INF("ERS", "Layout tab: %s, pressed 0x%x, size %u, line step %u, margin %u",
          kScope[static_cast<uint8_t>(change.scope)], static_cast<unsigned>(change.pressed),
          static_cast<unsigned>(change.values.fontSize), static_cast<unsigned>(change.values.lineSpacing),
          static_cast<unsigned>(change.values.marginHorizontal));
  {
    // The render task reads the font names in there. onExit() comes here with the lock held, and it is not recursive.
    std::optional<RenderLock> lock;
    if (!RenderLock::heldByCurrentTask()) lock.emplace();
    if (stores.writeGlobals) setGlobalReaderValues(stores.globals);
    settings_ = std::move(next);
  }
  if (stores.writeGlobals) settingsSaveOwed_ = true;
  return profileKept;
}

void EpubReaderActivity::saveSettingsOncePageIsUp() {
  if (!settingsSaveOwed_) return;
  {
    // Try, never wait: a pass that holds the lock is drawing that page. Not through its refresh either, where the card
    // shares the panel's bus (loop(), the page's own save).
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock() || liveOverlayPageOwed_ || liveOverlayStale_ || isUpdateSuperseded() ||
        renderer.isRefreshPending()) {
      return;
    }
  }
  saveOwedSettings();
}

void EpubReaderActivity::saveOwedSettings() {
  if (!settingsSaveOwed_.exchange(false)) return;
  if (!SETTINGS.saveToFile()) LOG_ERR("ERS", "Layout tab: the settings could not be saved");
}

void EpubReaderActivity::onButtonAction(const CrossPointSettings::BUTTON_ACTION action,
                                        const uint8_t pagesTurnedAhead) {
  carryOutButtonAction(action, pagesTurnedAhead);
  // Its screen, over the live bars, gave way to a change that opens the book again: it opens over the new page.
  if (std::exchange(afterReopen_.screenGaveWay, false)) {
    afterReopen_.then = [action](EpubReaderActivity& reader) { reader.onButtonAction(action, 0); };
  }
}

void EpubReaderActivity::carryOutButtonAction(const CrossPointSettings::BUTTON_ACTION action,
                                              const uint8_t pagesTurnedAhead) {
  using BA = CrossPointSettings::BUTTON_ACTION;
  // The sheet open: only its page turns come here (takesButtonAction), and they turn the note, not the book.
  if (liveNote_) {
    if (FootnoteSheet::takesAction(action)) serviceLiveNote(action);
    return;
  }
  switch (action) {
    case BA::BTN_PAGE_FORWARD:
      pageTurn(true);
      break;
    case BA::BTN_PAGE_BACK:
      pageTurn(false);
      break;
    case BA::BTN_PAGE_FORWARD_10:
      jumpPages(true, 10 - pagesTurnedAhead, pagesTurnedAhead > 0);
      break;
    case BA::BTN_PAGE_BACK_10:
      jumpPages(false, 10 - pagesTurnedAhead, pagesTurnedAhead > 0);
      break;
    case BA::BTN_STAR_PAGE: {
      RenderLock lock(*this);
      toggleStarOnCurrentPage();
    } break;
    case BA::BTN_DICTIONARY:
      openDictionary();
      break;
    case BA::BTN_FOOTNOTES:
      if (!currentPageFootnotes.empty()) {
        if (currentPageFootnotes.size() == 1) {
          followLink(0);
        } else {
          openFootnoteList();
        }
      }
      break;
    case BA::BTN_OPEN_TOC:
      if (epub) {
        int spineIdx;
        int tocIdx;
        {
          RenderLock lock(*this);
          spineIdx = currentSpineIndex;
          tocIdx = chapterAtReader().value_or(shownTocIndex());
        }
        ReaderUtils::enforceExitFullRefresh(renderer);
        startActivityForResult(std::make_unique<EpubReaderChapterSelectionActivity>(renderer, mappedInput, epub,
                                                                                    epub->getPath(), spineIdx, tocIdx),
                               [this](const ActivityResult& result) {
                                 if (result.isCancelled) return;
                                 // See the matching comment in onReaderMenuConfirm's SELECT_CHAPTER
                                 // case: the override armed before launch was already consumed by
                                 // the chapter list's own paint, so arm a fresh one for the resumed page.
                                 ReaderUtils::enforceExitFullRefresh(renderer);
                                 RenderLock lock(*this);
                                 const int entry = std::get<ChapterResult>(result.data).tocIndex;
                                 jumpToChapter(ChapterJump::toEntry(*epub, currentSpineIndex, section.get(), entry));
                               });
      }
      break;
    case BA::BTN_NEXT_SECTION:
    case BA::BTN_PREV_SECTION: {
      const bool forward = (action == BA::BTN_NEXT_SECTION);
      {
        RenderLock lock(*this);
        const auto entry = chapterAtReader();
        const bool restToCome = heldLayout_ || secondTry_.owed(currentSpineIndex);
        const auto jump = entry ? ChapterJump::toNeighbour(*epub, currentSpineIndex, section.get(), navTarget, *entry,
                                                           forward, restToCome)
                                : std::nullopt;
        if (!jump) {
          // As a page turn then (stepPageStateLocked): from a chapter that is not the reader's it led to a wrong one.
          LOG_DBG("ERS", "Section step ignored: the reader's chapter in spine %d is not known", currentSpineIndex);
          break;
        }
        // Deliberate chapter jump: arm a HALF refresh for the next displayed screen, exactly like the
        // other deliberate jumps (percent / TOC / footnote / reader exit). The indexing popup consumes
        // this override so hasRefreshOverridePending() reads true there, which arms
        // forceHalfRefreshAfterPopup_; the first page of the target chapter then paints HALF instead of
        // a FAST differential. Without it, the dramatic previous-chapter -> new-chapter transition
        // under-drives on X4 and the previous chapter's text ghosts through the new page.
        ReaderUtils::enforceExitFullRefresh(renderer);
        jumpToChapter(*jump);
      }
      requestUpdate();
      break;
    }
    case BA::BTN_EXIT_READER:
      ReaderUtils::enforceExitFullRefresh(renderer);
      if (tryAutoPushOnClose()) break;
      finish();
      break;
    case BA::BTN_READER_MENU:
      if (epub) {
        openReaderMenu();
      }
      break;
    case BA::BTN_READER_BARS:
      // Live bars run inside the reader, which still gets the actions: a second press would stack a second set.
      if (!liveBarsOpen()) openReaderBars();
      break;
    case BA::BTN_TOGGLE_BIONIC_READING:
      if (epub) {
        BookReaderOverrides next = settings_.own;
        next.bionicReadingOverride = static_cast<int8_t>(getEffectiveBionicReading() ? 0 : 1);
        applyBookReaderOverrides(std::move(next));
        // No ToggleNotice: the page laid out again shows it (#930).
        requestUpdate();
      }
      break;
    case BA::BTN_NEXT_PROFILE:
      pickNextProfile();
      break;
    case BA::BTN_CYCLE_FONT_SIZE:
      if (epub) {
        const auto current = static_cast<uint8_t>(settings_.value(Field::FontSize));
        const ReaderSizeList sizes = sdFontSystem.sizeListFor(bookSdFontFamily(settings_));
        BookReaderOverrides changed = settings_.own;
        changed.fontSizeOverride = static_cast<int8_t>(sizes.next(current));
        applyBookReaderOverrides(std::move(changed));
        requestUpdate();
      }
      break;
    case BA::BTN_FONT_SIZE_SMALLER:
    case BA::BTN_FONT_SIZE_LARGER:
      if (epub) {
        const auto current = static_cast<uint8_t>(settings_.value(Field::FontSize));
        const ReaderSizeList sizes = sdFontSystem.sizeListFor(bookSdFontFamily(settings_));
        const uint8_t next = sizes.step(current, action == BA::BTN_FONT_SIZE_LARGER ? 1 : -1);
        // Clamped at both ends, so at the limit this is a no-op -- don't pay for a repaginate and a
        // full repaint to show the same page again. Compared with the size SHOWN, not the one
        // stored: a stored size the family does not offer is drawn as its nearest, and "smaller"
        // from there can land on that same size.
        if (next != sizes.snap(current)) {
          BookReaderOverrides changed = settings_.own;
          changed.fontSizeOverride = static_cast<int8_t>(next);
          applyBookReaderOverrides(std::move(changed));
          requestUpdate();
        }
      }
      break;
    case BA::BTN_CYCLE_ORIENTATION:
    case BA::BTN_CYCLE_ORIENTATION_BACK:
      if (epub) {
        // + COUNT before the modulo so the reverse step stays positive: the
        // operands are promoted to int and (0 - 1) % 4 is -1, not 3.
        const int step = action == BA::BTN_CYCLE_ORIENTATION_BACK ? CrossPointSettings::ORIENTATION_COUNT - 1 : 1;
        const uint8_t nextOrientation =
            static_cast<uint8_t>((SETTINGS.orientation + step) % CrossPointSettings::ORIENTATION_COUNT);
        turnByHand(nextOrientation);
        requestUpdate();
      }
      break;
    case BA::BTN_KOREADER_SYNC:
      if (epub) {
        if (const auto why = SyncKey::refusal(epub->hasSyncPositions(), KOREADER_STORE.hasCredentials())) {
          showNoSyncNotice(*why);
        } else {
          launchKOReaderSync(SyncLaunchMode::COMPARE);
        }
      }
      break;
    case BA::BTN_QUICK_OVERRIDES:
      if (epub) {
        openQuickOverrides();
      }
      break;
    case BA::BTN_AUTO_PAGE_TURN:
      // At the interval the reader menu last set; Confirm or Back stops it as well (loop()).
      if (automaticPageTurnActive) {
        stopAutomaticPageTurn();
      } else {
        toggleAutoPageTurn(SETTINGS.autoTurnSeconds);
      }
      // The status bar shows the turn while it runs, and its band may lay the page out again.
      requestUpdate();
      ToggleNotice::show(StrId::STR_AUTO_PAGE_TURN, automaticPageTurnActive, /*afterFrame=*/true);
      break;
    default:
      break;
  }
}

bool EpubReaderActivity::handleForcedRefresh(const HalDisplay::RefreshMode mode) {
  // Re-display the CURRENT page to clear ghosting — do NOT raw displayBuffer() (the
  // framebuffer may hold a Background-A pre-render of the *next* page, which would look
  // like a page turn). Clear the pre-render flags so classifyRenderPass() picks a Normal
  // render of the current page, request the forced mode for that render, and re-render.
  {
    RenderLock lock(*this);
    pendingPreRender = false;
    usePreRenderedBuffer = false;
    preRenderedPage.ready = false;
    preRenderedPlanesStaged_ = false;
    forceRefreshModeNextRender_ = static_cast<int8_t>(mode);
    // Under the live bars too: the page and the bars over it.
    if (liveOverlayOpen()) liveOverlayPageOwed_ = true;
  }
  requestUpdate();
  return true;
}
