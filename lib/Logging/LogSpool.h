#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

/// Log lines on their way to the card (LOG_TO_CARD, src/CardLog.h). Any task logs, also one that holds the card's or
/// the SPI bus's lock, so a log call only copies its line in here and the loop task writes the lines out later.
/// Not locked itself: the logger's mutex covers push() and take(). A line that does not fit is dropped whole and
/// counted, and the count stands in the log where the lines are missing. Pure, so it is host-tested.
template <size_t N>
class LogSpool {
 public:
  bool push(const char* line, const size_t len) {
    char note[32];
    size_t noteLen = 0;
    if (lost_ != 0) {
      const int n = snprintf(note, sizeof(note), "-- %lu lines lost --\n", static_cast<unsigned long>(lost_));
      noteLen = n > 0 ? static_cast<size_t>(n) : 0;
    }
    if (len == 0 || noteLen + len > N - used_) {
      if (len != 0) ++lost_;
      return false;
    }
    copyIn(note, noteLen);
    copyIn(line, len);
    lost_ = 0;
    return true;
  }

  /// Moves up to `cap` bytes, oldest first, to `out`; how many.
  size_t take(char* out, const size_t cap) {
    const size_t len = used_ < cap ? used_ : cap;
    const size_t first = len < N - head_ ? len : N - head_;
    memcpy(out, buf_ + head_, first);
    memcpy(out + first, buf_, len - first);
    head_ = (head_ + len) % N;
    used_ -= len;
    return len;
  }

  size_t size() const { return used_; }

 private:
  void copyIn(const char* data, const size_t len) {
    const size_t at = (head_ + used_) % N;
    const size_t first = len < N - at ? len : N - at;
    memcpy(buf_ + at, data, first);
    memcpy(buf_, data + first, len - first);
    used_ += len;
  }

  char buf_[N] = {};
  size_t head_ = 0;
  size_t used_ = 0;
  uint32_t lost_ = 0;
};
