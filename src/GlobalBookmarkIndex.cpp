#include "GlobalBookmarkIndex.h"

#include <FailedSaves.h>
#include <FileReplace.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>

#include "BookmarkFile.h"

GlobalBookmarkIndex GlobalBookmarkIndex::instance;

namespace {
using bookmark_file::CardIn;
using bookmark_file::CardOut;
using bookmark_file::copyBytes;
using bookmark_file::kMostOfVersion4;
using bookmark_file::ReadResult;
using Book = GlobalBookmarkIndex::Book;

constexpr char FILE_PATH[] = "/.crosspoint/global_bookmarks.bin";
// Its layout is as older firmware reads it, which holds up to 1,000 books and takes a file of more for a damaged one. A
// book of more than 1,000 bookmarks it takes for damage too: it has the books before it, and its next save writes no
// others. So such books are behind all the rest.
constexpr uint8_t FILE_VERSION = 1;
constexpr uint32_t HEADER_BYTES = sizeof(uint8_t) + sizeof(uint16_t);
// noteChange(): a version, then the start of an entry, with no bookmarks.
constexpr char NOTE_PATH[] = "/.crosspoint/bookmarks-due.bin";
constexpr uint8_t NOTE_VERSION = 1;
constexpr size_t MAX_FIELD_BYTES = UINT16_MAX;
// Three empty strings, isTxt and the bookmark count.
constexpr size_t MIN_ENTRY_BYTES = 3 * sizeof(uint16_t) + 1 + sizeof(uint16_t);

// Some of the file's bytes, `end` not included.
struct Span {
  uint32_t start = 0;
  uint32_t end = 0;
};

// Where the parts of an entry are.
struct EntryPlace {
  Span span;
  uint32_t afterTexts = 0;  // isTxt, the bookmark count, the bookmarks
  uint16_t bookmarks = 0;
};

template <typename In>
ReadResult readBookHead(In& f, Book& book, EntryPlace& place) {
  place.span.start = static_cast<uint32_t>(f.position());
  for (std::string* field : {&book.sourcePath, &book.cacheDir, &book.title}) {
    const ReadResult result = bookmark_file::readString(f, *field, MAX_FIELD_BYTES);
    if (result != ReadResult::Ok) return result;
  }
  place.afterTexts = static_cast<uint32_t>(f.position());
  uint8_t isTxtByte = 0;
  if (!bookmark_file::readPod(f, isTxtByte) || !bookmark_file::readPod(f, place.bookmarks)) {
    return bookmark_file::shortRead(f);
  }
  book.isTxt = isTxtByte != 0;
  return ReadResult::Ok;
}

// The same without the texts.
ReadResult skipBookHead(FsFile& f, uint32_t& bookmarks) {
  for (int text = 0; text < 3; ++text) {
    uint16_t length = 0;
    if (!bookmark_file::readPod(f, length)) return bookmark_file::shortRead(f);
    if (length > static_cast<size_t>(f.available())) return ReadResult::Damaged;
    if (!f.seekSet(f.position() + length)) return ReadResult::Unreadable;
  }
  uint8_t isTxtByte = 0;
  uint16_t count = 0;
  if (!bookmark_file::readPod(f, isTxtByte) || !bookmark_file::readPod(f, count)) return bookmark_file::shortRead(f);
  bookmarks = count;
  return ReadResult::Ok;
}

template <typename In>
ReadResult skipBookmarks(In& f, const size_t count) {
  for (size_t i = 0; i < count; ++i) {
    uint16_t head[3];  // spine, page, the length of the name
    static_assert(sizeof(head) == bookmark_file::kMinRecordBytes);
    if (!bookmark_file::readPod(f, head)) return bookmark_file::shortRead(f);
    const size_t name = head[2];
    if (name == 0) continue;
    if (name > bookmark_file::kMaxNameBytes || name > static_cast<size_t>(f.available())) return ReadResult::Damaged;
    if (!f.seekSet(f.position() + name)) return ReadResult::Unreadable;
  }
  return ReadResult::Ok;
}

// The entries from the start of the file on, one by one: onEntry(book, place), false to stop there. Damaged: the
// entries before the damage were given.
template <typename OnEntry>
ReadResult walk(CardIn& f, OnEntry&& onEntry) {
  uint8_t version = 0;
  if (!bookmark_file::readPod(f, version)) return bookmark_file::shortRead(f);
  if (version != FILE_VERSION) return version > FILE_VERSION ? ReadResult::Newer : ReadResult::Damaged;
  uint16_t count = 0;
  if (!bookmark_file::readPod(f, count)) return bookmark_file::shortRead(f);

  Book book;
  for (uint16_t i = 0; i < count; ++i) {
    EntryPlace place;
    ReadResult result = readBookHead(f, book, place);
    if (result == ReadResult::Ok) result = skipBookmarks(f, place.bookmarks);
    if (result != ReadResult::Ok) return result;
    place.span.end = static_cast<uint32_t>(f.position());
    if (!onEntry(std::as_const(book), std::as_const(place))) break;
  }
  return ReadResult::Ok;
}

// The walk over the index on the card. False when it says nothing about what is in there, and so nothing is to be
// written over it. No file is an index without entries, and one that is damaged has those before the damage: the next
// change writes them back whole.
template <typename OnEntry>
bool walkIndex(OnEntry&& onEntry) {
  FileReplace::recover(FILE_PATH);
  CardIn f;
  if (!f.open(FILE_PATH)) {
    if (FileReplace::isMissing(FILE_PATH)) return true;
    LOG_ERR("GBI", "Cannot open the global bookmarks file");
    return false;
  }
  switch (walk(f, onEntry)) {
    case ReadResult::Ok:
      return true;
    case ReadResult::Damaged:
      LOG_ERR("GBI", "Damaged file: only the entries before the damage are left");
      return true;
    case ReadResult::NoMemory:
      LOG_ERR("GBI", "Not enough memory to read the file");
      return false;
    case ReadResult::Unreadable:
      LOG_ERR("GBI", "Card error, file not read");
      return false;
    case ReadResult::Newer:
      LOG_ERR("GBI", "A later firmware wrote the file");
      return false;
  }
  return false;
}

bool copy(CardIn& from, const Span span, CardOut& to) {
  return span.start >= span.end || (from.seekSet(span.start) && copyBytes(from, to, span.end - span.start));
}

template <typename Out>
bool writeTexts(Out& f, const Book& book) {
  return bookmark_file::writeString(f, book.sourcePath, MAX_FIELD_BYTES) &&
         bookmark_file::writeString(f, book.cacheDir, MAX_FIELD_BYTES) &&
         bookmark_file::writeString(f, book.title, MAX_FIELD_BYTES);
}

// An entry up to its bookmarks.
template <typename Out>
bool writeBookHead(Out& f, const Book& book, const size_t bookmarks) {
  const uint8_t isTxtByte = book.isTxt ? 1 : 0;
  return writeTexts(f, book) && bookmark_file::writePod(f, isTxtByte) &&
         bookmark_file::writePod(f, static_cast<uint16_t>(bookmarks));
}
}  // namespace

