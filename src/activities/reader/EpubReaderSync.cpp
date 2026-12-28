// KOReader sync handoff for EpubReaderActivity: launching a sync session (compare / pull / push /
// auto-push-on-close) and applying a completed session's result back into live reader state. Split
// out of EpubReaderActivity.cpp because this has almost no coupling to the render-pass state
// machine that dominates that file — it only touches navigation/position state and APP_STATE's
// koReaderSyncSession.
#include <CrossPointPosition.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <esp_heap_caps.h>
#include <esp_system.h>

#include <algorithm>

#include "CrossPointState.h"
#include "EpubReaderActivity.h"
#include "KOReaderCredentialStore.h"
#include "ReaderUtils.h"
#include "activities/util/ConfirmationActivity.h"

#ifndef DEBUG_MEMORY_CONSUMPTION
#define DEBUG_MEMORY_CONSUMPTION 0
#endif

namespace {
#if DEBUG_MEMORY_CONSUMPTION
void logReaderMemSnapshot(const char* stage) {
  const uint32_t freeHeap = esp_get_free_heap_size();
  const uint32_t contigHeap = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  LOG_DBG("ERS", "Reader mem[%s]: free=%lu contig=%lu", stage, freeHeap, contigHeap);
}
#else
inline void logReaderMemSnapshot(const char*) {}
#endif
}  // namespace

std::optional<EpubReaderActivity::SyncPlace> EpubReaderActivity::placeForSync() const {
  // Past the last chapter, as the finished book's screen leaves the reader: the last chapter's end.
  if (currentSpineIndex >= epub->getSpineItemsCount()) return SyncPlace{1, 2};
  // No live section, typically because the reader menu dropped it for a relayout (a changed layout
  // override, the orientation, the auto-turn status band) before running the sync it was closed
  // with. The drop kept the page, the chapter's page count and the text in navTarget
  // (resetSectionKeepingPosition() and its siblings), so sync that page. The session used to get
  // 0/0: X3, 2026-10-21, a push from the menu on page 19 of 83 uploaded the first page of the
  // chapter. A jump to a text (a bookmark, a search hit) has the text alone.
  // The same for a build that has not come to that page, whose number is of the layout before, as the count is: until
  // then the section is on page 0. And for a chapter without a page: between two builds, or when none came to anything.
  const bool noPages = section && !section->hasActiveBuild() && section->pageCount == 0;
  if (!section || section->hasActiveBuild() || noPages) {
    if (auto kept = navTarget.placeKept(currentSpineIndex)) {
      kept->pagesEndEarly = bookGoesOn_ && currentSpineIndex + 1 == epub->getSpineItemsCount();
      LOG_DBG("ERS", "Sync during a relayout: page %d/%d of spine %d kept from before it, text %s", kept->page,
              kept->pageCount, currentSpineIndex, kept->text ? "known" : "not known");
      return kept;
    }
    if (!navTarget.isOnBuiltPage(section ? section->activeBuildPageCount() : 0)) return std::nullopt;
  }
  if (!section || noPages) return SyncPlace{};
  // Of a chapter still being laid out the estimate: its pageCount is the pages so far, and page 11 of 13 is a place
  // near the chapter's end. Its tables come with its end, and under a page laid out alone they are of the layout
  // before.
  const bool tablesFit = !section->hasActiveBuild() && !sectionStale();
  auto place =
      SyncPlace::of(section->currentPage, section->estimatedTotalPages(), tablesFit ? std::nullopt : readingOffset());
  place.pagesEndEarly = section->endsBeforeItsText();
  return place;
}

bool EpubReaderActivity::startOwedSync() {
  if (!syncOwed_) return false;
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock()) return false;
    // Marked as read since: the finished book has a sync of its own, and one from here would come before its 100 %
    // record and its screen.
    const bool pastTheEnd = currentSpineIndex >= epub->getSpineItemsCount();
    const bool known = !pastTheEnd && placeForSync();
    // The chapter could not be laid out, so its page will not be known: nothing is owed for a place the reader leaves.
    const bool neverKnown = !known && chapterNotBuilt_ && section && !section->hasActiveBuild();
    if (pastTheEnd || neverKnown) {
      LOG_INF("ERS", "Sync put off before is dropped: %s",
              pastTheEnd ? "past the last chapter" : "chapter not laid out");
      syncOwed_.reset();
    }
    if (!known) return false;
  }
  return launchKOReaderSync(*std::exchange(syncOwed_, std::nullopt));
}

