#pragma once

#include <FreeInkUI.h>

// Which rows of a list are on the screen: ListNav::syncToProps(), corrected by what the last frame measured. Render
// task, or under the RenderLock.
namespace ListViewport {

inline void sync(freeink::ui::ListNav& nav, const freeink::ui::Rect& body, const int count,
                 freeink::ui::ListProps& props) {
  const int top = nav.top;
  const int drawn = nav.trusts(count) ? nav.drawnRows : 0;
  nav.syncToProps(body, props.rowHeight, props.rowGap, count, props);
  const int selected = props.selectedIndex;
  // Off the last frame, or scrolled since: a swipe's new viewport must stand.
  if (selected < top || selected >= top + drawn || (!nav.followPending && nav.top != top)) return;

  // A selection the last frame already drew needs no scroll, but the follow above does not
  // know that: it clamps the viewport to count minus the fixed-height ESTIMATE of rows per
  // page, and when labels wrap to two lines fewer rows really fit. On the last page that clamp
  // pulled a still-visible selection one row up, and the next press down drew the selection
  // off-page and paid a follow-correction rebuild -- a one-row jump and an extra build on
  // every press near the bottom. Keep the viewport the measurement says is valid.
  nav.top = top;
  props.topIndex = static_cast<uint16_t>(top);
  // And the selection stays on the screen, whatever drew the list again: a changed setting whose
  // value moves below its label makes its row a line taller, and pushed itself off the foot.
  nav.followPending = true;
}

// A page turned back on `nav`: the row above the page it left, which the new page has to reach. Or any other row below
// the selection that has to be on the screen with it.
struct PageBack {
  const freeink::ui::ListNav* nav = nullptr;
  int lastRow = -1;
};

// Whether the list just drawn has to be drawn again, further down: its selection is not on the page, or a page turned
// back does not reach the one it came from. `selectable(row)`: not a heading.
template <typename Selectable>
bool moved(freeink::ui::ListNav& nav, PageBack& back, const Selectable& selectable) {
  if (nav.consumeRebuildNeeded()) return true;
  const int missing = back.nav == &nav ? back.lastRow - (nav.top + nav.drawnRows - 1) : 0;
  if (missing <= 0) {
    back = {};
    return false;
  }
  nav.top += missing;
  // The selection keeps its row, or is the first of the page that has left it behind.
  int selected = nav.selected.load();
  if (selected < nav.top) {
    int row = nav.top;
    while (row < back.lastRow && !selectable(row)) ++row;
    nav.selected.compare_exchange_strong(selected, row);
  }
  return true;
}

}  // namespace ListViewport