// ---- The view

void GlobalBookmarkIndex::View::clear() {
  markCount = 0;
  booksPerMark = 1;
  rows = 0;
  read = true;
  ++loads;
}

void GlobalBookmarkIndex::View::load() {
  clear();
  size_t books = 0;  // with bookmarks: the others have no rows
  const bool walked = walkIndex([this, &books](const Book&, const EntryPlace& place) {
    if (place.bookmarks == 0) return true;
    if (books % booksPerMark == 0 && markCount == marks.size()) {
      // Full: every second one goes, and from here on one is made half as often.
      markCount /= 2;
      for (size_t i = 0; i < markCount; ++i) marks[i] = marks[2 * i];
      booksPerMark *= 2;
    }
    if (books % booksPerMark == 0) marks[markCount++] = {place.span.start, rows};
    ++books;
    rows += 1u + place.bookmarks;
    return true;
  });
  if (walked) return;
  // The rows so far would pass for all there are.
  clear();
  read = false;
}

const GlobalBookmarkIndex::View::Mark& GlobalBookmarkIndex::View::markBefore(const uint32_t row) const {
  const auto* const end = marks.data() + markCount;
  // The first book's is at row 0, so there is one before any other.
  return *(std::upper_bound(marks.data(), end, row,
                            [](const uint32_t wanted, const Mark& mark) { return wanted < mark.firstRow; }) -
           1);
}

