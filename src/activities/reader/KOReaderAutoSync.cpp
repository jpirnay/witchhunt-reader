#include "KOReaderAutoSync.h"

#if CROSSPOINT_KOREADER_AUTOSYNC

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HalStorage.h>
#include <JsonFile.h>
#include <Logging.h>
#include <PowerWatch.h>
#include <esp_heap_caps.h>

#include <atomic>
#include <utility>

#include "BleRadio.h"
#include "KOReaderCredentialStore.h"
#include "KOReaderDocumentId.h"
#include "KOReaderSyncMetadata.h"
#include "KOReaderSyncWorker.h"
#include "LastPushFile.h"
#include "ReaderActivity.h"
#include "network/WifiSessionVerdict.h"

AutoSyncState AutoSyncState::instance;

namespace {
constexpr char AUTOSYNC_FILE_JSON[] = "/.crosspoint/autosync.json";

// What a session needs to start, shared with the check at a Wi-Fi screen's exit (WifiSessionVerdict.h).
static_assert(KOReaderSyncWorker::WORKER_STACK_BYTES == wifi_session::kWorkerStackBytes,
              "wifi_session's free-heap minimum counts the worker's stack");

KOReaderSyncJob buildSilentPushJob(const std::string& epubPath, const KOReaderPosition& localKoPos, const int spine,
                                   const int page, const std::string& title, const std::string& authors) {
  KOReaderSyncJob job;
  job.kind = KOReaderSyncJob::SILENT_PUSH;
  job.path = epubPath;
  job.spine = spine;
  job.page = page;
  job.progress.document = KOReaderAutoSync::documentHashFor(epubPath);
  job.progress.progress = localKoPos.xpath;
  job.progress.percentage = localKoPos.percentage;
  if (KOREADER_STORE.getSendMetadata()) {
    job.progress.metadata = KOReaderSyncMetadata::forBook(epubPath, title, authors);
  }
  return job;
}

KOReaderSyncJob pendingSleepPush;

// Set by the sleeping task once a power press was accepted, asked by the worker's (KOReaderSyncJob::cancelled). Not
// PowerWatch::accepted() itself, which only one task may ask when its timer could not start.
std::atomic<bool> sleepPushCalledOff{false};

// Whether a power press ended the wait for the push `seq` (0: not posted yet). Gives a running one a moment to end.
bool callOffSleepPush(const uint64_t seq) {
  if (!PowerWatch::accepted()) return false;
  sleepPushCalledOff.store(true, std::memory_order_relaxed);
  const bool ended = seq == 0 || KOReaderSyncWorker::waitFor(seq, KOReaderAutoSync::SLEEP_PUSH_CALL_OFF_MS);
  LOG_INF("AutoSync", "Power press: sleep push called off%s; the position goes at the next boundary",
          ended ? "" : ", still running");
  return true;
}

}  // namespace

bool AutoSyncState::saveToFile() {
  JsonDocument doc;
  doc["lastDocPath"] = lastDocPath;
  doc["lastPushedSpine"] = lastPushedSpine;
  doc["lastPushedPage"] = lastPushedPage;
  doc["pending"] = pending;
  doc["lastSyncFailed"] = lastSyncFailedFlag;
  doc["lastSeenSpine"] = lastSeenSpine;
  doc["lastSeenPage"] = lastSeenPage;
  doc["turnsSincePush"] = turnsSincePush;

  Storage.mkdir("/.crosspoint");
  const bool written = JsonFile::save("AutoSync", AUTOSYNC_FILE_JSON, doc);
  if (written) {
    dirty = false;
  }
  return written;
}

bool AutoSyncState::loadFromFile() {
  JsonDocument doc;
  if (JsonFile::load("AutoSync", AUTOSYNC_FILE_JSON, doc) != JsonFile::Loaded::Yes) return false;
  lastDocPath = doc["lastDocPath"] | std::string("");
  lastPushedSpine = doc["lastPushedSpine"] | -1;
  lastPushedPage = doc["lastPushedPage"] | -1;
  // as<T>() reads a missing key as false or 0, as `| false` did; cppcheck took that `|` for a bitmask with a zero
  // operand (badBitmaskCheck, on the S3 builds, the only ones that compile this file).
  pending = doc["pending"].as<bool>();
  lastSyncFailedFlag = doc["lastSyncFailed"].as<bool>();
  lastSeenSpine = doc["lastSeenSpine"] | -2;
  lastSeenPage = doc["lastSeenPage"] | -2;
  turnsSincePush = doc["turnsSincePush"].as<int32_t>();
  lastNoteWasTurnFlag = false;
  return true;
}

bool AutoSyncState::isPositionSynced(const std::string& bookPath, const int spine, const int page) const {
  return !lastDocPath.empty() && bookPath == lastDocPath && spine == lastPushedSpine && page == lastPushedPage;
}

