#include "EpubReaderActivity.h"

#if CROSSPOINT_KOREADER_AUTOSYNC

#include <Arduino.h>
#include <Logging.h>

#include <utility>

#include "CrossPointState.h"
#include "KOReaderCredentialStore.h"
#include "KOReaderDocumentId.h"
#include "LastPushFile.h"
#include "ProgressComparison.h"
#include "activities/ActivityManager.h"

namespace {
// The reader's position as ProgressComparison wants it: the page; the paragraph LUT at the end of
// this page and of the one before; and the page's content-offset window [start, end), where end is
// the first later page start greater than this page's (UINT32_MAX on the last page).
LocalReadingPosition localReadingPosition(const Section& section, const int spineIndex, const int page) {
  LocalReadingPosition local;
  local.spineIndex = spineIndex;
  local.page = page;
  local.paragraphAtPageEnd = section.getParagraphIndexForPage(static_cast<uint16_t>(page)).value_or(0);
  if (page > 0) {
    local.paragraphAtPreviousPageEnd = section.getParagraphIndexForPage(static_cast<uint16_t>(page - 1)).value_or(0);
  }
  if (const auto start = section.getVisibleTextOffsetForPage(static_cast<uint16_t>(page))) {
    local.visibleOffsetAtPage = *start;
    local.visibleOffsetAtNextPage =
        section.getVisibleTextOffsetAfterPage(static_cast<uint16_t>(page)).value_or(UINT32_MAX);
    local.hasVisibleOffset = true;
  }
  return local;
}

DocumentMatchMethod otherMethod(const DocumentMatchMethod method) {
  return method == DocumentMatchMethod::FILENAME ? DocumentMatchMethod::BINARY : DocumentMatchMethod::FILENAME;
}

std::string hashFor(const std::string& path, const DocumentMatchMethod method) {
  return method == DocumentMatchMethod::FILENAME ? KOReaderDocumentId::calculateFromFilename(path)
                                                 : KOReaderDocumentId::calculate(path);
}
}  // namespace

// Auto-sync runs on the loop task (serviceAutoSync() from loop()), but what it reads belongs to
// the render task: `section`, which the render task replaces under the render lock, and `epub`'s
// metadata cache, whose seek-then-read pairs the status bar also runs (BookMetadataCache keeps
// one file position). It used to peek at the lock and then read with nothing held, so a pass that
// started in between could free the Section being read or move the cache's file position mid-read.
//
// So every entry point takes the lock WITHOUT waiting (RenderLock::Mode::Try) and holds it for
// all of its section and epub reads. A busy lock means a pass is in flight: skip the tick, as
// the peek meant to. The cost is that a pass wanting the lock waits for the read to finish --
// for a push or an upload that includes the chapter inflate behind the local XPath. That happens
// once per push interval at most, and only while the reader is otherwise idle.
//
// The lock is NOT recursive, so nothing that takes it itself may run under it: the compare screen
// is launched after release (pollAutoSyncPull), and silentApplyRemote() relies on its caller's lock.

// The caller holds the render lock (see above).
bool EpubReaderActivity::autoSyncReaderIsQuiet() const {
  // Under a page laid out alone (a change on the Layout sheet) the section is of the layout before, on the page before
  // the turns since: not the reader's place.
  // Nor is the page shown while the saved place is awaited: compared with it, a server's older place counts as the
  // further one, and would be written over the reader's.
  // Nor is a chapter without pages, one that could not be laid out: the section is on page 0, wherever the jump led.
  return epub != nullptr && section != nullptr && !section->hasActiveBuild() && section->pageCount > 0 &&
         !sectionStale() && !savedPlaceAwaited() && readerPhase_ == ReaderPhase::READING;
}