std::optional<int> GlobalBookmarkIndex::View::find(const std::string& sourcePath, const size_t bookmarkIndex) const {
  std::optional<uint32_t> found;
  uint32_t row = 0;
  walkIndex([&](const Book& book, const EntryPlace& place) {
    if (book.sourcePath == sourcePath) {
      if (bookmarkIndex < place.bookmarks) found = row + 1u + static_cast<uint32_t>(bookmarkIndex);
      return false;
    }
    if (place.bookmarks != 0) row += 1u + place.bookmarks;
    return true;
  });
  return found && *found < rows ? std::optional<int>(static_cast<int>(*found)) : std::nullopt;
}

bool GlobalBookmarkIndex::View::Reader::open() {
  if (!isOpen) isOpen = Storage.openFileForRead("GBI", FILE_PATH, file);
  return isOpen;
}

void GlobalBookmarkIndex::View::Reader::close() {
  if (isOpen) file.close();
  isOpen = false;
}

// The file before the bookmark with this number, or behind the last one.
bool GlobalBookmarkIndex::View::Reader::skipTo(const uint32_t bookmarkIndex) {
  if (bookmarkIndex < nextIndex) {
    nextAt = place->firstBookmark;
    nextIndex = 0;
  }
  if (!open() || !file.seekSet(nextAt) || skipBookmarks(file, bookmarkIndex - nextIndex) != ReadResult::Ok)
    return false;
  nextAt = static_cast<uint32_t>(file.position());
  nextIndex = bookmarkIndex;
  return true;
}

// `place` at the book this row belongs to.
bool GlobalBookmarkIndex::View::Reader::goTo(const uint32_t row) {
  if (loadSeen != view.loads) {
    loadSeen = view.loads;
    close();
    place.reset();
  }
  if (place && row >= place->firstRow && row <= place->firstRow + place->bookmarks) return true;

  Mark from = view.markBefore(row);
  if (place && row > place->firstRow && place->firstRow >= from.firstRow) {
    // On from here: the next book starts behind this one's bookmarks.
    if (!skipTo(place->bookmarks)) return false;
    from = {nextAt, place->firstRow + place->bookmarks + 1};
  }
  place.reset();
  if (!open() || !file.seekSet(from.offset)) return false;
  for (;;) {
    Place here;
    here.start = static_cast<uint32_t>(file.position());
    here.firstRow = from.firstRow;
    if (skipBookHead(file, here.bookmarks) != ReadResult::Ok) return false;
    here.firstBookmark = static_cast<uint32_t>(file.position());
    if (here.bookmarks != 0) {
      if (row <= here.firstRow + here.bookmarks) {
        place = here;
        nextAt = here.firstBookmark;
        nextIndex = 0;
        return true;
      }
      from.firstRow += 1 + here.bookmarks;
    }
    if (skipBookmarks(file, here.bookmarks) != ReadResult::Ok) return false;
  }
}

std::optional<GlobalBookmarkIndex::View::Row> GlobalBookmarkIndex::View::Reader::at(const int row) {
  if (row < 0 || row >= view.rowCount() || !goTo(static_cast<uint32_t>(row))) return std::nullopt;
  const uint32_t inBook = static_cast<uint32_t>(row) - place->firstRow;
  return Row{place->start, inBook == 0, inBook == 0 ? 0 : inBook - 1, place->bookmarks};
}

bool GlobalBookmarkIndex::View::Reader::readBook(const int row, Book& out) {
  const auto found = at(row);
  EntryPlace head;
  return found && open() && file.seekSet(found->book) && readBookHead(file, out, head) == ReadResult::Ok;
}

