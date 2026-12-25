#pragma once

#include <cstdint>
#include <string_view>

// What a text format makes of a file, for the book class that reads it (TextBook). A format has a scan, one pass that
// says where the book's spines begin, what its headings are and what language it is in, and a writer, which makes HTML
// of a range of the file.

// The bytes [begin, end) of the file. Each spine begins where the one before ends; the last ends with the text.
struct TextSpine {
  uint32_t begin = 0;
  uint32_t end = 0;
  uint16_t state = 0;  // what the writer has to know of the range's start, in the format's own terms
};

struct TextHeading {
  uint32_t offset = 0;     // in the file
  uint8_t rank = 0;        // 0 is the widest a format has
  std::string_view title;  // good for the call only
};

// How many ranks a format may have.
inline constexpr uint8_t kTextRanks = 6;

// Takes both in the order of the text, a heading before the spine it is in. False stops the scan.
class TextScanSink {
 public:
  virtual ~TextScanSink() = default;
  virtual bool onHeading(const TextHeading& heading) = 0;
  virtual bool onSpine(const TextSpine& spine) = 0;
};
