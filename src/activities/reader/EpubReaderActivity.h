#pragma once

#include <BookCache.h>
#include <BuildArena.h>
#include <Epub.h>
#include <Epub/FootnoteEntry.h>
#include <Epub/LineSpacing.h>
#include <Epub/Section.h>
#include <Epub/blocks/DecodeFailures.h>
#include <ScratchLend.h>

#include <array>
#include <atomic>
#include <optional>

#include "AaSettle.h"
#include "BookReaderSettings.h"
#include "BookSearchSession.h"
#include "BookmarkStore.h"
#include "BuildPageGray.h"
#include "BuildThroughGate.h"
#include "ChapterBounds.h"
#include "ChapterJump.h"
#include "ChapterPageSpan.h"
#include "ChapterRebuilds.h"
#include "CrossPointState.h"
#include "CutChapterNote.h"
#include "DiagnosticScreens.h"  // ENABLE_BENCHMARKS: the reader menu's Render Benchmark
#include "EpubLinkBackStack.h"
#include "EpubNavigationTarget.h"
#include "EpubProgressRecord.h"
#include "EpubReaderMenuActivity.h"
#include "GlobalBookmarkIndex.h"
#include "ImageMemoryLadder.h"
#include "InputFirst.h"
#include "KOReaderAutoSync.h"
#include "KOReaderSyncWorker.h"
#include "LaneBeforeBuild.h"
#include "LookAheadGate.h"
#include "LookAheadPause.h"
#include "OpenBookkeeping.h"
#include "PackOffer.h"
#include "PageGrayPass.h"
#include "ProgressMapper.h"
#include "ReaderUtils.h"
#include "ReadingPace.h"
#include "ReadingProfileChoice.h"
#include "SavedPercent.h"
#include "TxtStateMigration.h"
#include "UnreadPlace.h"
#include "activities/Activity.h"
#include "components/themes/BaseTheme.h"
#include "components/themes/TapTargets.h"

class ReaderBarsController;
class FootnoteSheet;
struct LayoutPreview;
namespace ReaderLayout {
struct TabState;
}

class EpubReaderActivity final : public Activity {
  // Reader can launch sync in several UX modes:
  // - COMPARE: legacy chooser (apply/upload) for power users.
  // - PULL_REMOTE / PUSH_LOCAL: direct one-step actions from menu entries.
  // - AUTO_PUSH: silent push on reader exit; skips when remote is already ahead.
  // Keeping this split in the caller avoids branching on menu semantics deep
  // inside generic reader state handling.
  enum class SyncLaunchMode {
    COMPARE,
    PULL_REMOTE,
    PUSH_LOCAL,
    AUTO_PUSH,
  };

  // Explicit spine/page/path override for launchKOReaderSync(), used when pushing progress from
  // the finished-book flow: by the time that flow runs, currentSpineIndex already points past the
  // last spine (see classifyRenderPass()'s FinishedBook check / the RowModel::Action::OpenNext
  // handler at end-of-book), so the live currentSpineIndex/section state no longer describes a
  // position to sync. Callers pass the last valid spine/page/pageCount they already computed
  // for the progress.bin write at finish. No paragraph/XPath hint is available for this
  // position, so mapping falls back to the same percentage-based estimate used for any position
  // without a LUT match — see docs/contributing/koreader-synchronization.md.
  // bookPath overrides epub->getPath(): the finished-book flow may have already moved the file to
  // /COMPLETED (SETTINGS.moveFinishedBooksToCompleted) before requesting the sync, and the live
  // `epub` object's path member does not follow a rename made outside of it. Empty means
  // "use epub->getPath() as before".
  struct SyncPositionOverride {
    int spineIndex;
    int page;
    int pageCount;
    std::string bookPath;
  };

  // Where launchKOReaderSync() should land once the sync (and the reboot it triggers to reclaim
  // WiFi-session heap fragmentation) completes — see KOReaderSyncPostAction in CrossPointState.h.
  // `target` is the book path (OpenBook) or OPDS author (OpdsSearch); unused otherwise. Deliberately
  // no default member initializer on `action` (KOReaderSyncPostAction::Reader == 0 covers it via
  // plain value-init) — one triggers a "required before the end of its enclosing class" error from
  // launchKOReaderSync()'s own `= SyncPostAction()` default argument, since that argument appears
  // textually before EpubReaderActivity (the enclosing class of this nested struct) is complete.
  struct SyncPostAction {
    KOReaderSyncPostAction action;
    std::string target;
  };

  // Where to land once the target section is loaded (EpubNavigationTarget.h).
  using NavigationTarget = EpubNavigationTarget;

  // Phase lifecycle for memory management at chapter boundaries.
  // READING:      normal state — section loaded
  // PRECOMPILING: a section build is running
  enum class ReaderPhase : uint8_t { READING, PRECOMPILING };
  ReaderPhase readerPhase_ = ReaderPhase::READING;

  // One render() invocation services exactly one of these passes. The pass is
  // selected from the pending flags + reader state at entry by classifyRenderPass();
  // render() then dispatches to the matching helper. Replaces the former in-line
  // ladder of isPreRenderPass / isBufferDisplayPass / !section bool checks.
  enum class RenderPass : uint8_t {
    FinishedBook,     // currentSpineIndex == spineCount: hand off to FinishedBookActivity
    PreRender,        // Background A: render next page content into the framebuffer only
    BufferDisplay,    // fast page-turn: framebuffer already holds content; add status bar + flush
    BuildSection,     // no section loaded → build/load the cache, then render normally
    SectionBuilding,  // current section is being built incrementally (Background-C): draw the
                      // requested page from the in-progress LUT, or an "Indexing" popup if it
                      // isn't built yet. The build itself runs on the loop task, not here.
    Normal,           // section present → load page, render, display
  };

  // Resolved screen geometry for one render pass: oriented + padded margins and the
  // derived viewport. Computed once at the top of render() and threaded into the pass
  // helpers so each helper takes one struct instead of six loose ints.
  struct RenderLayout {
    int marginTop = 0;
    int marginRight = 0;
    int marginBottom = 0;
    int marginLeft = 0;
    uint16_t viewportWidth = 0;
    uint16_t viewportHeight = 0;
  };