bool EpubReaderActivity::launchKOReaderSync(const SyncLaunchMode mode, const SyncPositionOverride* positionOverride,
                                            const SyncPostAction& postAction) {
  if (!epub || !epub->hasSyncPositions()) {
    return false;
  }

  // The render task ends a build and replaces `section` under this lock. Held until the page's text is read too: a
  // build that ended in between would look the page up in a layout its number is not of.
  std::optional<RenderLock> lock;
  if (!positionOverride) lock.emplace(*this);
  const std::optional<SyncPlace> known =
      positionOverride ? SyncPlace{positionOverride->page, positionOverride->pageCount} : placeForSync();
  // A pull sends nothing. The reader comes back to the place on the card should it fail (leavesSavedPlace).
  if (!known && mode != SyncLaunchMode::PULL_REMOTE) {
    const bool asked = mode != SyncLaunchMode::AUTO_PUSH;
    if (asked) syncOwed_ = mode;
    LOG_INF("ERS", "Sync %s: the chapter is not laid out as far as the place jumped to",
            asked ? "put off" : "left out");
    return false;
  }
  const SyncPlace place = known.value_or(SyncPlace{});
  int currentPage = place.page;
  int totalPages = place.pageCount;

  // An override only ever comes from the finished-book flow, so it always means "the reader
  // reached the end of this book". Its call sites can usually say which page that was, but not
  // when there is no live section left to ask (renderFinishedBookPass, and the guarded fallbacks
  // in the other two), and they then hand over 0/0 — the same end-of-book sentinel they write to
  // progress.bin, where a page count of zero plus 100% is understood locally as "finished".
  //
  // ProgressMapper does not read it that way. It derives intra-spine progress as
  // page / (pageCount - 1), so 0/0 becomes 0.0 and the upload describes the START of the final
  // chapter. Field log of exactly that: a book finished at "Chapter 20, Page 4 (100%)" went up as
  // "spine=20 progress=0.000 -> /body/DocFragment[21]/body/p[1]/span[1]/b[1]", 98.85%.
  //
  // Any pair with page == pageCount - 1 encodes "the end of this spine", which is what finishing
  // the book means, so use the smallest one.
  if (positionOverride && totalPages <= 0) {
    currentPage = 1;
    totalPages = 2;
    LOG_DBG("ERS", "Finished-book sync has no page count; syncing the end of spine %d", positionOverride->spineIndex);
  }
  KOReaderSyncIntentState syncIntent = KOReaderSyncIntentState::COMPARE;
  if (mode == SyncLaunchMode::PULL_REMOTE) {
    syncIntent = KOReaderSyncIntentState::PULL_REMOTE;
  } else if (mode == SyncLaunchMode::PUSH_LOCAL) {
    syncIntent = KOReaderSyncIntentState::PUSH_LOCAL;
  } else if (mode == SyncLaunchMode::AUTO_PUSH) {
    syncIntent = KOReaderSyncIntentState::AUTO_PUSH;
  }

  auto& sync = APP_STATE.koReaderSyncSession;
  sync.active = true;
  sync.epubPath =
      (positionOverride && !positionOverride->bookPath.empty()) ? positionOverride->bookPath : epub->getPath();
  const bool pastTheEnd = !positionOverride && currentSpineIndex >= epub->getSpineItemsCount();
  sync.spineIndex = positionOverride ? positionOverride->spineIndex
                    : pastTheEnd     ? std::max(0, epub->getSpineItemsCount() - 1)
                                     : currentSpineIndex;
  sync.page = currentPage;
  sync.totalPagesInSpine = totalPages;
  // Populate the paragraph indices from the section LUT if available. Not applicable
  // (and not attempted) for an overridden position — see the SyncPositionOverride comment.
  sync.paragraphIndex = 0;
  sync.hasParagraphIndex = false;
  sync.paragraphIndexBefore = 0;
  sync.visibleOffsetAtPage = 0;
  sync.visibleOffsetAtNextPage = UINT32_MAX;
  sync.hasVisibleOffset = false;
  sync.savedPlaceUnread = !positionOverride && savedPlaceAwaited();
  sync.pagesEndEarly = place.pagesEndEarly;
  if (place.text) {
    // Not from the section's tables: they are of another layout than the page, or not there yet. Its end is not known,
    // so only its first character is the same place to a comparison.
    sync.visibleOffsetAtPage = *place.text;
    sync.visibleOffsetAtNextPage = *place.text + 1;
    sync.hasVisibleOffset = true;
  } else if (section && !section->hasActiveBuild() && section->pageCount > 0 && !positionOverride && !pastTheEnd) {
    // Without pages the page is one kept from the layout before, and a file of this one may still be on the card.
    if (const auto pIdx = section->getParagraphIndexForPage(static_cast<uint16_t>(currentPage))) {
      sync.paragraphIndex = *pIdx;
      sync.hasParagraphIndex = true;
    }
    if (currentPage > 0) {
      sync.paragraphIndexBefore = section->getParagraphIndexForPage(static_cast<uint16_t>(currentPage - 1)).value_or(0);
    }
    if (const auto start = section->getVisibleTextOffsetForPage(static_cast<uint16_t>(currentPage))) {
      sync.visibleOffsetAtPage = *start;
      sync.visibleOffsetAtNextPage =
          section->getVisibleTextOffsetAfterPage(static_cast<uint16_t>(currentPage)).value_or(UINT32_MAX);
      sync.hasVisibleOffset = true;
    }
  }
  lock.reset();
  sync.intent = syncIntent;
  sync.outcome = KOReaderSyncOutcomeState::PENDING;
  sync.clearResult();
  // Reset here (rather than trusting whatever the struct already held) so a stale destination
  // from a prior run cannot steal the user to the wrong place; every caller states what it wants,
  // defaulting to Reader (the pre-existing behavior for reader-menu-triggered syncs).
  sync.postAction = postAction.action;
  sync.postActionTarget = postAction.target;
  APP_STATE.saveToFile();

  LOG_DBG("ERS", "Standalone sync handoff: spine=%d page=%d/%d", sync.spineIndex, currentPage, totalPages);
  logReaderMemSnapshot("before_replace_with_sync");
  activityManager.goToKOReaderSync();
  return true;
}

