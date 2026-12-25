#pragma once

#include <HalStorage.h>
#include <Serialization.h>

#include <cstddef>
#include <cstdint>

// Header of `index.bin`, the page offsets the readers of TXT and Markdown files kept until those files became books of
// the EPUB reader. TxtStateMigration finds an old reading place by it. The firmware writes none any more: write() is
// for the tests.
namespace LineIndexHeader {

constexpr uint32_t TXT_MAGIC = 0x54585449;  // "TXTI"
constexpr uint8_t TXT_VERSION = 2;
constexpr uint32_t MD_MAGIC = 0x4D4B4449;  // "MKDI"
constexpr uint8_t MD_VERSION = 12;
// After the header, for each page: its offset in the file, 4 bytes, and in a Markdown file's index 5 more of state.
constexpr size_t TXT_RECORD_BYTES = 4;
constexpr size_t MD_RECORD_BYTES = 9;

struct Fields {
  uint32_t fileSize = 0;
  int32_t viewportWidth = 0;
  int32_t linesPerPage = 0;
  int32_t fontId = 0;
  int32_t sideMargin = 0;
  uint8_t alignment = 0;
  uint32_t pageCount = 0;
};

// magic 4 + version 1 + file size 4 + four int32 + alignment 1
constexpr size_t PAGE_COUNT_OFFSET = 26;
static_assert(PAGE_COUNT_OFFSET == sizeof(uint32_t) + sizeof(uint8_t) + sizeof(Fields::fileSize) +
                                       sizeof(Fields::viewportWidth) + sizeof(Fields::linesPerPage) +
                                       sizeof(Fields::fontId) + sizeof(Fields::sideMargin) + sizeof(Fields::alignment),
              "PAGE_COUNT_OFFSET must match the field order in write()");

inline void write(FsFile& f, uint32_t magic, uint8_t version, const Fields& fields) {
  serialization::writePod(f, magic);
  serialization::writePod(f, version);
  serialization::writePod(f, fields.fileSize);
  serialization::writePod(f, fields.viewportWidth);
  serialization::writePod(f, fields.linesPerPage);
  serialization::writePod(f, fields.fontId);
  serialization::writePod(f, fields.sideMargin);
  serialization::writePod(f, fields.alignment);
  serialization::writePod(f, fields.pageCount);
}

// From the start of f: false unless magic and version match; then the count at PAGE_COUNT_OFFSET.
inline bool readPageCount(FsFile& f, uint32_t magic, uint8_t version, uint32_t& pageCount) {
  if (!f.seek(0)) return false;
  uint32_t fileMagic = 0;
  uint8_t fileVersion = 0;
  serialization::readPod(f, fileMagic);
  serialization::readPod(f, fileVersion);
  if (fileMagic != magic || fileVersion != version) return false;
  if (!f.seek(PAGE_COUNT_OFFSET)) return false;
  uint32_t count = 0;
  serialization::readPod(f, count);
  pageCount = count;
  return true;
}

}  // namespace LineIndexHeader
