#pragma once

#include <cstdint>

// When the network picker (WifiSelectionActivity) ends a join that has no link yet, and how. Free of Wi-Fi types so the
// host tests reach it.
namespace wifi_join {

inline constexpr int STATUS_CONNECT_FAILED = 4;  // WL_CONNECT_FAILED

// The network a join is for.
enum class Target : uint8_t {
  Last,      // the last network, tried before any scan
  Fallback,  // a saved network the scan heard, tried because the last one could not be joined
  Picked,    // chosen from the list, or typed
};

enum class Verdict : uint8_t { Wait, Failed, NotFound, TimedOut };

inline constexpr unsigned long JOIN_MS = 15000;
// For a fallback network to let the reader in. That took 2.6 s where the first sweep heard it
// (WifiSelectionActivity::issueWifiBegin()), and each missed sweep adds 1.94 s (WifiJoinTally.h): two of them still
// fit. After that only the address is missing, and the join gets the full JOIN_MS.
inline constexpr unsigned long FALLBACK_JOIN_MS = 7000;

struct Progress {
  bool begun;               // WiFi.begin() took the join: without it no event comes
  int status;               // WiFi.status(), not WL_CONNECTED
  bool missing;             // WifiJoinWatch::networkMissing()
  bool associated;          // the access point has let the reader in
  unsigned long elapsedMs;  // since the join began
};

constexpr Verdict judge(const Target target, const Progress& now) {
  if (!now.begun || now.status == STATUS_CONNECT_FAILED) return Verdict::Failed;
  // WL_NO_SSID_AVAIL is no verdict: the core sets it after every sweep that missed the network, until its own reconnect
  // hides it again. `missing` counts those sweeps. Only the last network is given up for them before its time: the
  // others, except for a name typed by hand, were in the scan seconds before, so a report there is a missed sweep.
  if (now.missing && target == Target::Last) return Verdict::NotFound;
  const unsigned long limitMs = target == Target::Fallback && !now.associated ? FALLBACK_JOIN_MS : JOIN_MS;
  if (now.elapsedMs <= limitMs) return Verdict::Wait;
  return now.missing ? Verdict::NotFound : Verdict::TimedOut;
}

}  // namespace wifi_join
