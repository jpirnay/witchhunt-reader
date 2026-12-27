#pragma once

#include <cstdint>

#include "activities/Activity.h"

class SyncTimeActivity final : public Activity {
 public:
  // Where leaving leads: Clock settings, which opened it and lies below it; or, opened by a key or gesture in place of
  // the screen in front (ActivityManager::goToSyncTime()), the open book (APP_STATE.openEpubPath) or Home. The C3s
  // restart there; the PSRAM boards go there in this boot while the heap allows (leave(), onExit()).
  enum class ReturnTo : uint8_t { ClockSettings, Book, Home };
  explicit SyncTimeActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                            const ReturnTo returnTo = ReturnTo::ClockSettings)
      : Activity("SyncTime", renderer, mappedInput), returnTo_(returnTo) {}

  void onEnter() override;
  bool usesWifi() const override { return true; }
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  enum State { WAITING_FOR_SYNC, CONNECTING, SYNCING, SUCCESS, FAILED };
  const ReturnTo returnTo_;
  State state = CONNECTING;
  time_t preSyncTime = 0;
  time_t prevSyncTime = 0;
  int32_t driftSeconds = 0;
  bool hadTimeBeforeSync = false;
  bool wifiWasUsed_ = false;
  bool radioForRetry_ = false;  // on after a failure, since failedAtMs_
  unsigned long failedAtMs_ = 0;
  char syncErrorMsg[64] = {};
  void onWifiSelectionComplete(bool success);
  void onWifiSelectionCancelled();
  void joinAndSync();
  void performSync();
  void leave();
  // returnTo_ is the book, and one is recorded as open.
  bool returnsToBook() const;
};