  std::shared_ptr<Epub> epub;
  // Build scratch backed by the borrowed secondary framebuffer (see the Background-C
  // release site). Handed to section->setExternalBuildScratch() so build allocations
  // land inside the lent block instead of the heap — nothing can allocate in the region,
  // so the return can never fail on a fragmented hole. Declared BEFORE `section`: the
  // section (whose in-flight build releases into this arena) must destroy first.
  std::unique_ptr<BuildArena> buildScratch_;
  // True while the secondary framebuffer is lent to buildScratch_ (borrowed, not freed).
  // Gates the returnSecondaryBuffer() path in recoverSecondaryBufferIfNeeded()/onExit.
  bool secondaryBorrowed_ = false;
  // True when the CURRENT holder of that borrow is Background-B rather than Background-C.
  // The two have opposite lifetimes: C's borrow lasts until its build ends (the reader is
  // waiting on it and has no AA to lose), while B's is pure look-ahead and must be handed
  // back the moment the reader needs the buffer again — AA is gated on a resident secondary
  // (see renderContents), so a borrow held across a page turn silently renders it BW.
  // Ownership transfers to C (this clears, secondaryBorrowed_ stays) when buildSection()
  // adopts B's in-flight section on a consecutive boundary cross.
  bool backgroundBorrowActive_ = false;
  std::unique_ptr<Section> section = nullptr;
  int currentSpineIndex = 0;
  // Where to land when this section is (re)built. INVARIANT: while a section is loaded this
  // names the page currently on screen, not the page the section was entered at — see
  // anchorNavTargetToCurrentPage().
  NavigationTarget navTarget;
  int pagesUntilFullRefresh =
      1;  // initialized to freq in onEnter(); 1 triggers HALF on first render if somehow not reset
  unsigned long lastPageTurnTime = 0UL;
  unsigned long pageTurnDuration = 0UL;
  // The reader's pace, for the wait before an inline gray pass (AaSettle). turnGapMs_: how long after the turn before
  // it the last page turn was asked for, until the render pass that answers it takes it as passTurnGapMs_; kNoTurn for
  // a pass no page turn asked for. turnAskedMs_: when loop() read the turn it is about to make (0: none), and
  // lastTurnAskedMs_ the turn before. inlineGrayTailMs_: how long the last inline pass ran past its last abort point.
  unsigned long turnAskedMs_ = 0UL;
  unsigned long lastTurnAskedMs_ = 0UL;
  uint32_t turnGapMs_ = AaSettle::kNoTurn;
  uint32_t passTurnGapMs_ = AaSettle::kNoTurn;
  // For the status bar's time left. paceAsked_: the statistics were asked for it. pageTimed_: the page on screen came
  // with the last page turn, so the gap to the next one is how long it was read; not after an open, a jump or a link.
  ReadingPace pace_;
  bool paceAsked_ = false;
  bool pageTimed_ = false;
  uint32_t inlineGrayTailMs_ = AaSettle::kMaxWaitMs;
  // When the reader last put a page on screen, for ANY reason — a turn, the first page of a
  // freshly opened book, a jump, a rebuild. Background-B's borrow quiet period measures from
  // here rather than from lastPageTurnTime, which is only stamped by actual page turns and so
  // reads as "settled forever" until the reader turns for the first time. Device-observed
  // (X3, 2026-08-11): B took the buffer 731 ms after a book's first page appeared and lost it
  // 513 ms later, because millis() - lastPageTurnTime was still measured from 0.
  unsigned long lastPageOnScreenMs_ = 0UL;
  bool pendingHalfRefreshAfterImagePage = false;
  // A gray pass put a picture's grays on the glass, and no HALF or FULL has cleared them since. The frame the panel
  // diffs against has the picture as its black-and-white dither, and a FAST leaves a pixel that is white in both
  // frames as it is: the live bars' white came out with the cover in it. overlayRefreshMode() reads it. Set only after
  // a gray pass that finished, so a pass the bars dropped asks for no HALF. Under RenderLock.
  bool pictureGrayOnGlass_ = false;
  // Force-refresh button: -1 = none, else a HalDisplay::RefreshMode to apply on the next
  // normal render of the CURRENT page (overrides the fast/half cadence for that one render).
  // Used by BTN_FORCE_REFRESH / BTN_FORCE_FAST_REFRESH so the user's manual refresh re-displays
  // the current page in the requested mode instead of raw-flushing a possibly pre-rendered buffer.
  int8_t forceRefreshModeNextRender_ = -1;
  // A pass that draws the page on screen again is asked for and has not drawn it. The forced mode is asked apart: it
  // also stands while the render task has taken the request and waits for the lock. Loop task, under the render lock.
  bool pageRedrawAsked() const { return forceRefreshModeNextRender_ >= 0 || isUpdateSuperseded(); }
  bool mayArmPreRender() const;
  // Refresh mode + display-mode byte of the page just shown, captured at its triggerDisplay
  // before the deferred-AA grayscale display overwrites the renderer's live last-mode. Logged
  // by the page summary so it reflects the page, not the AA pass.
  HalDisplay::RefreshMode lastPageRefreshMode_ = HalDisplay::RefreshMode::FAST_REFRESH;
  uint8_t lastPageDisplayModeByte_ = 0;
  // Page index/count of the page a display pass actually rendered, captured when that pass
  // begins. The page summary MUST log these rather than section->currentPage: pageTurn() runs
  // on the loop task without the render lock, so a turn arriving mid-render advances
  // currentPage before the summary is emitted and the render gets labelled with the page it is
  // about to be replaced by — which reads as the same page rendering twice.
  // The spine completes the identity for the Background-A re-arm, which may only retry the
  // pre-render of the page on screen (see stepBackgroundSectionBuild).
  int lastRenderedSpineIndex_ = -1;
  int lastRenderedPageIndex_ = 0;
  int lastRenderedPageCount_ = 0;
  // True when secondary display buffer allocation failed; while set we prefer
  // conservative refresh policy and skip grayscale AA to reduce ghosting.
  bool secondaryBufferDegraded_ = false;
  // Guard against repeated reboot attempts in a single reader session.
  bool fragmentationRecoveryRestartAttempted_ = false;
  // True for the duration of the per-page image warm pass (secondary buffer released,
  // JPEG/PNG decode in progress, secondary buffer realloc pending). RenderLock already
  // excludes Background-B/C from running during this window (they bail on
  // RenderLock::peek()); this flag is a second, explicit guard so that invariant doesn't
  // silently depend on renderContents() never yielding mid-warm-pass. Checked by
  // stepBackgroundSectionBuild() and stepCurrentSectionBuild() before they start any
  // heap-hungry work.
  bool imageProcessingActive_ = false;
  // The page drawn last with an image as a low-memory box (the memory ladder gave up on it, ImageMemoryLadder): its
  // redraws skip the decodes, the image lane leaves it, and the status bar shows the low-memory indicator while it is
  // on screen. -1: none.
  int memoryDegradedSpine_ = -1;
  int memoryDegradedPage_ = -1;
  // The page drawn last with a TrueType glyph that found no memory to be drawn in (glyph_miss): drawn once more by
  // itself, and the status bar shows the low-memory indicator while it is on screen with a gap. -1: none.
  int glyphStarvedSpine_ = -1;
  int glyphStarvedPage_ = -1;
  bool glyphStarvedRedraw_ = false;  // that redraw is owed by the pass that found the gap
  // The next render lays the chapter out again at the same position: the ladder left an accent family out (or found no
  // font it could load), or a build decided the book's body size (adoptBuiltBodySize).
  bool relayoutPending_ = false;
  // Arms forceHalfRefreshAfterPopup_ for the NEXT incremental section build, marking that build's
  // popup -> content transition as "dramatic" and worth a clean HALF baseline (vs. the routine,
  // frequent forward-reading crossing into a still-building Background-B section, where forcing
  // HALF made every section traversal pay a slow refresh). Two dramatic cases set it:
  //   - cold open of a book (set in onEnter()); valid only for the FIRST section entry, so any
  //     non-incremental entry — a cache hit or a blocking build — clears it (see buildSection),
  //     ensuring a cached re-open's first uncached forward crossing is NOT treated as dramatic.
  //   - a deliberate jump to a possibly-uncached section (chapter/percent/footnote): those sites
  //     arm a HALF refresh override via ReaderUtils::enforceExitFullRefresh(), which the indexing
  //     popup would otherwise consume, leaving the content page a FAST diff. buildSection detects
  //     that pending override (renderer.hasRefreshOverridePending()) and moves it to the content
  //     page: the popup paints FAST and the flag paints the content HALF. The X3 leaves a jump's
  //     HALF on its popup.
  // A HALF still pending at the first section entry, the one the reader was launched with (a book
  // open, or main.cpp after a boot), moves to the content page on every board, the X3 included.
  bool coldOpenHalfRefreshArmed_ = true;
  // True after the "Indexing..." popup is drawn for a build flagged as a dramatic transition (see
  // coldOpenHalfRefreshArmed_), until the first real page replaces it on screen. That first page is
  // forced to HALF_REFRESH instead of the normal FAST cadence, establishing a clean baseline for the
  // popup -> content transition. Consumed by whichever path shows the first real page:
  // displayBuildPage() for a multi-slice build, or renderContents() directly when the build finishes
  // in a single slice (e.g. a one-page cover) and never goes through displayBuildPage at all. Also the page after the
  // live bars closed on a changed layout (dismissLiveBars).
  bool forceHalfRefreshAfterPopup_ = false;
  // What to offer before the book's first page (none: nothing): set at book open when the card lacks the hyphenation
  // pack of the book's language or a reading font of its script, asked from the first loop() (offerBookPacks()).
  PackOffer::Offer pendingBookOffer_;
  void offerBookPacks();
  // When true, large images on the current page are decoded instead of shown as placeholders.
  // Reset to false on every page turn so the next image page starts with a placeholder again.
  bool forceLoadLargeImages = false;
  // Set after each render: true if the current page contains at least one placeholder image.
  bool pageHasPlaceholders = false;
  // The page on the panel went out on the gray canvas (displayPageOnGrayCanvas); its status-bar ticks wait for the
  // next page (shouldSkipPeriodicUpdate). Under RenderLock.
  bool grayCanvasOnScreen_ = false;
  bool showTruncatedSectionHintThisRender = false;
  CutChapterNote cutChapterNote_;
  // The text of the book's last chapter goes on after its last page (Section::endsBeforeItsText()), as it was laid out
  // last: that page can be saved, or synced, when `section` is another chapter or none.
  bool bookGoesOn_ = false;
  // `section` is complete, on whichever path: says so once when it is cut short.
  void noteIfCutShort();
  // A turn on from the last page of a chapter that is cut short waits while the page is drawn again with the note.
  // Under the RenderLock.
  bool holdTurnAtCut();
  // The last page there is of a book whose text goes on. Takes the RenderLock.
  bool atCutOfBook();
  // The chapters built again this session because their cached layout is less than the book's (see the cache probe in
  // buildSection): one retry each, not one per entry.
  ChapterRebuilds chapterRebuilds_;
  // Such a build behind the chapter's page, which is on screen: Background-B's, with the chapter itself as its target
  // (backgroundSecondTry_). Under RenderLock, as all of this.
  SecondTry secondTry_;
  // What it made, waiting beside the file the pages on screen are read from. It takes that one's place when the chapter
  // is entered next, or at the next page turn in it (turnIntoNewLayout()): nothing changes under the reader's eyes.
  std::optional<Section::Held> heldLayout_;
  // The chapter whose second try gave the secondary buffer to the heap. Should it not come back, the reader goes on
  // without it to the chapter's end instead of restarting for it: a try nobody asked for must not end in a restart.
  int noRestartSpine_ = -1;
  struct RenderPhaseStats {
    unsigned long prewarmMs = 0UL;
    unsigned long bwRenderMs = 0UL;
    unsigned long displayMs = 0UL;
    unsigned long bwStoreMs = 0UL;      // unused (sequential path)
    unsigned long grayLsbMs = 0UL;      // LSB+MSB render+copy (planes phase)
    unsigned long grayMsbMs = 0UL;      // unused (sequential path)
    unsigned long grayDisplayMs = 0UL;  // displayGrayBuffer() waveform
    unsigned long bwRestoreMs = 0UL;    // BW re-render + controller resync
    unsigned long totalMs = 0UL;
  };
  struct LastRenderStats {
    bool valid = false;
    bool cacheRebuilt = false;
    bool usedGrayscale = false;
    bool hadImages = false;
    bool imagePageWithAA = false;
    bool forcedHalfRefresh = false;
    uint8_t orientation = 0;
    uint8_t imageRendering = 0;  // what the chapter is laid out with: Black & White as Display (ReaderImageMode)
    bool embeddedStyle = false;
    bool textAntiAliasing = false;
    int effectiveFontId = 0;
    int spineIndex = 0;
    int pageIndex = 0;
    int pageCount = 0;
    int footnoteCount = 0;
    int marginTop = 0;
    int marginRight = 0;
    int marginBottom = 0;
    int marginLeft = 0;
    uint16_t viewportWidth = 0;
    uint16_t viewportHeight = 0;
    unsigned long sectionLoadMs = 0UL;
    unsigned long pageLoadMs = 0UL;
    unsigned long requestRenderMs = 0UL;
    RenderPhaseStats phases;
    uint32_t freeHeapBefore = 0;
    uint32_t largestFreeBlockBefore = 0;
    uint32_t freeHeapAfter = 0;
    uint32_t largestFreeBlockAfter = 0;
    uint32_t fontCacheHits = 0;
    uint32_t fontCacheMisses = 0;
    uint32_t fontDecompressMs = 0;
    uint16_t fontUniqueGroups = 0;
    uint32_t fontPageBufferBytes = 0;
    uint32_t fontPageGlyphsBytes = 0;
    uint32_t fontPeakTempBytes = 0;
    uint32_t fontGetBitmapTimeUs = 0;
    uint32_t fontGetBitmapCalls = 0;
  };
#if ENABLE_BENCHMARKS
  struct BenchmarkAggregate {
    int renderCount = 0;
    int imagePageCount = 0;
    int cacheRebuildCount = 0;
    int maxFootnotes = 0;
    unsigned long totalRequestRenderMs = 0UL;
    unsigned long minRequestRenderMs = 0UL;
    unsigned long maxRequestRenderMs = 0UL;
    unsigned long totalRenderMs = 0UL;
    unsigned long minRenderMs = 0UL;
    unsigned long maxRenderMs = 0UL;
    unsigned long totalSectionLoadMs = 0UL;
    unsigned long totalPageLoadMs = 0UL;
    RenderPhaseStats totalPhases;
    uint32_t totalFontCacheHits = 0;
    uint32_t totalFontCacheMisses = 0;
    uint32_t totalFontDecompressMs = 0;
    uint32_t totalFontGetBitmapTimeUs = 0;
    uint32_t totalFontGetBitmapCalls = 0;
    uint32_t minFreeHeapAfter = 0;
    uint32_t maxFreeHeapAfter = 0;
  };
#endif  // ENABLE_BENCHMARKS
  LastRenderStats lastRenderStats;
  // Pre-rendered next page: frame buffer holds page content (no status bar) ready to display.
  // Set by the pre-render pass in render(); consumed and cleared by the fast path in pageTurn().
  // Invalidated (ready=false) on any navigation that is not a simple forward page turn.
  struct PreRenderedPage {
    bool ready = false;
    int spineIndex = -1;
    int pageIndex = -1;
    unsigned long renderDurationMs = 0UL;
    unsigned long completedAtMs = 0UL;
    // The draw ran short of memory and dropped glyphs. The framebuffer still holds this page
    // (so `ready` stays true for restoreCurrentPageToBufferIfPreRendered), but the page turn
    // must not show it: it renders the page afresh, by when the pass's own Page is gone.
    bool incomplete = false;
    // Drawn for an inverted output (Dark Mode): its pictures went into the buffer inverted. Shown only in the polarity
    // it was drawn for; Scheduled can switch between the pre-render and the page turn that shows it.
    bool inverted = false;
  };
  PreRenderedPage preRenderedPage;
  // The pre-render staged this page's grayscale planes, so displaying it can go
  // out as one waveform like a fresh render. Consumed (and cleared) by the
  // display; cleared with preRenderedPage.ready wherever the buffer is dropped,
  // because a stale plane pair belongs to a page that is no longer in the
  // framebuffer.
  bool preRenderedPlanesStaged_ = false;
  // Debug-only Background B (section pre-analysis) progress, surfaced as a small
  // status-bar overlay when DEBUG_BACKGROUND_WORK is enabled. Background A's state is
  // derived at draw time from pendingPreRender / preRenderedPage, so only B needs a
  // field. -1 means no background build is active.
  int8_t backgroundBuildPercent_ = -1;
  // --- Background B (idle build of the next consecutive sections' caches) ---
  // Lookahead cursor: spine index the B state below currently targets; -1 when B has no
  // target. Walks forward from currentSpineIndex+1 toward the book end as each target settles,
  // stopping once BG_BUILD_LOOKAHEAD_PAGES of runway is built ahead (see below), then idles
  // until navigation re-anchors the window.
  int backgroundBuildSpineIndex_ = -1;
  // Reading position the lookahead window is anchored at. When it no longer matches
  // currentSpineIndex (any navigation) the held B state is stale and the window restarts.
  int backgroundBuildBaseSpine_ = -1;
  // Pages B has laid out ahead in the current window (sum of pageCounts of the subsequent
  // sections built/cached since the last re-anchor). Combined with the current section's unread
  // tail, this is the runway the page-budget gate compares against BG_BUILD_LOOKAHEAD_PAGES.
  // Reset only on re-anchor; preserved across the per-target resetBackgroundBuild() in Settled.
  int backgroundWindowPagesBuilt_ = 0;
  // Section being built (or already built) for backgroundBuildSpineIndex_. Owned here
  // until buildSection() adopts it on a consecutive boundary cross or discards it on any
  // other navigation. Its destructor aborts a partial build and deletes the partial file.
  std::unique_ptr<Section> backgroundSection_;
  // True when the target spine's footnote links have never been scanned, so its build will run
  // the inline-preview resolve before laying out a line. Decided once in the Probe step; the pass
  // is sliced like the rest of the build, so all this buys is the BG_BUILD_RESOLVE_EXTRA_HEAP_BYTES
  // the resolver holds on the heap while it runs.
  bool backgroundBuildNeedsResolve_ = false;
  // Last WaitHeap gate evaluation; the heap-walk checks re-run at most ~1×/s.
  unsigned long backgroundBuildGateCheckMs_ = 0;
  // A clock-minute / battery status refresh held back while Background-B holds the secondary
  // buffer (shouldSkipPeriodicUpdate); endBackgroundBorrow requests it when the buffer returns.
  mutable bool statusRefreshDeferred_ = false;
  // Image lane (memory audit 2026-09, R7): between page turns, decode the pixel caches of the
  // images in a window of pages so the turn that reaches them replays a cache instead of running
  // a 1-4 s decode. Ranked above Background-B's look-ahead build. The window is the page on
  // screen (a large-image placeholder, or a decode the render could not afford, is loaded
  // lazily and the page redrawn) and the next kImageWarmLookahead pages, continuing into the
  // next section's first pages when its cache exists. The pair below marks a window already
  // found clean, so an idle reader does not re-read those pages every tick.
  static constexpr int kImageWarmLookahead = 5;
  int imageWarmCleanSpine_ = -1;
  int imageWarmCleanPage_ = -1;
  // That look was during Background-C's build, so at the page on screen alone: the window is looked at again after it.
  bool imageWarmCleanDuringBuild_ = false;
  // Pages whose warm came back incomplete although no input preempted it (an unsupported or
  // corrupt image, a decode refused for heap). Each gets kImageWarmMaxTries attempts, then the
  // lane skips it for the session -- a failed decode writes no cache, so without this the lane
  // retried the same page on every loop tick. Eight slots hold every page of one window (the
  // page on screen plus five), so a window of broken images cannot evict its own entries.
  struct ImageWarmMiss {
    int16_t spine = -1;
    int16_t page = -1;
    uint8_t tries = 0;
  };
  static constexpr uint8_t kImageWarmMaxTries = 2;
  std::array<ImageWarmMiss, 8> imageWarmMisses_{};
  uint8_t imageWarmMissNext_ = 0;
  // The pictures whose decode failed for the file's own fault (a cut or corrupt JPEG) in this session: a render draws
  // their frame without decoding them again. 8 x 4 B + 2 B inside the activity, no allocation; ImageBlock reads it
  // through a pointer set in onEnter and cleared in onExit. Not a stack local (it must outlive every render), not a
  // static (it is the book's, and a static would need its own reset), not on the card (a false verdict would outlast
  // the book).
  DecodeFailures imageDecodeFailures_;
  // When input last preempted a lane decode. Counts as activity for the settle rule: the press
  // that aborted the decode is usually still held (no new edge queued), so without this the lane
  // restarted on the very next tick and was aborted again by the release, delaying the page turn
  // the press was for (~260 ms on the X3, 2026-09-26).
  unsigned long imageWarmPreemptedMs_ = 0;
  // Times a build of backgroundBuildSpineIndex_ was preempted (reader needed the borrowed
  // buffer back) before reaching Done. Bounds the retry loop: a spine whose parse cannot fit
  // between two page turns would otherwise re-inflate and re-parse forever, burning CPU, SD
  // writes and battery for a cache it never finishes. After BG_BUILD_MAX_PREEMPTIONS the
  // target is abandoned to Background-C and the look-ahead stops (below). Reset per target.
  uint8_t backgroundPreemptCount_ = 0;
  // B abandoned backgroundBuildSpineIndex_ and starts no build until the reader pauses or enters another chapter
  // (LookAheadPause). Reset per target.
  bool backgroundStoppedAfterAbandon_ = false;
  // What a pause has to outlast: the longest a page had been up when a turn took a build of this target away, counted
  // from the quiet rule's clock as it read when B took the buffer. Reset per target.
  unsigned long backgroundBorrowActivityMs_ = 0;
  uint32_t backgroundPreemptedStayMs_ = 0;
  // Times B gave the buffer back to an image decode for backgroundBuildSpineIndex_ (LaneBeforeBuild): bounded by
  // LaneBeforeBuild::kMaxYields, after which the images wait for B. Kept apart from backgroundPreemptCount_, which
  // abandons the chapter to the foreground. Reset per target.
  uint8_t backgroundImageYields_ = 0;
  // The last background build ran short of memory -- degraded, truncated or failed -- and was
  // skipped (the foreground builds that chapter when the reader gets there). B then waits for the
  // reader to enter the next chapter before it tries another, so a book that never fits costs
  // one wasted attempt per chapter entered, not one per target: it used to switch B off for the
  // book after three in a row (a 154-page PDF conversion had run 132 builds, 8 kept, each ~600 ms
  // and a 55-62 KB partial file written and deleted). Cleared when the reading position moves.
  bool backgroundPausedForChapter_ = false;
  // The free heap when B took the buffer, and whether the allocator is tracking the low point
  // since (heap_caps_monitor_local_minimum_free_size_start): logged when the buffer goes back.
  uint32_t backgroundBorrowFreeAtStart_ = 0;
  bool backgroundHeapLowTracked_ = false;
  // B is building the next chapter while the reader is on the last few pages of this one, so its
  // borrow survives page turns instead of being taken back by every render (see
  // BG_BUILD_THROUGH_PAGES). Those pages draw in BW with no pre-render; the one still on screen
  // when the buffer comes back gets its gray then (buildThroughGray_). Cleared when the buffer
  // goes back or the build passes to the foreground.
  bool backgroundBuildThrough_ = false;
  // B's lend kept the page on the glass (quietLendKeeps): unless a page was drawn while it was out, the buffer goes
  // back as the frame on the glass (endBackgroundBorrow).
  bool backgroundLendKeptPage_ = false;
  // A render drew while B held the lend: a build-through page (recoverSecondaryBufferIfNeeded keeps the lend for it).
  // Every other render takes the buffer back before it draws. Not the build-through itself: armed on a chapter's last
  // pages, it often finishes with no page turned, and the page on the glass is still the one the lend kept (X4,
  // 2026-12-12: the turn after such a build went two-pass).
  bool backgroundDrewWhileLent_ = false;
  // B's lend left the panel's previous-frame plane (RED) holding the frame on screen (beginBackgroundBorrow), at
  // framesShipped() == backgroundSeedFrame_. Only on a panel whose FAST refresh diffs against the host's previous frame
  // (the X4); what lets its pages draw FAST while B holds the buffer.
  bool backgroundRedSeeded_ = false;
  uint32_t backgroundSeedFrame_ = 0;
  // A build-through on such a panel turned single-buffer fast differential on for its pages; turned
  // off when the buffer goes back.
  bool backgroundBuildThroughFastDiff_ = false;
  bool backgroundNextSettled_ = false;  // the look-ahead is past the next chapter, which is laid out
  bool backgroundSecondTry_ = false;    // B's target is the chapter on screen (secondTry_), not one after it
  bool backgroundReleased_ = false;     // its buffer is in the heap, not lent (beginBackgroundRelease)
  // The next chapter, abandoned to BG_BUILD_MAX_PREEMPTIONS while the reader was mid-chapter. It
  // gets one more try once the reader is on its last pages, in build-through mode, instead of
  // being left to the foreground "Indexing". -1 when none; cleared when the reader moves on.
  int backgroundAbandonedSpine_ = -1;
  // One-shot Background-A re-arm latch (see serviceBackgroundWork): the (spine, page)
  // whose pre-render was already retried after the deferred AA released its memory.
  // Bounds retries to one per displayed page so an image-only next page (which can
  // never produce a pre-render) doesn't re-trigger the pass every idle tick.
  int preRenderRearmSpine_ = -1;
  int preRenderRearmPage_ = -1;
  // Escalation latch for a page that will not load off the SD (see renderNormalPass). A null
  // Page is overwhelmingly a transient allocation failure in Page::deserialize (~10.5 KB of
  // small allocations, the one reader path with no arena), not a damaged cache — so the first
  // failure must not delete the chapter's cache file and charge the reader a full re-index.
  // Keyed on (spine, page) so any successful load or navigation clears it implicitly.
  //   0 — no failure recorded here
  //   1 — reloaded the section without touching the cache (transient hypothesis)
  //   2 — chapter laid out again beside the file (structural hypothesis); a third failure gives up
  //       rather than looping, which is the TODO that used to sit at that call site.
  int pageLoadFailSpine_ = -1;
  int pageLoadFailPage_ = -1;
  uint8_t pageLoadFailStage_ = 0;
  // No build of the chapter came to anything and there is no file of it: `section` has no page, though the chapter has
  // text for all that is known (Section::hasNoText()).
  bool chapterNotBuilt_ = false;
  // One-shot-per-target probe/settle latch so idle ticks don't re-hit the SD every loop:
  //   Probe    — not yet checked whether the target's cache already exists
  //   WaitHeap — cache missing; waiting for the heap gates to pass (rechecked each tick)
  //   Building — backgroundSection_ has an in-flight incremental build
  //   Settled  — done for this target (built / cached / failed); advances the cursor to the
  //              next section in the lookahead window (or idles if the window is exhausted)
  enum class BackgroundBuildState : uint8_t { Probe, WaitHeap, Building, Settled };
  BackgroundBuildState backgroundBuildState_ = BackgroundBuildState::Probe;
  // WaitHeap's last gate check found the reader settled and no input queued, so only the heap or
  // the buffer refused: B may wait like this for the rest of the chapter. Read by
  // hasPendingBackgroundWork(), which then stops calling B pending.
  bool backgroundBuildStarved_ = false;
  // Set between suspendBackgroundWork() and resumeBackgroundWork(): no look-ahead
  // build is probed, armed or stepped, and no page is pre-rendered.
  bool backgroundWorkSuspended_ = false;
  // The build state behind skipLoopDelay() / preventAutoSleep(), as last read under the render
  // lock. Loop task only: main.cpp polls both hooks from there, and refreshLoopHints() is their
  // only writer.
  bool loopHintCurrentBuild_ = false;     // section && section->hasActiveBuild()
  bool loopHintAskedPageDrawn_ = false;   // and the page asked for is the one that build has drawn
  bool loopHintBackgroundBuild_ = false;  // backgroundBuildState_ == Building
  void refreshLoopHints();
  // --- Background C (incremental build of the CURRENT section while the reader watches) ---
  // When the spine the user just entered has no cache, buildSection() starts an in-place
  // incremental build owned by `section` and hands the slicing to stepCurrentSectionBuild()
  // on the loop task, so input stays responsive. The render task only ever draws (the
  // SectionBuilding pass). State below coordinates that hand-off.
  //
  // Page last drawn by the SectionBuilding pass (-1 = none yet / popup showing). Stops the
  // pass redrawing the same page every idle tick.
  int buildDisplayedPage_ = -1;
  // The page stepCurrentSectionBuild() last asked the render task to draw (-1: none since buildDisplayedPage_ was last
  // reset). Each readable page is asked for once.
  int buildPageAskedFor_ = -1;
  // The page displayBuildPage() last put on the panel, where it drew it (spine -1: none, or the popup since). When the
  // build ends on it, it stays there with its provisional page count instead of being drawn again
  // (keepBuildPageOnScreen).
  struct BuildPageOnScreen {
    int spine = -1;
    int page = -1;
    bool hasImages = false;
    int marginLeft = 0;
    int contentTop = 0;
    std::optional<uint32_t> start = std::nullopt;  // where it starts in the text: a build that failed cannot say
    BuildPageGray::Gray gray = BuildPageGray::Gray::None;
    bool message = false;  // with a toggle notice over it (messageForPage_): in black and white, and not to stay
    // framesShipped() right after its push. While unchanged, the panel and the framebuffer still hold the page: a gray
    // pass or a popup ships a frame, a draw happens only in a pass that pushes, and the build's slices run under the
    // render lock in the lent block.
    uint32_t frame = 0;
  };
  BuildPageOnScreen buildPageOnScreen_;
  // What displayBuildPage() is to draw over its next page, once (drawMessageInNextFrame).
  std::string messageForPage_;
  // The page a build-through sent out in black and white, its gray owed once the buffer is back
  // (serviceBuildThroughGray, BuildThroughGate::owedGray). frame: framesShipped() after its
  // refresh; while unchanged, the panel still shows that page. shown.spine -1: nothing owed.
  struct BuildThroughGray {
    BuildPageOnScreen shown;
    uint32_t frame = 0;
  };
  BuildThroughGray buildThroughGray_;
  // Called by both draws of a page (renderContents, displayPreRenderedPage): records the page when
  // a build-through kept its gray off (grayWentOut false), clears the record otherwise. Any other
  // frame on the panel makes the record stale (frame).
  void noteBuildThroughPage(const Page& page, int marginLeft, int contentTop, bool grayWentOut);
  // From the loop under the render lock, ahead of the look-ahead: arms the owed gray pass, or asks
  // for a redraw. True when it did, or when it waits on something that passes within a tick and
  // the work below must not draw into the write buffer meanwhile.
  bool serviceBuildThroughGray();
  // The first open's Indexing popup, drawn by ReaderActivity before the book was indexed: the panel's frame count with
  // it on screen, and the orientation it was drawn in. The chapter build that follows leaves it there rather than paint
  // the same popup again, while nothing else has been drawn since (indexingPopupStillShown).
  struct IndexingPopupOnScreen {
    bool set = false;
    uint32_t frame = 0;
    GfxRenderer::Orientation orientation = GfxRenderer::Portrait;
  };
  IndexingPopupOnScreen indexingPopupOnScreen_;
  bool indexingPopupStillShown() const;
  bool keepBuildPageOnScreen();
  // The deferred gray pass of the page the build drew (`shown`, loaded as `page`), its glyphs warmed first.
  void armBuildPageGray(const BuildPageOnScreen& shown, std::unique_ptr<Page> page);
  // How the gray of the page the live build draws can come while the build goes on (BuildPageGray::Pass).
  BuildPageGray::Pass buildPageGrayPass() const;
  // Between two build slices, where the gray comes while the build goes on, once the page's refresh is over: arms the
  // deferred gray pass of the page the build drew (Restore; runDeferredGrayscalePass() runs it before the next slice),
  // or runs it here (Redraw). True when it did either.
  bool askBuildPageGray();
  // The Redraw pass of the page `shown`, under the render lock, in the build's arena. False when it could not start.
  bool runBuildPageGrayRedraw(const BuildPageOnScreen& shown);
  // displayBuildPage() drew a page whose gray askBuildPageGray() is to ask for. A hint, read without the lock; the
  // state under the lock decides, and clears it once the page has gone or its pass is asked for.
  std::atomic<bool> buildPageGrayDue_{false};
  // The text a relayout or a sync landed on (noteLandedText). Cleared by a page turn.
  struct LandedText {
    int spine = -1;
    int page = -1;
    uint32_t offset = 0;
    NavigationTarget::PicturePage picture;
    PageElementKey pictureShown;
  };
  LandedText landedText_;
  // True while pageTurn() waits for the render lock: the one sign the render task can read that a turn is on its way.
  std::atomic<bool> pageTurnWaitingForLock_{false};
  // True while displayBuildPage() waits for its page's waveform without the bus lock (or the SectionBuilding pass for
  // its Indexing popup's, IndexingPopupGate::buildsThroughPopup): the loop task's build slice may run through that
  // pending refresh (BuildDuringRefresh.h). Written by the render task, read by the loop task.
  std::atomic<bool> buildPageWaitOffBus_{false};
  // Where a press stands on its way to a turn, for the background work's gate (InputFirst). Loop task.
  InputFirst::Press pressInFlight() const;
  // True once the "Indexing" popup has been drawn for the current pending page, so the pass
  // doesn't re-flush it every tick. Cleared whenever a real page is drawn or the build ends.
  bool buildingPopupShown_ = false;
  // Spine for which the incremental build failed/degraded and must be retried with the old
  // blocking (secondary-buffer-released) path instead of Background-C. -1 = no such latch.
  int forceBlockingBuildSpine_ = -1;
  // Spine whose RESIDENT Background-C build aborted on the proactive low-heap guard and must be
  // retried as IncrementalReleased (buffer freed, still sliced — the first page still appears
  // mid-build). Distinct from forceBlockingBuildSpine_: a low-heap abort is a headroom problem
  // the release solves, not a parse failure, so it must not collapse to the blocking path
  // (which indexes the whole section before showing anything). -1 = no such latch.
  int forceReleasedBuildSpine_ = -1;
  // Debug-only Background A glyph for the status-bar overlay. The transient flags
  // (pendingPreRender / preRenderedPage.ready) are cleared at the top of render()
  // before the status bar is drawn, so the overlay could never sample a non-idle
  // state. Instead we latch per-page provenance here just before the status bar
  // draws: 'x' = this page was served from the pre-render buffer (a Background-A
  // hit), '-' = it was rendered fresh (a miss). Drawn only under the flag.
  char backgroundAGlyph_ = '-';
  // Debug-only counters flushed to serial every ~5s by serviceBackgroundDebugLog() when
  // DEBUG_BACKGROUND_WORK is enabled. "Runs" counts how often each background routine was
  // invoked with work to do; "completes" counts how often it finished a unit (a pre-rendered
  // page for A, a fully built section for B). Cheap monotonic counters; no release-build cost
  // since the logger is compiled out when the flag is 0.
  struct BackgroundWorkCounters {
    uint32_t aRuns = 0;       // pre-render pass entered with a page to render
    uint32_t aCompletes = 0;  // pre-render produced a ready next page
    uint32_t bRuns = 0;       // Background-B (look-ahead) ran a build slice
    uint32_t bCompletes = 0;  // Background-B build reached Done
    // Background-C (the section the reader is waiting on) is counted SEPARATELY. It used to
    // share B's pair, which made the debug line unreadable exactly when it mattered: a long C
    // build over a big spine printed "B runs=211" while B's own state said probe/spine=-1, so
    // the one counter you would check to see whether look-ahead is working was being driven by
    // something else entirely.
    uint32_t cRuns = 0;
    uint32_t cCompletes = 0;
  };
  BackgroundWorkCounters bgCounters_;
  unsigned long lastBgDebugLogMs_ = 0UL;
  // Emit the background-work counters to serial roughly every 5s. No-op unless
  // DEBUG_BACKGROUND_WORK is set. Called from loop().
  void serviceBackgroundDebugLog();
  struct PageTurnStatsWindow {
    uint16_t turns = 0;
    uint16_t preRenderHits = 0;
    uint16_t preRenderMisses = 0;
    unsigned long totalPreRenderMs = 0UL;
    unsigned long totalIdleSlackMs = 0UL;
  };
  static constexpr uint16_t PAGE_TURN_STATS_WINDOW_SIZE = 10;
  PageTurnStatsWindow pageTurnStatsWindow;
  // Set by render() after a normal page render to request a pre-render of the next page.
  bool pendingPreRender = false;
  // Deferred grayscale (Phase 8): after the BW display pass, defer the AA render until the
  // next idle loop tick (no navigation input pending). This makes rapid page turns feel faster
  // — only the BW pass runs while flipping; AA runs once when the user pauses.
  // Cleared by loop() after running the deferred pass, and on every page turn.
  struct PendingGrayscale {
    bool active = false;
    std::shared_ptr<Page> page;  // page that needs the AA pass
    // What the pass draws, as decided when the page was: Dark Mode can change before the pass runs, and the page on the
    // glass is still the one drawn then.
    PageGrayPass::Covers covers;
    // covers.pictures, and at least one was drawn, not a placeholder: pictureGrayOnGlass_ once the pass ran.
    bool picturesGray = false;
    int fontId = 0;
    int marginLeft = 0;
    int contentTop = 0;
  };
  PendingGrayscale pendingGrayscale_;
  // The reading position the owed deferred AA and the armed pre-render belong to: the page on
  // screen when either was armed (every arming site runs with that page current). render() and
  // the deferred-AA runner drop both once the position has moved, so a navigation that does not
  // make pageTurn()'s hand-off (10-page jump, chapter jump, any future one) still gets its page
  // drawn instead of having its render shelved as a pre-render of the page it left.
  int stagedForSpine_ = -1;
  int stagedForPage_ = -1;
  void markStagedForCurrentPage() {
    stagedForSpine_ = currentSpineIndex;
    stagedForPage_ = section ? section->currentPage : -1;
  }
  // True (and the staged work dropped) when the position has moved since it was staged.
  bool dropStagedWorkIfPositionMoved(const char* where);
  // Set by pageTurn() fast path to tell render() the frame buffer already holds the next page
  // content and only the status bar + display flush are needed.
  bool usePreRenderedBuffer = false;
  // Progress save is posted by render() and consumed by loop() to keep SD I/O off the render task.
  // render() writes spineIndex/page/pageCount then sets pending with release semantics so loop()
  // sees a coherent snapshot when it observes pending==true via acquire. An exit that skips loop() writes it instead
  // (writeOwedPageSave), and a restart's save of the live page drops it; every one of them, loop() included, holds
  // the RenderLock, so one write per post.
  struct PageSave {
    int spineIndex = 0;
    int page = 0;
    int pageCount = 0;
    std::optional<NavigationTarget::TextPlace> text;  // where the page's number is of a layout given up
  };
  struct PendingProgressSave {
    std::atomic<bool> pending{false};
    PageSave save;
  };
  PendingProgressSave pendingProgressSave;
  void postPageSave(const PageSave& save);
  // The caller has taken `pending`, under the RenderLock.
  void writePostedPageSave();
  SavedPercent savedPercent_;
  // state.json's last book and the recent books, owed from onEnter() until the first page is up.
  OpenBookkeeping openBookkeeping_;
  bool pendingScreenshot = false;
  bool skipNextButtonCheck = false;  // Skip button processing for one frame after subactivity exit
  bool finishedBookActivityStarted_ = false;
  // Armed by renderFinishedBookPass() (render task), consumed by loop() (loop task). The launch
  // itself must not run on the render task: it ends in pushActivity(), which writes
  // ActivityManager's pendingActivity/pendingAction — and loop() reads and std::move()s those
  // with no lock at all, because the invariant they rely on is "only the loop task touches
  // them", not "the render lock covers them". A unique_ptr assigned from one task while another
  // moves it is a double-free waiting to happen.
  std::atomic<bool> finishedBookLaunchPending_{false};
  // The book on screen turns its pages right to left (spec 5.5): stored by renderContents from the section's flow
  // context, read by loop() for the buttons, taps and swipes and by the percent picker and the status bar.
  std::atomic<bool> pageProgressionRtl_{false};
  // Last valid spine/page/pageCount at book-finish time, stashed for onFinishedBookSyncRequested()
  // — see the SyncPositionOverride comment for why currentSpineIndex/section can't be used there.
  int finishedBookSyncSpineIndex_ = 0;
  int finishedBookSyncPage_ = 0;
  int finishedBookSyncPageCount_ = 0;
  ReaderUtils::InputDrainGuard inputDrainGuard;
  bool automaticPageTurnActive = false;
  // Pages turned in the current reader session. Used to gate auto-push-on-close: a brief
  // inspection of a book should not trigger a network round-trip. Reset on every reader
  // entry; not persisted, since "session" means the lifetime of this activity instance.
  int sessionPagesAdvanced = 0;

#if CROSSPOINT_KOREADER_AUTOSYNC
  bool autoSyncPullPending = false;
  unsigned long autoSyncLastPushAt = 0;
  uint64_t autoSyncPushSeq = 0;
  uint64_t autoSyncPullSeq = 0;
  KOReaderSyncJob autoSyncPullJob;
  bool autoSyncPullJobPending = false;
  bool autoSyncPullDialogLaunched = false;
  SyncIndicator autoSyncIndicator = SyncIndicator::None;
  void refreshAutoSyncIndicator();

