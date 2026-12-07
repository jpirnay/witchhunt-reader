#pragma once

#include <atomic>
#include <cstdint>

// The count behind WifiJoinWatch, kept free of Wi-Fi types so the host tests reach it.
//
// A join to a network that is not there gets a disconnect with reason 201 (NO_AP_FOUND) after every sweep that does
// not find it, and WiFi.status() stays WL_DISCONNECTED to the deadline (the core's reconnect hides WL_NO_SSID_AVAIL).
// On the X3 the picker's reports came at ~1.95 s and every ~1.94 s after, the sleep join's at 2.4, 4.8 and 7.3 s.
// A present network can miss sweeps too: docs/network-stack-findings.md has PYSY missed at most once at -63 to
// -69 dBm with today's scan budget, and two or three times at -72 dBm under one since reverted (min = max = 120 ms,
// while the signal dropped too). So a join gives up at the third report in a row: two misses are tolerated, a network
// missed three times running is given up. Any reason that shows the AP answering starts the count over.
namespace wifi_join {

inline constexpr uint8_t REASON_ASSOC_LEAVE = 8;   // a deliberate disconnect
inline constexpr uint8_t REASON_STA_LEAVING = 36;  // follows every NO_AP_FOUND on the X3, a millisecond later
inline constexpr uint8_t REASON_NO_AP_FOUND = 201;
inline constexpr uint8_t MISSING_AFTER_REPORTS = 3;

// Counts the reports of the latest join. Joins are numbered because two watches can be alive at once (the picker
// starts when BackgroundSyncWait has given up on a sync that is still joining): the earlier join's reports are then
// ignored and it keeps its timeout. report() runs on the event task, begin() and missing() on the joining task.
class MissTally {
 public:
  // A new join: returns its number, never 0, and starts its count at 0.
  uint32_t begin() {
    uint32_t join = issued.fetch_add(1, std::memory_order_acq_rel) + 1;
    if (join == 0) join = issued.fetch_add(1, std::memory_order_acq_rel) + 1;
    count.store(0, std::memory_order_relaxed);
    latest.store(join, std::memory_order_release);
    return join;
  }

  void report(const uint32_t join, const uint8_t reason) {
    if (join == 0 || join != latest.load(std::memory_order_acquire)) return;
    switch (reason) {
      case REASON_NO_AP_FOUND: {
        const uint8_t now = count.load(std::memory_order_relaxed);
        if (now < UINT8_MAX) count.store(now + 1, std::memory_order_relaxed);
        break;
      }
      case REASON_ASSOC_LEAVE:
      case REASON_STA_LEAVING:
        break;
      default:
        count.store(0, std::memory_order_relaxed);
        break;
    }
  }

  // True once `join`, still the latest, has had MISSING_AFTER_REPORTS reports in a row.
  bool missing(const uint32_t join) const {
    return join != 0 && join == latest.load(std::memory_order_acquire) &&
           count.load(std::memory_order_relaxed) >= MISSING_AFTER_REPORTS;
  }

 private:
  std::atomic<uint32_t> issued{0};
  std::atomic<uint32_t> latest{0};
  std::atomic<uint8_t> count{0};
};

}  // namespace wifi_join
