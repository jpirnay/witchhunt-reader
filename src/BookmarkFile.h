#pragma once

#include <FailedSaves.h>
#include <FileReplace.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <Logging.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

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

template <typename T>
bool readPod(FsFile& f, T& value) {
  return f.read(reinterpret_cast<uint8_t*>(&value), sizeof(value)) == static_cast<int>(sizeof(value));
}

// Why a read came up short: a file that ends early has nothing left, one the card failed on still has (SdFat's read
// stops at the block it could not get).
inline ReadResult shortRead(const FsFile& f) {
  return f.available() > 0 ? ReadResult::Unreadable : ReadResult::Damaged;
}

template <typename T>
bool writePod(FsFile& f, const T& value) {
  return f.write(reinterpret_cast<const uint8_t*>(&value), sizeof(value)) == sizeof(value);
}

// A 16-bit length and that many bytes.
inline ReadResult readString(FsFile& f, std::string& out, const size_t maxBytes) {
  uint16_t length = 0;
  if (!readPod(f, length)) return shortRead(f);
  out.clear();
  if (length == 0) return ReadResult::Ok;
  if (length > maxBytes || length > f.available()) return ReadResult::Damaged;
  if (!heapReserveFor(out, length)) return ReadResult::NoMemory;
  out.resize(length);
  return f.read(reinterpret_cast<uint8_t*>(&out[0]), length) == length ? ReadResult::Ok : shortRead(f);
}

inline bool writeString(FsFile& f, const std::string& s, const size_t maxBytes) {
  const auto length = static_cast<uint16_t>(std::min(s.size(), maxBytes));
  if (!writePod(f, length)) return false;
  return length == 0 || f.write(reinterpret_cast<const uint8_t*>(s.data()), length) == length;
}

inline ReadResult readBookmark(FsFile& f, Bookmark& bookmark, const bool named = true) {
  if (!readPod(f, bookmark.spineIndex) || !readPod(f, bookmark.pageNumber)) return shortRead(f);
  bookmark.name.clear();
  return named ? readString(f, bookmark.name, kMaxNameBytes) : ReadResult::Ok;
}

inline bool writeBookmark(FsFile& f, const Bookmark& bookmark) {
  return writePod(f, bookmark.spineIndex) && writePod(f, bookmark.pageNumber) &&
         writeString(f, bookmark.name, kMaxNameBytes);
}

// What follows each bookmark in a book's bookmarks.bin from version 3 on (`withOffset`: version 4); the session-only
// fields are not stored. A version 3 anchor has no offset: its XPath finds the text, once.
inline ReadResult readStarAnchor(FsFile& f, StarAnchor& anchor, const bool withOffset = true) {
  if (!readPod(f, anchor.layout) || !readPod(f, anchor.pageCount)) return shortRead(f);
  const ReadResult xpath = readString(f, anchor.xpath, kMaxXPathBytes);
  if (xpath != ReadResult::Ok || !withOffset) return xpath;
  if (!readPod(f, anchor.offsetFormat) || !readPod(f, anchor.offset)) return shortRead(f);
  return ReadResult::Ok;
}

inline bool writeStarAnchor(FsFile& f, const StarAnchor& anchor) {
  if (!writePod(f, anchor.layout) || !writePod(f, anchor.pageCount)) return false;
  // Never cut (kMaxXPathBytes): one too long is written as none.
  const bool xpath =
      anchor.xpath.size() > kMaxXPathBytes ? writePod(f, uint16_t{0}) : writeString(f, anchor.xpath, kMaxXPathBytes);
  return xpath && writePod(f, anchor.offsetFormat) && writePod(f, anchor.offset);
}

// What bookmarks.bin has behind its last bookmark: blocks that older firmware, which reads as many bookmarks as the
// count says and closes the file, does not see. A higher FILE_VERSION instead would lose every bookmark there: a
// version it does not know reads as no bookmarks, and its next save writes over them. It saves without these blocks.
// A block is u8 kind (never 0), u16 length and that many bytes, so one of a kind not known here is passed over.
// One kind so far, kPicturePages: per star that says it (StarAnchor::picture) its place in the list, `picture` and
// `pictures`, a u16 each.
inline constexpr uint8_t kPicturePages = 1;
inline constexpr size_t kPicturePageBytes = 3 * sizeof(uint16_t);

inline bool saysPicture(const StarAnchor& anchor) { return anchor.picture != StarAnchor::kPictureNotSaid; }

// onPicture(place in the list, picture, pictures) for each of the `stars` bookmarks that says it. Damaged where a block
// is cut off or says something impossible, which costs no bookmark: what it says of a star that is there stands, the
// rest is left. Unreadable where the card failed, as for a bookmark.
template <typename OnPicture>
ReadResult readBlocks(FsFile& f, const size_t stars, OnPicture&& onPicture) {
  while (f.available() > 0) {
    uint8_t kind = 0;
    uint16_t length = 0;
    if (!readPod(f, kind) || !readPod(f, length)) return shortRead(f);
    if (kind == 0) return ReadResult::Damaged;
    for (; kind == kPicturePages && length >= kPicturePageBytes; length -= kPicturePageBytes) {
      uint16_t star = 0;
      uint16_t picture = 0;
      uint16_t pictures = 0;
      if (!readPod(f, star) || !readPod(f, picture) || !readPod(f, pictures)) return shortRead(f);
      if (star < stars) onPicture(static_cast<size_t>(star), picture, pictures);
    }
    if (length > f.available()) return ReadResult::Damaged;
    if (length > 0 && !f.seekCur(length)) return ReadResult::Unreadable;
  }
  return ReadResult::Ok;
}

