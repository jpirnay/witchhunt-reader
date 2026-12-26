#pragma once

#include <TxtHeading.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "MdLine.h"

// A Markdown file, or a range of it, as lines. One longer than the buffer comes in pieces, the first of which says what
// block it is. The scan and the writer read through this both, so that they cut a long line in the same places.
// Where a line's start fills the buffer its padding goes (mdWithoutPadding): the header of a table is as wide as the
// widest cells below it, and has to come whole.
// 2 KB: a member of what is allocated.
class MdLines {
 public:
  static constexpr size_t kBytes = 2048;

  struct Piece {
    std::string_view text;  // valid UTF-8, without the line end; good for the call only
    uint32_t begin = 0;     // in the file
    bool first = false;
    bool last = false;
  };

  // `begin` is where in the file the first byte is.
  explicit MdLines(const uint32_t begin) : begin_(begin), offset_(begin) {}

  // A codepoint as TxtUtf8 hands it out, and the bytes it took. Calls onPiece(const Piece&) for what it completes.
  // `inCode`: in a block of code no space is padding.
  template <typename OnPiece>
  void push(uint32_t cp, uint8_t bytes, bool inCode, OnPiece&& onPiece);
  // The text ends here, with or without a line end.
  template <typename OnPiece>
  void finish(OnPiece&& onPiece);

 private:
  // Less room than this is not worth going on for: each time the whole buffer is looked through.
  static constexpr size_t kMinRoom = kBytes / 8;

  void restart(const uint32_t begin) {
    begin_ = begin;
    length_ = 0;
    space_ = 0;
    first_ = true;
    open_ = false;
  }

  std::array<char, kBytes> buffer_{};
  size_t length_ = 0;
  uint32_t begin_;            // of what the buffer holds
  uint32_t offset_;           // of the next codepoint
  size_t space_ = 0;          // after the last space in the buffer, 0 for none
  uint32_t spaceOffset_ = 0;  // the same place in the file
  bool first_ = true;         // the buffer holds a line's start
  bool open_ = false;         // a line has begun
  bool afterCr_ = false;
};

template <typename OnPiece>
void MdLines::push(uint32_t cp, const uint8_t bytes, const bool inCode, OnPiece&& onPiece) {
  const uint32_t start = offset_;
  offset_ += bytes;
  // A line ends at LF, CR or CR LF.
  const bool lineFeedOfCr = afterCr_ && cp == '\n';
  afterCr_ = cp == '\r';
  if (lineFeedOfCr) {
    begin_ = offset_;
    return;
  }
  if (cp == '\n' || cp == '\r') {
    onPiece(Piece{{buffer_.data(), length_}, begin_, first_, true});
    restart(offset_);
    return;
  }
  open_ = true;
  // The section build stops at a NUL, and a byte order mark is no text wherever it is.
  if (cp == 0 || cp == 0xFEFF) return;
  cp = txtShown(cp);
  char encoded[4];
  const size_t length = txtEncode(cp, encoded);
  bool isFull = length_ + length > kBytes;
  if (isFull && first_ && !inCode) {
    length_ = mdWithoutPadding(buffer_.data(), length_, space_);
    isFull = length_ + kMinRoom > kBytes;
  }
  if (isFull) {
    // After a space, but not one near the start: the first piece says what the line is, and has to hold some of it.
    const bool atSpace = space_ > kBytes / 2;
    const size_t cut = atSpace ? space_ : length_;
    onPiece(Piece{{buffer_.data(), cut}, begin_, first_, false});
    begin_ = atSpace ? spaceOffset_ : start;
    first_ = false;
    length_ -= cut;
    memmove(buffer_.data(), buffer_.data() + cut, length_);
    space_ = 0;
  }
  memcpy(buffer_.data() + length_, encoded, length);
  length_ += length;
  if (cp == ' ' || cp == '\t') {
    space_ = length_;
    spaceOffset_ = offset_;
  }
}

template <typename OnPiece>
void MdLines::finish(OnPiece&& onPiece) {
  if (open_) onPiece(Piece{{buffer_.data(), length_}, begin_, first_, true});
  restart(offset_);
}
