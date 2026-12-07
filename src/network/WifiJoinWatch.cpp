#include "WifiJoinWatch.h"

#include <WiFi.h>

#include <type_traits>

#include "WifiJoinTally.h"

static_assert(std::is_same_v<WifiJoinWatch::EventId, wifi_event_id_t>);

static_assert(wifi_join::REASON_ASSOC_LEAVE == WIFI_REASON_ASSOC_LEAVE);
static_assert(wifi_join::REASON_STA_LEAVING == WIFI_REASON_STA_LEAVING);
static_assert(wifi_join::REASON_NO_AP_FOUND == WIFI_REASON_NO_AP_FOUND);

namespace {
// One for every join; a report for any but the latest is ignored (MissTally).
wifi_join::MissTally tally;
}  // namespace

void WifiJoinWatch::start() {
  stop();
  const uint32_t thisJoin = tally.begin();
  // The join number goes into the handler by value, so a later watch's begin() makes this one's reports stale. The
  // core dispatches and removes handlers under one mutex (NetworkEvents, core 3.3.11): none runs after stop().
  handler =
      WiFi.onEvent([thisJoin](arduino_event_id_t,
                              arduino_event_info_t info) { tally.report(thisJoin, info.wifi_sta_disconnected.reason); },
                   ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  join = thisJoin;
}

void WifiJoinWatch::stop() {
  if (join == 0) return;
  WiFi.removeEvent(handler);
  handler = 0;
  join = 0;
}

bool WifiJoinWatch::networkMissing() const { return tally.missing(join); }