// The caller holds the render lock: this reads `section`'s lookup tables, and ProgressMapper reads
// `epub`'s metadata cache.
KOReaderPosition EpubReaderActivity::currentKoPosition(const SyncPlace& place) const {
  CrossPointPosition pos{};
  pos.spineIndex = currentSpineIndex;
  pos.pageNumber = place.page;
  pos.totalPages = place.pageCount;
  pos.pagesEndEarly = place.pagesEndEarly;
  if (place.text) {
    pos.visibleTextOffset = *place.text;
    pos.hasVisibleTextOffset = true;
  } else if (section && section->pageCount > 0) {  // else the page is one kept from the layout before
    if (const auto off = section->getVisibleTextOffsetForPage(static_cast<uint16_t>(place.page))) {
      pos.visibleTextOffset = *off;
      pos.hasVisibleTextOffset = true;
    }
    if (const auto paragraph = section->getParagraphIndexForPage(static_cast<uint16_t>(place.page))) {
      pos.paragraphIndex = *paragraph;
      pos.hasParagraphIndex = true;
    }
  }
  return ProgressMapper::toKOReader(epub, pos);
}

void EpubReaderActivity::maybeAutoPullOnWake() {
  if (!KOReaderAutoSync::pullEnabled()) {
    autoSyncPullPending = false;
    return;
  }
  if (KOReaderAutoSync::jobActive()) {
    return;
  }
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock() || !autoSyncReaderIsQuiet()) {
      return;
    }
  }
  if (!KOReaderAutoSync::heapAllowsBackgroundSession("Wake pull")) {
    return;
  }

  const std::string path = epub->getPath();
  const auto method = KOReaderAutoSync::effectiveMatchMethod(path);
  std::string primaryHash = method ? hashFor(path, *method) : std::string();
  if (primaryHash.empty()) {
    LOG_ERR("AutoSync", "Wake pull: document hash failed for %s", path.c_str());
    autoSyncPullPending = false;
    return;
  }

  KOReaderSyncJob job;
  job.kind = KOReaderSyncJob::FETCH_PROGRESS;
  if (KOREADER_STORE.getSyncBehavior() == KOReaderSyncBehavior::SMART) {
    std::string altHash = hashFor(path, otherMethod(*method));
    if (!altHash.empty() && altHash != primaryHash) {
      job.smartProbe = true;
      job.altHash = std::move(altHash);
    }
  }
  job.primaryHash = std::move(primaryHash);

  uint64_t seq = 0;
  if (!KOReaderSyncWorker::post(std::move(job), &seq)) {
    LOG_DBG("AutoSync", "Wake pull deferred: sync worker busy");
    return;
  }
  autoSyncPullPending = false;
  autoSyncPullSeq = seq;
  LOG_DBG("AutoSync", "Wake pull started in background: %s", path.c_str());
}

bool EpubReaderActivity::pollAutoSyncPull() {
  if (autoSyncPullSeq != 0) {
    if (!KOReaderSyncWorker::isDone(autoSyncPullSeq)) {
      return false;
    }
    autoSyncPullJob = KOReaderSyncWorker::consume(autoSyncPullSeq);
    autoSyncPullSeq = 0;
    autoSyncPullJobPending = true;
  }
  if (!autoSyncPullJobPending) {
    return false;
  }
  bool askUser = false;
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock() || !autoSyncReaderIsQuiet()) {
      return false;
    }
    autoSyncPullJobPending = false;
    askUser = evaluateAutoSyncPull();
  }
  // After release: launching the compare screen pushes an activity, which takes the lock.
  autoSyncPullDialogLaunched = askUser && handOffToInteractiveSync();
  return autoSyncPullDialogLaunched;
}