  void serviceAutoSync();
  bool autoSyncReaderIsQuiet() const;
  void maybeAutoPullOnWake();
  bool pollAutoSyncPull();
  bool evaluateAutoSyncPull();
  bool handOffToInteractiveSync();
  void silentUploadCurrentPosition();
  void silentApplyRemote(const KOReaderProgress& remote);
  void maybeAutoPushInterval();
  void pollAutoSyncJob();
  void maybeAutoPushOnSleep();
  void releaseAutoSyncSlot();
  KOReaderPosition currentKoPosition(const NavigationTarget::SyncPlace& place) const;
#endif  // CROSSPOINT_KOREADER_AUTOSYNC

  // What the book is read with: its own settings (a value of -1, the family name empty, for none) over the base.
  BookReaderSettings settings_;
  // Whether the book's language is ever set vertically (TypographyProfile::verticalAllowed); read once in onEnter.
  bool bookVerticalAllowed_ = false;

  // Bookmarks (starred pages)
  BookmarkStore bookmarkStore;
  LookAheadGate::StarSave starSave_;
  // How far stepStarredPages() is with the stars of a chapter layout: spine, Section::layoutFingerprint() and page
  // count. Forgotten when a star is made or a jump learns where one's text is.
  struct StarUpkeep {
    int spine = -1;
    uint32_t layout = 0;
    uint16_t pageCount = 0;
    size_t stars = 0;     // the book's: with another number they have other places in the list
    size_t lookFrom = 0;  // StarAnchoring::settleSome()
    bool isDone = false;
    [[nodiscard]] bool isFor(const StarUpkeep& o) const {
      return spine == o.spine && layout == o.layout && pageCount == o.pageCount && stars == o.stars;
    }
  };
  StarUpkeep starUpkeep_;
  // stepStarredPages() has a parse to do and found the secondary framebuffer out, when it last looked.
  bool starsWaitForBuffer_ = false;
  unsigned long starsAskedMs_ = 0UL;
  // The page on screen whose star changed while input was waiting (stepStarredPages): redrawn once input is idle, if
  // nothing has been drawn since. The page a turn lands on draws its own star.
  struct StarMarkerRedraw {
    bool owed = false;
    int spine = -1;
    int page = 0;
    unsigned long drawnAt = 0UL;  // lastPageOnScreenMs_ of the page it is owed to
  };
  StarMarkerRedraw starMarkerRedraw_;

