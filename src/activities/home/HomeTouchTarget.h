#pragma once

#include <cstdint>

#include "components/themes/TapTargets.h"

// What a point on Home falls on: a book, or an entry of the menu and the widgets numbered after it. From the targets
// the active theme published as it drew (TapTargets), so this knows nothing of where a cover or a row sits.
struct HomeTouchTarget {
  enum class Kind : uint8_t { None, Book, Menu };
  Kind kind = Kind::None;
  int index = -1;  // the book, or the menu entry, each counted from 0

  // Covers first: in the carousel theme the side covers slide behind the centre one, and the recorder orders them so
  // the visible one wins. The two sets never overlap each other. Both are checked against what Home has NOW (`books`
  // shown, `entries` in the menu), not what the render saw: the targets come from the render task, and the lists can
  // change under a touch.
  static HomeTouchTarget at(const int x, const int y, const int books, const int entries) {
    const int book = TapTargets::homeCovers().hitTest(x, y);
    // cppcheck-suppress knownConditionTrueFalse ; always a miss in a build without touch
    if (book >= 0 && book < books) return {Kind::Book, book};
    const int entry = TapTargets::homeMenu().hitTest(x, y);
    // cppcheck-suppress knownConditionTrueFalse ; always a miss in a build without touch
    if (entry >= 0 && entry < entries) return {Kind::Menu, entry};
    return {};
  }
};
