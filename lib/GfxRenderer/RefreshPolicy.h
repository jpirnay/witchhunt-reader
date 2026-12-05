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

// The fraction of the panel's pixels that leaves black on one page turn of a plain text book, in 1/65536ths. Measured
// on the X3 on 2026-12-02: 20 turns of Pride and Prejudice in Serif 14 pt at 100% line spacing, from 7.7% to 12.1% of
// the panel, median 9.91% (6496). No X4 was at hand. 0 would mean "not calibrated": any change weighs one page.
inline constexpr uint32_t kPageFractionQ16 = 6496;

// Set bits, without a call: the C3 has no popcount instruction, and __builtin_popcount is a libgcc call per word.
inline uint32_t popcount32(uint32_t x) {
  x = x - ((x >> 1) & 0x55555555u);
  x = (x & 0x33333333u) + ((x >> 2) & 0x33333333u);
  x = (x + (x >> 4)) & 0x0F0F0F0Fu;
  return (x * 0x01010101u) >> 24;
}

namespace detail {
// `aligned`: both pointers are 4-aligned, so the memcpy loads become plain word loads. Otherwise they stay byte loads:
// the C3 faults on an unaligned 32-bit load.
template <bool aligned>
inline uint32_t countLeavingBlackWords(const uint8_t* shown, const uint8_t* next, const size_t words,
                                       const uint32_t flip) {
  if (aligned) {
    shown = static_cast<const uint8_t*>(__builtin_assume_aligned(shown, 4));
    next = static_cast<const uint8_t*>(__builtin_assume_aligned(next, 4));
  }
  uint32_t count = 0;
  for (size_t w = 0; w < words; w++) {
    uint32_t s, n;
    memcpy(&s, shown + w * 4, 4);
    memcpy(&n, next + w * 4, 4);
    count += popcount32(~(s ^ flip) & (n ^ flip));
  }
  return count;
}
}  // namespace detail

// Pixels black on the glass in `shown` and white in `next`. Framebuffer bit 1 is white; with the output inverted the
// glass shows the opposite, so there black is bit 1 (flipping both frames turns that case into the other).
inline uint32_t countLeavingBlack(const uint8_t* shown, const uint8_t* next, const size_t bytes, const bool inverted) {
  const uint32_t flip = inverted ? 0xFFFFFFFFu : 0u;
  const size_t words = bytes / 4;
  const bool aligned = ((reinterpret_cast<uintptr_t>(shown) | reinterpret_cast<uintptr_t>(next)) & 3u) == 0;
  uint32_t count = aligned ? detail::countLeavingBlackWords<true>(shown, next, words, flip)
                           : detail::countLeavingBlackWords<false>(shown, next, words, flip);
  for (size_t i = words * 4; i < bytes; i++) count += popcount32(~(shown[i] ^ flip) & (next[i] ^ flip) & 0xFFu);
  return count;
}

// The renderer weighs every 4th row. Measured on the X3 (C3, 52 KB frames) on 2026-12-02 over 60 frames: every row
// 3.1 ms (median), every 4th row 0.9 ms, and never more than 0.03 pages off the exact count. Every 2nd row was slower
// than every row there: 99-byte rows leave half the rows unaligned, read byte by byte.
inline constexpr size_t kWeighRowStep = 4;