  // Footnote support
  std::vector<FootnoteEntry> currentPageFootnotes;
  // Where a footnote jump came FROM, so page-back returns to the caller instead of to the
  // previous page (objective: a note is a detour, not a place in the reading order). Anchored on
  // the caller's paragraph rather than its page number: any repagination between the jump and the
  // return — a font change made from inside the note, a background rebuild — moves page numbers,
  // and landing a page or two off is exactly the disorientation the return is meant to prevent.
  // pageNumber/pageCount stay as the proportional fallback for a spine with no paragraph LUT --
  // and for the far more common case of a book whose <p>s are not direct children of <body>
  // (`<body><div><p>`, what Calibre emits), where no page has an anchorable paragraph at all and
  // getParagraphIndexForPage answers nullopt for every one of them.
  using SavedPosition = EpubLinkBackStack::Entry;
  static constexpr int MAX_FOOTNOTE_DEPTH = EpubLinkBackStack::kMaxDepth;
  SavedPosition savedPositions[MAX_FOOTNOTE_DEPTH] = {};
  int footnoteDepth = 0;
  // How many of those entries were pushed in this reader session (EpubLinkBackStack::push). A stack
  // loaded from linkstack.bin leaves it at 0: Back uses footnoteDepth, but the KOSync push on sleep
  // is skipped only for a link followed this session, as it was before the stack was persisted.
  int sessionLinkDepth_ = 0;
  // True while linkstack.bin exists and holds exactly the stack above. The first push or pop after
  // that deletes the file, and the reader's exit writes the stack only while this is false -- so the
  // file is written when the stack changed, never per page turn, and never disagrees with memory.
  // An unclean shutdown (crash, flat battery) can therefore lose a stack but never bring back one
  // the reader had already returned from, which would be worse than none: Back would jump from
  // wherever they had read on to an origin they had already left behind.
  bool linkStackOnDisk_ = false;
  // Delete Book Cache's answer, set when the reader leaves for it: what onExit() keeps of the folder.
  std::optional<BookCache::Keep> clearCacheOnExit_;

  // --- render() pass dispatch (see RenderPass) ---
  // Opportunistically restore the secondary display buffer if a prior OOM degraded it. A build's borrowed buffer goes
  // back with `holds`: WriteBufferHolds::DisplayedFrame where the caller knows its last push is still the frame on the
  // glass and nothing drew since (keepBuildPageOnScreen), so the display tracks that frame again.
  void recoverSecondaryBufferIfNeeded(HalDisplay::WriteBufferHolds holds = HalDisplay::WriteBufferHolds::Unknown);
  // At most BG_BUILD_THROUGH_PAGES pages follow the one on screen in its chapter (the last four),
  // on a panel that can show pages while Background-B holds the secondary buffer (BuildThroughGate).
  bool nearChapterEndForBuildThrough() const;
  // What the renderer says for BuildThroughGate.
  BuildThroughGate::Panel buildThroughPanel() const;
  // Turns build-through mode on for B's live build: single-buffer fast differential on the X4,
  // where B's borrow seeded RED with the frame still on screen. False, and nothing changed, where
  // that seed is not there (BuildThroughGate::mayBegin).
  bool beginBuildThrough();
  // `spine` is a later file of the TOC chapter on screen, and the status bar shows the chapter page
  // counter, which stays an estimate until that file's page count is recorded (ChapterPageSpan).
  // Background-B builds such a file past the BG_BUILD_LOOKAHEAD_PAGES budget (#580).
  bool chapterCounterAwaits(int spine) const;
  // The spine item the reader enters after the one on screen: the next, or the one after it when the next holds only
  // its chapter's heading, which that one's first page shows (HeadingCarry). Background-B's next chapter, the image
  // lane's spill-over and build-through go by it. Looked up once per spine on screen.
  int nextReadingSpine() const;
  mutable int nextReadingFrom_ = -1;
  mutable int nextReadingSpine_ = -1;
  // The page on screen is starred: on itself, or, on a chapter's first page, on the heading file it now shows (a star
  // set while that file had a page of its own; carriedStarHere names it).
  bool pageStarred() const;
  std::optional<std::pair<uint16_t, uint16_t>> carriedStarHere() const;
  // Realloc the secondary buffer, evicting rebuildable caches (FDC page slots, CSS
  // resolve caches) that a released build may have planted inside the freed hole and
  // retrying once before reporting failure. Shared by the post-build and opportunistic
  // recovery paths.
  bool reallocSecondaryEvictingCaches();
  // The sizes of the book's images (images.bin), once `imageRendering`, its own or its profile's, shows any. Without
  // them a build reads each header through a ring of up to 32 KB, and on a small heap sets the alt text instead.
  void loadImageManifestIfShown(uint8_t imageRendering);
  // Walk the image headers the manifest still has queued (walks that were short of memory) from
  // the borrowed secondary framebuffer, the one region of full-ring size a reader session can
  // always get. No-op without a resident buffer, a queue, or while a background build holds the
  // borrow. Returns true when at least one image was resolved.
  bool resolvePendingImageHeadersFromFramebuffer();
  // Kind of each of currentPageFootnotes, and where its note text stands: for the footnote list, and (kind only) for
  // the footnote sheet's notes (pageNotes). One rule for both. The preview store decides once it opens for the chapter,
  // in one pass: a hit gives the text's place AND says the link is a note, a miss says it is navigation. Without it the
  // link's own text decides, by the test the store's scan uses (FootnoteShape::isMarkerText): "12", "*", "[3]" are
  // notes, "Chapter 2" is not. A pure read: note text is resolved by the section build that needs it, never by opening
  // the list. Both hold Page::MAX_FOOTNOTES_PER_PAGE entries at most. Takes the render lock itself.
  struct PageLinkInfo {
    std::vector<uint32_t> textAt;  // in the preview store (FootnotePreviews::TextReader); NO_TEXT where it has none
    std::vector<uint8_t> isNote;   // 1 = footnote, 0 = navigation
  };
  PageLinkInfo pageLinkInfoForCurrentPage();
  // The page's links in a list, to pick one from.
  void openFootnoteList();
  // Clamp currentSpineIndex into [0, spineCount]. spineCount itself is the finished-book sentinel.
  void clampSpineIndex(int spineCount);
  // Compute oriented + padded margins and the derived viewport for this render.
  RenderLayout computeRenderLayout() const;
  // Select which pass this render() invocation should run, from pending flags + reader state.
  RenderPass classifyRenderPass() const;
  // FinishedBook pass: arm the transition to the finished-book flow. Runs under the render
  // lock and keeps it; the launch itself is deferred to the loop task (see the pair below).
  void renderFinishedBookPass(int spineCount);
  // Loop-task half of renderFinishedBookPass(): performs the launch it armed.
  void serviceFinishedBookLaunch();
  // PreRender pass (Background A): render the next page's content into the framebuffer only.
  void renderPreRenderPass(const RenderLayout& layout);
  // BufferDisplay pass: framebuffer already holds the next page; add status bar + flush.
  // Returns true if the page was displayed (render() should return); false if the fast path
  // could not be taken (load failed / image page) and render() must fall through to Normal.
  bool renderBufferDisplayPass(RenderLock& lock, const RenderLayout& layout);
  // Stores the section's page direction for the buttons, taps and bar; every pass that draws a page calls it, a
  // building section included (its flow context answers from the live parser).
  void pinPageProgression();
  // BuildSection pass: construct/load the section cache for currentSpineIndex and resolve the
  // nav target. Returns true if a section is ready to render; false if render() should return
  // (build failed, finished-book handoff, or a requestUpdate retry was posted).
  bool buildSection(const RenderLayout& layout);
  // Outcome of compileSectionCache(). Restarting means a fragmented-heap recovery reboot was
  // triggered and the caller must return immediately without further work.
  enum class BuildOutcome : uint8_t { Built, Failed, Restarting };
  // Draws the indexing popup, then builds the section cache file for the current section.
  // Prefers an in-place build that keeps the secondary display buffer (preserving the fast-
  // refresh baseline); falls back to releasing the buffer — for parse/decode headroom — when
  // heap is tight or the in-place attempt fails. On the released path it pre-decodes images
  // eagerly and reallocates the buffer (arming a half-refresh); the in-place path defers images
  // to lazy per-page decode and leaves the baseline intact for a normal fast refresh.
  BuildOutcome compileSectionCache(const RenderLayout& layout, bool embeddedStyle, uint8_t imageRendering);
  // True when heap is ample enough to build the current section WITHOUT releasing the secondary
  // buffer (the in-place path). Reuses Section::heapAllowsEmbeddedStyle for CSS books.
  // inflatedSize is the spine's uncompressed size: the extraction phase holds an inflate ring
  // sized to the entry (≤32 KB), a per-spine cost the static floors don't cover — a big spine
  // must clear floor+ring or the resident build is doomed to the low-heap abort. 0 = unknown
  // (fall back to the static floors alone).
  bool heapAllowsInPlaceBuild(bool embeddedStyle, size_t inflatedSize) const;
  // Normal pass: load the current page from the section cache, render it, persist progress.
  void renderNormalPass(RenderLock& lock, const RenderLayout& layout);
  // What the page area says where there is no page to draw.
  void drawChapterMessage(const char* text);
  void dropPageLinks();  // where something takes the page's place on the panel
  // SectionBuilding pass: while Background-C builds the current section, draw the requested
  // page from the in-progress LUT once it's been written (text-only pages only), or an
  // "Indexing" popup until then. Does no build work itself — that's stepCurrentSectionBuild().
  void renderSectionBuildingPass(RenderLock& lock, const RenderLayout& layout);