bool GlobalBookmarkIndex::View::Reader::readBookmark(const int row, Bookmark& out) {
  const auto found = at(row);
  if (!found || found->isHeading || !skipTo(static_cast<uint32_t>(found->bookmarkIndex))) return false;
  if (bookmark_file::readBookmark(file, out) != ReadResult::Ok) return false;
  nextAt = static_cast<uint32_t>(file.position());
  ++nextIndex;
  return true;
}

// ---- Changes

template <typename Body>
bool GlobalBookmarkIndex::writeNew(const size_t count, Body&& body) {
  if (count > UINT16_MAX) {
    LOG_ERR("GBI", "No room for another book");
    return false;
  }
  Storage.mkdir("/.crosspoint");
  preparedCount = static_cast<uint16_t>(count);
  const bool written = bookmark_file::writeNewFile("GBI", FILE_PATH, [this, &body](CardOut& out) {
    // Not there for the first entry, and then no bytes of it are asked for.
    CardIn old;
    old.open(FILE_PATH);
    return bookmark_file::writePod(out, FILE_VERSION) && bookmark_file::writePod(out, preparedCount) && body(old, out);
  });
  if (!written) {
    LOG_ERR("GBI", "Failed to save");
  }
  return written;
}

bool GlobalBookmarkIndex::put() {
  if (!bookmark_file::putNewFile(FILE_PATH)) {
    // The old file may stand or a replace may be half done: the next hasAny() reads what is there.
    fileState = FileState::Unknown;
    LOG_ERR("GBI", "Failed to save");
    return false;
  }
  LOG_DBG("GBI", "Saved %u entries", static_cast<unsigned>(preparedCount));
  noteFileHolds(preparedCount != 0);
  return true;
}

template <typename Write>
GlobalBookmarkIndex::Prepared GlobalBookmarkIndex::prepareEntry(const Book& book, const size_t bookmarks,
                                                                Write&& write) {
  std::optional<Span> old;
  std::optional<uint32_t> firstLarge;  // where the books start that older firmware does not read
  uint32_t end = HEADER_BYTES;
  size_t count = 0;
  if (!walkIndex([&](const Book& other, const EntryPlace& place) {
        if (!old && other.sourcePath == book.sourcePath) old = place.span;
        if (!firstLarge && place.bookmarks > kMostOfVersion4) firstLarge = place.span.start;
        end = place.span.end;
        ++count;
        return true;
      })) {
    return Prepared::Unread;
  }
  if (!old && bookmarks == 0) return Prepared::NothingToPut;
  if (!old) ++count;
  if (bookmarks == 0) --count;
  // Where it was, unless that is on the wrong side of the first large one.
  uint32_t at = old ? old->start : end;
  if (bookmarks > kMostOfVersion4) {
    at = end;
  } else if (firstLarge) {
    at = std::min(at, *firstLarge);
  }
  const auto copyOthers = [&old](CardIn& from, const Span span, CardOut& to) {
    if (!old || old->start < span.start || old->start >= span.end) return copy(from, span, to);
    return copy(from, {span.start, old->start}, to) && copy(from, {old->end, span.end}, to);
  };
  const bool written = writeNew(count, [&](CardIn& from, CardOut& to) {
    return copyOthers(from, {HEADER_BYTES, at}, to) &&
           (bookmarks == 0 || (writeBookHead(to, book, bookmarks) && write(to))) && copyOthers(from, {at, end}, to);
  });
  return written ? Prepared::Ready : Prepared::Unwritten;
}

bool GlobalBookmarkIndex::putIfNeeded(const Prepared prepared) {
  switch (prepared) {
    case Prepared::NothingToPut:
      return true;
    case Prepared::Unread:
      return false;
    case Prepared::Ready:
      if (put()) return true;
      break;
    case Prepared::Unwritten:
      break;
  }
  FailedSaves::note();
  return false;
}