// The caller holds the render lock. Settles what it can silently and returns true when the user
// has to be asked instead (the caller launches the compare screen once the lock is released).
bool EpubReaderActivity::evaluateAutoSyncPull() {
  autoSyncPullDialogLaunched = false;
  KOReaderSyncJob job = std::exchange(autoSyncPullJob, {});

  const bool smart = KOREADER_STORE.getSyncBehavior() == KOReaderSyncBehavior::SMART;
  const std::string path = epub->getPath();

  // What each record says from its XPath alone (spine, body-child paragraph): enough to compare
  // without inflating a chapter, which only an upload or an apply needs.
  const int spineCount = epub->getSpineItemsCount();
  const auto peek = [spineCount](const KOReaderProgress& progress) {
    return ProgressMapper::peekRemote({progress.progress, progress.percentage}, spineCount);
  };

  KOReaderSyncClient::Error result = job.result;
  KOReaderProgress remote = std::move(job.remote);
  std::string remoteHash = std::move(job.primaryHash);
  const auto alternateIsLive = [&] {
    const auto further =
        selectRemoteRecord(peek(remote), remote.percentage, peek(job.altRemote), job.altRemote.percentage);
    return LastPushFile::liveRecord(
               epub->getCachePath(), further, {remoteHash, remote.progress, remote.percentage, remote.timestamp},
               {job.altHash, job.altRemote.progress, job.altRemote.percentage, job.altRemote.timestamp}) ==
           RemoteRecordChoice::Alternate;
  };
  if (smart && job.altResult == KOReaderSyncClient::OK && !job.altHash.empty() &&
      (result == KOReaderSyncClient::NOT_FOUND || alternateIsLive())) {
    LOG_INF("AutoSync", "Wake pull: found remote progress under the alternate id; adopting it");
    if (const auto method = KOReaderAutoSync::effectiveMatchMethod(path)) {
      KOReaderDocumentId::saveLearnedMatchMethod(path, otherMethod(*method));
    }
    remote = std::move(job.altRemote);
    remoteHash = std::move(job.altHash);
    result = KOReaderSyncClient::OK;
  }

  if (result == KOReaderSyncClient::NOT_FOUND) {
    if (!smart) {
      return true;
    }
    LOG_DBG("AutoSync", "Wake pull: no remote progress; uploading local silently");
    silentUploadCurrentPosition();
    return false;
  }
  if (result != KOReaderSyncClient::OK) {
    LOG_INF("AutoSync", "Wake pull failed (%s); keeping current position", KOReaderSyncClient::errorString(result));
    AUTOSYNC_STATE.markSyncFailed();
    return false;
  }

  const int page = section->currentPage;
  const int total = section->estimatedTotalPages();
  // The percentage only. The local XPath costs an inflate and two parses of the chapter, and is
  // computed by silentUploadCurrentPosition() if an upload turns out to be needed.
  // Not known in a chapter cut short: by its pages the reader's place would count as further than it is, and be written
  // over a record that is really ahead. Where nothing better compares the two, the reader is asked.
  const std::optional<ProgressPpb> localPercentage =
      section->endsBeforeItsText() ? std::nullopt
                                   : std::optional(ProgressMapper::percentageFor(epub, currentSpineIndex, page, total));
  const ProgressComparison comparison = compareProgress(localReadingPosition(*section, currentSpineIndex, page),
                                                        localPercentage, peek(remote), remote.percentage);
  const RecordOwner owner =
      LastPushFile::matching(epub->getCachePath(), remoteHash, remote.progress, remote.percentage).owner;
  switch (keptPlace(comparison, owner)) {
    case SyncKeeps::Both:
      AUTOSYNC_STATE.markSynced(path, currentSpineIndex, page);
      LOG_DBG("AutoSync", "Wake pull: remote matches local (%lu ppb at %s); nothing to do",
              static_cast<unsigned long>(remote.percentage ? remote.percentage->ppb() : 0), remote.progress.c_str());
      return false;
    case SyncKeeps::Local:
      if (smart) {
        LOG_DBG("AutoSync", "Wake pull: %s, uploading silently",
                owner == RecordOwner::Us ? "the record is our own last push" : "local ahead");
        silentUploadCurrentPosition();
        return false;
      }
      break;
    case SyncKeeps::Remote:
      if (smart) {
        LOG_DBG("AutoSync", "Wake pull: remote ahead, applying silently");
        silentApplyRemote(remote);
        return false;
      }
      break;
    case SyncKeeps::Unknown:
      LOG_DBG("AutoSync", "Wake pull: cannot tell which side is further; asking");
      break;
  }

  return true;
}

bool EpubReaderActivity::handOffToInteractiveSync() {
  if (!KOREADER_STORE.hasCredentials() || !epub) {
    return false;
  }
  LOG_DBG("AutoSync", "Wake pull: progress differs, handing off to the compare screen");
  return launchKOReaderSync(SyncLaunchMode::COMPARE, nullptr, {KOReaderSyncPostAction::Reader, {}});
}

