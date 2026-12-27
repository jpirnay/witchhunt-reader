#include "SyncTimeActivity.h"

#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalClock.h>
#include <I18n.h>
#include <Logging.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdlib>
#include <string>

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/BookProgressPresentation.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/BackgroundSyncWait.h"
#include "network/WifiSessionEnd.h"
#include "util/DecimalFormat.h"

namespace {
// How long the radio stays on after a failure for Retry, which joins again without it.
constexpr unsigned long kRadioForRetryMs = 60000;
}  // namespace

static void formatDuration(char* buf, size_t bufSize, int32_t totalSeconds) {
  const char* sign = totalSeconds < 0 ? "-" : "+";
  int32_t abs = totalSeconds < 0 ? -totalSeconds : totalSeconds;

  int32_t days = abs / 86400;
  int32_t hours = (abs % 86400) / 3600;
  int32_t mins = (abs % 3600) / 60;
  int32_t secs = abs % 60;

  if (days > 0) {
    snprintf(buf, bufSize, "%s%ldd %ldh %ldm", sign, (long)days, (long)hours, (long)mins);
  } else if (hours > 0) {
    snprintf(buf, bufSize, "%s%ldh %ldm %lds", sign, (long)hours, (long)mins, (long)secs);
  } else if (mins > 0) {
    snprintf(buf, bufSize, "%s%ldm %lds", sign, (long)mins, (long)secs);
  } else {
    snprintf(buf, bufSize, "%s%lds", sign, (long)secs);
  }
}

static void formatElapsed(char* buf, size_t bufSize, int32_t totalSeconds) {
  int32_t days = totalSeconds / 86400;
  int32_t hours = (totalSeconds % 86400) / 3600;
  int32_t mins = (totalSeconds % 3600) / 60;

  if (days > 0) {
    snprintf(buf, bufSize, "%ldd %ldh", (long)days, (long)hours);
  } else if (hours > 0) {
    snprintf(buf, bufSize, "%ldh %ldm", (long)hours, (long)mins);
  } else {
    snprintf(buf, bufSize, "%ldm", (long)mins);
  }
}

void SyncTimeActivity::onEnter() {
  Activity::onEnter();

  // Before this screen joins, or turns the radio off after its request: a background push may hold it.
  background_sync::waitBeforeRadioUse("CLK", [this] {
    {
      RenderLock lock(*this);
      state = WAITING_FOR_SYNC;
    }
    requestUpdateAndWait();
  });
  if (state == WAITING_FOR_SYNC) {
    RenderLock lock(*this);
    state = CONNECTING;
  }

  joinAndSync();
}

void SyncTimeActivity::joinAndSync() {
  if (WiFi.status() == WL_CONNECTED) {
    onWifiSelectionComplete(true);
    return;
  }

  // performSync() sets the clock, and shows how far off it was.
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput, /*autoConnect=*/true,
                                                                 WifiSelectionActivity::ClockSync::ByCaller),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             onWifiSelectionCancelled();
                             return;
                           }
                           onWifiSelectionComplete(true);
                         });
}

void SyncTimeActivity::onExit() {
  Activity::onExit();
  // The session end turns the radio off itself, and not under a busy background sync. Left by a global action while
  // the join screen was still up (wifiWasUsed_ unset), the radio stays up for the screen change to end the session
  // toward where it was going (ActivityManager, endWifiSessionLeftUp()).
  // Turning the radio off does not give the heap back: a torn-down session still
  // ends well below the pre-WiFi baseline. The C3s reboot, as DetectTimezoneActivity
  // does; the PSRAM boards go where leave() sent them in this boot while the heap allows.
  if (!wifiWasUsed_ || wifi_session::end("NTP") == wifi_session::Exit::CarryOn) return;
  if (returnsToBook()) {
    silentRestartToReader();
  } else if (returnTo_ == ReturnTo::ClockSettings) {
    silentRestartToClockSettings();
  } else {
    silentRestart();
  }
}

bool SyncTimeActivity::returnsToBook() const { return returnTo_ == ReturnTo::Book && !APP_STATE.openEpubPath.empty(); }

void SyncTimeActivity::leave() {
  // The C3s restart to returnTo_ from onExit(): no book is opened here for that restart to discard.
  if (returnsToBook() && !HalCapabilities::restartsAfterWifiSession()) {
    activityManager.openBook(APP_STATE.openEpubPath);
    return;
  }
  // Back to Clock settings below; with nothing below, Home (ActivityManager::returnFromChild()).
  finish();
}

void SyncTimeActivity::onWifiSelectionComplete(bool success) {
  if (!success) {
    state = FAILED;
    requestUpdate();
    return;
  }

  {
    RenderLock lock(*this);
    state = SYNCING;
  }
  requestUpdateAndWait();

  performSync();
}

// The join screen brought the radio up (station mode, a scan) before it was backed out of. That
// is a WiFi session like any other, so onExit() ends it: on the C3s by restarting to where Back
// leads (returnTo_); on the PSRAM boards by turning the radio off and carrying on while the heap
// allows (wifi_session::end()).
void SyncTimeActivity::onWifiSelectionCancelled() {
  wifiWasUsed_ = true;
  leave();
}

