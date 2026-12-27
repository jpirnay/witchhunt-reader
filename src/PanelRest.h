#pragma once

#include <cstdint>

// When the X3 gets one full sync because it has come to rest after heavy use (#1180).
//
// A stretch of many refreshes leaves the X3's panel in a state in which a full sync does not last. On the owner's X3
// (2026-12-26) about 90 refreshes in 9 minutes, then a full sync at once: clean, and mottled again within 7 minutes,
// with no refresh in between on one of the runs, the old text showing through. A sync made after 12 to 30 minutes of
// rest left the glass clean for as long as it was watched (10 to 15 minutes). One reader, one run each. So the sync
// that lasts is one made after a rest, and a device left alone gets it by itself.
//
// Refreshes are counted by GfxRenderer::refreshesCounted(), which leaves out the frames that draw only the clock's
// minute: a Home screen nobody uses is at rest although its clock moves.
//
// Loop task only. Integers only: the C3 has no FPU.
class PanelRest {
 public:
  // How long without a counted refresh makes a rest. 15 minutes held with a single full sync; 12 were tried with
  // Screen Repair's thirteen only, and a sync within a minute did not last.
  static constexpr uint32_t kRestMs = 15UL * 60UL * 1000UL;
  // How many refreshes with no rest between them are heavy use. A choice, not a measured limit: the runs had about 90.
  // Too low costs one flash of about 2 s on a device nobody is using; too high leaves the mottling.
  static constexpr uint32_t kHeavyRefreshes = 30;

  // Every pass of the loop, with the count as it stands. A refresh after a rest starts a new stretch of use.
  void note(const uint32_t refreshes, const uint32_t nowMs) {
    if (refreshes == seen_) return;
    if (rested(nowMs)) stretchStart_ = seen_;
    seen_ = refreshes;
    lastRefreshMs_ = nowMs;
  }

  // The panel has rested, and the use before the rest was heavy. Stays true until restart() or the next refresh.
  bool due(const uint32_t nowMs) const { return rested(nowMs) && seen_ - stretchStart_ >= kHeavyRefreshes; }

  // The sync is on its way: once per heavy use.
  void restart() { stretchStart_ = seen_; }

 private:
  // Unsigned, so right across the wrap of millis().
  bool rested(const uint32_t nowMs) const { return nowMs - lastRefreshMs_ >= kRestMs; }

  uint32_t seen_ = 0;
  uint32_t stretchStart_ = 0;
  uint32_t lastRefreshMs_ = 0;
};