// Nothing where no star says it.
inline bool writePicturePages(FsFile& f, const std::vector<StarAnchor>& anchors) {
  const auto count = static_cast<size_t>(std::count_if(anchors.begin(), anchors.end(), saysPicture));
  if (count == 0) return true;
  bool ok = writePod(f, kPicturePages) && writePod(f, static_cast<uint16_t>(count * kPicturePageBytes));
  for (size_t i = 0; ok && i < anchors.size(); i++) {
    if (!saysPicture(anchors[i])) continue;
    ok = writePod(f, static_cast<uint16_t>(i)) && writePod(f, anchors[i].picture) && writePod(f, anchors[i].pictures);
  }
  return ok;
}

// A new file for `path`, written beside it: a write that fails, or a card that fills, leaves the old one standing.
template <typename Write>
bool writeNewFile(const char* module, const std::string& path, Write&& write) {
  const std::string part = path + ".part";
  FsFile f;
  if (!Storage.openFileForWrite(module, part.c_str(), f)) {
    FailedSaves::note();
    return false;
  }
  const bool written = std::forward<Write>(write)(f);
  const bool closed = f.close();
  if (written && closed) return true;
  Storage.remove(part.c_str());
  FailedSaves::note();
  return false;
}

// Gives the file writeNewFile() wrote the place of the old one.
inline bool putNewFile(const std::string& path) {
  const std::string part = path + ".part";
  if (FileReplace::replaceOwn(part.c_str(), path.c_str())) return true;
  Storage.remove(part.c_str());
  return false;
}

template <typename Write>
bool replaceFile(const char* module, const std::string& path, Write&& write) {
  return writeNewFile(module, path, std::forward<Write>(write)) && putNewFile(path);
}

// A book's own file, in its cache folder.
inline std::string starsPath(const std::string& cacheDir) { return cacheDir + "/bookmarks.bin"; }
// Not raised for more: older firmware reads a higher one as no bookmarks (kPicturePages).
// 4: the anchor's offset and its format. 3: a StarAnchor after each bookmark (layout, page count, XPath). 2: names.
// 1: spine and page.
inline constexpr uint8_t kStarsVersion = 4;
inline constexpr uint16_t kMaxStars = 1000;

// The bookmarks of that file one by one, in any version: for BookmarkStore, which keeps them, and for what needs each
// only once.
class StarReader {
 public:
  // Ok with no bookmarks for a book that has no file. Damaged: nothing in it stands, and it may be written over.
  ReadResult open(const std::string& path) {
    FileReplace::recover(path.c_str());
    if (!Storage.openFileForRead("BKM", path, f)) {
      if (FileReplace::isMissing(path.c_str())) return ReadResult::Ok;
      LOG_ERR("BKM", "Cannot open the bookmarks file");
      return ReadResult::Unreadable;
    }
    uint16_t said = 0;
    if (!readPod(f, version) || !readPod(f, said)) {
      LOG_ERR("BKM", "Cannot read the bookmarks file");
      return shortRead(f);
    }
    if (version < 1 || version > kStarsVersion) {
      // A newer firmware's bookmarks stay for it; no firmware wrote a 0.
      LOG_ERR("BKM", "The bookmarks file has version %u", static_cast<unsigned>(version));
      return version < 1 ? ReadResult::Damaged : ReadResult::Newer;
    }
    if (said > kMaxStars) {
      LOG_ERR("BKM", "Invalid bookmark count: %u", static_cast<unsigned>(said));
      return ReadResult::Damaged;
    }
    // A count the file cannot hold is damage, and what it can hold is all there is to read.
    const size_t recordBytes =
        (version >= 2 ? kMinRecordBytes : 2 * sizeof(uint16_t)) + (version >= 4   ? kMinAnchorBytes
                                                                   : version >= 3 ? kMinAnchorBytesV3
                                                                                  : 0);
    stars = std::min<size_t>(said, static_cast<size_t>(f.available()) / recordBytes);
    isWhole = stars == said;
    return ReadResult::Ok;
  }

  // How many there are, if none of them is damaged.
  [[nodiscard]] size_t count() const { return stars; }

  // The next of count() bookmarks. Both may be those of the call before. Damaged: the ones before it stand.
  ReadResult next(Bookmark& bookmark, StarAnchor& anchor) {
    ReadResult result = readBookmark(f, bookmark, version >= 2);
    if (result == ReadResult::Ok && version >= 3) result = readStarAnchor(f, anchor, version >= 4);
    switch (result) {
      case ReadResult::Ok:
        ++given;
        break;
      case ReadResult::Damaged:
        LOG_ERR("BKM", "Damaged bookmarks file at entry %u", static_cast<unsigned>(given));
        break;
      default:
        LOG_ERR("BKM", "%s at entry %u", result == ReadResult::NoMemory ? "Not enough memory" : "Card error",
                static_cast<unsigned>(given));
        break;
    }
    return result;
  }

  // After the last bookmark: readBlocks(). Behind a file cut off or damaged before them there are none.
  template <typename OnPicture>
  ReadResult readPictures(OnPicture&& onPicture) {
    if (version < 4 || !isWhole || given != stars) return ReadResult::Ok;
    const ReadResult result = readBlocks(f, stars, std::forward<OnPicture>(onPicture));
    if (result == ReadResult::Unreadable) LOG_ERR("BKM", "Card error behind the bookmarks");
    return result;
  }

 private:
  FsFile f;
  uint8_t version = 0;
  size_t stars = 0;
  bool isWhole = false;
  size_t given = 0;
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
