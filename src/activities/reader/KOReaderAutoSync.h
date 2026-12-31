#pragma once

#include <BoardConfig.h>

#if FREEINK_MCU_S3 && defined(BOARD_HAS_PSRAM)
#define CROSSPOINT_KOREADER_AUTOSYNC 1
#else
#define CROSSPOINT_KOREADER_AUTOSYNC 0
#endif

#if CROSSPOINT_KOREADER_AUTOSYNC

#include <cstdint>
#include <optional>
#include <string>

#include "KOReaderCredentialStore.h"
#include "ProgressMapper.h"

class AutoSyncState {
  static AutoSyncState instance;

  std::string lastDocPath;
  int32_t lastPushedSpine = -1;
  int32_t lastPushedPage = -1;
  bool pending = false;
  bool lastSyncFailedFlag = false;

  int32_t lastSeenSpine = -2;
  int32_t lastSeenPage = -2;
  int32_t turnsSincePush = 0;
  bool lastNoteWasTurnFlag = false;
  bool dirty = false;

  AutoSyncState() = default;

 public:
  AutoSyncState(const AutoSyncState&) = delete;
  AutoSyncState& operator=(const AutoSyncState&) = delete;

  static AutoSyncState& getInstance() { return instance; }

  bool saveToFile();
  bool loadFromFile();

  void flush();

  bool isPending() const { return pending; }

  bool isPositionSynced(const std::string& bookPath, int spine, int page) const;

  void noteProgress(const std::string& bookPath, int spine, int page);

  void markSynced(const std::string& bookPath, int spine, int page);

  void markSyncFailed();
  bool lastSyncFailed() const { return lastSyncFailedFlag; }

  int32_t getTurnsSincePush() const { return turnsSincePush; }
  bool lastNoteWasTurn() const { return lastNoteWasTurnFlag; }

  void seedLastSeen(int spine, int page);
};

#define AUTOSYNC_STATE AutoSyncState::getInstance()

class KOReaderAutoSync {
 public:
  static constexpr unsigned long SLEEP_PUSH_CONNECT_TIMEOUT_MS = 6000;
  static constexpr unsigned long SLEEP_PUSH_JOIN_TIMEOUT_MS = 15000;
  // How long a push that a power press called off may take to end. After that the restart comes over it.
  static constexpr unsigned long SLEEP_PUSH_CALL_OFF_MS = 1500;

  static constexpr unsigned long MIN_INTERVAL_PUSH_GAP_MS = 60 * 1000;

  static bool jobActive();

  static bool heapAllowsBackgroundSession(const char* what);

  // nullopt when the card could not say what was learned for this book, and documentHashFor() is empty: no sync then.
  static std::optional<DocumentMatchMethod> effectiveMatchMethod(const std::string& epubPath);
  static std::string documentHashFor(const std::string& epubPath);

  static bool pullEnabled();
  static bool sleepPushEnabled();
  // The sleep under way sends nothing: on an empty battery the radio's peaks could take the supply down. The position
  // stays pending, as after a push that failed.
  static void withholdSleepPush();
  static bool intervalPushEnabled();

  static uint64_t pushSilentAsync(const std::string& epubPath, const KOReaderPosition& localKoPos, int spine, int page,
                                  const std::string& title = "", const std::string& authors = "");

  static bool finalizeSilentPush(uint64_t seq);

  static bool stashSleepPush(const std::string& epubPath, const KOReaderPosition& localKoPos, int spine, int page,
                             const std::string& title = "", const std::string& authors = "");
  static uint64_t pushStashedSleepPushAsync();
  // Waits for the push, unless a power press seen by PowerWatch calls it off: enterDeepSleep() then wakes instead of
  // sleeping. The position stays pending, for the next sleep.
  static void joinStashedSleepPush(uint64_t seq);
};

#endif
