#include "GlobalBookmarkIndex.h"

#include <FileReplace.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>

GlobalBookmarkIndex GlobalBookmarkIndex::instance;

namespace {
using bookmark_file::ReadResult;
using Book = GlobalBookmarkIndex::Book;

constexpr char FILE_PATH[] = "/.crosspoint/global_bookmarks.bin";
// Its layout is as older firmware reads it, which holds up to 1,000 books and takes a file of more for a damaged one.
constexpr uint8_t FILE_VERSION = 1;
constexpr uint32_t HEADER_BYTES = sizeof(uint8_t) + sizeof(uint16_t);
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

ReadResult readBookHead(FsFile& f, Book& book, EntryPlace& place) {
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

ReadResult skipBookmarks(FsFile& f, const size_t count) {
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
ReadResult walk(FsFile& f, OnEntry&& onEntry) {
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
  FsFile f;
  if (!Storage.openFileForRead("GBI", FILE_PATH, f)) {
    if (FileReplace::isMissing(FILE_PATH)) return true;
    LOG_ERR("GBI", "Cannot open the global bookmarks file");
    return false;
  }
  const ReadResult result = walk(f, onEntry);
  f.close();
  switch (result) {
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

bool copy(FsFile& from, const Span span, FsFile& to) {
  if (span.start >= span.end) return true;
  if (!from.seekSet(span.start)) return false;
  uint8_t buffer[256];
  for (uint32_t at = span.start; at < span.end;) {
    const size_t bytes = std::min<size_t>(sizeof(buffer), span.end - at);
    if (from.read(buffer, bytes) != static_cast<int>(bytes) || to.write(buffer, bytes) != bytes) return false;
    at += bytes;
  }
  return true;
}

bool writeTexts(FsFile& f, const Book& book) {
  return bookmark_file::writeString(f, book.sourcePath, MAX_FIELD_BYTES) &&
         bookmark_file::writeString(f, book.cacheDir, MAX_FIELD_BYTES) &&
         bookmark_file::writeString(f, book.title, MAX_FIELD_BYTES);
}

bool writeEntry(FsFile& f, const Book& book, const std::vector<Bookmark>& bookmarks) {
  const uint8_t isTxtByte = book.isTxt ? 1 : 0;
  const auto count = static_cast<uint16_t>(std::min<size_t>(bookmarks.size(), UINT16_MAX));
  bool ok = writeTexts(f, book) && bookmark_file::writePod(f, isTxtByte) && bookmark_file::writePod(f, count);
  for (uint16_t i = 0; ok && i < count; ++i) ok = bookmark_file::writeBookmark(f, bookmarks[i]);
  return ok;
}
}  // namespace

// ---- The view

void GlobalBookmarkIndex::View::load() {
  close();
  places.clear();
  bool whole = true;
  walkIndex([this, &whole](const Book&, const EntryPlace& place) {
    whole = places.push_back({place.span.start, place.bookmarks});
    return whole;
  });
  if (!whole) LOG_ERR("GBI", "Not enough memory to list more than %u books", static_cast<unsigned>(places.size()));
}

void GlobalBookmarkIndex::View::close() {
  if (open) file.close();
  open = false;
  next.reset();
}

bool GlobalBookmarkIndex::View::seekTo(const size_t book) {
  next.reset();
  if (book >= places.size()) return false;
  if (!open) open = Storage.openFileForRead("GBI", FILE_PATH, file);
  return open && file.seekSet(places[book].offset);
}

bool GlobalBookmarkIndex::View::readBook(const size_t book, Book& out) {
  if (!seekTo(book)) return false;
  EntryPlace place;
  if (readBookHead(file, out, place) != ReadResult::Ok) return false;
  next = Next{book, 0};
  return true;
}

bool GlobalBookmarkIndex::View::readBookmark(const size_t book, const size_t index, Bookmark& out) {
  if (book >= places.size() || index >= places[book].bookmarks) return false;
  if (!open || !next || next->book != book || next->index > index) {
    Book head;
    if (!readBook(book, head)) return false;
  }
  const size_t from = next->index;
  next.reset();  // what is read below can fail half way
  if (skipBookmarks(file, index - from) != ReadResult::Ok) return false;
  if (bookmark_file::readBookmark(file, out) != ReadResult::Ok) return false;
  next = Next{book, index + 1};
  return true;
}

std::optional<size_t> GlobalBookmarkIndex::View::find(const std::string& sourcePath) const {
  std::optional<size_t> found;
  size_t at = 0;
  walkIndex([&](const Book& book, const EntryPlace&) {
    if (book.sourcePath == sourcePath) found = at;
    ++at;
    return !found;
  });
  return found && *found < places.size() ? found : std::nullopt;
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
  const bool written = bookmark_file::writeNewFile("GBI", FILE_PATH, [this, &body](FsFile& out) {
    // Not there for the first entry, and then no bytes of it are asked for.
    FsFile old;
    const bool hasOld = Storage.openFileForRead("GBI", FILE_PATH, old);
    const bool ok =
        bookmark_file::writePod(out, FILE_VERSION) && bookmark_file::writePod(out, preparedCount) && body(old, out);
    if (hasOld) old.close();
    return ok;
  });
  if (!written) LOG_ERR("GBI", "Failed to save");
  return written;
}

void GlobalBookmarkIndex::put() {
  if (bookmark_file::putNewFile(FILE_PATH)) {
    LOG_DBG("GBI", "Saved %u entries", static_cast<unsigned>(preparedCount));
    noteFileHolds(preparedCount != 0);
  } else {
    // The old file may stand or a replace may be half done: the next hasAny() reads what is there.
    fileState = FileState::Unknown;
    LOG_ERR("GBI", "Failed to save");
  }
}

bool GlobalBookmarkIndex::prepare(const Book& book, const std::vector<BookmarkStore::Bookmark>& bookmarks) {
  std::optional<Span> old;
  uint32_t end = HEADER_BYTES;
  size_t count = 0;
  if (!walkIndex([&](const Book& other, const EntryPlace& place) {
        if (!old && other.sourcePath == book.sourcePath) old = place.span;
        end = place.span.end;
        ++count;
        return true;
      })) {
    return false;
  }
  if (!old && bookmarks.empty()) return false;
  if (!old) {
    old = Span{end, end};
    ++count;
  } else if (bookmarks.empty()) {
    --count;
  }
  return writeNew(count, [&](FsFile& from, FsFile& to) {
    return copy(from, {HEADER_BYTES, old->start}, to) && (bookmarks.empty() || writeEntry(to, book, bookmarks)) &&
           copy(from, {old->end, end}, to);
  });
}

void GlobalBookmarkIndex::upsertFromStore(const std::string& sourcePath, const std::string& cacheDir,
                                          const std::string& title, bool isTxt,
                                          const std::vector<BookmarkStore::Bookmark>& bookmarks) {
  if (prepare({sourcePath, cacheDir, title, isTxt}, bookmarks)) put();
}

void GlobalBookmarkIndex::syncFromStore(const BookmarkStore& store, const std::string& sourcePath,
                                        const std::string& cacheDir, const std::string& title, bool isTxt) {
  if (!store.wasRead()) return;  // empty, but not because the book has no bookmarks
  upsertFromStore(sourcePath, cacheDir, title, isTxt, store.getAll());
}

void GlobalBookmarkIndex::removeBySourcePath(const std::string& sourcePath) {
  upsertFromStore(sourcePath, {}, {}, false, {});
}

void GlobalBookmarkIndex::relocate(const std::string& oldPath, const std::string& newPath,
                                   const std::string& newCacheDir) {
  if (oldPath == newPath) return;
  std::optional<EntryPlace> moved;
  Book book;
  bool taken = false;
  uint32_t end = HEADER_BYTES;
  size_t count = 0;
  const auto find = [&](const Book& other, const EntryPlace& place) {
    if (other.sourcePath == oldPath) {
      moved = place;
      book = other;
    } else if (other.sourcePath == newPath) {
      taken = true;
    }
    end = place.span.end;
    ++count;
    return true;
  };
  if (!walkIndex(find) || !moved) return;
  if (taken) {
    // Of a book that was at that path before, and is gone or was replaced by this one.
    removeBySourcePath(newPath);
    moved.reset();
    taken = false;
    end = HEADER_BYTES;
    count = 0;
    if (!walkIndex(find) || !moved || taken) return;
  }
  book.sourcePath = newPath;
  book.cacheDir = newCacheDir;
  if (writeNew(count, [&](FsFile& from, FsFile& to) {
        return copy(from, {HEADER_BYTES, moved->span.start}, to) && writeTexts(to, book) &&
               copy(from, {moved->afterTexts, end}, to);
      })) {
    put();
  }
}

bool GlobalBookmarkIndex::reconcile() {
  ChunkedVector<Span, 8, 256, UINT16_MAX> kept;  // runs of entries that stay
  size_t count = 0;
  size_t dropped = 0;
  bool startRun = true;
  bool noMemory = false;
  if (!walkIndex([&](const Book& book, const EntryPlace& place) {
        for (const std::string* path : {&book.sourcePath, &book.cacheDir}) {
          // Not exists(): it says no for a card error too.
          if (Storage.lookUp(path->c_str()) != HalStorage::Found::No) continue;
          LOG_DBG("GBI", "Dropping orphan entry of %s: missing %s", book.sourcePath.c_str(), path->c_str());
          startRun = true;
          ++dropped;
          return true;
        }
        if (startRun && !kept.push_back(place.span)) {
          noMemory = true;
          return false;
        }
        startRun = false;
        kept.back().end = place.span.end;
        ++count;
        return true;
      })) {
    return false;
  }
  if (noMemory) LOG_ERR("GBI", "Not enough memory to drop the books that are gone");
  if (dropped == 0 || noMemory) return false;
  if (!writeNew(count, [&kept](FsFile& from, FsFile& to) {
        for (size_t i = 0; i < kept.size(); ++i) {
          if (!copy(from, kept[i], to)) return false;
        }
        return true;
      })) {
    return false;
  }
  put();
  return true;
}

bool GlobalBookmarkIndex::hasAny() const {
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
