#pragma once

#include <HalStorage.h>
#include <HeapFit.h>
#include <Logging.h>
#include <MdHeadingScan.h>
#include <Serialization.h>

#include <cstdint>
#include <vector>

// The headings as index.bin keeps them, after the page records, so a cached open does not read the whole file to
// find them. pageIndex is not stored: it follows from the page offsets.
namespace MdHeadingRecords {

constexpr uint32_t MAX_HEADINGS = 65535;
// A record without a title: u32 offset, u8 level, u16 length.
constexpr size_t MIN_RECORD_BYTES = 7;

// u32 count; per heading: u32 offset, u8 level, u16 title length, the title's bytes.
inline void write(FsFile& f, const std::vector<MdHeading>& headings) {
  serialization::writePod(f, static_cast<uint32_t>(headings.size()));
  for (const MdHeading& h : headings) {
    serialization::writePod(f, static_cast<uint32_t>(h.offset));
    serialization::writePod(f, static_cast<uint8_t>(h.level));
    serialization::writePod(f, static_cast<uint16_t>(h.title.size()));
    if (!h.title.empty()) {
      f.write(h.title.data(), h.title.size());
    }
  }
}

namespace detail {
// serialization::readPod ignores a short read; a truncated cache must fail instead.
template <typename T>
bool readExact(FsFile& f, T& value) {
  return f.read(&value, sizeof(T)) == static_cast<int>(sizeof(T));
}
}  // namespace detail

// Replaces `headings`. False on a short read, a count over MAX_HEADINGS, a level outside 1-3, or a title longer than
// MdHeadingScan::MAX_SCANNED_LINE; `headings` is then empty.
inline bool read(FsFile& f, std::vector<MdHeading>& headings) {
  headings.clear();
  uint32_t count = 0;
  if (!detail::readExact(f, count)) {
    LOG_ERR("MDR", "Heading records: short read of the count");
    return false;
  }
  if (count > MAX_HEADINGS) {
    LOG_ERR("MDR", "Heading records: count %u over the cap", count);
    return false;
  }
  // The count is data: a damaged tail must make read() return false, not abort in a reserve that does not fit.
  const size_t left = f.size() > f.position() ? f.size() - f.position() : 0;
  if (static_cast<size_t>(count) > left / MIN_RECORD_BYTES) {
    LOG_ERR("MDR", "Heading records: count %u cannot fit in the %u bytes left", count, static_cast<unsigned>(left));
    return false;
  }
  // One reserve, asked of HeapFit first, so push_back below never grows the vector (a growth could abort).
  if (!heapReserveFor(headings, count)) {
    LOG_ERR("MDR", "Heading records: no room for %u headings", count);
    return false;
  }
  for (uint32_t i = 0; i < count; i++) {
    MdHeading h;
    uint32_t offset = 0;
    uint8_t level = 0;
    uint16_t length = 0;
    if (!detail::readExact(f, offset) || !detail::readExact(f, level) || !detail::readExact(f, length)) {
      LOG_ERR("MDR", "Heading records: short read in record %u", i);
      headings.clear();
      return false;
    }
    if (level < 1 || level > 3 || length > MdHeadingScan::MAX_SCANNED_LINE) {
      LOG_ERR("MDR", "Heading records: bad level %u or title length %u in record %u", level, length, i);
      headings.clear();
      return false;
    }
    h.offset = offset;
    h.level = level;
    if (length > 0 && !heapHasBlockFor(static_cast<size_t>(length) + 1)) {
      LOG_ERR("MDR", "Heading records: no room for a %u-byte title", length);
      headings.clear();
      return false;
    }
    h.title.resize(length);
    if (length > 0 && f.read(h.title.data(), length) != static_cast<int>(length)) {
      LOG_ERR("MDR", "Heading records: short read of the title in record %u", i);
      headings.clear();
      return false;
    }
    headings.push_back(std::move(h));
  }
  return true;
}

}  // namespace MdHeadingRecords