// The caller holds the render lock.
void EpubReaderActivity::silentUploadCurrentPosition() {
  if (autoSyncPushSeq != 0) {
    LOG_DBG("AutoSync", "Wake upload deferred: another push in flight");
    return;
  }
  if (!epub || !section || savedPlaceAwaited()) {
    return;
  }
  const int page = section->currentPage;
  const int total = section->estimatedTotalPages();
  if (page < 0 || total <= 0) {
    return;
  }
  const KOReaderPosition local = currentKoPosition({page, total, std::nullopt, section->endsBeforeItsText()});
  autoSyncPushSeq = KOReaderAutoSync::pushSilentAsync(epub->getPath(), local, currentSpineIndex, page, epub->getTitle(),
                                                      epub->getAuthor());
}

// The caller holds the render lock, which covers both the position mapping (epub's metadata
// cache) and the jump below. It used to take the lock just for the jump; under the caller's
// lock that would now deadlock, the mutex not being recursive.
void EpubReaderActivity::silentApplyRemote(const KOReaderProgress& remote) {
  if (!epub) {
    return;
  }
  const KOReaderPosition koPos{remote.progress, remote.percentage};
  const int total = section ? section->estimatedTotalPages() : 0;
  const CrossPointPosition remotePos = ProgressMapper::toCrossPoint(epub, koPos, currentSpineIndex, total);
  if (!remotePos.isPlaced() || remotePos.spineIndex < 0 || remotePos.spineIndex >= epub->getSpineItemsCount()) {
    LOG_ERR("AutoSync", "Wake apply: remote position unmappable (spine %d)", remotePos.spineIndex);
    return;
  }

  currentSpineIndex = remotePos.spineIndex;
  navTarget = NavigationTarget::makeSynced(remotePos);
  section.reset();
  if (!writeSyncedPlace()) {
    LOG_ERR("AutoSync", "Wake apply: failed to persist remote position; live state still seeded");
  }
  placeWasAskedFor();
  AUTOSYNC_STATE.markSynced(epub->getPath(), remotePos.spineIndex, remotePos.pageNumber);
  requestUpdate();
  LOG_DBG("AutoSync", "Wake apply: jumped to spine %d page %d (%lu ppb)", remotePos.spineIndex, remotePos.pageNumber,
          static_cast<unsigned long>(remote.percentage ? remote.percentage->ppb() : 0));
}

void EpubReaderActivity::maybeAutoPushInterval() {
  if (activityManager.inSleepTransition()) {
    return;
  }
  if (!KOReaderAutoSync::intervalPushEnabled()) {
    return;
  }
  if (!AUTOSYNC_STATE.lastNoteWasTurn()) {
    return;
  }
  const uint16_t interval = KOREADER_STORE.getPushIntervalPages();
  if (interval == 0 || AUTOSYNC_STATE.getTurnsSincePush() < interval) {
    return;
  }
  if ((autoSyncLastPushAt != 0 && millis() - autoSyncLastPushAt < KOReaderAutoSync::MIN_INTERVAL_PUSH_GAP_MS) ||
      KOReaderAutoSync::jobActive()) {
    return;
  }

  // Taken last, once a push is actually due, so the cheap checks above never touch the mutex.
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock() || !autoSyncReaderIsQuiet()) {
    return;
  }
  const int page = section->currentPage;
  const int total = section->estimatedTotalPages();
  if (page < 0 || total <= 0) {
    return;
  }
  const KOReaderPosition local = currentKoPosition({page, total, std::nullopt, section->endsBeforeItsText()});
  autoSyncLastPushAt = millis();
  autoSyncPushSeq = KOReaderAutoSync::pushSilentAsync(epub->getPath(), local, currentSpineIndex, page, epub->getTitle(),
                                                      epub->getAuthor());
}

void EpubReaderActivity::pollAutoSyncJob() {
  if (autoSyncPushSeq == 0 || !KOReaderSyncWorker::isDone(autoSyncPushSeq)) {
    return;
  }
  KOReaderAutoSync::finalizeSilentPush(autoSyncPushSeq);
  autoSyncPushSeq = 0;
}

