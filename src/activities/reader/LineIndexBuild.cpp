#include "LineIndexBuild.h"

#include <Arduino.h>

#include <climits>

// The loop the old TXT reader's buildPageIndex ran whole on the render task, so the TXT cache keeps its format; only an
// empty file differs (no page 0), and a failed page, which the old loop took for the end of the file.
LineIndexBuild::Status LineIndexBuild::step(LinePager& pager, const uint32_t budgetMs) {
  if (status_ != Status::Building) return status_;
  ++steps_;
  const unsigned long start = millis();
  if (!started_) {
    started_ = true;
    if (fileSize_ == 0) {
      status_ = Status::Complete;
      return status_;
    }
    pager.addIndexPage(0, state_);
  }
  for (;;) {
    size_t next = cursor_;
    LinePageState end = state_;
    switch (pager.layoutIndexPage(cursor_, state_, next, end)) {
      case LinePager::Layout::Page:
        break;
      case LinePager::Layout::End:
        status_ = Status::Complete;
        return status_;
      case LinePager::Layout::Failed:
        status_ = Status::Failed;
        return status_;
    }
    if (next <= cursor_) {
      status_ = Status::Failed;
      return status_;
    }
    ++laidOut_;
    cursor_ = next;
    state_ = end;
    if (cursor_ >= fileSize_) {
      status_ = Status::Complete;
      return status_;
    }
    pager.addIndexPage(cursor_, state_);
    if (millis() - start >= budgetMs) return status_;
  }
}

int LineIndexBuild::estimateTotal(const uint32_t pagesLaidOut, const uint32_t pagesKnown, const uint32_t cursor,
                                  const uint32_t fileSize, const bool complete) {
  const int known = static_cast<int>(pagesKnown);
  if (complete || pagesLaidOut == 0 || cursor == 0) return known;
  const uint64_t scaled = static_cast<uint64_t>(pagesLaidOut) * fileSize / cursor;
  if (scaled > static_cast<uint64_t>(INT_MAX)) return INT_MAX;
  return static_cast<int>(scaled) > known ? static_cast<int>(scaled) : known;
}
