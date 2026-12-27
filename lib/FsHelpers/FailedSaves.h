#pragma once

#include <atomic>

// Whether the card refused to take something the reader is to find again: a setting, an account, a place in a book, a
// bookmark.
//
// The save's caller can seldom say so (a page turn, a list row, a sync worker), and most did nothing but log it: the
// change held until the reader restarted, and then was gone without a word. The savers note it here, from whichever
// task they run on, and the main loop tells it once a start.
namespace FailedSaves {

inline std::atomic<bool> noted{false};

inline void note() { noted.store(true, std::memory_order_release); }

// True once for the saves that failed since the last call.
inline bool take() {
  if (!noted.load(std::memory_order_acquire)) return false;
  return noted.exchange(false, std::memory_order_acq_rel);
}

}  // namespace FailedSaves