bool EpubReaderActivity::syncAvailable() const {
  return epub && epub->hasSyncPositions() && KOREADER_STORE.hasCredentials();
}

void EpubReaderActivity::showNoSyncNotice(const StrId why) {
  ConfirmationActivity::Question question;
  question.headline = tr(STR_KOREADER_SYNC);
  question.message = I18N.get(why);
  question.cancelLabel = StrId::STR_BACK;
  question.acceptLabel = StrId::STR_OK_BUTTON;
  auto notice = makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, std::move(question));
  if (!notice) {
    LOG_ERR("ERS", "OOM: sync notice (%zu bytes)", sizeof(ConfirmationActivity));
    return;
  }
  startActivityForResult(std::move(notice), [this](const ActivityResult&) {
    ReaderUtils::enforceExitFullRefresh(renderer);
    requestUpdate();
  });
}

bool EpubReaderActivity::onFinishedBookSyncRequested(void* ctx, const std::string& bookPath,
                                                     const KOReaderSyncPostAction postAction,
                                                     const std::string& target) {
  auto* self = static_cast<EpubReaderActivity*>(ctx);
  if (!KOREADER_STORE.hasCredentials()) {
    LOG_DBG("ERS", "Finished-book sync requested without credentials; leaving navigation to the caller");
    return false;
  }
  // launchKOReaderSync() silently does nothing without a live Epub, and since the sync path
  // replaces the finished-book flow's own navigation, that would strand the user. Check the same
  // condition here so the caller can fall back instead.
  if (!self->epub) {
    LOG_ERR("ERS", "Finished-book sync requested with no Epub loaded; leaving navigation to the caller");
    return false;
  }
  const SyncPositionOverride position{self->finishedBookSyncSpineIndex_, self->finishedBookSyncPage_,
                                      self->finishedBookSyncPageCount_, bookPath};
  self->launchKOReaderSync(SyncLaunchMode::PUSH_LOCAL, &position, {postAction, target});
  return true;
}

