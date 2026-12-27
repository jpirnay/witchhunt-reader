#include "BookmarkFile.h"

#include <RecordFile.h>

namespace bookmark_file {

namespace {

// As a bookmark that says nothing, but for the block its XPath has: a walk reads one after the other into it.
void clear(StarAnchor& anchor) {
  std::string xpath = std::move(anchor.xpath);
  xpath.clear();
  anchor = StarAnchor{};
  anchor.xpath = std::move(xpath);
}

// What follows each bookmark from version 3 on (`withOffset`: version 4). A version 3 anchor has no offset: its XPath
// finds the text, once.
ReadResult readStarAnchor(CardIn& f, StarAnchor& anchor, const bool withOffset) {
  if (!readPod(f, anchor.layout) || !readPod(f, anchor.pageCount)) return shortRead(f);
  const ReadResult xpath = readString(f, anchor.xpath, kMaxXPathBytes);
  if (xpath != ReadResult::Ok || !withOffset) return xpath;
  if (!readPod(f, anchor.offsetFormat) || !readPod(f, anchor.offset)) return shortRead(f);
  return ReadResult::Ok;
}

bool writeStarAnchor(CardOut& f, const StarAnchor& anchor) {
  if (!writePod(f, anchor.layout) || !writePod(f, anchor.pageCount)) return false;
  // Never cut (kMaxXPathBytes): one too long is written as none.
  const bool xpath =
      anchor.xpath.size() > kMaxXPathBytes ? writePod(f, uint16_t{0}) : writeString(f, anchor.xpath, kMaxXPathBytes);
  return xpath && writePod(f, anchor.offsetFormat) && writePod(f, anchor.offset);
}

}  // namespace

// ---- Files

bool copyBytes(CardIn& from, CardOut& to, size_t count) {
  uint8_t buffer[256];
  while (count > 0) {
    const size_t bytes = std::min(sizeof(buffer), count);
    if (from.read(buffer, bytes) != static_cast<int>(bytes) || to.write(buffer, bytes) != bytes) return false;
    count -= bytes;
  }
  return true;
}

bool keepDamaged(const std::string& path) {
  CardIn from;
  if (!from.open(path)) return false;
  const size_t bytes = from.available();
  if (bytes == 0) return true;
  for (const char* const suffix : RecordFile::kUnreadSuffixes) {
    const std::string copy = path + suffix;
    switch (Storage.lookUp(copy.c_str())) {
      case HalStorage::Found::Yes:
        continue;
      case HalStorage::Found::Unknown:
        return false;
      case HalStorage::Found::No:
        break;
    }
    const bool isKept = replaceFile("BKM", copy, [&from, bytes](CardOut& to) { return copyBytes(from, to, bytes); });
    LOG_ERR("BKM", "The damaged file %s %s", isKept ? "is kept as" : "could not be kept as", copy.c_str());
    return isKept;
  }
  LOG_ERR("BKM", "Three damaged files are kept already: %s is not", path.c_str());
  return true;
}

// ---- The pictures

ReadResult PictureReader::open(const std::string& path, const uint32_t at, const size_t stars) {
  this->stars = stars;
  left = 0;
  entry.reset();
  isOver = false;
  return f.open(path) && f.seekSet(at) ? ReadResult::Ok : ReadResult::Unreadable;
}

ReadResult PictureReader::read(const size_t star, StarAnchor& anchor) {
  while (!isOver && (!entry || entry->star < star)) {
    if (const ReadResult result = next(); result != ReadResult::Ok) {
      isOver = true;
      entry.reset();
      if (result == ReadResult::Unreadable) return result;
    }
  }
  if (entry && entry->star == star) {
    anchor.picture = entry->picture;
    anchor.pictures = entry->pictures;
  }
  return ReadResult::Ok;
}

ReadResult PictureReader::next() {
  entry.reset();
  for (;;) {
    while (left < kPicturePageBytes) {
      // Bytes a later firmware put behind the entries this one knows.
      if (left > f.available()) return ReadResult::Damaged;
      if (left > 0 && !f.seekCur(static_cast<int64_t>(left))) return ReadResult::Unreadable;
      left = 0;
      if (f.available() == 0) {
        isOver = true;
        return ReadResult::Ok;
      }
      uint8_t kind = 0;
      uint16_t length = 0;
      if (!readPod(f, kind) || !readPod(f, length)) return shortRead(f);
      if (kind == 0) return ReadResult::Damaged;
      if (kind == kPicturePages) {
        left = length;
      } else if (length > f.available()) {
        return ReadResult::Damaged;
      } else if (!f.seekCur(length)) {
        return ReadResult::Unreadable;
      }
    }
    Entry said;
    if (!readPod(f, said)) return shortRead(f);
    left -= kPicturePageBytes;
    if (said.star < stars) {
      entry = said;
      return ReadResult::Ok;
    }
  }
}

// ---- Reading

ReadResult StarReader::open(const std::string& path, const uint32_t picturesAt) {
  FileReplace::recover(path.c_str());
  if (!f.open(path)) {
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
  // A count the file cannot hold is damage, and what it can hold is all there is to read.
  const size_t recordBytes =
      (version >= 2 ? kMinRecordBytes : 2 * sizeof(uint16_t)) + (version >= 4   ? kMinAnchorBytes
                                                                 : version >= 3 ? kMinAnchorBytesV3
                                                                                : 0);
  stars = std::min<size_t>(said, f.available() / recordBytes);
  isWhole = stars == said;
  if (!isWhole) {
    LOG_ERR("BKM", "Damaged bookmarks file: %u said, room for %u", static_cast<unsigned>(said),
            static_cast<unsigned>(stars));
  }
  if (picturesAt == 0) return ReadResult::Ok;
  const ReadResult result = pictures.emplace().open(path, picturesAt, stars);
  if (result != ReadResult::Ok) {
    LOG_ERR("BKM", "Card error behind the bookmarks");
  }
  return result;
}

ReadResult StarReader::next(Bookmark& bookmark, StarAnchor& anchor) {
  clear(anchor);
  ReadResult result = readBookmark(f, bookmark, version >= 2);
  if (result == ReadResult::Ok && version >= 3) result = readStarAnchor(f, anchor, version >= 4);
  if (result == ReadResult::Ok && pictures) result = pictures->read(given, anchor);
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

bool StarReader::goTo(const size_t star, const uint32_t at) {
  given = star;
  return f.seekSet(at);
}

// ---- Writing

StarWriter::StarWriter(CardOut& to, const std::string& path, const size_t expected)
    : to(to),
      expected(expected),
      isOk(writeHeader(expected, false)),
      // Heap: 768 bytes too many for the stack of what calls this; without them each picture goes to the spare file.
      held(new (std::nothrow) uint8_t[kHeldBytes]),
      sparePath(path + ".pictures") {}

StarWriter::~StarWriter() {
  if (!hasSpare) return;
  spare.close();
  Storage.remove(sparePath.c_str());
}

bool StarWriter::writeHeader(const size_t count, const bool again) {
  const uint8_t version = count > kMostOfVersion4 ? kStarsVersion : kStarsVersion - 1;
  const uint8_t header[] = {version, static_cast<uint8_t>(count & 0xFF), static_cast<uint8_t>(count >> 8)};
  return count <= kMostStars &&
         (again ? to.writeOver(0, header, sizeof(header)) : to.write(header, sizeof(header)) == sizeof(header));
}

bool StarWriter::add(const Bookmark& bookmark, const StarAnchor& anchor) {
  isOk = isOk && stars < kMostStars && writeBookmark(to, bookmark) && writeStarAnchor(to, anchor) &&
         (!saysPicture(anchor) || addPicture(anchor));
  if (isOk) ++stars;
  return isOk;
}

bool StarWriter::addPicture(const StarAnchor& anchor) {
  const uint16_t entry[] = {static_cast<uint16_t>(stars), anchor.picture, anchor.pictures};
  static_assert(sizeof(entry) == kPicturePageBytes);
  const bool isFull = heldBytes == kHeldBytes;
  if (held && !isFull) {
    memcpy(held.get() + heldBytes, entry, sizeof(entry));
    heldBytes += sizeof(entry);
    return true;
  }
  if (!hasSpare) hasSpare = Storage.openFileForWrite("BKM", sparePath.c_str(), spare);
  if (!hasSpare) return false;
  if (isFull) {
    if (spare.write(held.get(), heldBytes) != heldBytes) return false;
    spareBytes += heldBytes;
    heldBytes = 0;
    return addPicture(anchor);
  }
  spareBytes += sizeof(entry);
  return spare.write(reinterpret_cast<const uint8_t*>(entry), sizeof(entry)) == sizeof(entry);
}

bool StarWriter::writePictures() {
  size_t bytes = spareBytes + heldBytes;
  if (bytes == 0) return true;
  picturesAt = position();
  size_t left = 0;  // of the block
  const auto put = [&](const uint8_t* const from, const size_t count) {
    if (left == 0) {
      left = std::min<size_t>(bytes, UINT16_MAX / kPicturePageBytes * kPicturePageBytes);
      if (!writePod(to, kPicturePages) || !writePod(to, static_cast<uint16_t>(left))) return false;
    }
    left -= count;
    bytes -= count;
    return to.write(from, count) == count;
  };
  // Entry by entry, so that a block ends with one.
  uint8_t entry[kPicturePageBytes];
  if (hasSpare) {
    CardIn from(kHeldBytes);
    if (!spare.close() || !from.open(sparePath)) return false;
    for (size_t i = 0; i < spareBytes; i += sizeof(entry)) {
      if (!readPod(from, entry) || !put(entry, sizeof(entry))) return false;
    }
  }
  for (size_t i = 0; i < heldBytes; i += sizeof(entry)) {
    if (!put(held.get() + i, sizeof(entry))) return false;
  }
  return true;
}

bool StarWriter::finish() {
  isOk = isOk && writePictures() && (stars == expected || writeHeader(stars, true));
  return isOk;
}

}  // namespace bookmark_file