void AutoSyncState::noteProgress(const std::string& bookPath, const int spine, const int page) {
  if (!KOReaderAutoSync::sleepPushEnabled() && !KOReaderAutoSync::intervalPushEnabled()) {
    return;
  }
  lastNoteWasTurnFlag = spine != lastSeenSpine || page != lastSeenPage;
  if (lastNoteWasTurnFlag) {
    lastSeenSpine = spine;
    lastSeenPage = page;

    if (KOReaderAutoSync::intervalPushEnabled()) {
      turnsSincePush++;
      dirty = true;
    }
  }
  if (!pending && (bookPath != lastDocPath || spine != lastPushedSpine || page != lastPushedPage)) {
    pending = true;
    saveToFile();
  }
}

void AutoSyncState::flush() {
  if (dirty) {
    saveToFile();
  }
}

void AutoSyncState::markSyncFailed() {
  if (lastSyncFailedFlag) {
    return;
  }
  lastSyncFailedFlag = true;
  saveToFile();
}

void AutoSyncState::markSynced(const std::string& bookPath, const int spine, const int page) {
  pending = false;
  lastSyncFailedFlag = false;
  lastDocPath = bookPath;
  lastPushedSpine = spine;
  lastPushedPage = page;

  lastSeenSpine = spine;
  lastSeenPage = page;
  turnsSincePush = 0;
  saveToFile();
}

void AutoSyncState::seedLastSeen(const int spine, const int page) {
  lastSeenSpine = spine;
  lastSeenPage = page;
  lastNoteWasTurnFlag = false;
}

std::optional<DocumentMatchMethod> KOReaderAutoSync::effectiveMatchMethod(const std::string& epubPath) {
  std::optional<DocumentMatchMethod> learned;
  if (!KOReaderDocumentId::loadLearnedMatchMethod(epubPath, learned)) return std::nullopt;
  return learned.value_or(KOREADER_STORE.getMatchMethod());
}

std::string KOReaderAutoSync::documentHashFor(const std::string& epubPath) {
  const auto method = effectiveMatchMethod(epubPath);
  if (!method) return {};
  return *method == DocumentMatchMethod::FILENAME ? KOReaderDocumentId::calculateFromFilename(epubPath)
                                                  : KOReaderDocumentId::calculate(epubPath);
}

bool KOReaderAutoSync::jobActive() { return KOReaderSyncWorker::isBusy(); }

bool KOReaderAutoSync::heapAllowsBackgroundSession(const char* what) {
  constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  const auto fits = [] {
    return heap_caps_get_free_size(caps) >= wifi_session::kMinFreeInternalBytes &&
           heap_caps_get_largest_free_block(caps) >= wifi_session::kMinLargestInternalBytes;
  };
  if (fits()) return true;
#if FREEINK_CAP_BLE_HID_HOST
  // A Bluetooth remote's radio holds about 47 KB of internal RAM. Where the session and the radio do not fit together
  // (the T5S3: 66.6 KB free with it up), the radio steps aside for this session and comes back after it; before, the
  // session was skipped for as long as a remote was on.
  if (BleRadio::status().on && BleRadio::yieldForWifi() && fits()) {
    LOG_INF("AutoSync", "%s: the Bluetooth radio stepped aside for it", what);
    return true;
  }
#endif
  LOG_DBG("AutoSync", "%s skipped: internal heap too tight (free=%lu contig=%lu)", what,
          static_cast<unsigned long>(heap_caps_get_free_size(caps)),
          static_cast<unsigned long>(heap_caps_get_largest_free_block(caps)));
  return false;
}

bool KOReaderAutoSync::pullEnabled() { return KOREADER_STORE.hasCredentials() && KOREADER_STORE.getSyncOnWake(); }

// Loop task only: set as the sleep begins, which ends in a reset.
static bool sleepPushWithheld = false;

bool KOReaderAutoSync::sleepPushEnabled() {
  return !sleepPushWithheld && KOREADER_STORE.hasCredentials() && KOREADER_STORE.getSyncOnSleep();
}

void KOReaderAutoSync::withholdSleepPush() { sleepPushWithheld = true; }

bool KOReaderAutoSync::intervalPushEnabled() {
  return KOREADER_STORE.hasCredentials() && KOREADER_STORE.getPushIntervalPages() > 0;
}

