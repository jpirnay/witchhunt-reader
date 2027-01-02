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
  layOut(current);
}

int TocOutline::entryAt(const int row) {
  if (row < 0 || row >= rows_) return -1;
  if (!folds_) return row;
  if (row < rowsFirst_ || rowsKnown_ == 0) {
    // From the start: whether an entry has a row depends on those before it.
    rowsFirst_ = 0;
    rowsKnown_ = 0;
    keep(describe(0), 0);
  }
  while (row >= rowsFirst_ + rowsKnown_) {
    Row next = shown_[rowsKnown_ - 1];
    if (!step(next)) return -1;  // the card did not give what it gave before
    keep(next, rowsFirst_ + rowsKnown_);
  }
  return shown_[row - rowsFirst_].entry;
}

int TocOutline::rowOf(const int entry) {
  if (!folds_) return std::clamp(entry, 0, std::max(rows_ - 1, 0));
  if (const Row* const row = known(entry)) return rowsFirst_ + static_cast<int>(row - shown_);
  int found = 0;
  Row row = describe(0);
  for (int at = 0; row.entry <= entry; ++at) {
    found = at;
    if (!step(row)) break;
  }
  return found;
}

TocOutline::Mark TocOutline::markOf(const int entry) {
  if (!folds_ || entry < 0 || entry >= count_) return Mark::None;
  const Row* const row = known(entry);
  if (!(row ? row->branch : describe(entry).branch)) return Mark::None;
  return isOpen(entry) ? Mark::Open : Mark::Folded;
}

bool TocOutline::open(const int entry) {
  if (markOf(entry) != Mark::Folded) return false;
  openTo(entry, true);
  layOut(entry);
  return true;
}

int TocOutline::headingToFold(const int entry) {
  if (!folds_ || entry < 0 || entry >= count_) return -1;
  if (isOpen(entry)) return entry;
  const Row* const row = known(entry);
  const int level = row ? row->level : levelOf(entry);
  for (int i = pathLength_ - 1; i >= 0; --i) {
    if (path_[i] < entry && pathLevel_[i] < level) return path_[i];
  }
  return -1;
}

int TocOutline::fold(const int entry) {
  const int heading = headingToFold(entry);
  if (heading < 0) return -1;
  while (pathLength_ > 0 && path_[pathLength_ - 1] >= heading) --pathLength_;
  layOut(heading);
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
  uint8_t part[256];  // each call finds its place in the book's index anew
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

TocOutline::Row TocOutline::describe(const int entry) {
  const int level = levelOf(entry);
  return {entry, static_cast<uint8_t>(level), entry + 1 < count_ && levelOf(entry + 1) > level};
}

bool TocOutline::step(Row& row) {
  int next = row.entry + 1;
  if (row.branch && !isOpen(row.entry)) {
    while (next < count_ && levelOf(next) > row.level) ++next;
  }
  if (next >= count_) return false;
  row = describe(next);
  return true;
}

const TocOutline::Row* TocOutline::known(const int entry) const {
  const Row* const end = shown_ + rowsKnown_;
  const Row* const at =
      std::lower_bound(shown_, end, entry, [](const Row& row, const int wanted) { return row.entry < wanted; });
  return at != end && at->entry == entry ? at : nullptr;
}

bool TocOutline::isOpen(const int entry) const {
  return std::find(path_, path_ + pathLength_, entry) != path_ + pathLength_;
}

void TocOutline::openTo(const int entry, const bool itself) {
  // Innermost first, into the end of the path, then to its front. Each heading is at a level less than the one
  // below it, so that kMaxDepth of them is all there can be.
  int at = kMaxDepth;
  int level = levelOf(entry);
  const auto add = [this, &at](const int heading, const int headingLevel) {
    path_[--at] = heading;
    pathLevel_[at] = static_cast<uint8_t>(headingLevel);
  };
  if (itself) add(entry, level);
  for (int i = entry - 1; i >= 0 && level > topLevel_; --i) {
    const int above = levelOf(i);
    if (above >= level) continue;
    add(i, above);
    level = above;
  }
  pathLength_ = kMaxDepth - at;
  std::copy(path_ + at, path_ + kMaxDepth, path_);
  std::copy(pathLevel_ + at, pathLevel_ + kMaxDepth, pathLevel_);
}

void TocOutline::layOut(const int entry) {
  rowsFirst_ = 0;
  rowsKnown_ = 0;
  rows_ = 0;
  int around = 0;
  bool room = true;
  Row row = describe(0);
  do {
    if (row.entry <= entry) around = rows_;
    room = room && keep(row, around);
    ++rows_;
  } while (step(row));
}

bool TocOutline::keep(const Row& row, const int around) {
  if (rowsKnown_ == kRowWindow) {
    const int gone = around - kRowWindow / 2 - rowsFirst_;
    if (gone <= 0) return false;
    std::copy(shown_ + gone, shown_ + kRowWindow, shown_);
    rowsFirst_ += gone;
    rowsKnown_ -= gone;
  }
  shown_[rowsKnown_++] = row;
  return true;
}
