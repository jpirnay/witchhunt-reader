#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Which saved networks to try when the last one could not be joined, kept free of Wi-Fi types so the host tests reach
// it. Shared by the network picker (WifiSelectionActivity) and the sleep join (main.cpp).
//
// A scan names no hidden network, so one is never a candidate.
class WifiFallback {
 public:
  // `tried`: the network that just failed, left out. Empty when none was tried.
  explicit WifiFallback(std::string tried) : tried(std::move(tried)) {}

  // One access point of a scan. `saved`: its network has a stored credential. A network heard on several access points
  // counts once, at its strongest. Only saved networks are kept, so the list is as short as the credential store.
  void hear(const std::string& ssid, const int32_t rssi, const bool saved) {
    if (!saved || ssid.empty() || ssid == tried) return;
    const auto known =
        std::find_if(networks.begin(), networks.end(), [&ssid](const Network& n) { return n.ssid == ssid; });
    if (known == networks.end()) {
      networks.push_back({ssid, rssi});
    } else {
      known->rssi = std::max(known->rssi, rssi);
    }
  }

  // The networks to try, strongest first.
  std::vector<std::string> candidates() const {
    std::vector<Network> ordered = networks;
    std::sort(ordered.begin(), ordered.end(), [](const Network& a, const Network& b) { return a.rssi > b.rssi; });
    std::vector<std::string> ssids;
    ssids.reserve(ordered.size());
    for (Network& n : ordered) ssids.push_back(std::move(n.ssid));
    return ssids;
  }

 private:
  struct Network {
    std::string ssid;
    int32_t rssi;
  };

  std::string tried;
  std::vector<Network> networks;
};
