#pragma once

#include <cstdint>

// What the reading statistics count, as the settings rows choose it (activities/settings/ReadingStatsLimitOption.h).
// The settings file keeps the option, not the seconds: append new values, never reorder.
//
// Minimum Session Time (#1084): a sitting shorter than this is no session. The book the device reopens at boot and is
// left a few seconds later, a book opened to look something up: its time, pages, progress, day and "last read" all stay
// out, so the time-to-finish estimate still pairs a book's time with its progress. Idea from CrossInk d4f644eb3 (Julia
// Nguyen), which counts a session from 60 s; here the reader picks the floor.
//
// Idle Time Threshold (#84): the most one page counts. Past it the book is lying open, not being read. The name and its
// range, 30 s to 10 min, are CrossInk's (066ed891d, Julia Nguyen). CrossInk leaves a longer page out whole; here it
// counts up to the threshold, as the fixed 90 s cap did before it was a setting, and 90 s stays the default.
namespace ReadingStatsLimits {

inline constexpr uint16_t MIN_SESSION_SECONDS[] = {0, 10, 30, 60, 120};
inline constexpr uint8_t MIN_SESSION_COUNT = sizeof(MIN_SESSION_SECONDS) / sizeof(MIN_SESSION_SECONDS[0]);
inline constexpr uint8_t MIN_SESSION_DEFAULT = 2;  // 30 s

inline constexpr uint16_t IDLE_TIME_THRESHOLD_SECONDS[] = {30, 60, 90, 120, 300, 600};
inline constexpr uint8_t IDLE_TIME_THRESHOLD_COUNT =
    sizeof(IDLE_TIME_THRESHOLD_SECONDS) / sizeof(IDLE_TIME_THRESHOLD_SECONDS[0]);
inline constexpr uint8_t IDLE_TIME_THRESHOLD_DEFAULT = 2;  // 90 s

// An option past the table (a hand-edited settings file) reads as the default.
constexpr uint16_t minSessionSeconds(const uint8_t option) {
  return MIN_SESSION_SECONDS[option < MIN_SESSION_COUNT ? option : MIN_SESSION_DEFAULT];
}
constexpr uint16_t idleTimeThresholdSeconds(const uint8_t option) {
  return IDLE_TIME_THRESHOLD_SECONDS[option < IDLE_TIME_THRESHOLD_COUNT ? option : IDLE_TIME_THRESHOLD_DEFAULT];
}

}  // namespace ReadingStatsLimits
