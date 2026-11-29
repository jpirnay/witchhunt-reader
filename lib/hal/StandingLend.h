#pragma once

// Who holds a standing lend of the secondary framebuffer, and how it is asked to give the block back
// (HalDisplay::lendSecondaryBufferStanding). Apart from the display so host tests can hold the rules
// (test/standing_lend/).
//
// A standing lend is the buffer lent for as long as nothing else needs it: the C3's Bluetooth LE radio
// keeps its heap in the block while the reader is open (docs/future_work/ble-keyboards.md, step 7).
// Whoever needs the block itself asks for it with reclaim(), which calls the holder's callback; the
// callback stops whatever lives in the block and ends the lend before it returns.

#include <atomic>

class StandingLend {
 public:
  // Runs on the task that needs the block, the render task or the loop task, outside the display's bus
  // lock. It must end the lend (HalDisplay::endStandingLend) and must not wait for the task it runs on.
  using Reclaim = void (*)();

  // The holder's callback, set once the block is lent. False when one is held already or none is given.
  bool begin(const Reclaim reclaim) {
    if (reclaim == nullptr) return false;
    Reclaim none = nullptr;
    return reclaim_.compare_exchange_strong(none, reclaim);
  }

  // The holder gave the block back. False when nothing was held.
  bool end() { return reclaim_.exchange(nullptr) != nullptr; }

  [[nodiscard]] bool held() const { return reclaim_.load() != nullptr; }

  // Asks the holder for the block. True when no lend stands afterwards: there was none, or the holder gave
  // it back. False when the holder kept it (its stop failed), and the block is not to be touched.
  bool reclaim() {
    const Reclaim holder = reclaim_.load();
    if (holder == nullptr) return true;
    holder();
    return !held();
  }

 private:
  std::atomic<Reclaim> reclaim_{nullptr};
};
