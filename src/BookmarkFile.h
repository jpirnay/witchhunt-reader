#pragma once

#include <BufferedFileIO.h>
#include <FileReplace.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <Logging.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "Bookmark.h"

// What a book's bookmarks.bin and the global index have in common: the record, and how the file is read and replaced.
//
// A count or a length read from a file is data. On the device a std container that cannot get its block aborts
// (-fno-exceptions, HeapFit.h), so each is held to what the file can hold and what the heap can give before it reaches
// reserve() or resize(). Ideas from CrossInk 53aa4f39 (Julia Nguyen).
namespace bookmark_file {

enum class ReadResult : uint8_t {
  Ok,
  Damaged,     // the file ends early or says something impossible: what came before it stands
  NoMemory,    // the file may be fine: it is not to be written over from what could be read
  Unreadable,  // as NoMemory: the card did not give bytes the file has
  Newer,       // as NoMemory: a later firmware wrote it, in a version this one does not know
};

inline constexpr size_t kMaxNameBytes = 128;
// spine, page and the length of an empty name.
inline constexpr size_t kMinRecordBytes = 3 * sizeof(uint16_t);
// A KOReader XPath names one text node by its element path. One longer than this is dropped when it is made, never
// cut: a cut XPath names something else.
inline constexpr size_t kMaxXPathBytes = 512;
// A StarAnchor as bookmarks.bin keeps it: layout, page count and the length of an empty XPath (version 3), then the
// offset's format and the offset (version 4).
inline constexpr size_t kMinAnchorBytesV3 = sizeof(uint32_t) + 2 * sizeof(uint16_t);
inline constexpr size_t kMinAnchorBytes = kMinAnchorBytesV3 + sizeof(uint8_t) + sizeof(uint32_t);

// ---- Files read and written from front to back

// The names are FsFile's, so what reads a record reads it from either. The fields of a record are a few bytes each, and
// a change reads one file while it writes another: taken from the card one by one, each field had both files change
// places in SdFat's one-sector cache.
class CardIn {
 public:
  explicit CardIn(const size_t window = 2048) : window(window) {}

  bool open(const std::string& path) {
    if (!Storage.openFileForRead("BKM", path, file)) return false;
    bytes = static_cast<size_t>(file.available());
    in.emplace(file, window);
    return true;
  }
  void close() {
    in.reset();
    file.close();
  }
  int read(void* const to, const size_t count) { return in->read(to, count) ? static_cast<int>(count) : -1; }
  [[nodiscard]] size_t position() const { return in->position(); }
  [[nodiscard]] size_t available() const { return bytes - std::min<size_t>(bytes, in->position()); }
  bool seekSet(const size_t to) { return to <= bytes && in->seek(static_cast<uint32_t>(to)); }
  bool seekCur(const int64_t by) { return seekSet(static_cast<size_t>(static_cast<int64_t>(position()) + by)); }

 private:
  const size_t window;
  FsFile file;
  size_t bytes = 0;
  std::optional<serialization::BufferedFileReader> in;
};

class CardOut {
 public:
  bool open(const char* const module, const std::string& path) {
    if (!Storage.openFileForWrite(module, path.c_str(), file)) return false;
    out.emplace(file, 2048);
    return true;
  }
  size_t write(const void* const from, const size_t count) { return out->write(from, count) ? count : 0; }
  [[nodiscard]] size_t position() const { return out->position(); }
  // Over what was written at `at`, and the last there is to write.
  bool writeOver(const size_t at, const void* const from, const size_t count) {
    return out->flush() && file.seekSet(at) && file.write(static_cast<const uint8_t*>(from), count) == count;
  }
  // False when the card did not take all of it.
  bool close() {
    const bool written = out->flush();
    out.reset();
    return file.close() && written;
  }

