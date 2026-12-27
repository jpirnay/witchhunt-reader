#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <utility>

#include "TouchUi.h"
#include "components/SeqPublish.h"

// Rectangles a screen painted that a finger can mean something by, published by the draw for
// the input side to match against.
//
// The third recorder in this family, and it exists because the other two do not fit everything:
//
//   ButtonHintStrip  four equal boxes in a fixed strip, resolved to a raw button.
//   ListTouchBand    a vertical run of contiguous rows, resolved to an item index. Rows may
//                    differ in height but they always span the band's full width.
//   TapTargets       arbitrary rects, each carrying a value. For the elements that are neither
//                    a list nor a hint strip: the home cover tile(s), and the home menu -- which
//                    is a vertical row list in two themes and a HORIZONTAL icon strip in the
//                    carousel theme, so no y-band model can describe all three.
//
// Unlike the other two this is a type with named instances rather than one global, because the
// home screen has two of these live at the same time (its covers and its menu) and they must not
// overwrite each other.
//
// Coordinates are LIVE-orientation logical pixels, as for ListTouchBand: the home draws happen
// in whatever orientation the renderer is in, not in a forced Portrait like the hint strip.
namespace TapTargets {

// Ten is the home menu at its longest (browse, recents, bookmarks, OPDS, transfer, weather,
// settings, plus continue-reading) with room to spare; the cover recorders use three. One
// capacity for both keeps this a plain class instead of a capacity template, which in this
// firmware mints a fresh copy of the code in flash per instantiation.
inline constexpr int kMaxTargets = 10;

struct Target {
  int16_t x = 0;
  int16_t y = 0;
  int16_t w = 0;
  int16_t h = 0;
  // What the hit means to the screen: a menu entry index, a book index. Interpretation is the
  // recorder's and the consumer's shared business; this does not care.
  int16_t value = 0;
};

struct Set {
  Target items[kMaxTargets]{};
  int16_t count = 0;
};

// Pure geometry, split out so the arithmetic is testable without the shared state. Returns the
// VALUE of the first rect containing the point, or -1 for a miss. First rather than best: the
// recorders paint non-overlapping rects, and where the carousel's side covers do overlap the
// centre one, the one recorded first is the one drawn on top.
inline int hitTestIn(const Set& s, const int px, const int py) {
  for (int i = 0; i < s.count && i < kMaxTargets; ++i) {
    const Target& t = s.items[i];
    if (t.w <= 0 || t.h <= 0) continue;
    if (px >= t.x && px < t.x + t.w && py >= t.y && py < t.y + t.h) return t.value;
  }
  return -1;
}

// How deep a point lies in a target: by the edge nearest to it first, then by the other direction. The greater pair is
// the deeper one; {0, 0}: outside.
inline std::pair<int, int> depthIn(const Target& t, const int px, const int py) {
  const int across = std::min(px - t.x + 1, t.x + t.w - px);
  const int down = std::min(py - t.y + 1, t.y + t.h - py);
  if (across <= 0 || down <= 0) return {0, 0};
  return std::minmax({across, down});
}

#if !CP_TOUCH_UI

// No digitiser: nothing ever hit-tests a target, so the recorder keeps no storage
// and the builder collects nothing. Same bargain as ListTouchBand -- the four named
// instances below still exist and every theme call site is untouched, but each one
// is an empty object instead of 108 bytes of .bss.
class Recorder {
 public:
  class Builder {
   public:
    void add(int, int, int, int, int) {}
  };
  void record(const Set&) {}
  void record(const Builder&) {}
  void invalidate() {}
  bool snapshot(Set&) const { return false; }
  bool hasTargets() const { return false; }
  int hitTest(int, int) const { return -1; }
};

class LinkRecorder {
 public:
  void invalidate() {}
};

#else

// One published set. Seqlock for the same reason ButtonHintStrip has one: the draw runs on the
// render task and the hit test on the loop task, and a half-written Set would be matched against
// a mix of two screens' geometry. A torn read answers "nothing here", and the tap falls through
// to whoever else wants it -- the safe way to be wrong.
class Recorder {
 public:
  // Built up during a draw, then published in one call.
  class Builder {
   public:
    void add(const int x, const int y, const int w, const int h, const int value) {
      if (set_.count >= kMaxTargets) return;
      Target& t = set_.items[set_.count];
      t.x = static_cast<int16_t>(x);
      t.y = static_cast<int16_t>(y);
      t.w = static_cast<int16_t>(w);
      t.h = static_cast<int16_t>(h);
      t.value = static_cast<int16_t>(value);
      set_.count = static_cast<int16_t>(set_.count + 1);
    }
    const Set& set() const { return set_; }

   private:
    friend class Recorder;
    Set set_{};
  };

