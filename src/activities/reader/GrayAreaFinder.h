#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

// Whether a 2-bit XTC page has a gray area, from its rows of gray marks (1 bit per pixel) as they pass by: a square of
// 64 by 64 pixels that is at least half gray. Such a page goes out like one with a picture
// (ReaderUtils::pictureRefreshMode). Anti-aliased text stays below: in four levels, at sizes from 16 px, the fullest
// square is 29 % gray in small CJK and 15 % in Latin script. Apart from the reader so the host can test it.
class GrayAreaFinder {
 public:
  void addRow(const uint8_t* const marks, const int pixels) {
    const int bytes = std::min<int>((pixels + 7) / 8, MAX_BYTES);
    for (int i = 0; i < bytes; i += 4) {
      uint32_t word = 0;
      memcpy(&word, marks + i, std::min(4, bytes - i));
      if (word != 0) squares_[i / SQUARE_BYTES] += static_cast<uint16_t>(__builtin_popcount(word));
    }
    if (++rows_ < SQUARE) return;
    found_ = found();
    squares_.fill(0);
    rows_ = 0;
  }

  bool found() const {
    return found_ || std::any_of(squares_.begin(), squares_.end(),
                                 [](const uint16_t gray) { return gray >= SQUARE * SQUARE / 2; });
  }

 private:
  static constexpr int SQUARE = 64;
  static constexpr int SQUARE_BYTES = SQUARE / 8;
  static constexpr int MAX_BYTES = 960 / 8;

  std::array<uint16_t, MAX_BYTES / SQUARE_BYTES> squares_{};
  int rows_ = 0;
  bool found_ = false;
};