uint64_t KOReaderAutoSync::pushSilentAsync(const std::string& epubPath, const KOReaderPosition& localKoPos,
                                           const int spine, const int page, const std::string& title,
                                           const std::string& authors) {
  if (!KOREADER_STORE.hasCredentials()) return 0;
  if (!heapAllowsBackgroundSession("Silent push")) return 0;
  KOReaderSyncJob job = buildSilentPushJob(epubPath, localKoPos, spine, page, title, authors);
  if (job.progress.document.empty()) {
    LOG_ERR("AutoSync", "Document hash failed for %s", epubPath.c_str());
    return 0;
  }
  if (job.progress.progress.empty()) {
    LOG_ERR("AutoSync", "Local mapping produced no xpath for %s; skipping push", epubPath.c_str());
    return 0;
  }
  uint64_t seq = 0;
  if (!KOReaderSyncWorker::post(std::move(job), &seq)) {
    LOG_DBG("AutoSync", "Push deferred: sync worker busy");
    return 0;
  }
  LOG_DBG("AutoSync", "Silent push queued: %s (%lu ppb)", epubPath.c_str(),
          static_cast<unsigned long>(localKoPos.percentage ? localKoPos.percentage->ppb() : 0));
  return seq;
}

bool KOReaderAutoSync::finalizeSilentPush(const uint64_t seq) {
  if (seq == 0) {
    return false;
  }
  const KOReaderSyncJob job = KOReaderSyncWorker::consume(seq);
  if (job.kind != KOReaderSyncJob::SILENT_PUSH) {
    return false;
  }
  if (job.result != KOReaderSyncClient::OK) {
    LOG_INF("AutoSync", "Silent push failed: %s", KOReaderSyncClient::errorString(job.result));
    AUTOSYNC_STATE.markSyncFailed();
    return false;
  }
  AUTOSYNC_STATE.markSynced(job.path, job.spine, job.page);
  // Without the page's content offset, which the job does not carry: enough to know the record again. A push that went
  // through with nobody left to collect it (the reader asleep before the answer) is not noted: the record then counts
  // as another reader's, once.
  LastPushFile::save(ReaderActivity::bookCacheDir(job.path),
                     LastPush::make(job.progress.document.c_str(), job.progress.progress.c_str(),
                                    job.progress.percentage, job.spine, job.page, 0, /*hasOffset=*/false));
  LOG_DBG("AutoSync", "Silent push OK: %s (%lu ppb)", job.path.c_str(),
          static_cast<unsigned long>(job.progress.percentage ? job.progress.percentage->ppb() : 0));
  return true;
}

bool KOReaderAutoSync::stashSleepPush(const std::string& epubPath, const KOReaderPosition& localKoPos, const int spine,
                                      const int page, const std::string& title, const std::string& authors) {
  if (!KOREADER_STORE.hasCredentials()) return false;
  KOReaderSyncJob job = buildSilentPushJob(epubPath, localKoPos, spine, page, title, authors);
  if (job.progress.document.empty() || job.progress.progress.empty()) {
    return false;
  }
  job.connectTimeoutMs = SLEEP_PUSH_CONNECT_TIMEOUT_MS;
  sleepPushCalledOff.store(false, std::memory_order_relaxed);
  job.cancelled = [] { return sleepPushCalledOff.load(std::memory_order_relaxed); };
  pendingSleepPush = std::move(job);
  return true;
}

uint64_t KOReaderAutoSync::pushStashedSleepPushAsync() {
  if (pendingSleepPush.path.empty()) {
    return 0;
  }

  KOReaderSyncJob job = pendingSleepPush;
  uint64_t seq = 0;
  if (!KOReaderSyncWorker::post(std::move(job), &seq)) {
    LOG_DBG("AutoSync", "Sleep push deferred: sync worker busy; join tail will retry");
    return 0;
  }
  pendingSleepPush = KOReaderSyncJob{};
  return seq;
}

void KOReaderAutoSync::joinStashedSleepPush(const uint64_t postedSeq) {
  uint64_t seq = postedSeq;
  unsigned long budget = SLEEP_PUSH_JOIN_TIMEOUT_MS;
  if (seq == 0) {
    if (pendingSleepPush.path.empty()) {
      return;
    }

    LOG_DBG("AutoSync", "Retrying deferred sleep push on the join tail");
    const unsigned long start = millis();
    KOReaderSyncWorker::drain(budget, PowerWatch::accepted);
    if (callOffSleepPush(0)) return;
    const bool posted = KOReaderSyncWorker::post(std::move(pendingSleepPush), &seq);

    pendingSleepPush = KOReaderSyncJob{};
    if (!posted) {
      LOG_DBG("AutoSync", "Sleep push retry timed out; deferring to the next boundary");
      AUTOSYNC_STATE.markSyncFailed();
      return;
    }
    const unsigned long elapsed = millis() - start;
    budget = elapsed < budget ? budget - elapsed : 0;
  }
  if (!KOReaderSyncWorker::waitFor(seq, budget, PowerWatch::accepted)) {
    if (callOffSleepPush(seq)) return;
    LOG_DBG("AutoSync", "Sleep push still running at the join deadline; deferring to the next boundary");
    AUTOSYNC_STATE.markSyncFailed();
    return;
  }
  if (finalizeSilentPush(seq)) {
    LOG_DBG("AutoSync", "Sleep push OK");
  }
}

#endif
