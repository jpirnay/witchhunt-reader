// What the reading statistics count (ReadingStatsLimits.h), and the settings rows that choose it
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