 private:
  FsFile file;
  std::optional<serialization::BufferedFileWriter> out;
};

// The next `count` bytes of one in the other.
bool copyBytes(CardIn& from, CardOut& to, size_t count);

// ---- Records

template <typename In, typename T>
bool readPod(In& f, T& value) {
  return f.read(reinterpret_cast<uint8_t*>(&value), sizeof(value)) == static_cast<int>(sizeof(value));
}

// Why a read came up short: a file that ends early has nothing left, one the card failed on still has (SdFat's read
// stops at the block it could not get).
template <typename In>
ReadResult shortRead(const In& f) {
  return f.available() > 0 ? ReadResult::Unreadable : ReadResult::Damaged;
}

template <typename Out, typename T>
bool writePod(Out& f, const T& value) {
  return f.write(reinterpret_cast<const uint8_t*>(&value), sizeof(value)) == sizeof(value);
}

// A 16-bit length and that many bytes.
template <typename In>
ReadResult readString(In& f, std::string& out, const size_t maxBytes) {
  uint16_t length = 0;
  if (!readPod(f, length)) return shortRead(f);
  out.clear();
  if (length == 0) return ReadResult::Ok;
  if (length > maxBytes || length > static_cast<size_t>(f.available())) return ReadResult::Damaged;
  if (!heapReserveFor(out, length)) return ReadResult::NoMemory;
  out.resize(length);
  return f.read(reinterpret_cast<uint8_t*>(&out[0]), length) == length ? ReadResult::Ok : shortRead(f);
}

template <typename Out>
bool writeString(Out& f, const std::string& s, const size_t maxBytes) {
  const auto length = static_cast<uint16_t>(std::min(s.size(), maxBytes));
  if (!writePod(f, length)) return false;
  return length == 0 || f.write(reinterpret_cast<const uint8_t*>(s.data()), length) == length;
}

template <typename In>
ReadResult readBookmark(In& f, Bookmark& bookmark, const bool named = true) {
  if (!readPod(f, bookmark.spineIndex) || !readPod(f, bookmark.pageNumber)) return shortRead(f);
  bookmark.name.clear();
  return named ? readString(f, bookmark.name, kMaxNameBytes) : ReadResult::Ok;
}

template <typename Out>
bool writeBookmark(Out& f, const Bookmark& bookmark) {
  return writePod(f, bookmark.spineIndex) && writePod(f, bookmark.pageNumber) &&
         writeString(f, bookmark.name, kMaxNameBytes);
}

// ---- Replacing a file

// A new file for `path`, written beside it by `write(CardOut&)`: a write that fails, or a card that fills, leaves the
// old one standing.
template <typename Write>
bool writeNewFile(const char* module, const std::string& path, Write&& write) {
  const std::string part = path + ".part";
  CardOut f;
  if (!f.open(module, part)) return false;
  const bool written = std::forward<Write>(write)(f);
  const bool closed = f.close();
  if (written && closed) return true;
  Storage.remove(part.c_str());
  return false;
}

// The file writeNewFile() wrote is not wanted after all.
inline void dropNewFile(const std::string& path) { Storage.remove((path + ".part").c_str()); }

// Gives it the place of the old one.
inline bool putNewFile(const std::string& path) {
  if (FileReplace::replaceOwn((path + ".part").c_str(), path.c_str())) return true;
  dropNewFile(path);
  return false;
}

template <typename Write>
bool replaceFile(const char* module, const std::string& path, Write&& write) {
  return writeNewFile(module, path, std::forward<Write>(write)) && putNewFile(path);
}

// Keeps a copy of a damaged file that is about to be replaced by what could be read of it, under the first of the names
// RecordFile::setAside() gives that is free; past those none. A copy, for with the file itself out of the way a power
// cut before the new one is there would leave no bookmarks. False when the card did not give the file or take the copy.
bool keepDamaged(const std::string& path);

// ---- A book's own file, in its cache folder

inline std::string starsPath(const std::string& cacheDir) { return cacheDir + "/bookmarks.bin"; }

// 5: as 4, for more bookmarks than kMostOfVersion4. 4: the anchor's offset and its format. 3: a StarAnchor after each
// bookmark (layout, page count, XPath). 2: names. 1: spine and page.
//
// Older firmware takes a file that says more than 1,000 bookmarks for a damaged one and writes over it. A version it
// does not know it leaves alone (from 2.60.0-rc.3 on) or takes for no bookmarks. So only a file it does not read
// anyway gets the higher number: a smaller one with it would lose every bookmark there.
inline constexpr uint8_t kStarsVersion = 5;
inline constexpr uint16_t kMostOfVersion4 = 1000;
// As many as the count in the file can say.
inline constexpr size_t kMostStars = UINT16_MAX;

inline bool saysPicture(const StarAnchor& anchor) { return anchor.picture != StarAnchor::kPictureNotSaid; }

// What bookmarks.bin has behind its last bookmark: blocks that older firmware, which reads as many bookmarks as the
// count says and closes the file, does not see, and saves without. A block is u8 kind (never 0), u16 length and that
// many bytes, so one of a kind not known here is passed over. One kind so far, kPicturePages: per star that says it
// (StarAnchor::picture) its place in the list, `picture` and `pictures`, a u16 each, in the order of the list.
inline constexpr uint8_t kPicturePages = 1;
inline constexpr size_t kPicturePageBytes = 3 * sizeof(uint16_t);

// What those blocks say, for bookmarks asked for in their order. Damaged where a block is cut off or says something
// impossible costs no bookmark: what was said before it stands.
class PictureReader {
 public:
  // The blocks start at `at` in the file, behind `stars` bookmarks.
  ReadResult open(const std::string& path, uint32_t at, size_t stars);
  // Puts what is said of `star` into `anchor`. Not Ok where the card failed.
  ReadResult read(size_t star, StarAnchor& anchor);