  // --- idle-time background work ---
  // Called by loop() when input is idle and no page turn is pending. Dispatches the
  // cooperative background routines in priority order, giving each a small time slice:
  //   1. deferred grayscale AA (visible quality of the page just shown)
  //   2. Background A — pre-render of the next page (scheduled via pendingPreRender)
  //   3. Background B — idle section pre-analysis (only once A is finished; not yet implemented)
  // Each routine must be partial-work-capable and yield promptly so the next loop tick
  // can service input. Returns nothing; routines self-gate on their own pending flags.
  void serviceBackgroundWork();
  // Runs the deferred grayscale AA pass for the page just displayed, if one is pending and
  // the display bus is free. Serialises against the render task via RenderLock. No-op when
  // nothing is pending. Extracted from loop()'s idle branch.
  void runDeferredGrayscalePass();
  // Frees a large SD font page arena (PAGE_ARENA_RELEASE_MIN_BYTES) once its page is on the panel:
  // after the AA pass, a pre-render, or a render that owes no AA. Called under the render lock.
  void releasePageGlyphArena(const char* after);
  // The pre-render's heap floor: PreRenderGate's from the costs measured so far, raised by the arena the last release
  // freed, which the pre-render would allocate again on top.
  uint32_t preRenderMinFreeHeap(bool inkOnly) const;
  // The pre-render can keep 1-bit ink masks (SdCardFont::setInkOnlyPrewarm) instead of 2-bit glyphs:
  // its draw is black and white only. Not on a single-push panel (its pre-render captures the grey
  // planes from the same glyphs), and only for a native-size SD font, the font that has an arena.
  bool inkOnlyPrerenderAvailable() const;
  // Every glyph on the page is drawn at the font's own size: a scaled draw (a heading multiplier,
  // a sized span, sup/sub, small caps) resamples the 2-bit levels, which an ink mask has lost.
  static bool pageDrawsUnscaled(const Page& page);
  uint32_t releasedPageArenaBytes_ = 0;
  // The most a pre-render pass has cost in this book, measured by the pass (PreRenderGate), and apart the most one cost
  // that drew glyphs the glyph store did not hold yet; 0 until one is. And whether the page drawn last drew such.
  uint32_t preRenderCostMax_ = 0;
  uint32_t preRenderMissCostMax_ = 0;
  bool lastPageDrewMisses_ = false;
  // Background B: advance the idle build of the next consecutive section by one bounded
  // step (state probe, heap gate, or one ~BG_BUILD_BUDGET_MS parse slice). Runs only after
  // Background A has had its slice (A keeps priority: it drives perceived page-turn speed).
  // Serialises SD access against the render task via RenderLock; skips the tick instead of
  // blocking when the render task is busy.
  void stepBackgroundSectionBuild();
  // One step of making room in the TrueType glyph store (a segment reclaimed or the index rebuilt), under a Try
  // RenderLock. True when it did work; the tick then yields to the loop.
  bool stepGlyphStoreRoom();
  // Writes the stars changed since the last save, at the first idle moment, under a Try RenderLock. True when it did;
  // the tick then yields to the loop.
  bool saveChangedStars();
  // The change of a star that waits for the card, saved now. Says so when the card does not take it.
  void saveStarsOfOpenBook();
  void tellBookmarkLost();
  // The bookmarks of the book, which it says so about when they cannot be read.
  void loadBookmarks();
  void noteBookmarkChanges();
  [[nodiscard]] GlobalBookmarkIndex::Book listedBook() const;
  // One step of the starred pages' upkeep (StarAnchoring): the chapter on screen's stars counted in another layout
  // moved onto their text, or a new star's text named. At most one chapter parse, in the lent secondary framebuffer,
  // under a Try RenderLock, at the glyph-store step's moments. True when it did work; the tick then yields to the loop.
  bool stepStarredPages();
  // Stars or unstars the page on screen; a new star keeps what finds its text again (StarAnchoring::forPage). The
  // caller holds the render lock.
  void toggleStarOnCurrentPage();
  // Where a jump to the star on (spine, page) lands: the page holding its text, by the offset it keeps while that was
  // counted under this section format (StarAnchoring::knownOffset). Without one, that page while the star was counted
  // in `expectedLayout`, the layout the chapter will be shown in (0: not known yet), else by its XPath (a chapter
  // parse). A star without an anchor goes by its page. The caller holds the render lock.
  NavigationTarget starJumpTarget(uint16_t spine, uint16_t number, uint32_t expectedLayout);
  // What Background-B, the idle glyph-store step and the stars wait for (LookAheadGate.h).
  LookAheadGate::Reader readerAtWork() const;
  bool lookAheadMayRun() const { return LookAheadGate::mayLookAhead(readerAtWork()); }
  // The image lane's step, with the RenderLock held. What it found in its window (LaneBeforeBuild::Window): Dirty when
  // it did a page's worth of work this tick (the caller then yields to the loop); Background-B may borrow only on
  // Clean or Closed. Its list is the window; during Background-C's build, the page on screen alone.
  LaneBeforeBuild::Window stepImageWarmLocked();
  // The lane between two slices of Background-C's build. True when it decoded, and the tick was spent; false leaves the
  // tick to the build.
  bool stepImageLaneDuringBuild();
  // Background-C's arena where its build holds the buffer, or nullptr: a decode beside it works above its cursor.
  BuildArena* arenaOfBuildHoldingBuffer() const;
  // What a lend that draws nothing keeps (a star parse, a decode into the image caches, a note's capture, B's quiet
  // borrow): the page on the glass, unless the framebuffer holds a page staged for the next turn, which has to stay.
  ScratchLend::Keeps quietLendKeeps() const;
  // A decode would be cut short or hold up a press: a gesture is in flight, or a page has only just moved.
  bool imageLaneMustWait() const;
  // Whether a decode here also writes the page's grey caches.
  bool imageLaneWarmsGrayscale() const;
  // warmPageForImageLane() with the buffer taken back from Background-B first, if B holds it. False
  // when there was no buffer to lend, so nothing was done.
  bool warmPageTakingBuffer(const Page& page, int spine, int pageIndex, bool onScreen, bool warmGrayscale);
  // Decode one page's missing image caches into the borrowed secondary buffer (or, during a build that holds it, what
  // the build leaves free of it), writing no framebuffer byte. `onScreen`: the page is the one displayed; once the
  // images it showed as placeholders are cached it is redrawn. Always returns true (the tick was spent).
  bool warmPageForImageLane(const Page& page, int spine, int pageIndex, bool onScreen, bool warmGrayscale);
  // The memory ladder (ImageMemoryLadder): warms `page`'s missing image caches at (xOffset, yOffset), and while a
  // decode is short of memory, decodes again with font memory freed, step by step. `arena` is the decode scratch
  // (the lent framebuffer), rewound between steps. `drawsPage`: the page is drawn next, so its glyphs are put into
  // the glyph store before the light step frees what a miss needs. Returns where it ended: Done, Emergency, or what
  // finishLadder() is for; at DropAccent the book already keeps one accent family fewer.
  ImageMemoryLadder::Action warmImagesClimbingLadder(const Page& page, int xOffset, int yOffset, bool forceLoad,
                                                     bool warmGrayscale, BuildArena* arena, bool drawsPage);
  // The ladder's DropAccent and Restart, once the decode scratch is home: the book's fonts are loaded again and the
  // next render lays the chapter out; or the device restarts to the reader. True when the page must not be drawn now.
  bool finishLadder(ImageMemoryLadder::Action action);
  // The scan pass over `page`'s text and the prewarm of every font and style it uses: TrueType glyphs into the glyph
  // store, built-in ones into the decompressor's page slots.
  void prewarmPageFonts(const Page& page, int xOffset, int yOffset);
  bool memoryDegradedPage(int spine, int page) const {
    return memoryDegradedSpine_ == spine && memoryDegradedPage_ == page;
  }
  bool glyphStarvedPage(int spine, int page) const { return glyphStarvedSpine_ == spine && glyphStarvedPage_ == page; }
  bool imageWarmGaveUp(int spine, int page) const;
  void noteImageWarmMiss(int spine, int page);
  // Lend the secondary framebuffer to Background-B's build arena. Mirrors the Background-C
  // borrow site in buildSection(): the lent block never enters the heap, so the return cannot
  // fail on a fragmented hole, and the build's scratch — parse working set, inflate ring, CSS
  // index — bump-allocates inside it instead of competing for the ~24 KB the reading heap has
  // left. Sets the single-buffer display flags AA/fast-diff need while the buffer is away.
  // Returns false (changing nothing) when there is no secondary buffer to lend or the arena
  // could not be constructed. Requires backgroundSection_ to exist and its build not started.
  bool beginBackgroundBorrow();
  // For a second try alone (SecondTry::Memory::Released): the secondary buffer goes to the heap, the most memory there
  // is for a build. Also counts as Background-B's borrow, and ends as one, but the buffer may not come back
  // (noRestartSpine_). What was staged for the next page is given up.
  bool beginBackgroundRelease();
  // Whether Background-B's next build is the second try, before the chapters after this one.
  [[nodiscard]] bool secondTryDue() const;
  // Starts the second try in one of the two, by what it is due and what there is. False when it is not to begin now.
  bool beginSecondTry(uint32_t borrowFreeFloor);
  // The second try's build has ended: keeps the better of the two layouts, gives the memory back, and says what
  // follows.
  void finishSecondTry(Section::BuildStep step);
  // heldLayout_ takes its place. The chapter's file must not be open.
  void settleHeldLayout();
  // The turn off the page on screen into another layout of its chapter: the one that waits (heldLayout_), or at the end
  // of a chapter cut short the one its second try is still to make, which the reader then waits for. The page is found
  // by its text (EpubNavigationTarget::turnOffPage). False for every other turn.
  bool turnIntoNewLayout(bool isForwardTurn);
  // A hint on the next pages that the chapter is cut short, once each time one is entered.
  void hintAtCutChapter();
  // Hand the borrowed buffer back to the display and restore the normal AA/fast-diff paths.
  // Discards Background-B's in-flight build first — not optional: the build's live state
  // (parser, inflate ring, CSS index) points into the lent region, which is about to become
  // a framebuffer again. No-op unless Background-B currently holds the borrow. The one path
  // that must NOT call this is the buildSection() adoption, where the borrow transfers to
  // Background-C with the build intact; it clears backgroundBorrowActive_ directly instead.
  // `preemption`: a live build discarded here counts toward BG_BUILD_MAX_PREEMPTIONS; false for
  // an overlay opening or a yield to an image decode, which say nothing about the parse fitting.
  void endBackgroundBorrow(bool preemption = true);
  // Background-B gives its borrowed buffer back to an image decode the reader is about to see (LaneBeforeBuild): the
  // live build is discarded, not counted as a preemption, and counted as a yield instead. `to` names the decode.
  void yieldBackgroundBorrowToImages(const char* to);
  // Background C: advance the incremental build of the CURRENT section (the one the reader is
  // looking at) by one bounded slice. Runs only while `section` has an active build, with the
  // highest reader-build priority (ahead of A and B). On a newly built target page or on
  // completion it posts a requestUpdate() so the render task draws it; on completion it resolves
  // the nav target and transitions back to READING; on a failed/degraded build it latches a
  // blocking-rebuild fallback. The slice starts through ReaderBuildSlice::run, which tries the
  // render lock and skips the tick when it is held. `work` and `press` are serviceBackgroundWork's.
  void stepCurrentSectionBuild(InputFirst::Work work, const InputFirst::Press& press);
  // The slice itself, with the render lock and HalPowerManager::Lock held (ReaderBuildSlice::run).
  void runCurrentSectionSlice();
  // What follows a slice that returned `step`: the low-heap guard, the target and page the build now reaches, and the
  // build's end. Under the same locks.
  void afterCurrentSectionSlice(Section::BuildStep step);
  // Proactive low-heap guard of a resident build (the AA buffer kept): it bails to the released path before the heap
  // reaches the fault zone. False for a build that already runs released, with that headroom.
  bool residentBuildHeapLow(uint32_t freeBytes, uint32_t contig) const;
  // How the current section's (re)build should run. Resident/Released are both incremental
  // Background-C builds (responsive, build-while-you-read); they differ only in whether the
  // secondary buffer stays in RAM or is freed for headroom on a tight heap. Blocking is the old
  // synchronous path, used only when C can't apply (latch set, no buffer, or a CSS-fallback
  // rebuild — decided by the caller).
  enum class SectionBuildMode : uint8_t {
    Blocking,             // synchronous build (no mid-build display)
    IncrementalResident,  // Background-C, secondary buffer kept resident
    IncrementalReleased,  // Background-C, secondary buffer released for headroom, restored after
  };
  // Pick the build mode (blocking-fallback latch / buffer presence aside). X3 always releases
  // (its baseline lives in the controller, so a resident buffer only starves the build); X4
  // releases for CSS books (resident reliably css-degrades) and for non-CSS books that don't fit
  // the in-place floors, keeping the buffer resident only for non-CSS builds that do fit.
  // inflatedSize: the spine's uncompressed size (see heapAllowsInPlaceBuild); 0 = unknown.
  SectionBuildMode chooseSectionBuildMode(bool embeddedStyle, size_t inflatedSize) const;
  // Render params for a section build of `spineIndex`, identical to what buildSection()
  // passes to createSectionFile — B must build the exact variant the foreground will load.
  Section::BuildParams makeSectionBuildParams() const;
  // The book's other font families, which makeSectionBuildParams() fills and points the params at: a build keeps
  // its params across slices, so the table lives as long as the reader.
  mutable BlockFontFamilies bookFontFamilies_;
  mutable BackupFontSet backupFonts_;  // likewise, BuildParams::backupFonts
  // The size of the book's running text (BodySize), read once at open: 100 until it has been measured.
  uint8_t bookBodySizePct_ = 100;
  // Not measured yet (BodySize::read gave 0): the builds count their running text (BuildParams::measureBodySize) until
  // one decides it (adoptBuiltBodySize).
  bool bodySizeUndecided_ = false;
  // Takes the body size `built` decided, if it is the first to: keeps it for the book, and returns true when it is not
  // the size the chapters were laid out at so far, so the chapter on screen is to be laid out again (relayoutPending_).
  bool adoptBuiltBodySize(const Section& built);
  // Drop all Background-B state (aborting a partial build and deleting its partial cache
  // file via ~Section). Resets the overlay percent.
  void resetBackgroundBuild();

  void renderContents(RenderLock& lock, std::unique_ptr<Page> page, int orientedMarginTop, int orientedMarginRight,
                      int orientedMarginBottom, int orientedMarginLeft);
  // Renders page content into the frame buffer (prewarm + BW pass) without drawing the status bar
  // or flushing to the display. Used by the pre-render pass so the status bar can be superimposed
  // at display time with live values (clock, battery). Returns the number of glyphs the font
  // decompressor could not find memory for -- they drew nothing, so the page is incomplete.
  uint16_t renderPageContentOnly(const Page& page, int orientedMarginTop, int orientedMarginRight,
                                 int orientedMarginBottom, int orientedMarginLeft);
  // Draws a single text-only page from an in-progress Background-C build (no pre-render arming; its
  // AA only where BuildPageGray gives it one). Releases the lock before the waveform wait (like renderContents) so a C
  // build slice can run on the loop task during the refresh.
  // `drawBlock`: the arena block the page's TextBlock bytes live in, when the caller loaded the
  // page from the build's lent region. Released here, before the lock is, so a build slice that
  // runs during the waveform wait finds the arena cursor where it left it. The page is freed here for the same
  // reason: the build gets its heap back before it resumes.
  void displayBuildPage(RenderLock& lock, std::unique_ptr<Page> ownedPage, const RenderLayout& layout,
                        BuildArena::Block* drawBlock = nullptr);
  // The end of displayBuildPage(): lets the render lock go and waits for the refresh it started, so that the loop
  // task's build slices run meanwhile (without the bus lock where BuildDuringRefresh::waitsOffBus says so).
  void waitForBuildRefreshUnlocked(RenderLock& lock);
  // Draws the status bar over the current frame buffer and flushes to the display.
  // Handles the refresh cycle and grayscale AA pass. page must be the same page
  // that was last rendered into the buffer (needed for image AA re-render).
  void displayPreRenderedPage(const Page& page, int orientedMarginTop, int orientedMarginRight,
                              int orientedMarginBottom, int orientedMarginLeft);
  // True when the page currently being rendered is already on its way out, so its
  // anti-aliasing touch-up (cosmetic, and uncancellable once started) should be dropped.
  // Covers the whole gesture, not just its tail: the sampler seeing a press edge, a
  // navigation button being held, and an update already queued by a completed turn.
  // Advisory — call it from the render task as late as possible, and never gate anything
  // the next frame depends on it.
  bool aaPreemptedByNavigation() const;