GlobalBookmarkIndex::Prepared GlobalBookmarkIndex::prepareEntryFromCard(const Book& book) {
  const std::string path = bookmark_file::starsPath(book.cacheDir);
  size_t count = 0;
  const auto countOne = [&count](size_t, const Bookmark&) {
    ++count;
    return true;
  };
  if (!bookmark_file::forEachStar(path, countOne)) return Prepared::Unread;
  return prepareEntry(book, count, [&](CardOut& to) {
    size_t written = 0;
    return bookmark_file::forEachStar(path,
                                      [&](size_t, const Bookmark& bookmark) {
                                        ++written;
                                        return bookmark_file::writeBookmark(to, bookmark);
                                      }) &&
           written == count;
  });
}

bool GlobalBookmarkIndex::prepareFromCard(const Book& book) { return prepareEntryFromCard(book) == Prepared::Ready; }

GlobalBookmarkIndex::Prepared GlobalBookmarkIndex::prepareNoEntry(const std::string& sourcePath) {
  return prepareEntry({sourcePath, {}, {}}, 0, [](CardOut&) { return true; });
}

bool GlobalBookmarkIndex::prepareRemoval(const std::string& sourcePath) {
  return prepareNoEntry(sourcePath) == Prepared::Ready;
}

void GlobalBookmarkIndex::noteChange(const Book& book) {
  listNotedBook();
  if (note != Note::None) return;
  FsFile f;
  if (!Storage.openFileForWrite("GBI", NOTE_PATH, f)) return;
  // Not by way of a second file: one that is cut off is dropped, and the book's own file has not changed yet.
  const bool written = bookmark_file::writePod(f, NOTE_VERSION) && writeBookHead(f, book, 0);
  const bool closed = f.close();
  if (written && closed) {
    note = Note::OfOpenBook;
  } else {
    LOG_ERR("GBI", "Cannot note the book whose bookmarks changed");
    removeNote();
  }
}

void GlobalBookmarkIndex::listNotedBook() {
  if (note != Note::Unknown) return;
  switch (Storage.lookUp(NOTE_PATH)) {
    case HalStorage::Found::No:
      note = Note::None;
      return;
    case HalStorage::Found::Unknown:
      return;
    case HalStorage::Found::Yes:
      break;
  }
  FsFile f;
  if (!Storage.openFileForRead("GBI", NOTE_PATH, f)) return;
  uint8_t version = 0;
  Book book;
  EntryPlace place;
  ReadResult result = bookmark_file::readPod(f, version) ? ReadResult::Ok : bookmark_file::shortRead(f);
  if (result == ReadResult::Ok) {
    result = version == NOTE_VERSION ? readBookHead(f, book, place) : ReadResult::Damaged;
  }
  f.close();
  switch (result) {
    case ReadResult::Ok:
      LOG_INF("GBI", "A book with changed bookmarks was not closed: listing them");
      if (!putIfNeeded(prepareEntryFromCard(book))) return;
      break;
    case ReadResult::Damaged:
    case ReadResult::Newer:
      LOG_ERR("GBI", "Damaged note of a book with changed bookmarks");
      break;
    case ReadResult::NoMemory:
    case ReadResult::Unreadable:
      return;
  }
  removeNote();
}

void GlobalBookmarkIndex::removeNote() { note = Storage.remove(NOTE_PATH) ? Note::None : Note::Unknown; }

void GlobalBookmarkIndex::listOpenBook(const Book& book) {
  const bool isListed = putIfNeeded(prepareEntryFromCard(book));
  if (note != Note::OfOpenBook) return;
  if (isListed) {
    removeNote();
  } else {
    note = Note::Unknown;  // it stays, and the next book that opens is another one
  }
}

void GlobalBookmarkIndex::removeBySourcePath(const std::string& sourcePath) { putIfNeeded(prepareNoEntry(sourcePath)); }