// countLeavingBlack() over every `rowStep`-th of `rows` rows `rowBytes` long, scaled back up by the step: a cheaper
// estimate for a frame, since a menu change covers many rows.
inline uint32_t countLeavingBlackRows(const uint8_t* shown, const uint8_t* next, const size_t rowBytes,
                                      const size_t rows, const bool inverted, const size_t rowStep) {
  uint32_t count = 0;
  for (size_t row = 0; row < rows; row += rowStep) {
    count += countLeavingBlack(shown + row * rowBytes, next + row * rowBytes, rowBytes, inverted);
  }
  return count * static_cast<uint32_t>(rowStep);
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

// A box on the panel in physical pixels, so it means the same in every orientation. Empty when w or h is 0.
struct PanelBox {
  uint16_t x = 0;
  uint16_t y = 0;
  uint16_t w = 0;
  uint16_t h = 0;

  bool empty() const { return w == 0 || h == 0; }
  // Nothing is inside anything; an empty box holds nothing else.
  bool contains(const PanelBox& o) const {
    if (o.empty()) return true;
    if (empty()) return false;
    return o.x >= x && o.y >= y && o.x + o.w <= x + w && o.y + o.h <= y + h;
  }
  // The smallest box holding both.
  void unite(const PanelBox& o) {
    if (o.empty()) return;
    if (empty()) {
      *this = o;
      return;
    }
    const uint32_t right = x + w > o.x + o.w ? x + w : o.x + o.w;
    const uint32_t bottom = y + h > o.y + o.h ? y + h : o.y + o.h;
    x = x < o.x ? x : o.x;
    y = y < o.y ? y : o.y;
    w = static_cast<uint16_t>(right - x);
    h = static_cast<uint16_t>(bottom - y);
  }
};

// Where the pictures are: in the frame being drawn, and on the glass since the last clean. A FAST leaves a picture's
// residue visible after one refresh (X3, 2026-12-05: Home's cover on Settings with the debt at 10.6 of 20 pages), so
// it is no matter for the debt: a checkpoint frame pays when a picture on the glass is not drawn over again
// (RefreshDebt::onFast's pictureLeaving). A `_half` there left nothing on the X3. One box each, the union of the
// pictures: a screen that draws its pictures where they were contains the box on the glass.
class PictureTrail {
 public:
  // A picture drawn into the frame, or pasted back from a cache.
  void onPicture(const PanelBox& box) { frame_.unite(box); }
  // The frame was cleared: what it held is gone from it. A frame patched over the one shown keeps its pictures.
  void onNewFrame() { frame_ = PanelBox{}; }
  // At a checkpoint: a picture on the glass that the frame about to ship does not cover with pictures of its own.
  bool leaving() const { return !frame_.contains(glass_); }
  // A frame reached the panel. A clean leaves only that frame's pictures on the glass; a FAST leaves the residue of
  // every picture since the last clean.
  void onShipped(const bool clean) {
    if (clean) {
      glass_ = frame_;
    } else {
      glass_.unite(frame_);
    }
  }

 private:
  PanelBox frame_;
  PanelBox glass_;
};

enum class Ship : uint8_t { Fast, Clean };

// How a FAST frame meets the debt.
enum class FastFrame : uint8_t {
  // A popup, the busy indicator, an explicit mode or the minute tick: it neither pays nor uses a checkpoint up.
  Held,
  // A reader's page: it uses a pending checkpoint up without paying. The reader chose FAST before it drew, and its own
  // cadence cleans the page (pagesUntilFullRefresh); a clean the debt chose behind it would be followed by the
  // cadence's
  // a page later, and a page planned as one-pass would lose its text AA. Until one reader resolver decides the page's
  // mode from the debt (spec 6.5, PR 3).
  Page,
  // Any other frame: it pays an owed clean at a pending checkpoint.
  Screen,
};

// What the renderer knows about a FAST frame, as a FastFrame.
constexpr FastFrame fastFrameKind(const bool overridden, const bool held, const bool counted, const bool readerPage) {
  if (overridden || held || !counted) return FastFrame::Held;
  return readerPage ? FastFrame::Page : FastFrame::Screen;
}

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

  // A FAST about to ship. A Screen frame at a pending checkpoint uses the checkpoint up and becomes a clean if one is
  // owed with its weight, or if a picture leaves the glass with it (PictureTrail::leaving(), whatever the budget:
  // Refresh Frequency 0 turns the debt off, and the picture rule has a setting of its own). A Page frame uses the
  // checkpoint up without paying. Every frame that does not become a clean adds its weight; a Held one leaves a pending
  // checkpoint for the next frame.
  Ship onFast(const Pages weight, const FastFrame frame, const bool pictureLeaving = false) {
    if (frame != FastFrame::Held && checkpoint_.exchange(false, std::memory_order_relaxed) &&
        frame == FastFrame::Screen && (pictureLeaving || cleanOwed(weight))) {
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