  // True when this panel runs the AA pass deferred (from the idle loop) rather
  // than inline (hidden inside a running waveform). Inline needs a panel that can
  // genuinely overlap -- see GfxRenderer::supportsAsyncRefresh -- and the X3
  // defers even though it can, for the scheduling reasons the pre-render guards
  // below describe.
  //
  // Every deferred-AA user needs those guards: the pass is cancelled by a queued
  // update, so a pre-render armed before it runs preempts it *every time* and the
  // AA is never applied. That is not an X3 property, it is a property of
  // deferring, which is why this is one predicate and not a board name.
  bool usesDeferredAa() const;
  // If the frame buffer currently holds a pre-rendered next page, redraw the current page
  // into it (no status bar, no flush). Restores the invariant other activities — notably
  // SleepActivity's OVERLAY mode — rely on when transitioning out of the reader.
  // True when a pre-render was staged in the write buffer and the page on the panel is drawn there again.
  bool restoreCurrentPageToBufferIfPreRendered();
  void renderStatusBar() const;
  // The book percentage and the chapter title the status bar shows; section must be loaded.
  ProgressPpb statusBarBookProgress() const;
  // As the status bar writes it, for every other place that names it.
  int statusBarBookPercent() const { return statusBarBookProgress().percentHalfEven(); }
  std::string chapterTitle() const;
  // The status bar's time left in the chapter or the book ("~12m"), at the reader's pace. Empty while it is switched
  // off or no pace is known yet.
  std::string timeLeft(ProgressPpb bookProgress, const ChapterPageSpan::Display& chapter) const;
  static bool showsTimeLeft();
  // The pace the statistics hold for this book, read once an open and only where the status bar shows a time left.
  // From the loop task, no lock held.
  void askReadingPace();
  // A page's even share of the text of the chapter file on screen; 0 without a page.
  uint32_t textBytesPerPage() const;
  // The page with `pageBytes` of text was turned (turnGapMs_ is set): its time goes into the pace. Lock held.
  void timePageLeft(bool isForwardTurn, uint32_t pageBytes);
  // The TOC entry of the page shown, -1 for none. Under the render lock.
  int shownTocIndex() const;
  // The one the reader is in: that of a jump whose page the build has not come to, while the page before it is still
  // shown. nullopt while it is not known (ChapterJump::entryAt). Under the render lock.
  std::optional<int> chapterAtReader() const;
  void jumpToChapter(const ChapterJump& jump);
  // The status bar's chapter page counter: the current file's page and total, widened to the
  // whole TOC chapter when that spans several spine items (#325; see ChapterPageSpan).
  ChapterPageSpan::Display chapterPageDisplay() const;
  // The status bar's printed-page label for `page`: the label landing on it, else the last one
  // passed in this section, both parenthesised. Empty when the section has none so far.
  std::string printedPageLabelFor(uint16_t page) const;
  // What the status bar shows for the current page, recorded in progress.bin for readers of the
  // file that cannot lay the book out (EpubProgressRecord::Shown).
  EpubProgressRecord::Shown shownProgress() const;
  // Re-reads the recorded page counts of the current chapter's other spine items from the book's
  // SpinePageIndex on SD. Runs when chapterSpanSpine_ is not the current spine: -1 after a section
  // is created (spine change, settings change, cache clear) or a Background-B build completes,
  // i.e. whenever a sibling's count may have been recorded. Page turns within a spine cost nothing.
  void refreshChapterSpan() const;
  // Of the chapter last entered, resolved once for it.
  mutable ChapterBounds chapterBounds_;
  mutable ChapterPageSpan chapterSpan_;
  mutable int chapterSpanSpine_ = -1;
  // What the counter last showed, so a completed look-ahead build can tell whether it changed it.
  mutable int lastStatusBarChapterTotal_ = -1;
  mutable bool lastStatusBarChapterApprox_ = false;
  // Debug overlay: draws the background-work indicators (A: '.'/'x', B: section build %)
  // in a status-bar corner. Compiled to a no-op unless DEBUG_BACKGROUND_WORK is set.
  void renderBackgroundDebugOverlay() const;
  // Snapshot of the status-bar signals that can change while a page is otherwise idle.
  // Compared in shouldSkipPeriodicUpdate() to suppress no-op minute-tick re-renders that on
  // X3 panels accumulate visible speckle via repeated no-diff FAST refreshes.
  mutable int lastStatusBarPage = -1;
  // The spine lastStatusBarPage belongs to: renderContents() tells a tick from a turn by both (DisplayedPage).
  mutable int lastStatusBarSpine_ = -1;
  mutable int lastStatusBarBattery = -1;
  mutable int lastStatusBarClockMinute = -1;
  // The auto-sync indicator the status bar drew (refreshAutoSyncIndicator() asks for a redraw when it flips).
  mutable SyncIndicator lastStatusBarSyncIndicator_ = SyncIndicator::None;
  // A minute tick or an auto-sync indicator flip that came while the page on screen was still being
  // finished -- a pass in flight (a turn's display, its AA replay, a pre-render) or its deferred AA
  // still to run. Its refresh is asked for once all of that is done (serviceOwedPeriodicRefresh),
  // not queued behind it. Loop task only: set by shouldSkipPeriodicUpdate() (ActivityManager::loop,
  // refreshAutoSyncIndicator()), read in loop().
  mutable bool periodicRefreshOwed_ = false;
  // loop()'s idle branch: asks again for an owed minute-tick refresh once the reader has settled.
  void serviceOwedPeriodicRefresh();
  bool maybeRestartForFragmentedHeap(uint32_t freeHeap, uint32_t contigHeap);
  // The page save render() posted and loop() has not written yet, written now unless the book is finished: for
  // onExit() and a restart to the reader when they do not save the live position.
  void writeOwedPageSave();
  // The place in a chapter that is not laid out, or not to its end, or has no page, saved for a book left there. False,
  // with nothing written, where the chapter is laid out or the place is the one the book was opened at.
  bool savePlaceInText();
  // What a restart to the reader must save first, since it skips onExit: the position, when it is authoritative (else
  // a page save still owed), and the link back stack.
  void saveStateForRestart();
  // A layout change mid-session (a per-book override, the orientation, a status bar of another height, the memory
  // ladder's fewer families): the section goes, and the next render builds it again at the text on screen.
  void resetSectionKeepingPosition();
  // The place in the book's record becomes the one to open at.
  void goToSavedPlace(const EpubProgressRecord& record);
  // Whether the place shown may be saved: not over one that is on the card and has not been read yet (UnreadPlace).
  // Found at last, loop() goes there.
  bool maySavePlace();
  // The place on the card is lost, or there never was one.
  void forgetLastPush();
  // The place a record names, none for a torn one, one of the old form or a chapter the book does not have.
  std::optional<EpubProgressRecord> savedPlaceIn(const uint8_t* data, size_t size) const;
  // What the old readers of text files left (TxtStateMigration), at the open, or from loop() where it could not be read
  // then and can be now. False: it still cannot.
  bool moveOldTextState(TxtStateMigration::Jump* jump);
  void moveOldTextStateLate();
  // The page shown is not where the reader left off: that place could not be read, or loop() is about to go there. It
  // is neither sent to a sync server nor compared with what one has.
  [[nodiscard]] bool savedPlaceAwaited() const {
    return unreadPlace_.waiting() || savedPlaceFound_.load(std::memory_order_acquire);
  }
  // The reader goes to a place it was asked for (UnreadPlace::settle()), also where loop() was about to go to the
  // saved one. With the render lock held.
  void placeWasAskedFor() {
    // The book's start, drawn before this in place of the saved one, is not to go over it.
    if (savedPlaceAwaited()) pendingProgressSave.pending.store(false, std::memory_order_relaxed);
    unreadPlace_.settle();
    savedPlaceFound_.store(false, std::memory_order_relaxed);
    pageTimed_ = false;
  }
  UnreadPlace unreadPlace_;
  // Written before savedPlaceFound_ is set and read after. None: a text's record, of the old form or no record at all.
  std::optional<EpubProgressRecord> savedPlace_;
  std::atomic<bool> savedPlaceFound_{false};
  void saveProgress(int spineIndex, int currentPage, int pageCount,
                    std::optional<uint16_t> paragraphIndex = std::nullopt,
                    const std::optional<EpubProgressRecord::Shown>& shown = std::nullopt,
                    const std::optional<NavigationTarget::TextPlace>& text = std::nullopt);
  // Writes the canonical EPUB progress.bin record (EpubProgressRecord): spine(2) + page(2) +
  // pageCount(2) + percent(1), plus paragraph(2) when one is given, plus what the status bar
  // showed and where the page starts in the text when those are given. Used by the per-page saveProgress() and by
  // transient writers (sync restore, bookmark jump) so the on-disk format stays consistent regardless of caller. Static
  // (and shared across the split EpubReaderActivity/EpubReaderSync translation units) since it
  // needs no instance state.
  static bool writeReaderProgressCache(const std::string& cachePath, BookFormat format, int spineIndex, int currentPage,
                                       int pageCount, uint8_t percent,
                                       std::optional<uint16_t> paragraphIndex = std::nullopt,
                                       const std::optional<EpubProgressRecord::Shown>& shown = std::nullopt,
                                       const std::optional<NavigationTarget::TextPlace>& text = std::nullopt);
  // The place a sync has just set in navTarget, written before its chapter is laid out: a restart until then finds it,
  // and Home shows its percent.
  bool writeSyncedPlace() const;
  // Jump to a percentage of the book (0-100), mapping it to spine and page.
  void jumpToPercent(int percent);
  // The spine and the position within it that `percent` (0-100) of the book falls on. False
  // when the book has no size or spines to measure.
  bool resolvePercent(int percent, int& targetSpineIndex, ProgressPpb& spineProgress) const;
  void onReaderMenuConfirm(EpubReaderMenuActivity::MenuAction action);

  // Open word selection over the current page, or the dictionary picker when no
  // dictionary is configured. Both suspend background work for their duration.
  // From a long press, (touchX, touchY) is the point in the reader's frame: the word under it is looked up at once.
  void openDictionary(int touchX = -1, int touchY = -1);

  // Quiesce background work and hold it quiesced until resumeBackgroundWork(),
  // so a lookup does not compete with the look-ahead for a heap that is already
  // fragmented by the time anyone reaches for a dictionary.
  //
  // Releases the lent 48 KB region and the build arena inside it, aborts a
  // still-live look-ahead build, and discards the pre-rendered next page. Then
  // latches, so nothing re-arms while the overlay is up.
  //
  // Deliberately does NOT discard a look-ahead build that already finished.
  // Section building is designed to resume from previous work: an aborted build
  // keeps its completed extraction so the retry skips the inflate, and a
  // finished build's real product is the cache file on the card, not the
  // in-memory Section (which is a page-offset LUT worth a few hundred bytes).
  // The look-ahead's own Probe state makes the point -- it drops the Section as
  // soon as loadSectionFile() finds the file. Throwing it away here would free
  // nothing worth having and cost the next visit a needless re-open.
  void suspendBackgroundWork();
  void resumeBackgroundWork();
  // Takes down the live bars and the note, and stores what the Layout sheet still owes. Call it before a screen takes a
  // copy of the settings; startActivityForResult() calls it too, and a second call in one pass finds nothing to do.
  // True when the book is being opened again: the caller then opens no screen.
  bool settleForScreen(const char* screen);
  // Before a screen opens over the page, the bars' own or another (startActivityForResult): Background-B's borrow
  // handed back and the work staged for the page under it dropped. Under RenderLock.
  void prepareForOverlay(const char* overlay);
  // The deferred AA and the pre-render staged for the page dropped, `by` named in the log. Under RenderLock.
  void dropStagedPageWork(const char* by);
  // The page a sync sends as the reader's, and its chapter's length. nullopt while the build of the chapter has not
  // come to the place jumped to: nothing is sent then, for all there is to send is the chapter's start. The caller
  // holds the render lock.
  using SyncPlace = NavigationTarget::SyncPlace;
  [[nodiscard]] std::optional<SyncPlace> placeForSync() const;
  // A sync the reader asked for before that: started once the place is known. It goes with the reader, with the book
  // marked as read, and with a chapter that could not be laid out.
  std::optional<SyncLaunchMode> syncOwed_;
  // True when it was started.
  bool startOwedSync();
  // False when none was started: there is no book to sync, or the place is not known yet. A sync the reader asked for
  // is owed then.
  bool launchKOReaderSync(SyncLaunchMode mode = SyncLaunchMode::COMPARE,
                          const SyncPositionOverride* positionOverride = nullptr,
                          const SyncPostAction& postAction = {});
  // Whether the book can be synced with KOReader: there is an account, and it is no TXT, whose places KOReader names in
  // another way.
  bool syncAvailable() const;
  // Answers the KOReader Sync key where it cannot sync (SyncKey::refusal()) and every other way to it is hidden.
  void showNoSyncNotice(StrId why);
  // onFinishedBookSyncRequested() for the finished-book screen, null for a book that has no sync.
  auto finishedBookSync() const { return epub && !epub->hasSyncPositions() ? nullptr : &onFinishedBookSyncRequested; }

  // BookFinished::launchFinishedBookFlow callback trampoline (plain fn ptr + ctx, per the
  // project's std::function-avoidance convention): pushes finishedBookSync{SpineIndex,Page,
  // PageCount}_ (stashed by the three call sites right before launchFinishedBookFlow, from the
  // same values they write to progress.bin) to the KOReader sync server, landing on whichever
  // destination the finished-book flow resolved (the toggle composes with Go Home / Open Next /
  // Search OPDS rather than replacing them, so `bookPath` may already be the moved-to-/COMPLETED
  // path and `postAction`/`target` may point at the next book or an OPDS author search).
  // Returns false when it cannot run (no credentials, or no live Epub to read a position from),
  // which tells launchFinishedBookFlow to perform the picked action itself rather than leave the
  // user on a screen where nothing happened.
  static bool onFinishedBookSyncRequested(void* ctx, const std::string& bookPath, KOReaderSyncPostAction postAction,
                                          const std::string& target);
  // Reader-close auto-push gate. Returns true if AUTO_PUSH was launched (the caller
  // must not perform its own exit — the sync activity will route to home on completion).
  // Returns false when any of the gates fails (setting off, no credentials, fewer pages read
  // this session than SETTINGS.koSyncMinSessionPages),
  // letting the caller take its normal exit path.
  bool tryAutoPushOnClose();
  // Consume a persisted standalone KOReader sync session for this EPUB, once progress.bin is
  // loaded (`savedPlace`: it held a place). An applied remote position goes over that place, here
  // and in progress.bin; a session that applied nothing leaves both as they are.
  void applyPendingSyncSession(bool savedPlace);
  // Consume a persisted bookmark-jump request (from GlobalBookmarksActivity) for
  // this book. Rewrites progress.bin to the bookmarked position before the normal
  // reader startup path reads it. True when it applied one: onEnter() then lets the
  // star's text decide the page, once the book's stars are loaded (starJumpTarget).
  bool applyPendingBookmarkJump();
#if SERIAL_TEST_API
  // Opens at APP_STATE.pendingPercentJump (set by the serial CMD:ACT:READER:<path>@<n>%).
  void applyPendingPercentJump();
#endif
  void applyOrientation(uint8_t orientation);
  // The same, asked for by the reader rather than by the way the device is held: auto-rotate leaves it alone.
  void turnByHand(uint8_t orientation);
  void applyTextDarkness(uint8_t textDarkness);
  void toggleAutoPageTurn(uint8_t seconds);
  void stopAutomaticPageTurn();
  // Takes `next` as the book's own settings, saves them and lays the book out again where they need it. True when
  // the change reopens the book (Publisher Fonts it has not examined yet): this reader is on its way out, so the
  // caller does nothing more with it. `profilesSaved`: a profile was written, so the book's is read again.
  bool applyBookReaderOverrides(BookReaderOverrides next, bool profilesSaved = false);
  // The same with the book's profile looked up already.
  bool applyBookReaderSettings(BookReaderSettings after);
  // Saves the book's own values of `settings`, which are about to be the reader's. Values of the book's that could not
  // be read when it opened come into `settings` with them.
  void saveOwnSettings(BookReaderSettings& settings) const;
  // The "Next profile" action: picks it and names it on the screen.
  void pickNextProfile();
  // What a change that opens the book again (relayoutWithChangedSettings) leaves to the reader that comes up for it, as
  // this one is on its way out. Loop task.
  struct AfterReopen {
    std::string bookPath;          // empty: nothing is left
    uint32_t activityChanges = 0;  // ActivityManager::activityChangeCount() when the book was asked for
    std::string notice;            // the picked profile's name, which a message of this screen would lose
    uint8_t autoTurnSeconds = 0;   // the automatic page turn that ran, 0 for none
    std::function<void(EpubReaderActivity&)> then;  // what the same press or menu visit asked for, on the first page
    bool screenGaveWay = false;                     // settleForScreen() turned a screen away: `then` is to open it
  };
  static AfterReopen afterReopen_;
  // onEnter(): the notice and the automatic turn at once, `then` kept until a page is up (loop()).
  void takeOverFromReopened();
  std::function<void(EpubReaderActivity&)> onceShown_;
  // onButtonAction() without what follows a reopening.
  void carryOutButtonAction(CrossPointSettings::BUTTON_ACTION action, uint8_t pagesTurnedAhead);
  // An action that leaves the book: carried out in place of opening it again, which its next open makes up for.
  static bool leavesTheBook(EpubReaderMenuActivity::MenuAction action);
  void openReaderMenu();
  // The reader bars over the page: Confirm, a centre tap and a status-bar tap open them; a key bound to the reader
  // menu still opens the full menu, which the bars reach through More. Drawn by the reader itself, which lays the page
  // out again under them at each change; on the C3s a new font waits for them to close
  // (HalCapabilities::defersLiveFontChange).
  void openReaderBars();
  void onReaderBarsClosed(const ActivityResult& result);

  // --- The book's search ---
  // A search's hits while they are wanted (BookSearchSession): the results list (BookSearchActivity), and a hit shown
  // on its page, the query outlined there and the hint strip stepping through the others (Left/Right), back to the list
  // (Confirm) or closing the search (Back). Null while no search is open. Changed on the loop task under the render
  // lock; the render task reads it under the lock.
  std::unique_ptr<BookSearchSession> search_;
  // The results list: the session's last search, or the keyboard for a new one from this page; `startQuery` searches
  // for a word at once (a long Confirm in word selection).
  void openBookSearch(std::string startQuery = "");
  void onBookSearchClosed(const ActivityResult& result);
  // The page of hit `index`. The first hit a search shows saves where the reader was first (pushLinkOrigin), so Back
  // after the search returns there.
  void showSearchHit(int index);
  void closeBookSearch();
  bool bookSearchShown() const { return search_ != nullptr && search_->current >= 0; }
  // Something is drawn over the page (the live bars, a search's strip): it goes out in black and white, and the next
  // page is not drawn ahead without it.
  bool uiOverPage() const { return liveOverlayOpen() || bookSearchShown(); }
  // A key while a hit is shown. True when the search took it.
  bool handleBookSearchKey(const ButtonEventManager::ButtonEvent& ev);
  // The query outlined wherever it is on the page, and the hint strip. In the page's draw, after the status bar.
  void drawBookSearchOverlay(const Page& page, int marginLeft, int contentTop) const;
  // Where the reader is, onto the link Back stack, as a followed link saves it. False with no section to save.
  bool pushLinkOrigin();
  static NavigationTarget savedPositionTarget(const SavedPosition& saved);

