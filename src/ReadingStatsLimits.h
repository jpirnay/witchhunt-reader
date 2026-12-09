#pragma once

#include <cstdint>

// What the reading statistics count, as the settings rows choose it (activities/settings/ReadingStatsLimitOption.h).
// The settings file keeps the option, not the seconds: append new values, never reorder.
//
// Minimum Session Time (#1084): a sitting shorter than this is no session. The book the device reopens at boot and is
// left a few seconds later, a book opened to look something up: its time, pages, progress, day and "last read" all stay
// out, so the time-to-finish estimate still pairs a book's time with its progress. Idea from CrossInk d4f644eb3 (Julia
// Nguyen), which counts a session from 60 s; here the reader picks the floor.
namespace ReadingStatsLimits {

inline constexpr uint16_t MIN_SESSION_SECONDS[] = {0, 10, 30, 60, 120};
inline constexpr uint8_t MIN_SESSION_COUNT = sizeof(MIN_SESSION_SECONDS) / sizeof(MIN_SESSION_SECONDS[0]);
inline constexpr uint8_t MIN_SESSION_DEFAULT = 2;  // 30 s

// An option past the table (a hand-edited settings file) reads as the default.
constexpr uint16_t minSessionSeconds(const uint8_t option) {
  return MIN_SESSION_SECONDS[option < MIN_SESSION_COUNT ? option : MIN_SESSION_DEFAULT];
}

}  // namespace ReadingStatsLimits
