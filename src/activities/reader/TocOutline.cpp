#include "TocOutline.h"

#include <algorithm>
#include <iterator>

void TocOutline::load(const int count, const int current, const int fits, const ReadLevels read,
                      const void* const ctx) {
  *this = TocOutline{};
  read_ = read;
  ctx_ = ctx;
  count_ = std::max(count, 0);
  rows_ = count_;
  if (count_ <= fits || !read_) return;

  bool nested = false;
  int least = kMaxDepth;
  int before = kMaxDepth;
  for (int first = 0; first < count_; first += windowCount_) {
    if (!readWindow(first)) return;
    for (int entry = first; entry < first + windowCount_; ++entry) {
      const int level = levelOf(entry);
      nested |= level > before;
      least = std::min(least, level);
      before = level;
    }
  }
  if (!nested) return;
  folds_ = true;
  topLevel_ = static_cast<uint8_t>(least);
  if (current >= 0 && current < count_) openTo(current, false);
  countRows();
}

int TocOutline::entryAt(const int row) {
  if (row < 0 || row >= rows_) return -1;
  if (!folds_) return row;
  if (row < rowsFirst_ || rowsKnown_ == 0) {
    // From the start: whether an entry has a row depends on those before it.
    rowsFirst_ = 0;
    rowsKnown_ = 1;
    shown_[0] = 0;
  }
  while (row >= rowsFirst_ + rowsKnown_) {
    const int next = nextShown(shown_[rowsKnown_ - 1]);
    if (next < 0) return -1;  // the card did not give what it gave before
    if (rowsKnown_ == kRowWindow) {
      // Half of it stays, for a render that goes back to the top of its page.
      constexpr int kKept = kRowWindow / 2;
      std::copy(shown_ + kRowWindow - kKept, shown_ + kRowWindow, shown_);
      rowsFirst_ += kRowWindow - kKept;
      rowsKnown_ = kKept;
    }
    shown_[rowsKnown_++] = next;
  }
  return shown_[row - rowsFirst_];
}

int TocOutline::rowOf(const int entry) {
  if (!folds_) return std::clamp(entry, 0, std::max(rows_ - 1, 0));
  int row = 0;
  for (int next = nextShown(0); next >= 0 && next <= entry; next = nextShown(next)) ++row;
  return row;
}

TocOutline::Mark TocOutline::markOf(const int entry) {
  if (!folds_ || !hasBranch(entry)) return Mark::None;
  return isOpen(entry) ? Mark::Open : Mark::Folded;
}

bool TocOutline::open(const int entry) {
  if (markOf(entry) != Mark::Folded) return false;
  openTo(entry, true);
  countRows();
  return true;
}

int TocOutline::headingToFold(const int entry) {
  if (!folds_ || entry < 0 || entry >= count_) return -1;
  if (isOpen(entry)) return entry;
  const int level = levelOf(entry);
  for (int i = pathLength_ - 1; i >= 0; --i) {
    if (path_[i] < entry && levelOf(path_[i]) < level) return path_[i];
  }
  return -1;
}

int TocOutline::fold(const int entry) {
  const int heading = headingToFold(entry);
  if (heading < 0) return -1;
  while (pathLength_ > 0 && path_[pathLength_ - 1] >= heading) --pathLength_;
  countRows();
  return heading;
}

int TocOutline::levelOf(const int entry) {
  if (entry < windowFirst_ || entry >= windowFirst_ + windowCount_) {
    // Backwards the window ends with the entry asked for, as the walk goes on that way.
    readWindow(entry < windowFirst_ ? std::max(entry - kWindowEntries + 1, 0) : entry);
  }
  const int at = entry - windowFirst_;
  return (levels_[at / 2] >> (at % 2 * 4)) & 0x0F;
}

bool TocOutline::readWindow(const int first) {
  windowFirst_ = first;
  windowCount_ = 0;
  const int wanted = std::min(kWindowEntries, count_ - first);
  uint8_t part[64];
  while (windowCount_ < wanted) {
    const int count = std::min(static_cast<int>(sizeof(part)), wanted - windowCount_);
    if (!read_(ctx_, first + windowCount_, count, part)) {
      // Not asked for again at each entry: a walk over them would read the failing card as many times.
      std::fill(std::begin(levels_), std::end(levels_), static_cast<uint8_t>(topLevel_ | (topLevel_ << 4)));
      windowCount_ = wanted;
      return false;
    }
    for (int i = 0; i < count; ++i, ++windowCount_) {
      const uint8_t level = std::min<uint8_t>(part[i], kMaxDepth - 1);
      uint8_t& pair = levels_[windowCount_ / 2];
      pair = windowCount_ % 2 ? static_cast<uint8_t>((pair & 0x0F) | (level << 4)) : level;
    }
  }
  return true;
}

int TocOutline::nextShown(const int entry) {
  int next = entry + 1;
  if (next < count_ && !isOpen(entry)) {
    const int level = levelOf(entry);
    while (next < count_ && levelOf(next) > level) ++next;
  }
  return next < count_ ? next : -1;
}

bool TocOutline::isOpen(const int entry) const {
  return std::find(path_, path_ + pathLength_, entry) != path_ + pathLength_;
}

bool TocOutline::hasBranch(const int entry) {
  return entry >= 0 && entry + 1 < count_ && levelOf(entry + 1) > levelOf(entry);
}

void TocOutline::openTo(const int entry, const bool itself) {
  // Innermost first, into the end of the path, then to its front. Each heading is at a level less than the one
  // below it, so that kMaxDepth of them is all there can be.
  int at = kMaxDepth;
  if (itself) path_[--at] = entry;
  int level = levelOf(entry);
  for (int i = entry - 1; i >= 0 && level > topLevel_; --i) {
    const int above = levelOf(i);
    if (above >= level) continue;
    path_[--at] = i;
    level = above;
  }
  pathLength_ = kMaxDepth - at;
  std::copy(path_ + at, path_ + kMaxDepth, path_);
}

void TocOutline::countRows() {
  rowsFirst_ = 0;
  rowsKnown_ = 0;
  rows_ = 0;
  for (int entry = 0; entry >= 0; entry = nextShown(entry)) ++rows_;
}
