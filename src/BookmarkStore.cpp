#include "BookmarkStore.h"

#include <Logging.h>

#include <algorithm>
#include <utility>

using bookmark_file::ReadResult;

// ---- What is known without the card

void BookmarkStore::Window::start(const uint32_t around) {
  this->around = around;
  count = 0;
  low = 0;
  high = UINT32_MAX;
  isKnown = true;
}

void BookmarkStore::Window::forget() { isKnown = false; }

void BookmarkStore::Window::add(const uint32_t key) {
  if (!covers(key)) return;
  auto* const first = keys.data();
  auto* at = std::lower_bound(first, first + count, key);
  if (at != first + count && *at == key) return;
  if (count == keys.size()) {
    // Full: it covers less of the book from here on. A quarter stays for the pages before, for most readers go on.
    const auto before = static_cast<size_t>(std::lower_bound(first, first + count, around) - first);
    if (before > keys.size() / 4) {
      low = keys[0] + 1;
      std::move(first + 1, first + count, first);
    } else {
      high = keys[count - 1] - 1;
    }
    --count;
    if (!covers(key)) return;
    at = std::lower_bound(first, first + count, key);
  }
  std::move_backward(at, first + count, first + count + 1);
  *at = key;
  ++count;
}

void BookmarkStore::Window::remove(const uint32_t key) {
  auto* const end = keys.data() + count;
  auto* const at = std::lower_bound(keys.data(), end, key);
  if (at == end || *at != key) return;
  std::move(at + 1, end, at);
  --count;
}

bool BookmarkStore::Window::has(const uint32_t key) const {
  return std::binary_search(keys.data(), keys.data() + count, key);
}

void BookmarkStore::Marks::add(const size_t star, const uint32_t position) {
  if (star % every != 0) return;
  if (count == at.size()) {
    // Full: every second one goes, and from here on one is made half as often.
    count /= 2;
    for (size_t i = 0; i < count; ++i) at[i] = at[2 * i];
    every *= 2;
    if (star % every != 0) return;
  }
  at[count++] = position;
}

// ---- Reading

void BookmarkStore::clear() {
  readable = true;
  isDamaged = false;
  inFile = 0;
  picturesAt = 0;
  marks.clear();
  window.start(0);
  owedFrom = 0;
  discardChange();
  refused = false;
  failureUntold = false;
}

void BookmarkStore::discardChange() {
  added.reset();
  removed.reset();
}

void BookmarkStore::load(const std::string& cachePath) {
  clear();
  path = bookmark_file::starsPath(cachePath);
  bookmark_file::StarReader file;
  ReadResult result = file.open(path);
  Star star;
  std::optional<size_t> firstOwed;
  while (result == ReadResult::Ok && inFile < file.count()) {
    const uint32_t position = file.position();
    result = file.next(star.bookmark, star.anchor);
    if (result != ReadResult::Ok) break;
    marks.add(inFile, position);
    if (const auto page = pageOf(star.bookmark, star.anchor)) {
      window.add(*page);
    } else if (!firstOwed && star.anchor.xpath.empty()) {
      // Moved by TxtStateMigration and not named yet. Its offset stands for this section format only.
      firstOwed = inFile;
    }
    ++inFile;
  }
  switch (result) {
    case ReadResult::Ok:
      picturesAt = file.end();
      isDamaged = file.saysMore();
      break;
    case ReadResult::Damaged:
      isDamaged = true;
      break;
    case ReadResult::NoMemory:
    case ReadResult::Unreadable:
    case ReadResult::Newer:
      clear();
      readable = false;
      return;
  }
  if (isDamaged) damageUntold = true;
  owedFrom = firstOwed.value_or(inFile);
  LOG_DBG("BKM", "%u bookmarks", static_cast<unsigned>(inFile));
}

size_t BookmarkStore::count() const { return inFile - (removed ? removed->stars : 0) + (added ? 1 : 0); }