void EpubReaderActivity::refreshAutoSyncIndicator() {
  SyncIndicator indicator = SyncIndicator::None;
  if (KOREADER_STORE.getShowSyncIndicator()) {
    if (KOReaderSyncWorker::isBusy()) {
      indicator = SyncIndicator::Active;
    } else if (AUTOSYNC_STATE.lastSyncFailed()) {
      indicator = SyncIndicator::Failed;
    }
  }
  if (indicator == autoSyncIndicator) {
    return;
  }
  autoSyncIndicator = indicator;
  // Asked for the way a clock tick is. An interval push starts on the turn that completes the interval, so the
  // indicator flips while that page is still being finished: a request then was shelved by the "AA owed" guard, or
  // drew the unchanged page again FAST and owed its AA once more (deferred AA: the T5S3, the Murphy), or landed in the
  // inline AA's settle and dropped the gray (the X4 Pro without one-pass). shouldSkipPeriodicUpdate() makes it owed
  // instead while a pass is in flight or a deferred AA is still to run (serviceOwedPeriodicRefresh() asks once the
  // reader has settled), leaves Background-B's build alone, and skips the redraw when the status bar already shows
  // this indicator (it flipped back meanwhile).
  if (!shouldSkipPeriodicUpdate()) requestUpdate();
}

void EpubReaderActivity::serviceAutoSync() {
  if (epub && !epub->hasSyncPositions()) return;  // a TXT is never synced
  if (autoSyncPullPending) {
    maybeAutoPullOnWake();
  }
  if (pollAutoSyncPull()) {
    return;
  }
  pollAutoSyncJob();
  refreshAutoSyncIndicator();

  int spine = 0;
  int page = 0;
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock()) {
      return;
    }
    if (epub == nullptr || section == nullptr || savedPlaceAwaited()) {
      return;
    }
    spine = currentSpineIndex;
    page = section->currentPage;
  }
  // Outside the lock: noteProgress() may write its state file.
  AUTOSYNC_STATE.noteProgress(epub->getPath(), spine, page);
  maybeAutoPushInterval();
}

void EpubReaderActivity::releaseAutoSyncSlot() {
  if (autoSyncPushSeq != 0) {
    KOReaderAutoSync::finalizeSilentPush(autoSyncPushSeq);
    autoSyncPushSeq = 0;
  }
  if (autoSyncPullSeq != 0) {
    KOReaderSyncWorker::consume(autoSyncPullSeq);
    autoSyncPullSeq = 0;
  }
  autoSyncPullJob = KOReaderSyncJob{};
  autoSyncPullJobPending = false;
}

// From onExit(), which ActivityManager runs under the exclusive render lock, so the section and
// epub reads here are already covered.
void EpubReaderActivity::maybeAutoPushOnSleep() {
  if (!epub || !epub->hasSyncPositions()) return;  // a TXT is never synced
  if (savedPlaceAwaited()) return;                 // the page shown is not where the reader left off
  const std::optional<SyncPlace> known = placeForSync();
  if (known && section != nullptr) {
    AUTOSYNC_STATE.noteProgress(epub->getPath(), currentSpineIndex, known->page);
  }
  AUTOSYNC_STATE.flush();

  if (!activityManager.inSleepTransition() || !KOReaderAutoSync::sleepPushEnabled() || !AUTOSYNC_STATE.isPending()) {
    return;
  }
  // A link followed in THIS session, not the persisted Back stack (footnoteDepth): a stack loaded
  // from linkstack.bin would otherwise skip the push on every sleep until the reader pressed Back,
  // and every link pushes, contents links included.
  if (EpubLinkBackStack::onDetour(savedPositions, footnoteDepth)) {
    LOG_DBG("AutoSync", "Footnote open at sleep; push deferred to the next boundary");
    return;
  }
  if (!section) {
    return;
  }
  if (!known) {
    // onExit() saves on the card what is known of it, and the reader that opens there notes the page it comes to.
    LOG_INF("AutoSync", "The place jumped to is not laid out at sleep; push deferred to the next boundary");
    return;
  }
  const SyncPlace& place = *known;
  if (place.page < 0 || (place.pageCount <= 0 && !place.text)) {
    return;
  }

  // With the text: of a chapter being laid out anew the page number is the old layout's, and a power cut before
  // onExit() saves would leave the book on it.
  const auto text = place.text ? std::optional(NavigationTarget::TextPlace{*place.text, {}}) : std::nullopt;
  saveProgress(currentSpineIndex, place.page, place.pageCount, std::nullopt, std::nullopt, text);
  const KOReaderPosition local = currentKoPosition(place);
  KOReaderAutoSync::stashSleepPush(epub->getPath(), local, currentSpineIndex, place.page, epub->getTitle(),
                                   epub->getAuthor());
}

#endif
