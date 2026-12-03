#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct MdHeading {
  size_t offset = 0;  // where the heading's line starts in the file
  int level = 1;      // 1-3; "####" and deeper count as 3
  std::string title;
  int pageIndex = -1;  // MdReaderActivity::assignHeadingPageNumbers()
  bool operator==(const MdHeading&) const = default;
};

// Finds the Markdown headings of a file that arrives in pieces of any size, so the same scan serves a whole-file read
// and the sliced page-index build. Only a line's first MAX_SCANNED_LINE bytes are kept: a heading is short, and a
// line of the whole file would otherwise sit in RAM.
class MdHeadingScan {
 public:
  static constexpr size_t MAX_SCANNED_LINE = 1024;

  explicit MdHeadingScan(std::vector<MdHeading>& out) : out_(out) {}

  // The file's bytes [offset, offset + len), in order. A gap between pieces (a page whose next offset passes its
  // buffer) continues the open line; `offset` is read only where a line begins.
  void feed(const uint8_t* bytes, size_t len, size_t offset);
  // The file ended: scan a last line that has no '\n'.
  void finish();
  // A new build: drop the open line and the code-block state. Leaves `out` alone.
  void reset();

 private:
  void endLine();

  std::vector<MdHeading>& out_;
  std::string line_;
  size_t lineStart_ = 0;
  bool open_ = false;       // bytes of a line have arrived and its end has not
  bool truncated_ = false;  // bytes past MAX_SCANNED_LINE were dropped from line_
  bool inCodeBlock_ = false;
};