BookmarkStore::Walk BookmarkStore::walk(const bool withPictures,
                                        const FunctionRef<bool(size_t, Bookmark&, StarAnchor&)> visit) const {
  if (!readable) return Walk::Failed;
  size_t index = 0;
  if (inFile > 0) {
    bookmark_file::StarReader file;
    if (file.open(path, withPictures ? picturesAt : 0) != ReadResult::Ok || file.count() < inFile) return Walk::Failed;
    Star star;
    for (size_t i = 0; i < inFile; ++i) {
      if (file.next(star.bookmark, star.anchor) != ReadResult::Ok) return Walk::Failed;
      if (isRemoved(star.bookmark, star.anchor)) continue;
      if (!visit(index++, star.bookmark, star.anchor)) return Walk::Stopped;
    }
  }
  if (added) {
    Star star = *added;
    if (!visit(index, star.bookmark, star.anchor)) return Walk::Stopped;
  }
  return Walk::All;
}

bool BookmarkStore::forEach(const OnStar onStar) const {
  return walk(true, [&onStar](const size_t index, const Bookmark& bookmark, const StarAnchor& anchor) {
           return onStar(index, bookmark, anchor);
         }) != Walk::Failed;
}

std::optional<BookmarkStore::Star> BookmarkStore::find(const uint16_t spineIndex, const uint16_t pageNumber) const {
  std::optional<Star> found;
  forEach([&](const size_t index, const Bookmark& bookmark, const StarAnchor& anchor) {
    if (bookmark.spineIndex != spineIndex || bookmark.pageNumber != pageNumber) return true;
    found = Star{index, bookmark, anchor};
    return false;
  });
  return found;
}

bool BookmarkStore::has(const uint16_t spineIndex, const uint16_t pageNumber) const {
  const uint32_t key = keyOf(spineIndex, pageNumber);
  if (!window.covers(key)) {
    window.start(key);
    if (walk(false, [this](size_t, const Bookmark& bookmark, const StarAnchor& anchor) {
          if (const auto page = pageOf(bookmark, anchor)) window.add(*page);
          return true;
        }) != Walk::All) {
      window.forget();
      return false;
    }
  }
  return window.has(key);
}

const Bookmark* BookmarkStore::Rows::at(const size_t index) {
  if (read == index) return &bookmark;
  read.reset();
  if (index >= store.count()) return nullptr;
  if (store.added && index + 1 == store.count()) {
    bookmark = store.added->bookmark;
    read = index;
    return &bookmark;
  }
  if (!file || index < next) {
    file.emplace();
    next = 0;
    if (file->open(store.path) != ReadResult::Ok || file->count() < store.inFile) {
      file.reset();
      return nullptr;
    }
  }
  // With stars taken off that are still in the file, a mark does not say which row it is at.
  if (!store.removed) {
    const size_t mark = index / store.marks.every;
    if (mark * store.marks.every > next && mark < store.marks.count) {
      next = mark * store.marks.every;
      if (!file->goTo(next, store.marks.at[mark])) next = SIZE_MAX;
    }
  }
  while (next <= index) {
    if (file->next(bookmark, anchor) != ReadResult::Ok) {
      next = SIZE_MAX;  // from the start again for the next one asked for
      break;
    }
    if (!store.isRemoved(bookmark, anchor)) ++next;
  }
  if (next != index + 1) return nullptr;
  read = index;
  return &bookmark;
}

// ---- Changes