void GlobalBookmarkIndex::relocate(const std::string& oldPath, const std::string& newPath,
                                   const std::string& newCacheDir) {
  if (oldPath == newPath) return;
  struct Found {
    std::optional<EntryPlace> moved;
    Book book;
    bool isTaken = false;  // the new path has an entry
    uint32_t end = HEADER_BYTES;
    size_t count = 0;
  };
  // Nothing when there is nothing to move, or the index was not read.
  const auto look = [&]() -> std::optional<Found> {
    Found found;
    const bool read = walkIndex([&](const Book& other, const EntryPlace& place) {
      if (other.sourcePath == oldPath) {
        found.moved = place;
        found.book = other;
      } else if (other.sourcePath == newPath) {
        found.isTaken = true;
      }
      found.end = place.span.end;
      ++found.count;
      return true;
    });
    return read && found.moved ? std::optional<Found>(std::move(found)) : std::nullopt;
  };
  auto found = look();
  if (found && found->isTaken) {
    // Of a book that was at that path before, and is gone or was replaced by this one.
    removeBySourcePath(newPath);
    found = look();
  }
  if (!found || found->isTaken) return;  // two entries for one path would be worse than none moved
  found->book.sourcePath = newPath;
  found->book.cacheDir = newCacheDir;
  const bool written = writeNew(found->count, [&found](CardIn& from, CardOut& to) {
    return copy(from, {HEADER_BYTES, found->moved->span.start}, to) && writeTexts(to, found->book) &&
           copy(from, {found->moved->afterTexts, found->end}, to);
  });
  putIfNeeded(written ? Prepared::Ready : Prepared::Unwritten);
}

bool GlobalBookmarkIndex::reconcile() {
  listNotedBook();
  const auto isGone = [](const Book& book) {
    for (const std::string* path : {&book.sourcePath, &book.cacheDir}) {
      // Not exists(): it says no for a card error too.
      if (Storage.lookUp(path->c_str()) != HalStorage::Found::No) continue;
      LOG_DBG("GBI", "Dropping orphan entry of %s: missing %s", book.sourcePath.c_str(), path->c_str());
      return true;
    }
    return false;
  };
  // Mostly none is gone, and then nothing is written.
  size_t firstGone = 0;
  bool anyGone = false;
  const bool looked = walkIndex([&](const Book& book, const EntryPlace&) {
    anyGone = isGone(book);
    if (!anyGone) ++firstGone;
    return !anyGone;
  });
  if (!looked || !anyGone) return false;

  // From the first one on, each entry that stays is written as it is found. How many those are goes in front last.
  const bool written = writeNew(0, [&](CardIn& from, CardOut& to) {
    size_t seen = 0;
    uint16_t kept = 0;
    bool copied = true;
    const bool walked = walkIndex([&](const Book& book, const EntryPlace& place) {
      const size_t entry = seen++;
      if (entry == firstGone || (entry > firstGone && isGone(book))) return true;
      copied = copy(from, place.span, to);
      ++kept;
      return copied;
    });
    preparedCount = kept;
    return walked && copied && to.writeOver(sizeof(FILE_VERSION), &preparedCount, sizeof(preparedCount));
  });
  putIfNeeded(written ? Prepared::Ready : Prepared::Unwritten);
  return written;
}

bool GlobalBookmarkIndex::hasAny() {
  listNotedBook();
  switch (fileState) {
    case FileState::HasEntries:
      return true;
    case FileState::Empty:
      return false;
    case FileState::Unknown:
      break;
  }
  FileReplace::recover(FILE_PATH);
  FsFile f;
  if (!Storage.openFileForRead("GBI", FILE_PATH, f)) {
    // One that is there and does not open is asked again, not remembered as empty.
    if (FileReplace::isMissing(FILE_PATH)) noteFileHolds(false);
    return false;
  }
  uint8_t version = 0;
  uint16_t entryCount = 0;
  const bool read = bookmark_file::readPod(f, version) && bookmark_file::readPod(f, entryCount);
  const bool cardFailed = !read && bookmark_file::shortRead(f) == ReadResult::Unreadable;
  f.close();
  if (cardFailed) return false;  // as above
  noteFileHolds(read && version == FILE_VERSION && entryCount != 0);
  return fileState == FileState::HasEntries;
}