void SyncTimeActivity::performSync() {
  wifiWasUsed_ = true;
  hadTimeBeforeSync = HalClock::isTimeOfDayKnown();  // a lower bound is off by the time without power, not by drift
  preSyncTime = hadTimeBeforeSync ? time(nullptr) : 0;
  prevSyncTime = HalClock::lastSyncTime();
  syncErrorMsg[0] = '\0';

  bool ok = HalClock::syncNtp(syncErrorMsg, sizeof(syncErrorMsg), SETTINGS.ntpServer);

  if (ok && hadTimeBeforeSync) {
    driftSeconds = (int32_t)(time(nullptr) - preSyncTime);
  }

  // After a failure the connection stays for Retry a while (loop()); onExit() ends the session either way.
  if (ok) HalClock::wifiOff();
  radioForRetry_ = !ok;
  failedAtMs_ = millis();

  {
    RenderLock lock(*this);
    state = ok ? SUCCESS : FAILED;
  }
  requestUpdate();
}

void SyncTimeActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect contentRect = UITheme::getContentRect(renderer, true, false);
  const int headerBottom = contentRect.y + metrics.topPadding + metrics.headerHeight;
  const Rect bodyRect = Rect(contentRect.x, headerBottom, contentRect.width,
                             contentRect.height - (metrics.topPadding + metrics.headerHeight));

  renderer.clearScreen();
  GUI.drawHeader(renderer,
                 Rect(contentRect.x, contentRect.y + metrics.topPadding, contentRect.width, metrics.headerHeight),
                 tr(STR_SYNC_TIME));

  if (state == WAITING_FOR_SYNC) {
    GUI.drawBodyText(renderer, bodyRect, bodyRect.y + bodyRect.height / 2, tr(STR_KO_BG_SYNC_WAIT), {.bold = true});
    renderer.displayBuffer();
    return;
  }

  if (state == SYNCING) {
    GUI.drawBodyText(renderer, bodyRect, bodyRect.y + bodyRect.height / 2, tr(STR_SYNCING_CLOCK), {.bold = true});
    renderer.displayBuffer();
    return;
  }

  if (state == SUCCESS) {
    int y = bodyRect.y + bodyRect.height / 2 - 40;
    int below = GUI.drawBodyText(renderer, bodyRect, y, tr(STR_TIME_SYNCED), {.bold = true});

    time_t now = HalClock::now();
    struct tm timeinfo;
    localtime_r(&now, &timeinfo);
    char timePart[16];
    HalClock::formatTime(timePart, sizeof(timePart), !SETTINGS.clockFormat12h);
    char timeStr[32];
    snprintf(timeStr, sizeof(timeStr), "%s  %04d-%02d-%02d", timePart, timeinfo.tm_year + 1900, timeinfo.tm_mon + 1,
             timeinfo.tm_mday);
    y = std::max(y + 30, below);
    below = GUI.drawBodyText(renderer, bodyRect, y, timeStr);

    int32_t elapsedSinceSync = -1;
    if (prevSyncTime > 0) {
      elapsedSinceSync = (int32_t)(now - prevSyncTime);
    }

    char driftStr[80];
    if (hadTimeBeforeSync) {
      char driftFmt[24];
      formatDuration(driftFmt, sizeof(driftFmt), driftSeconds);

      if (elapsedSinceSync > 0) {
        // Seconds per hour: drift / (elapsed / 3600), as "%+.2f" wrote the double.
        char rateFmt[16];
        formatDecimal(rateFmt, sizeof(rateFmt), static_cast<int64_t>(driftSeconds) * 3600, elapsedSinceSync, 2,
                      /*plus=*/true);

        char driftWithRate[48];
        snprintf(driftWithRate, sizeof(driftWithRate), "%s (%s s/hr)", driftFmt, rateFmt);
        snprintf(driftStr, sizeof(driftStr), tr(STR_CLOCK_DRIFT), driftWithRate);
      } else {
        snprintf(driftStr, sizeof(driftStr), tr(STR_CLOCK_DRIFT), driftFmt);
      }
    } else {
      snprintf(driftStr, sizeof(driftStr), tr(STR_CLOCK_DRIFT), tr(STR_READING_STATS_UNKNOWN));
    }
    y = std::max(y + 30, below);
    below = GUI.drawBodyText(renderer, bodyRect, y, driftStr);

    if (elapsedSinceSync > 0) {
      char elapsedFmt[24];
      formatElapsed(elapsedFmt, sizeof(elapsedFmt), elapsedSinceSync);
      char lastSyncStr[80];  // a Cyrillic or Greek letter is two bytes
      snprintf(lastSyncStr, sizeof(lastSyncStr), tr(STR_LAST_NTP_SYNC),
               BookProgressPresentation::formatTimeAgo(elapsedFmt).c_str());
      y = std::max(y + 25, below);
      GUI.drawBodyText(renderer, bodyRect, y, lastSyncStr);
    }

    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == FAILED) {
    const int y = bodyRect.y + bodyRect.height / 2 - 10;
    const int below = GUI.drawBodyText(renderer, bodyRect, y, tr(STR_TIME_SYNC_FAILED), {.bold = true});

    if (syncErrorMsg[0] != '\0') {
      GUI.drawBodyText(renderer, bodyRect, std::max(y + 25, below), syncErrorMsg);
    }

    const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_RETRY), "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }
}

void SyncTimeActivity::loop() {
  if (state == SUCCESS || state == FAILED) {
    if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
      leave();
      return;
    }

    // Joins again first when the connection has gone meanwhile: without one every further try would fail.
    if (state == FAILED && mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      joinAndSync();
      return;
    }

    if (radioForRetry_ && millis() - failedAtMs_ >= kRadioForRetryMs) {
      radioForRetry_ = false;
      LOG_DBG("NTP", "No retry: the radio goes off");
      HalClock::wifiOff();
    }
  }
}