  // --- The reader bars, live ---
  // Open while the bars are over the page and the reader runs under them: their input in loop(), the build of a
  // chapter laid out anew in its idle branch, the bars drawn over every page (renderContents, displayBuildPage) or,
  // where a pass has no page to draw, over the frame on the panel (paintLiveOverlay). Null while closed. Opened and
  // closed on the loop task under the render lock; the render task reads it under the lock.
  std::unique_ptr<ReaderBarsController> liveBars_;
  // The footnote sheet, the reader's other live overlay, and the link it shows (an index of currentPageFootnotes). Null
  // while closed. Opened, stepped and closed on the loop task under the render lock; the render task draws it.
  std::unique_ptr<FootnoteSheet> liveNote_;
  size_t liveNoteLink_ = 0;
  // One loop() pass with the sheet open: its input, then what it asked for. `action`: a key's action the sheet takes
  // (onButtonAction, FootnoteSheet::takesAction), carried out in place of the input.
  void serviceLiveNote(CrossPointSettings::BUTTON_ACTION action = CrossPointSettings::BTN_DEFAULT);
  // The sheet closed by its own input: it comes down and the page is drawn again.
  void closeLiveNote();
  // The sheet down, the reader leaving or another screen opening over it. Under RenderLock.
  void dismissLiveNote();
  // A live overlay came down over a chapter still being built: the build's pass draws its page once, and its popup once
  // (renderSectionBuildingPass), so both are owed again, or the overlay stayed on the panel until the build was done
  // and keepBuildPageOnScreen() then kept it. Under RenderLock.
  void oweBuildPageAfterOverlay();
  // A page is owed under the live overlay: a forced refresh asked for one, a Dark Mode change, a footnote sheet that
  // does not cover the one before, the bars shrank (a shorter panel, the Layout sheet folded), or a message is on the
  // frame (render()). Cleared by the pass that draws a page (drawLiveOverlayOverPage). Under RenderLock.
  bool liveOverlayPageOwed_ = false;
  // The panel's polarity at the last render pass, to tell a Dark Mode change in the next one (render()). Render task.
  bool renderedInverted_ = false;
  // The page under the live bars is drawn again once the chapter's build is done: a build still running drew it, its
  // pictures as placeholders, or it was on the panel when the bars opened. Under RenderLock.
  bool liveOverlayRedrawWhenBuilt_ = false;
  // The bars on the panel are not the ones the controller would draw now: they opened, or their input changed them.
  // Without it a pass with no page to draw draws nothing. Under RenderLock.
  bool liveOverlayStale_ = false;
  // A message went up over the live bars (applyLiveLayout): until they close each pass draws the page under them again,
  // or the bars painted alone left the message on the page. Under RenderLock.
  bool liveMessageShown_ = false;
  // A live overlay came down and the panel still shows it over the page: set by dismissLiveBars/dismissLiveNote,
  // cleared where a pass pins the page it puts on the panel (lastRendered*). Until then the page drawn last is not the
  // frame on the panel, and the pre-render must not be armed for it: the pass the close asked for would be classified
  // as that pre-render, draw the next page off-screen and ship nothing (#1117: a key set to Page Forward closed the
  // sheet from main.cpp, the same tick's loop() re-armed the pre-render, and the sheet stayed until the next press
  // turned the page). Under RenderLock.
  bool overlayLeftOnPanel_ = false;
  // A change on the Layout sheet waits for the bars showing it to be painted (serviceLiveBars). Loop task only.
  bool liveLayoutOwed_ = false;
  // The live bars showed the page in another layout: the pass that takes them off cleans the panel where that is cheap
  // (dismissLiveBars). Under RenderLock.
  bool liveLayoutChanged_ = false;
  // Layouts of this chapter the live bars have seen complete on the card (noteLiveLayoutBuilt): the one they opened
  // on, every build that ended under them, every page drawn from a complete chapter. A change back to one goes in at
  // once and its page comes with the bars in one refresh, where a new one shows the bars first while it builds.
  // Cleared when the bars close. Under RenderLock.
  struct BuiltLiveLayout {
    ReaderLayoutValues values;
    int spine = -1;
  };
  std::array<BuiltLiveLayout, 8> builtLiveLayouts_{};
  uint8_t builtLiveLayoutsNext_ = 0;
  void noteLiveLayoutBuilt();
  // The Layout sheet asks for a layout other than the page's, and one this chapter already has on the card.
  bool liveLayoutChangeIsBuilt();
  // The live bars are open. False at compile time where they never open (the C3s), so their code drops out there.
  bool liveBarsOpen() const;
  // Something the reader draws over its page and takes the input for is open: the live bars or the footnote sheet. The
  // hooks below are the overlay's: painted over the frame on the panel when no page is due, drawn over a page that is.
  bool liveOverlayOpen() const;
  // The open overlay into the frame being drawn. Under RenderLock.
  void drawLiveOverlay();
  // One loop() pass with the live bars open: their input, then what it asked for.
  void serviceLiveBars();
  // The Layout sheet's values applied as they changed, the page owed, and the bars told what the book is read with now.
  // True when the book is opened again instead.
  bool applyLiveLayout();
  // The bars closed by their own input: they come down, and the reader does what they asked (onReaderBarsClosed).
  void closeLiveBars();
  // The bars down without their result: the reader is leaving, or another screen opens over it. Under RenderLock.
  void dismissLiveBars();
  // Before the bars are taken down without their result (another screen, the book closed, sleep): the star and the
  // Auto-Rotate switch they show as changed are changed. Under RenderLock.
  void applyLiveBarsToggles();
  // Whether this pass has a page to draw under the live bars; without one it paints only the bars (render()).
  bool liveOverlayPageDue() const;
  // The bars over the frame on the panel, for a pass with no page to draw, when they changed. Releases `lock` for the
  // refresh.
  void paintLiveOverlay(RenderLock& lock);
  // The refresh for a pass that puts the bars, the footnote sheet or a search's strip over the page: `mode`, or HALF
  // where a picture's gray is on the glass (pictureGrayOnGlass_) and "Refresh after image pages" is on.
  HalDisplay::RefreshMode overlayRefreshMode(HalDisplay::RefreshMode mode) const;
  // The refresh for a new page: `mode`, or the one its pictures need (ReaderUtils::pictureRefreshMode).
  HalDisplay::RefreshMode pictureRefreshMode(HalDisplay::RefreshMode mode, const Page& page);
  // The page's refresh is under way: a HALF or a FULL drives every pixel, so no picture's gray is left on the glass.
  void notePageRefreshSent();
  // The bars into the frame being drawn, over `page`, its top at `pageY`, and its status bar; the page is the one owed.
  // `redrawWhenBuilt`: liveOverlayRedrawWhenBuilt_. Under RenderLock.
  void drawLiveOverlayOverPage(const Page& page, int pageY, bool redrawWhenBuilt);
  // The sizes the reader's font offers, for the Layout sheet.
  ReaderSizeList layoutSheetSizes() const;
  // The Layout sheet's values (ReaderLayoutValues) of a book read with `settings`: as this one is read now, and as the
  // global settings alone have them.
  static ReaderLayoutValues layoutValuesOf(const BookReaderSettings& settings);
  ReaderLayoutValues effectiveLayoutValues() const { return layoutValuesOf(settings_); }
  static ReaderLayoutValues globalLayoutValues() { return layoutValuesOf({}); }
  // What the Layout sheet offers. Kept until the bars open again, as a change can be stored after they are gone. Loop
  // task.
  OfferedProfile offeredProfile_;
  enum class LayoutApplied : uint8_t {
    Done,
    NotStored,   // the profile could not be written: it keeps its values, and a message says so
    BookReopens  // instead of being laid out: this reader is on its way out
  };
  // Stores a change on the Layout sheet where its scope says, and lays the book out with it. `fontAtEntry`: the tab's
  // (TabState::fontAtEntry()).
  LayoutApplied applyReaderLayout(const ReaderLayoutChange& change, std::optional<ScopeFont>* fontAtEntry);
  // Its first half: the values are the book's, the settings' or the profile's from here on, and the chapter keeps the
  // layout it has. False when the profile could not be written; the scope counts all the same. Reads and writes the
  // card. The caller may hold the render lock.
  bool storeReaderLayout(ReaderLayoutChange change, std::optional<ScopeFont>* fontAtEntry);
  // The Layout sheet where it shows what the book is not laid out with yet, for bars that are taken down without their
  // result: a font that waits for them to close, or a change that waits for them to be painted. Loop task.
  std::optional<ReaderLayout::TabState> owedLiveLayout() const;
  // settings.json for the Layout sheet's last change, owed until that change's page is up: 0.2 s on the X3 that the
  // page waited for at each step. Whatever ends the reader or opens a screen over it before that writes it first, and
  // the chapter's layout, which leaves no heap for it, waits for it. Nothing reads the file meanwhile. Loop task, but
  // for a restart out of a render pass (saveStateForRestart).
  std::atomic<bool> settingsSaveOwed_{false};
  void saveSettingsOncePageIsUp();
  void saveOwedSettings();
  // After a change of the book's own settings or the global ones: opens the book again where its Publisher Fonts now
  // apply and were never examined, or Publisher Styles were switched on (`stylesSwitchedOn`) and its stylesheet was
  // never compiled (true), else lays it out again from the page on screen. `layoutTabBefore`: only the Layout sheet's
  // values have changed, from these, and the page on screen shows it first (previewLayoutChange).
  bool relayoutWithChangedSettings(bool stylesSwitchedOn, const ReaderLayoutValues* layoutTabBefore = nullptr);

  // --- The page on screen laid out alone, for a change on the Layout sheet (LayoutPreview,
  // docs/design/layout-preview.md) Made once the tab is open, gone with the page it is for. Under RenderLock, all of
  // these too.
  std::unique_ptr<LayoutPreview> layoutPreview_;
  // Makes one for the page on screen where there is none. `sectionValues`: what the chapter is laid out with. False
  // while its layout is not complete.
  bool beginPreview(const ReaderLayoutValues& sectionValues);
  // Looks for that page's place in the chapter's text for about `budgetMs` (0: until it is settled). True once it is
  // known.
  bool lookForPreviewPlace(uint32_t budgetMs);
  // The same in the live bars' idle time, where nothing is drawn or refreshed meanwhile. Takes the lock itself.
  void stepPreviewPlace();
  // A change on the Layout sheet can show on the page alone. True as well while its place is still being looked for.
  bool previewTakesChanges() const;
  // The Layout sheet's values have changed from `before`, and the book is read with the new ones now: has the next pass
  // lay the page out alone. False where it cannot: the chapter is laid out anew then.
  bool previewLayoutChange(const ReaderLayoutValues& before);
  // The reader is where the preview's page is: on its page of the section, or on the way to its text.
  bool atPreviewedPlace() const;
  // The page on screen is the preview's, not one of the section's.
  bool previewShown() const;
  // The section's pages are of the layout before the change, until the chapter is laid out anew.
  bool sectionStale() const;
  // render(): drops a preview the reader has left, or that no longer lays out as the book is read, and lays the page
  // out where a change wants it.
  void settlePreview();
  void layOutPreviewPage();
  Section::BuildParams previewBuildParams() const;
  // layOutPreviewPage() laid the page out that the pass it runs in draws. Render task.
  bool previewIsNew_ = false;
  // Without its page the section is all there is: one of another layout is laid out anew, as before.
  void dropPreview();
  // The next section is the preview's chapter laid out anew, and its place there the target.
  void aimAtPreviewedPlace();
  // In idle time, the page on the glass: the chapter is laid out anew, under the bars as well, so that the next page is
  // there when they close; the next change gives it up (previewLayoutChange). True when that has begun.
  bool startRelayoutBehindPreview();
  // What is over the page leaves room for it (hasPendingBackgroundWork asks too).
  bool relayoutMayStart() const;
  // The section, laid out whole, is what the next such change goes back to, and going back to it: the layout under way
  // given up, the section before it from the card. False where that one is not to be had; the section is gone then.
  void noteWholeSection();
  bool goBackToWholeSection();
  // A turn from the page laid out alone to the next one, laid out alone too, from its first word; or back to the one
  // before it, as it was. False where that cannot be done (a next page that does not start with text, or that would be
  // the same one again; the first of them, back), with nothing changed. Under RenderLock.
  bool turnOnAlone();
  bool turnBackAlone();
  // The page on screen is to be the one at `next`, its number `step` from this one's until the new layout gives it one.
  void showAlone(const PagePreview& next, int step);
  // A turn forward goes to the section's next page, which is worth drawing ahead. No as well where only a look at the
  // section's pages would tell (EpubNavigationTarget::pageIn): the turn does that, once.
  bool turnsToNextPage() const;
  // The page of the section, or of its running build, an offset of the chapter's visible text falls on.
  std::optional<int> sectionPageAt(uint32_t offset) const;
  // The page of the new layout that the preview's stands for (LayoutPreviewPages::standsFor), once the build has come
  // past it; and the reader put there.
  std::optional<int> previewedPageInSection() const;
  void landOnPreviewedPage(int page);
  // navTarget resolved in the section, complete now: the page it names, or the one the preview stands for.
  void resolveTargetInSection();
  // A turn from the preview's page: to what comes after it or before it, which lies on no page of the section it can be
  // counted from. nullopt: turned as any page.
  std::optional<bool> turnFromPreview(bool isForwardTurn);
  // The pages the status bar counts for the spine item on screen: an estimate while it is being laid out.
  int shownPageCount() const;
  // The page on screen, from wherever it is: the preview, the running build (its text in `arena`, where given), the
  // section's file. Null without one.
  std::unique_ptr<Page> loadShownPage(BuildArena* arena = nullptr) const;

