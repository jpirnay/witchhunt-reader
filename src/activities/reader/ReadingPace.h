#pragma once

#include <algorithm>
#include <cstdint>

// How fast the reader gets through this book, for the status bar's time left. Counted against the book's text (the
// bytes of its chapter files), not against pages, so a change of font size or margins does not change it, and a page of
// a chapter file is taken for its even share of the file.
//
// It starts from the pace the reading statistics hold for the book (startFrom), the one Home's "~45m" on a cover goes
// by, and the pages read since the book was opened take over from it one by one. Without statistics it is known once a
// few pages have been read.
//
// The idea of a time left in the status bar, and of leaving out pages that were only flipped past: lector PRs #283 and
// #681, by kiokonaki. The code is our own.
class ReadingPace {
 public:
  // A page left sooner was flipped past.
  static constexpr uint32_t kShortestPageMs = 3000;
  // Without statistics: as many pages until there is a pace.
  static constexpr uint8_t kPagesNeeded = 3;
  // As many pages until the statistics' pace no longer counts.
  static constexpr uint8_t kPagesToTakeOver = 8;
  // About as many pages the pace is the mean of; those before them fade.
  static constexpr uint8_t kPagesRemembered = 32;

  // The book's pace so far: `seconds` spent on `bytes` of its text. Either 0: not known.
  void startFrom(const uint32_t seconds, const uint64_t bytes) {
    before_ = bytes == 0 ? 0 : clamped(static_cast<uint64_t>(seconds) * 1000 * kUnit / bytes);
  }

  // A page with `bytes` of text was on screen for `ms`, of which at most `longestMs` count: past that the book was
  // lying open (the statistics' Idle Time Threshold).
  void pageRead(const uint32_t ms, const uint32_t bytes, const uint32_t longestMs) {
    if (ms < kShortestPageMs || bytes == 0) return;
    if (pages_ == kPagesRemembered) {
      ms_ -= ms_ / kPagesRemembered;
      bytes_ -= bytes_ / kPagesRemembered;
    } else {
      ++pages_;
    }
    ms_ += std::min(ms, longestMs);
    bytes_ += bytes;
  }

  // The time `bytes` of text will take, in seconds; 0 while no pace is known.
  [[nodiscard]] uint32_t secondsFor(const uint64_t bytes) const {
    const uint64_t pace = msPerUnit();
    if (pace == 0) return 0;
    const uint64_t seconds = (bytes * pace / kUnit + 500) / 1000;
    return static_cast<uint32_t>(std::clamp<uint64_t>(seconds, 1, UINT32_MAX));
  }

 private:
  static constexpr uint32_t kUnit = 1024;  // the pace is kept in ms per this many bytes

  static uint32_t clamped(const uint64_t pace) { return static_cast<uint32_t>(std::min<uint64_t>(pace, UINT32_MAX)); }

  [[nodiscard]] uint32_t msPerUnit() const {
    const uint32_t now = bytes_ == 0 ? 0 : clamped(ms_ * kUnit / bytes_);
    if (before_ == 0) return pages_ >= kPagesNeeded ? now : 0;
    const uint64_t weight = std::min(pages_, kPagesToTakeOver);
    return static_cast<uint32_t>((weight * now + (kPagesToTakeOver - weight) * before_) / kPagesToTakeOver);
  }

  uint32_t before_ = 0;  // the statistics' pace; 0: none
  uint64_t ms_ = 0;
  uint64_t bytes_ = 0;
  uint8_t pages_ = 0;
};
