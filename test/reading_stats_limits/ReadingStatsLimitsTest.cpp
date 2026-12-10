// What the reading statistics count (ReadingStatsLimits.h), and the settings rows that choose them
// (ReadingStatsLimitOption.h).
#include <gtest/gtest.h>

#include "CrossPointSettings.h"
#include "ReadingStatsLimits.h"
#include "activities/settings/ReadingStatsLimitOption.h"

// SettingInfo's inline accessors reference SETTINGS and I18N. Same definitions as test/dark_mode: the real settings
// type, and the generated English blob.
CrossPointSettings CrossPointSettings::instance;

I18n& I18n::getInstance() {
  static I18n instance;
  return instance;
}

const char* I18n::get(const StrId id) const { return _active.data + _active.offsets[static_cast<uint16_t>(id)]; }

namespace {

using S = CrossPointSettings;
namespace L = ReadingStatsLimits;

}  // namespace

TEST(ReadingStatsLimits, TheMinimumSessionTimeIs30sByDefault) {
  EXPECT_EQ(L::minSessionSeconds(L::MIN_SESSION_DEFAULT), 30u);
  EXPECT_EQ(L::minSessionSeconds(S::getInstance().minSessionTime), 30u) << "a new install, and one upgrading";
}

TEST(ReadingStatsLimits, TheMinimumSessionTimeCanBeOff) { EXPECT_EQ(L::minSessionSeconds(0), 0u); }

// A settings file edited by hand can hold any number: past the table it is the default, not a read past the end.
TEST(ReadingStatsLimits, AnOptionPastTheTableReadsAsTheDefault) {
  EXPECT_EQ(L::minSessionSeconds(L::MIN_SESSION_COUNT), 30u);
  EXPECT_EQ(L::minSessionSeconds(255), 30u);
}

// JsonSettingsIO saves and loads every keyed row of the settings list by its key, an enum bounded by its option count.
TEST(ReadingStatsLimits, TheMinimumSessionRowPersistsTheField) {
  const SettingInfo row = ReadingStatsLimitOption::minSessionRow();
  ASSERT_NE(row.key, nullptr);
  EXPECT_STREQ(row.key, "minSessionTime");
  EXPECT_EQ(row.type, SettingType::ENUM);
  EXPECT_EQ(row.valuePtr, &CrossPointSettings::minSessionTime);
  EXPECT_EQ(row.category, StrId::STR_CAT_SYSTEM);
  EXPECT_EQ(row.nameId, StrId::STR_MIN_SESSION_TIME);
  EXPECT_EQ(row.getEnumOptionCount(), L::MIN_SESSION_COUNT);
  EXPECT_TRUE(row.usesSelectorActivity);
}

TEST(ReadingStatsLimits, TheMinimumSessionOptionsReadAsDurations) {
  const SettingInfo row = ReadingStatsLimitOption::minSessionRow();
  EXPECT_EQ(row.getEnumOptionLabel(0), "Off");
  EXPECT_EQ(row.getEnumOptionLabel(1), "10 s");
  EXPECT_EQ(row.getEnumOptionLabel(2), "30 s");
  EXPECT_EQ(row.getEnumOptionLabel(3), "1 min");
  EXPECT_EQ(row.getEnumOptionLabel(4), "2 min");
}

// 90 s, the fixed cap before it was a setting: no install counts differently until its reader chooses to.
TEST(ReadingStatsLimits, TheIdleTimeThresholdIs90sByDefault) {
  EXPECT_EQ(L::idleTimeThresholdSeconds(L::IDLE_TIME_THRESHOLD_DEFAULT), 90u);
  EXPECT_EQ(L::idleTimeThresholdSeconds(S::getInstance().idleTimeThreshold), 90u);
}

// CrossInk's range, 30 s to 10 min. Never zero: a page that counted nothing would count no reading at all.
TEST(ReadingStatsLimits, TheIdleTimeThresholdRunsFrom30sTo10min) {
  EXPECT_EQ(L::idleTimeThresholdSeconds(0), 30u);
  EXPECT_EQ(L::idleTimeThresholdSeconds(L::IDLE_TIME_THRESHOLD_COUNT - 1), 600u);
  for (uint8_t option = 0; option < L::IDLE_TIME_THRESHOLD_COUNT; ++option) {
    EXPECT_GT(L::idleTimeThresholdSeconds(option), 0u) << int(option);
  }
  EXPECT_EQ(L::idleTimeThresholdSeconds(L::IDLE_TIME_THRESHOLD_COUNT), 90u) << "past the table: the default";
}

TEST(ReadingStatsLimits, TheIdleTimeThresholdRowPersistsTheField) {
  const SettingInfo row = ReadingStatsLimitOption::idleTimeThresholdRow();
  ASSERT_NE(row.key, nullptr);
  EXPECT_STREQ(row.key, "idleTimeThreshold");
  EXPECT_EQ(row.type, SettingType::ENUM);
  EXPECT_EQ(row.valuePtr, &CrossPointSettings::idleTimeThreshold);
  EXPECT_EQ(row.category, StrId::STR_CAT_SYSTEM);
  EXPECT_EQ(row.nameId, StrId::STR_IDLE_TIME_THRESHOLD);
  EXPECT_EQ(row.getEnumOptionCount(), L::IDLE_TIME_THRESHOLD_COUNT);
  EXPECT_TRUE(row.usesSelectorActivity);
}

TEST(ReadingStatsLimits, TheIdleTimeThresholdOptionsReadAsDurations) {
  const SettingInfo row = ReadingStatsLimitOption::idleTimeThresholdRow();
  EXPECT_EQ(row.getEnumOptionLabel(0), "30 s");
  EXPECT_EQ(row.getEnumOptionLabel(1), "1 min");
  EXPECT_EQ(row.getEnumOptionLabel(2), "90 s");
  EXPECT_EQ(row.getEnumOptionLabel(3), "2 min");
  EXPECT_EQ(row.getEnumOptionLabel(4), "5 min");
  EXPECT_EQ(row.getEnumOptionLabel(5), "10 min");
}