  void record(const Set& in) {
    seq_.fetch_add(1, std::memory_order_acq_rel);  // odd: write in progress
    storage_ = in;
    seq_.fetch_add(1, std::memory_order_release);  // even: stable
  }
  void record(const Builder& b) { record(b.set()); }

  // Forget the targets. Called on every activity transition, for the reason the other two
  // recorders document: a screen that paints none would otherwise inherit the previous
  // screen's rects and turn a tap into a phantom action.
  void invalidate() { record(Set{}); }

  bool snapshot(Set& out) const {
    const uint32_t before = seq_.load(std::memory_order_acquire);
    if (before == 0 || (before & 1u) != 0) return false;
    out = storage_;
    return seq_.load(std::memory_order_acquire) == before;
  }

  // True when something tappable is recorded, so a screen with none can leave the tap alone.
  bool hasTargets() const {
    Set s;
    return snapshot(s) && s.count > 0;
  }

  int hitTest(const int px, const int py) const {
    Set s;
    if (!snapshot(s)) return -1;
    return hitTestIn(s, px, py);
  }

 private:
  Set storage_{};
  mutable std::atomic<uint32_t> seq_{0};
};

// The links of the reader's page, which need two things the screens above do not. Room for every link a page can list:
// a contents page links each of its lines, and past kMaxTargets a tap on one turned the page. And an answer where
// targets overlap: each is grown for a finger, so on lines set close the lower edge of one link lies over the upper
// edge of the next. A point goes to the target it lies deepest in, not to the one recorded first.
//
// Held, and not looked for when a tap comes: the page is only on the card by then, and every tap on a page with links
// asks here first, also the one that turns it. That tap would wait for the render task and read the page again.
//
// Filled in place, begin() to publish(): the 640 bytes are too many for a copy on the render task's stack. A tap in
// between finds no link, and should not: the list its answer counts in is already the next page's.
class LinkRecorder {
 public:
  static constexpr int kMaxLinks = 64;

  void begin() {
    seq_.beginWrite();
    count_ = 0;
  }
  void add(const int x, const int y, const int w, const int h, const int value) {
    if (count_ >= kMaxLinks) return;
    items_[count_] = {static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(w),
                      static_cast<int16_t>(h), static_cast<int16_t>(value)};
    ++count_;
  }
  void publish() { seq_.endWrite(); }

  void invalidate() {
    begin();
    publish();
  }

  // False too while a page's links are being recorded.
  bool hasTargets() const {
    uint32_t before = 0;
    if (!seq_.beginRead(before)) return false;
    const bool any = count_ > 0;
    return seq_.endRead(before) && any;
  }

  // The value of the target at the point, -1 for none. Read where it lies, and dropped if a write came between.
  int hitTest(const int px, const int py) const {
    uint32_t before = 0;
    if (!seq_.beginRead(before)) return -1;
    int value = -1;
    std::pair<int, int> deepest{0, 0};
    const int count = std::min<int>(count_, kMaxLinks);
    for (int i = 0; i < count; ++i) {
      const std::pair<int, int> depth = depthIn(items_[i], px, py);
      if (depth <= deepest) continue;
      deepest = depth;
      value = items_[i].value;
    }
    return seq_.endRead(before) ? value : -1;
  }

 private:
  Target items_[kMaxLinks]{};
  int16_t count_ = 0;
  SeqPublish seq_;
};

#endif  // CP_TOUCH_UI

// The home screen's two live sets. Function-local statics rather than namespace-scope objects so
// there is no static-init order to reason about between the themes that write them and the
// activity that reads them.
//
// The cover values are BOOK indices and the menu values are MENU-ENTRY indices, both zero-based.
// HomeActivity's own selector runs covers-then-menu across one range, so it is the one that adds
// the offset -- a theme drawing the menu has no idea how many covers sit above it.
inline Recorder& homeCovers() {
  static Recorder r;
  return r;
}
inline Recorder& homeMenu() {
  static Recorder r;
  return r;
}

// The internal links on the reader's current page -- footnote markers and cross-references
// alike, which the parser collects into one list (every internal <a href> becomes a
// FootnoteEntry). Values are indices into EpubReaderActivity::currentPageFootnotes.
inline LinkRecorder& readerLinks() {
  static LinkRecorder r;
  return r;
}

// Buttons a screen draws for touch alone, where it would otherwise be left with nothing but the
// hint strip: the Exit button of the connection screens (components/TouchExitButton.h), the
// 30-day chart of Reading Stats, which opens its day list, and the keyboard's label that shows or
// hides a password. Values are the screen's own action ids.
//
// Like readerLinks, cleared on activity transitions but NOT at the start of each render pass:
// File Transfer paints its screen once and then releases the frame buffer, so its later passes
// draw nothing, and the button has to outlive them. A screen that stops offering the button
// calls TouchExitButton::forget().
inline Recorder& screenActions() {
  static Recorder r;
  return r;
}

}  // namespace TapTargets
