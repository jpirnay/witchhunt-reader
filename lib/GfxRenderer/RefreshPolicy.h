#pragma once

// The hygiene debt: when the panel owes a cleaning refresh, and where that clean is paid.
// Design: docs/superpowers/specs/2026-12-02-refresh-policy-design.md, 6.1-6.2.
//
// A FAST refresh leaves a pixel that goes from black to white short of white (on the X3, 10-12 points short in the
// 2026-12-01 lab), and the residue adds up. So each FAST adds what it did to one debt: the pixels it moved off black,
// counted in pages. The user's Refresh Frequency is the budget. Once the debt reaches it a clean is owed, and it is
// paid at the next checkpoint (an activity change other than an overlay opening, a tab change): never in the middle
// of a list, and never dropped. Any clean pays the debt off.
//
// Pure and integer-only: the C3 has no FPU. GfxRenderer.cpp includes this and is in check_no_float.py's FLOAT_FREE,
// which checks inlined header code in the objects that include it.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace refresh {

// Pages in 1/256ths.
using Pages = uint32_t;
inline constexpr Pages kOnePage = 256;

// The fraction of the panel's pixels that leaves black on one page turn of a plain text book, in 1/65536ths.
// 0 = not calibrated: a frame that moves any pixel off black weighs one page.
inline constexpr uint32_t kPageFractionQ16 = 0;

// Pixels black on the glass in `shown` and white in `next`. Framebuffer bit 1 is white; with the output inverted the
// glass shows the opposite, so there black is bit 1.
inline uint32_t countLeavingBlack(const uint8_t* shown, const uint8_t* next, const size_t bytes, const bool inverted) {
  uint32_t count = 0;
  size_t i = 0;
  for (; i + 4 <= bytes; i += 4) {
    uint32_t s, n;  // memcpy loads: the C3 faults on unaligned 32-bit loads
    memcpy(&s, shown + i, 4);
    memcpy(&n, next + i, 4);
    count += static_cast<uint32_t>(__builtin_popcount(inverted ? (s & ~n) : (~s & n)));
  }
  for (; i < bytes; i++) {
    const unsigned s = shown[i], n = next[i];
    count += static_cast<uint32_t>(__builtin_popcount((inverted ? (s & ~n) : (~s & n)) & 0xFFu));
  }
  return count;
}

// A count of pixels leaving black, in pages, saturating.
inline Pages pagesFromCount(const uint32_t count, const uint32_t panelPixels,
                            const uint32_t pageFractionQ16 = kPageFractionQ16) {
  if (count == 0) return 0;
  if (pageFractionQ16 == 0 || panelPixels == 0) return kOnePage;
  const uint64_t pages =
      static_cast<uint64_t>(count) * 65536u * kOnePage / (static_cast<uint64_t>(panelPixels) * pageFractionQ16);
  return pages > UINT32_MAX ? UINT32_MAX : static_cast<Pages>(pages);
}

enum class Ship : uint8_t { Fast, Clean };

class RefreshDebt {
 public:
  // Refresh Frequency, in pages; 0 = never clean for hygiene.
  void setBudgetPages(const uint8_t pages) { budget_ = static_cast<Pages>(pages) * kOnePage; }

  // The next frame that may pay is a checkpoint. Set on the loop task, read on the render task.
  void markCheckpoint() { checkpoint_.store(true, std::memory_order_relaxed); }
  bool checkpointPending() const { return checkpoint_.load(std::memory_order_relaxed); }

  bool cleanOwed(const Pages weight) const { return budget_ > 0 && add(debt_, weight) >= budget_; }

  // False when the weight cannot change a decision (a clean is owed already, or none ever is), so the caller may skip
  // weighing the frame.
  bool weightMatters() const { return budget_ > 0 && !cleanOwed(0); }

  // A FAST about to ship. A frame that may pay (no hold, no explicit FAST override) at a pending checkpoint uses the
  // checkpoint up and becomes a clean if one is owed with its weight. Any other frame adds its weight and leaves a
  // pending checkpoint for the next frame that may pay.
  Ship onFast(const Pages weight, const bool mayPay) {
    if (mayPay && checkpoint_.exchange(false, std::memory_order_relaxed) && cleanOwed(weight)) {
      debt_ = 0;
      return Ship::Clean;
    }
    debt_ = add(debt_, weight);
    return Ship::Fast;
  }

  // Any clean shipped: HALF, FULL or a full sync.
  void onClean() {
    debt_ = 0;
    checkpoint_.store(false, std::memory_order_relaxed);
  }

  Pages debt() const { return debt_; }

 private:
  static Pages add(const Pages a, const Pages b) { return a > UINT32_MAX - b ? UINT32_MAX : a + b; }

  // An unknown panel at boot owes a clean, as fastRefreshesSinceFull_ = 0xFF did.
  Pages debt_ = UINT32_MAX;
  Pages budget_ = 0;
  std::atomic<bool> checkpoint_{false};
};

}  // namespace refresh