 private:
  struct Entry {
    uint16_t star;
    uint16_t picture;
    uint16_t pictures;
  };
  static_assert(sizeof(Entry) == kPicturePageBytes);

  CardIn f{256};
  size_t stars = 0;
  size_t left = 0;  // of the block
  bool isOver = true;
  std::optional<Entry> entry;

  ReadResult next();
};

// The bookmarks of a book's file one by one, in any version.
class StarReader {
 public:
  // Ok with no bookmarks for a book that has no file. Damaged: nothing in it stands, and it may be written over.
  // `picturesAt`: end() of an earlier walk to the last bookmark, for a reader that is to say each one's picture too.
  ReadResult open(const std::string& path, uint32_t picturesAt = 0);

  // How many there are, if none of them is damaged.
  [[nodiscard]] size_t count() const { return stars; }
  // The file says more than count(), which is all it has room for: it is damaged.
  [[nodiscard]] bool saysMore() const { return !isWhole; }
  // The next of count() bookmarks. Both may be those of the call before. Damaged: the ones before it stand.
  ReadResult next(Bookmark& bookmark, StarAnchor& anchor);

  // Where the next one starts.
  [[nodiscard]] uint32_t position() const { return static_cast<uint32_t>(f.position()); }
  // Goes on with bookmark `star`, which starts at `at`. Not for a reader that says the pictures.
  bool goTo(size_t star, uint32_t at);
  // After the last bookmark: where the blocks behind it start. 0: there are none, or none that stand, behind a file cut
  // off or damaged before them.
  [[nodiscard]] uint32_t end() const {
    return version >= 4 && isWhole && given == stars && f.available() > 0 ? position() : 0;
  }

 private:
  CardIn f;
  std::optional<PictureReader> pictures;
  uint8_t version = 0;
  size_t stars = 0;
  bool isWhole = true;  // it has room for as many as it says
  size_t given = 0;
};

// Writes a new file for a book's bookmarks, one after the other: any number, and any number of pictures.
class StarWriter {
 public:
  // `path`: of the book's file, not of the new one behind `to`. `expected`: how many there will be; another number
  // costs one more access to the card.
  StarWriter(CardOut& to, const std::string& path, size_t expected);
  ~StarWriter();
  StarWriter(const StarWriter&) = delete;
  StarWriter& operator=(const StarWriter&) = delete;

  bool add(const Bookmark& bookmark, const StarAnchor& anchor);
  // After the last one: what goes behind and in front of them. False when the card did not take all of it.
  bool finish();
  [[nodiscard]] size_t count() const { return stars; }
  // Where the next one starts. After finish(): as StarReader::end().
  [[nodiscard]] uint32_t position() const { return static_cast<uint32_t>(to.position()); }
  [[nodiscard]] uint32_t end() const { return picturesAt; }

 private:
  // The pictures wait for the last bookmark, behind which they go: this many bytes here, the rest in a file of its own.
  static constexpr size_t kHeldBytes = 128 * kPicturePageBytes;

  CardOut& to;
  const size_t expected;
  bool isOk;
  size_t stars = 0;
  uint32_t picturesAt = 0;
  std::unique_ptr<uint8_t[]> held;
  size_t heldBytes = 0;
  const std::string sparePath;
  FsFile spare;
  bool hasSpare = false;  // on the card, and open to be written
  size_t spareBytes = 0;

  bool writeHeader(size_t count, bool again);
  bool addPicture(const StarAnchor& anchor);
  bool writePictures();
};

// Every bookmark that stands in the file at `path`: onStar(place in the list, bookmark), false to stop. False when it
// was stopped, or when the file says nothing about the bookmarks (BookmarkStore::wasRead()).
template <typename OnStar>
bool forEachStar(const std::string& path, OnStar&& onStar) {
  StarReader stars;
  const ReadResult opened = stars.open(path);
  if (opened != ReadResult::Ok) return opened == ReadResult::Damaged;
  Bookmark bookmark{};
  StarAnchor anchor;
  for (size_t i = 0; i < stars.count(); ++i) {
    const ReadResult result = stars.next(bookmark, anchor);
    if (result != ReadResult::Ok) return result == ReadResult::Damaged;
    if (!onStar(i, std::as_const(bookmark))) return false;
  }
  return true;
}

}  // namespace bookmark_file
