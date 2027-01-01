#pragma once

#include <cstdint>

// Whether the answer of a scan for networks is believed or the scan asked for again: shared by the network picker
// (WifiSelectionActivity) and the sleep join (main.cpp), and kept free of Wi-Fi types so the host tests reach it.
//
// The radio refuses a scan while it is busy with a join, and a join the core starts by itself cuts a running one short,
// which then ends with nothing heard. Believing either left the list empty and the other saved networks untried.
//
// Asking a refused scan again: crosspoint-reader PR #4752 (kanavnet).
namespace wifi_join {

inline constexpr int16_t SCAN_FAILED = -2;  // WIFI_SCAN_FAILED

// The pause before the scan is asked for again.
inline constexpr unsigned long SCAN_RETRY_MS = 500;
// A refused scan fails at once. The core also fails one that did not end within 60 s: that one is not repeated.
inline constexpr unsigned long SCAN_REFUSED_WITHIN_MS = 5000;

// One for each scan somebody asks for, with its repeats.
class ScanRetry {
 public:
  // `answer`: the access points heard, or SCAN_FAILED, `tookMs` after the scan was asked for. True: ask again.
  bool askAgain(const int16_t answer, const unsigned long tookMs) {
    if (answer == SCAN_FAILED) return tookMs < SCAN_REFUSED_WITHIN_MS && take(refusalsLeft);
    return answer == 0 && take(silencesLeft);
  }

 private:
  static bool take(uint8_t& left) {
    if (left == 0) return false;
    left--;
    return true;
  }

  uint8_t refusalsLeft = 2;
  uint8_t silencesLeft = 1;  // no network in range is a true answer too, and each scan costs over 2 s
};

}  // namespace wifi_join
