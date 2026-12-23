#pragma once

#include <cstdint>

// UTF-8 of a text file read in chunks of any size: takes a byte at a time and hands out codepoints. Unlike
// utf8NextCodepoint() it needs no terminated string, keeps a sequence a chunk cuts, and refuses what is not UTF-8
// (overlong forms, surrogates, codepoints past U+10FFFF), so what a TXT is written on as is always valid.
class TxtUtf8 {
 public:
  static constexpr uint32_t kBad = 0xFFFFFFFF;

  // Calls emit(codepoint, bytes) for what `byte` completes: nothing, one codepoint, or a cut sequence (kBad) and then
  // the codepoint `byte` is by itself. The `bytes` of all calls add up to the bytes pushed.
  template <typename Emit>
  void push(const uint8_t byte, Emit&& emit) {
    if (need_ != 0) {
      if (byte >= low_ && byte <= high_) {
        cp_ = (cp_ << 6) | (byte & 0x3F);
        have_++;
        low_ = 0x80;
        high_ = 0xBF;
        if (have_ < need_) return;
        const uint8_t bytes = have_;
        need_ = have_ = 0;
        emit(cp_, bytes);
        return;
      }
      finish(emit);
    }
    if (byte < 0x80) {
      emit(static_cast<uint32_t>(byte), uint8_t{1});
    } else if (byte >= 0xC2 && byte <= 0xDF) {
      begin(2, byte & 0x1F, 0x80, 0xBF);
    } else if (byte >= 0xE0 && byte <= 0xEF) {
      begin(3, byte & 0x0F, byte == 0xE0 ? 0xA0 : 0x80, byte == 0xED ? 0x9F : 0xBF);
    } else if (byte >= 0xF0 && byte <= 0xF4) {
      begin(4, byte & 0x07, byte == 0xF0 ? 0x90 : 0x80, byte == 0xF4 ? 0x8F : 0xBF);
    } else {
      emit(kBad, uint8_t{1});
    }
  }

  // The text ends here: a sequence still open is a bad one.
  template <typename Emit>
  void finish(Emit&& emit) {
    if (need_ == 0) return;
    const uint8_t bytes = have_;
    need_ = have_ = 0;
    emit(kBad, bytes);
  }

 private:
  void begin(const uint8_t need, const uint32_t bits, const uint8_t low, const uint8_t high) {
    need_ = need;
    have_ = 1;
    cp_ = bits;
    low_ = low;
    high_ = high;
  }

  uint32_t cp_ = 0;
  uint8_t need_ = 0;  // bytes of the open sequence, 0 when none is open
  uint8_t have_ = 0;
  uint8_t low_ = 0;  // what its next byte may be
  uint8_t high_ = 0;
};