bool EpubReaderActivity::tryAutoPushOnClose() {
  // A page minimum filters out brief inspections — opening to check the cover or skim the TOC
  // shouldn't burn a network round-trip. Counter is per-activity-instance. The threshold is a
  // user setting because what counts as "a real session" differs between someone reading a
  // couple of pages at a time and someone reading in long sittings.
  if (!SETTINGS.koSyncOnBookClose) {
    return false;
  }
  if (savedPlaceAwaited()) {
    LOG_INF("ERS", "Skipping AUTO_PUSH: the saved place could not be read, and this is not it");
    return false;
  }
  if (!syncAvailable()) {
    return false;
  }
  // Zero is a real setting here, shown as "Always": no minimum, so even a session that turned no
  // pages pushes. That is not pointless — jumping via the TOC and closing moves the position
  // without a single page turn.
  const int minSessionPages = SETTINGS.koSyncMinSessionPages;
  if (sessionPagesAdvanced < minSessionPages) {
    LOG_DBG("ERS", "Skipping AUTO_PUSH: %d pages this session, threshold is %d", sessionPagesAdvanced, minSessionPages);
    return false;
  }
  if (!epub) {
    return false;
  }

  const int spineCount = epub->getSpineItemsCount();
  if (spineCount == 0 || currentSpineIndex >= spineCount || !section) {
    LOG_DBG("ERS", "Skipping AUTO_PUSH on end-of-book sentinel: spine=%d section=%s", currentSpineIndex,
            section ? "present" : "null");
    return false;
  }

#if CROSSPOINT_KOREADER_AUTOSYNC
  if (AUTOSYNC_STATE.isPositionSynced(epub->getPath(), currentSpineIndex, section->currentPage)) {
    LOG_DBG("ERS", "Skipping AUTO_PUSH: spine %d page %d already synced", currentSpineIndex, section->currentPage);
    return false;
  }
#endif  // CROSSPOINT_KOREADER_AUTOSYNC

  // Reader-close auto-push has no reader session left to return to once it completes.
  return launchKOReaderSync(SyncLaunchMode::AUTO_PUSH, nullptr, {KOReaderSyncPostAction::Home, {}});
}

namespace {
// The remote position a sync session applied (KOReaderSyncActivity::storeRemoteResult).
CrossPointPosition remotePlaceOf(const KOReaderSyncSessionState& sync) {
  CrossPointPosition remote{sync.resultSpineIndex, sync.resultPage, 0};
  remote.paragraphIndex = sync.resultParagraphIndex;
  remote.hasParagraphIndex = sync.resultHasParagraphIndex;
  remote.listItemIndex = sync.resultListItemIndex;
  remote.hasListItemIndex = sync.resultHasListItemIndex;
  remote.visibleTextOffset = sync.resultVisibleOffset;
  remote.hasVisibleTextOffset = sync.resultHasVisibleOffset;
  if (sync.resultHasSpineShare) remote.spineShare = ProgressPpb(sync.resultSpineShare);
  return remote;
}
}  // namespace

