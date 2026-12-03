#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

// Where a TXT or Markdown reader reopens. The 7-byte progress.bin record carries the byte offset of the page, which
// lands on the same text under any font, margin or orientation; a page number does not survive such a change.
struct LineReadTarget {
  enum class Kind : uint8_t { Offset, Page };
  Kind kind = Kind::Offset;
  uint32_t value = 0;

  static LineReadTarget atOffset(uint32_t byteOffset) { return {Kind::Offset, byteOffset}; }
  static LineReadTarget atPage(uint32_t page) { return {Kind::Page, page}; }

  // progress.bin's first n bytes: 7 or more with the offset inside the file -> the offset; 2 to 6, or an offset at or
  // past the end -> the page; fewer than 2 -> offset 0.
  static LineReadTarget fromProgress(const uint8_t* data, size_t n, size_t fileSize) {
    if (n < 2) return atOffset(0);
    const uint32_t page = static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8);
    if (n >= 7) {
      uint32_t offset;
      memcpy(&offset, data + 2, sizeof(offset));  // little-endian on every target
      if (offset < fileSize) return atOffset(offset);
    }
    return atPage(page);
  }
};

// The page that holds `target`, or -1 while the index does not cover it. An offset is covered once the build has
// passed it (cursor > offset) or is complete: the last page starting at or before it. A page is covered once laid
// out (page < pageOffsets.size()) or when the build is complete (then clamped to the last page). An empty complete
// index gives 0.
inline int resolveReadTarget(const LineReadTarget& target, const std::vector<size_t>& pageOffsets, size_t cursor,
                             bool complete) {
  switch (target.kind) {
    case LineReadTarget::Kind::Offset: {
      if (!complete && cursor <= target.value) return -1;
      // First page starting after the offset; the one before it holds the offset.
      const auto after = std::upper_bound(pageOffsets.begin(), pageOffsets.end(), static_cast<size_t>(target.value));
      return after == pageOffsets.begin() ? 0 : static_cast<int>(after - pageOffsets.begin()) - 1;
    }
    case LineReadTarget::Kind::Page:
      if (target.value < pageOffsets.size()) return static_cast<int>(target.value);
      if (!complete) return -1;
      return pageOffsets.empty() ? 0 : static_cast<int>(pageOffsets.size()) - 1;
  }
  return 0;
}
