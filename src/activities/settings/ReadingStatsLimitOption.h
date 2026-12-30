#pragma once

#include <I18n.h>

#include <string>

#include "CrossPointSettings.h"
#include "ReadingStatsLimits.h"
#include "SettingInfo.h"

// The rows that decide what the reading statistics count (ReadingStatsLimits.h has what each does). One builder for
// the settings list, which the device's System tab, the web page and settings.json all read; built here so the host
// can check what persists them (test/reading_stats_limits).
namespace ReadingStatsLimitOption {

// "Off", "10 s", "2 min": in the units the sleep timer and the automatic page turn already show.
inline std::string durationLabel(const uint16_t seconds) {
  if (seconds == 0) return tr(STR_OFF);
  if (seconds % 60 == 0) return std::to_string(seconds / 60) + tr(STR_MIN_SUFFIX);
  return std::to_string(seconds) + tr(STR_SECONDS_SUFFIX);
}

inline SettingInfo minSessionRow() {
  auto row = SettingInfo::Enum(StrId::STR_MIN_SESSION_TIME, &CrossPointSettings::minSessionTime, {}, "minSessionTime",
                               StrId::STR_CAT_SYSTEM);
  row.withDynamicOptions([](const void*) -> uint16_t { return ReadingStatsLimits::MIN_SESSION_COUNT; },
                         [](const void*, const uint16_t option) {
                           return durationLabel(ReadingStatsLimits::minSessionSeconds(option));
                         })
      .withSelectorActivity();
  return row;
}

inline SettingInfo idleTimeThresholdRow() {
  auto row = SettingInfo::Enum(StrId::STR_IDLE_TIME_THRESHOLD, &CrossPointSettings::idleTimeThreshold, {},
                               "idleTimeThreshold", StrId::STR_CAT_SYSTEM);
  row.withDynamicOptions([](const void*) -> uint16_t { return ReadingStatsLimits::IDLE_TIME_THRESHOLD_COUNT; },
                         [](const void*, const uint16_t option) {
                           return durationLabel(ReadingStatsLimits::idleTimeThresholdSeconds(option));
                         })
      .withSelectorActivity();
  return row;
}

}  // namespace ReadingStatsLimitOption