void EpubReaderActivity::applyPendingSyncSession(const bool savedPlace) {
  auto& sync = APP_STATE.koReaderSyncSession;
  if (!sync.active || !epub || sync.epubPath != epub->getPath()) {
    return;
  }

  LOG_DBG("ERS", "Applying pending sync session outcome=%d path=%s", static_cast<int>(sync.outcome),
          sync.epubPath.c_str());

  // The reader saved its place as it closed for the session (onExit()), text included, and has it back from
  // progress.bin by now. A cancelled or failed session used to write its own page over that, a bare number: with the
  // chapter laid out anew meanwhile, or its layout changed later, the book opened pages off.
  if (sync.leavesSavedPlace(savedPlace)) {
    LOG_DBG("ERS", "Sync outcome=%d applied nothing: progress.bin stands", static_cast<int>(sync.outcome));
    sync.clear();
    APP_STATE.saveToFile();
    logReaderMemSnapshot("after_apply_pending_sync_session");
    return;
  }

  // Where the reader was: a page of the layout then, a share of a chapter that had none, or a text in it.
  EpubProgressRecord before;
  if (sync.spineIndex >= 0 && sync.spineIndex < epub->getSpineItemsCount()) {
    before.spineIndex = sync.spineIndex;
    before.page = sync.page;
    before.pageCount = sync.totalPagesInSpine;
    if (sync.hasVisibleOffset) before.visibleOffset = sync.visibleOffsetAtPage;
  } else {
    LOG_ERR("ERS", "Invalid sync restore spine index %d, resetting to 0", sync.spineIndex);
  }
  int restoreSpineIndex = before.spineIndex;
  NavigationTarget restoreTarget = NavigationTarget::makeFromRecord(before);

  // Build the navigation target from the sync result. For LUT-anchored targets the
  // estimated resultPage is plumbed through as fallbackPage so a LUT miss in the
  // target spine still lands the user on a sensible page rather than page 0.
  if (sync.outcome == KOReaderSyncOutcomeState::APPLIED_REMOTE) {
    const int spineCount = epub->getSpineItemsCount();
    if (sync.resultSpineIndex < 0 || sync.resultSpineIndex >= spineCount) {
      LOG_ERR("ERS", "Sync resultSpineIndex %d out of range [0,%d), clamping to previous %d", sync.resultSpineIndex,
              spineCount, restoreSpineIndex);
    } else {
      restoreSpineIndex = sync.resultSpineIndex;
      restoreTarget = NavigationTarget::makeSynced(remotePlaceOf(sync));
      // The page count of the local spine at launch time. When the restore targets a different spine, that count is
      // meaningless for rescaling the fallbackPage estimate (which was estimated from cross-spine density anyway): 0
      // leaves it unscaled -- the LUT lookup is the precise path, the record's share comes next.
      restoreTarget.cachedPageCount =
          restoreSpineIndex == sync.spineIndex ? EpubProgressRecord::pagesCounted(sync.totalPagesInSpine) : 0;
      LOG_DBG("ERS", "Applied synced remote position: spine=%d page=%d li[%u]=%d p[%u]=%d offset=%u/%d share=%u/%d",
              restoreSpineIndex, sync.resultPage, sync.resultListItemIndex, sync.resultHasListItemIndex,
              sync.resultParagraphIndex, sync.resultHasParagraphIndex, sync.resultVisibleOffset,
              sync.resultHasVisibleOffset, sync.resultSpineShare, sync.resultHasSpineShare);
    }
  } else {
    LOG_DBG("ERS", "Restored local pre-sync position: spine=%d page=%d/%d", before.spineIndex, before.page,
            before.pageCount);
  }

  // Seed live state directly — the previous write-then-reload-from-disk pattern relied
  // on progress.bin being read after this function ran, which clobbered the LUT target.
  // Live-state seeding is authoritative; the persistent write below is just for crash
  // recovery so a power loss before the next saveProgress() doesn't lose the synced
  // place. The next render's saveProgress() supplies the page's own percent.
  currentSpineIndex = restoreSpineIndex;
  navTarget = restoreTarget;
  if (!writeSyncedPlace()) {
    LOG_ERR("ERS", "Failed to persist sync restore to progress.bin; live state still seeded");
  }
  placeWasAskedFor();

  sync.clear();
  APP_STATE.saveToFile();
  logReaderMemSnapshot("after_apply_pending_sync_session");
}