bool BookmarkStore::toggle(const uint16_t spineIndex, const uint16_t pageNumber, StarAnchor anchor) {
  if (!readable) {
    failureUntold = true;
    return false;
  }
  const uint32_t key = keyOf(spineIndex, pageNumber);
  if (added && pageOf(added->bookmark, added->anchor) == key) {
    added.reset();
    window.remove(key);
    return false;
  }
  if (removed && removed->key == key) {
    // The ones it had, with their names.
    removed.reset();
    window.add(key);
    return true;
  }
  const bool isStarred = has(spineIndex, pageNumber);
  // What cannot be told of the page, or not be saved after this, is not begun.
  if (!window.covers(key) || !save()) {
    failureUntold = true;
    return isStarred;
  }
  if (!isStarred) {
    if (count() >= bookmark_file::kMostStars) {
      LOG_ERR("BKM", "No room for bookmark %u", static_cast<unsigned>(count() + 1));
      failureUntold = true;
      return false;
    }
    added = Star{inFile, {spineIndex, pageNumber, {}}, std::move(anchor)};
    window.add(key);
  } else {
    size_t stars = 0;
    size_t owed = owedFrom;
    if (!forEach([&](const size_t index, const Bookmark& bookmark, const StarAnchor& itsAnchor) {
          if (pageOf(bookmark, itsAnchor) != key) return true;
          ++stars;
          if (index < owedFrom) --owed;
          return true;
        })) {
      failureUntold = true;
      return true;
    }
    removed = Removed{key, stars};
    owedFrom = owed;
    window.remove(key);
  }
  refused = false;
  return !isStarred;
}

bool BookmarkStore::save() {
  if (!isDirty()) return true;
  return change([](size_t, const Bookmark&, const StarAnchor&) { return Edit::None; }) != Written::No;
}

BookmarkStore::Written BookmarkStore::change(const OnEdit edit) {
  if (!readable) return Written::No;
  const bool hadChange = hasChange();
  const size_t before = count();
  bool isChanged = isDirty();
  size_t owed = owedFrom;
  Marks newMarks;
  size_t stars = 0;
  uint32_t end = 0;
  bool isWhole = false;
  window.startAgain();
  const bool written = bookmark_file::writeNewFile("BKM", path, [&](bookmark_file::CardOut& to) {
    bookmark_file::StarWriter file(to, path, before);
    isWhole = walk(true, [&](const size_t index, Bookmark& bookmark, StarAnchor& anchor) {
                switch (edit(index, bookmark, anchor)) {
                  case Edit::None:
                    break;
                  case Edit::Changed:
                    isChanged = true;
                    break;
                  case Edit::Dropped:
                    isChanged = true;
                    if (index < owedFrom) --owed;
                    return true;
                }
                newMarks.add(file.count(), file.position());
                if (const auto page = pageOf(bookmark, anchor)) window.add(*page);
                return file.add(bookmark, anchor);
              }) == Walk::All;
    if (!isWhole || !isChanged || !file.finish()) return false;
    stars = file.count();
    end = file.end();
    return true;
  });
  if (isWhole && !isChanged) return Written::NothingToWrite;
  bool isPut = written && (!isDamaged || bookmark_file::keepDamaged(path));
  if (isPut) {
    if (onWriting) onWriting();
    isPut = bookmark_file::putNewFile(path);
  } else if (written) {
    bookmark_file::dropNewFile(path);
  }
  if (!isPut) {
    LOG_ERR("BKM", "Failed to save the bookmarks");
    window.forget();
    refused = true;
    failureUntold = failureUntold || hadChange;
    return Written::No;
  }
  discardChange();
  isDamaged = false;
  inFile = stars;
  picturesAt = end;
  marks = newMarks;
  owedFrom = std::min(owed, stars);
  refused = false;
  failureUntold = false;
  LOG_DBG("BKM", "Saved %u bookmarks", static_cast<unsigned>(stars));
  return Written::Yes;
}

bool BookmarkStore::rename(const size_t index, const std::string& name) {
  return change([&](const size_t i, Bookmark& bookmark, const StarAnchor&) {
           if (i != index) return Edit::None;
           bookmark.name = name.substr(0, MAX_NAME_LENGTH);
           return Edit::Changed;
         }) != Written::No;
}

bool BookmarkStore::removeAt(const size_t index) {
  return change([index](const size_t i, const Bookmark&, const StarAnchor&) {
           return i == index ? Edit::Dropped : Edit::None;
         }) != Written::No;
}
