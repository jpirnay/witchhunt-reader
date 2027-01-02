#include "LibraryIndexReader.h"

#include <algorithm>
#include <cstring>

#include "LibraryBlob.h"

namespace {

bool fits(const uint32_t offset, const uint64_t length, const uint32_t fileSize) {
  return uint64_t{offset} + length <= fileSize;
}

bool sectionsFit(const library::Header& h, const uint32_t size) {
  return h.bookCount <= library::MAX_BOOKS && h.newCount <= library::NEW_COUNT && h.newCount <= h.bookCount &&
         h.authorCount <= h.bookCount && h.recordsOff >= library::HEADER_WITHOUT_TEXTS &&
         fits(h.recordsOff, uint64_t{h.bookCount} * sizeof(library::BookRecord), size) &&
         fits(h.newOff, uint64_t{h.newCount} * sizeof(uint16_t), size) &&
         fits(h.authorsOff, uint64_t{h.authorCount} * sizeof(library::AuthorRecord), size) &&
         fits(h.authorBooksOff, uint64_t{h.bookCount} * sizeof(uint16_t), size) && fits(h.blobOff, h.blobLen, size) &&
         fits(h.blobOff + h.blobLen, h.textsLen, size);
}

}  // namespace

bool LibraryIndexReader::open(const std::string& path) {
  close();
  attempted = true;
  if (!Storage.openFileForRead("LIB", path, file)) return false;
  library::Header h{};
  const auto size = static_cast<uint32_t>(file.fileSize());
  // One without search texts may end before the field that says how long those are.
  const bool read = readDirect(0, &h, std::min<size_t>(sizeof(h), size));
  if (h.searchText == 0) h.textsLen = 0;
  if (!read || size < library::HEADER_WITHOUT_TEXTS || std::memcmp(h.magic, library::MAGIC, sizeof(h.magic)) != 0 ||
      h.version != library::VERSION || !sectionsFit(h, size)) {
    close();
    return false;
  }
  hdr = h;
  fileSize = size;
  windowFill = 0;
  opened = true;
  return true;
}

void LibraryIndexReader::close() {
  if (attempted) file.close();
  attempted = false;
  opened = false;
  hdr = {};
  fileSize = 0;
  windowFill = 0;
}

void LibraryIndexReader::setReadWindow(uint8_t* buffer, const size_t size) {
  window = buffer;
  windowCap = buffer != nullptr ? size : 0;
  windowFill = 0;
}

bool LibraryIndexReader::readDirect(const uint32_t offset, void* out, const size_t len) {
  return file.seek(offset) && library::readExact(file, out, len);
}

bool LibraryIndexReader::readAt(const uint32_t offset, void* out, const size_t len) {
  if (len == 0) return true;
  if (len > windowCap) return readDirect(offset, out, len);
  if (offset < windowStart || uint64_t{offset} + len > uint64_t{windowStart} + windowFill) {
    if (offset >= fileSize) return false;
    const size_t want = std::min<size_t>(windowCap, fileSize - offset);
    windowFill = 0;
    if (want < len || !readDirect(offset, window, want)) return false;
    windowStart = offset;
    windowFill = want;
  }
  std::memcpy(out, window + (offset - windowStart), len);
  return true;
}

bool LibraryIndexReader::book(const uint16_t index, library::BookRecord& out) {
  if (!opened || index >= hdr.bookCount) return false;
  return readAt(hdr.recordsOff + uint32_t{index} * sizeof(library::BookRecord), &out, sizeof(out));
}

bool LibraryIndexReader::newBook(const uint16_t rank, uint16_t& recordIndex) {
  if (!opened || rank >= hdr.newCount) return false;
  return readAt(hdr.newOff + uint32_t{rank} * sizeof(uint16_t), &recordIndex, sizeof(recordIndex)) &&
         recordIndex < hdr.bookCount;
}

bool LibraryIndexReader::author(const uint16_t index, library::AuthorRecord& out) {
  if (!opened || index >= hdr.authorCount) return false;
  return readAt(hdr.authorsOff + uint32_t{index} * sizeof(library::AuthorRecord), &out, sizeof(out));
}

bool LibraryIndexReader::authors(const uint16_t first, const uint16_t count, library::AuthorRecord* out) {
  if (!opened || uint32_t{first} + count > hdr.authorCount) return false;
  return readDirect(hdr.authorsOff + uint32_t{first} * sizeof(library::AuthorRecord), out,
                    count * sizeof(library::AuthorRecord));
}

bool LibraryIndexReader::authorBook(const uint32_t slot, uint16_t& recordIndex) {
  if (!opened || slot >= hdr.bookCount) return false;
  return readAt(hdr.authorBooksOff + slot * sizeof(uint16_t), &recordIndex, sizeof(recordIndex)) &&
         recordIndex < hdr.bookCount;
}

bool LibraryIndexReader::blobString(const uint32_t offset, std::string& out) {
  uint16_t len = 0;
  if (!opened || uint64_t{offset} + sizeof(len) > hdr.blobLen) return false;
  if (!readAt(hdr.blobOff + offset, &len, sizeof(len))) return false;
  if (len > library::MAX_STRING || uint64_t{offset} + sizeof(len) + len > hdr.blobLen) return false;
  out.resize(len);
  return readAt(hdr.blobOff + offset + sizeof(len), len > 0 ? &out[0] : nullptr, len);
}

bool LibraryIndexReader::searchText(uint32_t& offset, library::SearchTextEntry& entry, std::string& text) {
  text.clear();
  if (!hasSearchTexts() || !readAt(offset, &entry, sizeof(entry))) return false;
  const uint16_t length = entry.length == library::TEXT_PENDING_LENGTH ? 0 : entry.length;
  if (length > library::MAX_SEARCH_TEXT) return false;
  text.resize(length);
  if (!readAt(offset + sizeof(entry), text.data(), length)) return false;
  offset += sizeof(entry) + length;
  return true;
}

bool LibraryIndexReader::authorName(const library::AuthorRecord& author, std::string& name, std::string* filing) {
  if (!blobString(author.nameOff, name)) return false;
  return filing == nullptr ||
         blobString(author.nameOff + sizeof(uint16_t) + static_cast<uint32_t>(name.size()), *filing);
}