  // A tap on the status bar band (TapZones::statusBandFor), touch boards only.
  bool statusBarTapped() const;
  void openQuickOverrides();
  bool getEffectiveEmbeddedStyle() const;
  bool getEffectiveBionicReading() const;
  // The Images setting for this book: its override, else the setting (CrossPointSettings::IMAGE_RENDERING).
  uint8_t imageRenderingSetting() const;
  // Tells the pictures what their 1-bit cache is for (ImageBlock::setOneBitRule).
  void takeOneBitRule();
  // How this page's images are drawn: the setting, Display drawn as Black & White in Dark Mode on a panel without grays
  // there (ReaderImageMode::forOutput). Every gray-pass and gray-canvas decision reads this one.
  uint8_t getEffectiveImageRendering() const;
  // Whether the page's images take part in its gray pass: not in Black & White (ReaderImageMode).
  bool imagesTakeGrayPass(const Page& page) const;
  // What the page's gray pass draws, text, pictures or both; nothing: the page has none (PageGrayPass.h). Every site
  // that plans, runs or owes the pass of a page that may have pictures asks this; one of a page of text alone asks
  // getEffectiveTextAntiAliasing().
  PageGrayPass::Covers grayPassFor(const Page& page) const;
  // The same where the page is not at hand, only whether it has pictures the pass draws.
  PageGrayPass::Covers grayPassGiven(bool pageHasPictures) const;
  // Pictures take a gray pass of their own: Dark Mode, on a panel that lays one over an inverted page.
  bool graysPicturesInverted() const;
  uint8_t getEffectiveParagraphAlignment() const;
  // Text Anti-Aliasing is on, on a panel that shows gray at all: pictures have their grays with it too.
  bool grayIsWanted() const;
  // Text edges show in gray: wanted, and not lost to Dark Mode (DarkMode::showsTextAntiAliasing).
  bool getEffectiveTextAntiAliasing() const;
  // Text Anti-Aliasing's Fast, where the panel draws it (one refresh for a text page and its grey): the book's own
  // choice, else the setting. On any other panel Fast is the setting's On, and pages go the two-pass way.
  bool getEffectiveFastTextAntiAliasing() const;
  // Off, Fast or Two-Pass (CrossPointSettings::TEXT_ANTI_ALIASING): the book's own choice, else the setting.
  uint8_t effectiveTextAntiAliasingMode() const;
  // The book's own left and right margin, else the setting (CrossPointSettings::screenMarginHorizontal).
  uint8_t getEffectiveMarginHorizontal() const;
  bool getEffectiveExtraParagraphSpacing() const;
  // The book's own text darkness, else the setting. The renderer carries it while the book is open and gets the
  // setting back on exit, the darkness every other screen draws with.
  uint8_t getEffectiveTextDarkness() const;
  bool onePassTextFor(const Page& page) const;
  bool onePassComposedFor(const Page& page) const;
  bool displayComposedOnePass(const Page& page, int marginLeft, int contentTop, HalDisplay::RefreshMode mode);
  bool displayPageOnGrayCanvas(const Page& page, int marginLeft, int contentTop, const uint8_t* capLsb,
                               const uint8_t* capMsb, bool picturesAreBoxes, bool forceLoadLargeImages);
  bool picturesGoOutInGray() const;
  bool getEffectiveHyphenation() const;
  bool getEffectiveFontSizeNormalization() const;
  bool getEffectiveGuideDots() const;
  bool getEffectiveInlineFootnotePreviews() const;
  int getEffectiveReaderFontId() const;
  // getEffectiveReaderFontId(), and the family it resolved to (a built-in's label or an SD family
  // name) when `familyOut` is given.
  int resolveReaderFont(std::string* familyOut) const;
  uint8_t getEffectiveLineSpacingStep() const;
  // The vertical-text request the book's sections are built with: its override, else the setting; Off for a language
  // that is never set vertically.
  VerticalText getEffectiveVerticalText() const;
  LineSpacing getEffectiveLineSpacing() const;
  // The line spacing `epub` is laid out with at `step` (CrossPointSettings::LINE_COMPRESSION) in body font `fontId` at
  // the stored size `pointSize`: Chinese, Japanese and Korean books by an em pitch, others by a factor on the font's
  // line height. The reader and the sleep screen's page both take it from here, so both build under one section key.
  static LineSpacing lineSpacingForBook(uint8_t step, const Epub& epub, int fontId, uint8_t pointSize,
                                        const GfxRenderer& renderer);
  // Re-point navTarget at the page currently displayed. Must be called after every move of
  // section->currentPage that stays inside the loaded section — see the definition for why.
  void anchorNavTargetToCurrentPage();
  // The page the reader moved to while its chapter is being laid out, for loop() to save: the passes of a build post
  // none, and without it a sleep or a power cut then opened the book where the build began (issue #75).
  void postPlaceDuringBuild();
  // Records the text `target` landed on, for readingOffset().
  void noteLandedText(const NavigationTarget& target);
  // That text while the reader has not turned from its page.
  [[nodiscard]] std::optional<NavigationTarget::TextPlace> landedPlace() const;
  // Where the reader is in the chapter's text, for a position that has to outlive the layout: the text they landed on
  // while they stay on that page, otherwise the page's start. The landed text sits somewhere on its page, so the
  // page's start would lie before it and every relayout would walk the reader back a little.
  [[nodiscard]] std::optional<uint32_t> readingOffset() const;
  // The same for progress.bin: also which of the pages of pictures before that text the page is.
  [[nodiscard]] std::optional<NavigationTarget::TextPlace> readingPlace() const;
  bool stepPageState(bool isForwardTurn);
  bool stepPageStateLocked(bool isForwardTurn);
  void pageTurn(bool isForwardTurn);
  // Jump `count` pages (the 10-page double-click action): steps the page state under one lock
  // and makes pageTurn()'s hand-off -- drops the old page's deferred AA and pre-render -- before
  // requesting the render. Stops early at a chapter boundary. `afterTurn`: the rest of a ten-page
  // jump whose first page the same press already turned (Activity::onButtonAction's pagesTurnedAhead).
  void jumpPages(bool isForwardTurn, int count, bool afterTurn);
#if ENABLE_BENCHMARKS
  void runRenderBenchmark();
  std::string buildRenderBenchmarkReport(const LastRenderStats& startSnapshot, const BenchmarkAggregate& aggregate,
                                         int forwardTurns, unsigned long forwardMs, int backwardTurns,
                                         unsigned long backwardMs) const;
#endif  // ENABLE_BENCHMARKS

  // Footnote navigation.
  //
  // savePosition is TRUE for every link the reader follows, footnote or not. It was briefly
  // conditional on the link being a real note -- the reasoning being that a contents link is
  // navigation rather than a detour, so it should not push a position to return to. That is
  // wrong about the consequence: the saved position is the ONLY thing Back has to return to, so
  // a link that saves nothing leaves footnoteDepth at 0 and Back closes the book. Device log
  // 2026-09-09: a note reference jumped to the notes chapter and Back went to the home screen.
  //
  // The two kinds are still told apart, but only where the distinction is harmless -- the
  // footnote list groups them (see pageLinkInfoForCurrentPage). Following one always leaves a
  // way back.
  void navigateToHref(const std::string& href, bool savePosition = false);
  // A link the reader activates -- a tap on its marker, the footnote button, a row of the footnote list (`pageOnPanel`
  // false: the list is on the panel, not the page). `link` indexes currentPageFootnotes. A note opens in the footnote
  // sheet over the page (openFootnoteSheet), whose "Go to note" then follows it; anything else is followed at once, as
  // navigateToHref(href, true).
  void followLink(size_t link, bool pageOnPanel = true);
  // The link followed as navigateToHref(href, true) does, with no sheet: "Go to note", and any link that is no note.
  void followLinkDirectly(size_t link);
  // The same for a row picked in the footnote list, which hands back its index and href.
  void followListedLink(const FootnoteResult& picked);
  // The page's notes in page order: the links of currentPageFootnotes that open the sheet, by
  // pageLinkInfoForCurrentPage()'s rule. Takes the render lock itself.
  struct PageNotes {
    static constexpr uint16_t kMaxLinks = 64;  // Page::MAX_FOOTNOTES_PER_PAGE, checked where Page is complete
    uint8_t count = 0;
    uint8_t link[kMaxLinks] = {};
  };
  PageNotes pageNotes();
  // The footnote sheet for link `link`, as the reader's live overlay (liveNote_), in place of one already open: false
  // when it is no note, or its note could not be read or laid out, and the caller follows it (followLink) or tries the
  // next note (stepFootnoteSheet). `atLastPage`: stepped back to, so it opens on the note's last page. `pageOnPanel`:
  // the panel shows the page (or an earlier sheet over it), so a sheet that covers what is there is painted over it;
  // otherwise the page is drawn again under it. On the loop task, no lock held.
  bool openFootnoteSheet(size_t link, bool atLastPage = false, bool pageOnPanel = true);
  // The sheet showing link `link` asked for the note `delta` (+1, -1) away among the page's notes: the first one from
  // there that opens, or none, and the sheet closes.
  void stepFootnoteSheet(size_t link, int delta);
  void restoreSavedPosition();
  // A followed link's anchor has resolved to `page` of the current spine: if that is where an
  // earlier link was followed from, unwinds the Back stack below it (EpubLinkBackStack::returnDepth).
  // Called with the render lock held, wherever an Anchor target resolves.
  void settleFollowedLink(int page);
  // Persistence of savedPositions, in linkstack.bin beside progress.bin (EpubLinkBackStack).
  // Loaded on open; written on exit (and before a heap-recovery reboot, which skips onExit) when
  // it changed; deleted at the first change after it was loaded. See linkStackOnDisk_.
  void loadLinkBackStack();
  void saveLinkBackStack();
  void noteLinkBackStackChanged();

  // Find the internal links of `page` among the words it draws and publish a tap target for each.
  // Values are indices into currentPageFootnotes, which must already hold this page's links.
  //
  // Called from all three places a page reaches the panel -- the full render, the pre-rendered
  // fast display, and a page drawn from an in-progress build -- because the targets must
  // describe what is on screen and each of those paths shows a different Page object. Publishing
  // from only one of them is the carousel bug again.
  //
  // The parser attaches a link to a page by word COUNT and keeps only its display text and href
  // — where the text landed on screen is never recorded, and the Page object does not outlive the
  // render (renderContents takes it by value), so this cannot be deferred to the tap. Hence a
  // scan here, at each moment a page goes on screen.
  //
  // Cheap by construction: the walk compares stored word text, and only a word that MATCHES
  // costs a wordBox() — which itself reads a precomputed x from the block rather than laying
  // anything out. Nothing is allocated.
  void publishPageLinkTargets(const Page& page, int marginLeft, int contentTop) const;

  // A tap on one of those targets, resolved in loop(). Returns true when it claimed the tap, so
  // the reader stops before the page-turn zones -- a marker can sit anywhere on the page,
  // including inside one.
  bool handleLinkTouch();

#if CP_TOUCH_UI
  // The page link under (x, y), logical pixels in the reader's frame: its index in currentPageFootnotes, or -1, also
  // while the bars, the footnote sheet or the search strip are over the page or the page is still on its way.
  // longPressSpotAt() and handleLinkLongPress() ask the same question, so the gesture layer leaves exactly the presses
  // the reader then takes.
  int pageLinkAt(int x, int y);
  // A long press on a link, which the gesture layer left to the reader: followed as a tap on it is (a note opens its
  // sheet). True when it claimed the press.
  bool handleLinkLongPress();
  // A word of the page on screen lies under (x, y), within DictionaryWordSelectActivity::kPointSlop of its box: the
  // overlay then finds the same word (wordNear). Loads the page, as the reader keeps none between draws.
  bool pageHasWordAt(int x, int y);
#endif  // CP_TOUCH_UI

 public:
  // Both out of line: liveBars_ holds a type this header only declares.
  explicit EpubReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::unique_ptr<Epub> epub);
  ~EpubReaderActivity() override;
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&& lock) override;

  // ReaderActivity's Indexing popup is the frame on the panel: framesShipped() was `frame` with it shown, in
  // `orientation`. Set before the activity starts.
  void noteIndexingPopupOnScreen(const uint32_t frame, const GfxRenderer::Orientation orientation) {
    indexingPopupOnScreen_ = {true, frame, orientation};
  }

  // Hands Background-B's borrow back before a child activity (the reader menu and everything
  // reachable from it) is pushed on top.
  //
  // While a child is on top the stack keeps this object alive but stops calling loop(), so B
  // makes no progress — yet it still holds the display's secondary framebuffer as its build
  // arena. With no differential baseline the driver promotes every FAST refresh to HALF
  // (FreeInkDisplay::resolveRefreshMode), so each of the child's redraws costs ~1700 ms instead
  // of ~500. Measured X4 2026-08-19: four consecutive menu redraws at 1755 ms each, back to
  // 476 ms on the first refresh after the borrow was returned.
  //
  // Nothing is lost. This is the same endBackgroundBorrow() the first render after the overlay
  // closes would call anyway (via recoverSecondaryBufferIfNeeded), only earlier — and it was
  // frozen for the whole overlay regardless. A build still in flight is discarded and re-probed
  // exactly as it would have been; a COMPLETED one survives for buildSection() to adopt, which
  // is why this is not resetBackgroundBuild().
  //
  // Background-C is deliberately left alone: it builds the section the reader is waiting on, the
  // buffer is released (not borrowed) to give that build headroom, and reclaiming it here would
  // starve a build the user is actively waiting for. That case still degrades refreshes, and the
  // DISP log now says so out loud.
  void startActivityForResult(std::unique_ptr<Activity>&& activity, ActivityResultHandler resultHandler) override;
  bool isReaderActivity() const override { return true; }
  // Not while the live bars are open: reader actions on keys and gestures would turn the page under them.
  bool takesReaderControls() const override;
#if CP_TOUCH_UI
  bool canRotatePage() const override { return epub != nullptr && takesReaderControls(); }
#endif
  // With the footnote sheet open, the page turns a key is set to (FootnoteSheet::takesAction): they turn the note's
  // pages as they turn the book's (#1007).
  bool takesButtonAction(CrossPointSettings::BUTTON_ACTION action, MappedInputManager::Button button) const override;
#if CP_TOUCH_UI
  // A link (Screen: followed in loop(), handleLinkLongPress) or a word of the page (Text: "Long tap on text", which
  // comes back through onButtonActionAt()).
  LongPressSpot longPressSpotAt(int x, int y) override;
  // Dictionary from "Long tap on text" looks up the word at the point; every other action is the button's.
  void onButtonActionAt(CrossPointSettings::BUTTON_ACTION action, int x, int y) override;
#endif
  bool mirrorsLeftRight() const override {
    return pageProgressionRtl_.load() && SETTINGS.pageTurnButtons == CrossPointSettings::PAGE_TURN_FOLLOW_BOOK;
  }
  // Polled by main.cpp's loop without the render lock; see refreshLoopHints().
  bool preventAutoSleep() override;
  // Auto page turn is reading with no hands on the device: no input arrives, so without this the
  // sleep timeout fires mid-book (issue #293). keepAwake(), not preventAutoSleep(): the pages turn
  // every 5-60 s and the loop should still light-sleep between them.
  bool keepAwake() override { return automaticPageTurnActive; }
  // Hold full speed while a section build is in flight. A build only ever runs during reader
  // idle, so main.cpp's inactivity governor has passed IDLE_DOWNCLOCK_MS and drops the CPU
  // to 10 MHz between slices — the per-slice HalPowerManager::Lock then raises it right back,
  // and the loop spent a measured ~30 clock transitions per second bouncing between the two
  // (device trace 2026-08-07), with the build running at roughly a 50% duty cycle because every
  // 40 ms slice was followed by a 50 ms idle delay at 10 MHz. Declaring the work makes the loop
  // stop calling this state idle at all: slices run back to back, the build finishes sooner, and
  // Background-B hands the borrowed framebuffer back that much earlier. Same failure and same
  // remedy as HomeActivity's cover decoding (see its skipLoopDelay). Polled by main.cpp's loop
  // without the render lock; see refreshLoopHints().
  bool skipLoopDelay() override;
  // A pending pre-render leaves the *next* page in the frame buffer; redraw the current page
  // so a screenshot (or any raw frame-buffer capture) matches what the user sees.
  bool redrawVisibleFrame() override;
  // With the page a running build drew on the panel, which this can draw again with the text over it.
  bool canDrawMessage() const override;
  bool drawMessageInNextFrame(const char* text) override;
  // The build's page is drawn once (buildDisplayedPage_), so a pass that finds nothing new drew nothing, and a notice
  // over it stayed until the chapter was laid out (Murphy, 12 to 14 s).
  void owePanelFrame() override;
  ScreenshotInfo screenshotInfo() const override;
  // " book=<path> spine=<i>/<count> page=<n>/<count> font=<family> font_pt=<size>", then with a
  // section loaded " chapter=<toc title> chapter_page=<n>/<total>[~] percent=<book %>" (1-based;
  // 0/0 while no section is loaded; ~ = the total is an estimate).
  void appendDebugState(std::string& out) const override;
  bool hasPendingScreenWork(bool withPictures) override;
#if SERIAL_TEST_API
  bool hasPendingBackgroundWork() override;
  const char* sendPageOnScreen() override;
#endif
  bool shouldSkipPeriodicUpdate() const override;
  void onButtonAction(CrossPointSettings::BUTTON_ACTION action, uint8_t pagesTurnedAhead) override;
  bool handleForcedRefresh(HalDisplay::RefreshMode mode) override;

  // Renders the last saved page to the frame buffer without flushing to display.
  // Used by SleepActivity to prepare the background for the overlay sleep mode.
  // Returns false if the page cannot be loaded (missing cache / file error).
  // The book's SD font stays loaded for the caller to unload (unloadSdFontIfLoaded()), after a false too.
  static bool drawCurrentPageToBuffer(const std::string& filePath, GfxRenderer& renderer);
};
