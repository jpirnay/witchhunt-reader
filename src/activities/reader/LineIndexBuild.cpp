#include "LineIndexBuild.h"

#include <Arduino.h>

// The loop is the one TxtReaderActivity::buildPageIndex ran, so the TXT cache keeps its format; only an empty file
// differs (no page 0).
LineIndexBuild::Status LineIndexBuild::step(LinePager& pager, const uint32_t budgetMs) {
  if (complete_) return Status::Complete;
  ++steps_;
  const unsigned long start = millis();
  if (!started_) {
    started_ = true;
    if (fileSize_ == 0) {
      complete_ = true;
      return Status::Complete;
    }
    pager.addIndexPage(0, state_);
  }
  for (;;) {
    size_t next = cursor_;
    LinePageState end = state_;
    if (!pager.layoutIndexPage(cursor_, state_, next, end) || next <= cursor_) {
      complete_ = true;
      break;
    }
    ++laidOut_;
    cursor_ = next;
    state_ = end;
    if (cursor_ >= fileSize_) {
      complete_ = true;
      break;
    }
    pager.addIndexPage(cursor_, state_);
    if (millis() - start >= budgetMs) break;
  }
  return complete_ ? Status::Complete : Status::Building;
}
