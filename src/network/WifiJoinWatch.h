#pragma once

#include <cstddef>
#include <cstdint>

// Watches one Wi-Fi join for the station's reports that its network is missing, so the join can give up at the
// third one in a row instead of waiting out its timeout (the count and why: WifiJoinTally.h). Start it just before
// WiFi.begin(); ask networkMissing() in the wait loop.
//
//   WifiJoinWatch watch;
//   watch.start();
//   WiFi.begin(ssid, password);
//   while (WiFi.status() != WL_CONNECTED && !timedOut() && !watch.networkMissing()) delay(...);
//   const bool missing = watch.networkMissing();
//   watch.stop();
class WifiJoinWatch {
 public:
  // wifi_event_id_t, without <WiFi.h> in every header that holds a watch (checked in the .cpp).
  using EventId = size_t;

  WifiJoinWatch() = default;
  ~WifiJoinWatch() { stop(); }
  WifiJoinWatch(const WifiJoinWatch&) = delete;
  WifiJoinWatch& operator=(const WifiJoinWatch&) = delete;

  // Registers the disconnect handler for a new join. A watch already running starts over.
  void start();
  // Removes the handler and forgets the join: networkMissing() is false from here on.
  void stop();

  bool networkMissing() const;

 private:
  EventId handler = 0;
  uint32_t join = 0;  // 0 while not watching
};
