// Text Anti-Aliasing's rows (TextAntiAliasingOption.h): the setting, Off / Fast / Two-Pass where the panel draws Fast
// and Off / On elsewhere, and a book's override of it in the reader menu and Quick Overrides.
#include <gtest/gtest.h>

#include "CrossPointSettings.h"
#include "activities/settings/TextAntiAliasingOption.h"

// SettingInfo's inline accessors reference SETTINGS and I18N. Same definitions as
// test/setting_info_options: the real settings type, and the generated English blob.
CrossPointSettings CrossPointSettings::instance;

I18n& I18n::getInstance() {
  static I18n instance;
  return instance;
}

const char* I18n::get(const StrId id) const { return _active.data + _active.offsets[static_cast<uint16_t>(id)]; }

namespace {

using S = CrossPointSettings;
namespace Option = TextAntiAliasingOption;

// What persists the setting: JsonSettingsIO saves and loads every keyed row by its key, and keeps a stored value of a
// row with option values (withOptionValues) only when enumOptionOf() finds it an option.
TEST(TextAntiAliasingOption, TheRowPersistsTheSwitchItReplaces) {
  for (const bool fast : {false, true}) {
    const SettingInfo row = Option::make(fast);
    ASSERT_NE(row.key, nullptr);
    EXPECT_STREQ(row.key, "textAntiAliasing") << "the switch's key, so its 0 and 1 load";
    EXPECT_EQ(row.type, SettingType::ENUM);
    EXPECT_EQ(row.valuePtr, &CrossPointSettings::textAntiAliasing);
    EXPECT_EQ(row.nameId, StrId::STR_TEXT_AA);
    EXPECT_EQ(row.category, StrId::STR_CAT_READER);
    EXPECT_EQ(row.submenu, StrId::STR_MENU_READER_FONT);
    EXPECT_EQ(row.requiredCapability, SettingRequires::GrayscalePanel);
    ASSERT_NE(row.enumOptionOfValueFn, nullptr) << "or the load bounds the value by the option count";
  }
  EXPECT_EQ(S::getInstance().textAntiAliasing, S::TEXT_AA_FAST) << "Fast by default";
}

TEST(TextAntiAliasingOption, WithFastTheRowOffersOffFastAndTwoPass) {
  const SettingInfo row = Option::make(/*fastOffered=*/true);
  ASSERT_EQ(row.getEnumOptionCount(), S::TEXT_AA_COUNT);
  EXPECT_EQ(row.enumValues[S::TEXT_AA_OFF], StrId::STR_STATE_OFF);
  EXPECT_EQ(row.enumValues[S::TEXT_AA_FAST], StrId::STR_TEXT_AA_FAST);
  EXPECT_EQ(row.enumValues[S::TEXT_AA_TWO_PASS], StrId::STR_TEXT_AA_TWO_PASS);
  for (uint8_t value = 0; value < S::TEXT_AA_COUNT; ++value) {
    EXPECT_EQ(row.enumOptionOf(value), value);
    EXPECT_EQ(row.enumValueOf(value), value) << "option i stores i";
  }
  EXPECT_EQ(row.enumOptionOf(S::TEXT_AA_COUNT), -1) << "past the last value: the default";
}

// Without Fast the panel draws both alike: Off and On, On storing Fast. A stored Two-Pass (a card from a panel with
// Fast) shows as On.
TEST(TextAntiAliasingOption, WithoutFastTheRowOffersOffAndOn) {
  const SettingInfo row = Option::make(/*fastOffered=*/false);
  ASSERT_EQ(row.getEnumOptionCount(), 2);
  EXPECT_EQ(row.enumValues[0], StrId::STR_STATE_OFF);
  EXPECT_EQ(row.enumValues[1], StrId::STR_STATE_ON);
  EXPECT_EQ(row.enumValueOf(0), S::TEXT_AA_OFF);
  EXPECT_EQ(row.enumValueOf(1), S::TEXT_AA_FAST);
  EXPECT_EQ(row.enumOptionOf(S::TEXT_AA_OFF), 0);
  EXPECT_EQ(row.enumOptionOf(S::TEXT_AA_FAST), 1);
  EXPECT_EQ(row.enumOptionOf(S::TEXT_AA_TWO_PASS), 1);
  EXPECT_EQ(row.enumOptionOf(S::TEXT_AA_COUNT), -1);
}

// The settings load before the display is up, when no panel answers that it draws Fast: the row the load sees is the
// one without, and it must still keep every value a panel with Fast stores.
TEST(TextAntiAliasingOption, TheLoadBeforeTheDisplayKeepsEveryValue) {
  const SettingInfo atLoad = Option::make(/*fastOffered=*/false);
  for (uint8_t value = 0; value < S::TEXT_AA_COUNT; ++value) {
    EXPECT_GE(atLoad.enumOptionOf(value), 0) << int{value};
  }
}

TEST(TextAntiAliasingOption, ABookOverrideWithFastOffersTheSettingsOptions) {
  const auto options = Option::overrideOptions(/*fastOffered=*/true);
  ASSERT_EQ(options.size(), 4u);
  EXPECT_EQ(options[0], StrId::STR_DEFAULT_VALUE);
  EXPECT_EQ(options[1], StrId::STR_STATE_OFF);
  EXPECT_EQ(options[2], StrId::STR_TEXT_AA_FAST);
  EXPECT_EQ(options[3], StrId::STR_TEXT_AA_TWO_PASS);

  EXPECT_EQ(Option::overrideSlot(-1, true), 0);
  EXPECT_EQ(Option::overrideFromSlot(0, true), -1);
  for (int8_t value = 0; value < S::TEXT_AA_COUNT; ++value) {
    const uint8_t slot = Option::overrideSlot(value, true);
    EXPECT_EQ(slot, value + 1);
    EXPECT_EQ(Option::overrideFromSlot(slot, true), value) << int{value};
  }
}

// Without Fast the row stays Default / On / Off, as the menus' other switches; On stores Fast, and a stored Two-Pass
// shows as On.
TEST(TextAntiAliasingOption, ABookOverrideWithoutFastStaysOnOff) {
  const auto options = Option::overrideOptions(/*fastOffered=*/false);
  ASSERT_EQ(options.size(), 3u);
  EXPECT_EQ(options[0], StrId::STR_DEFAULT_VALUE);
  EXPECT_EQ(options[1], StrId::STR_STATE_ON);
  EXPECT_EQ(options[2], StrId::STR_STATE_OFF);

  EXPECT_EQ(Option::overrideSlot(-1, false), 0);
  EXPECT_EQ(Option::overrideSlot(S::TEXT_AA_OFF, false), 2);
  EXPECT_EQ(Option::overrideSlot(S::TEXT_AA_FAST, false), 1);
  EXPECT_EQ(Option::overrideSlot(S::TEXT_AA_TWO_PASS, false), 1);
  EXPECT_EQ(Option::overrideFromSlot(0, false), -1);
  EXPECT_EQ(Option::overrideFromSlot(1, false), S::TEXT_AA_FAST);
  EXPECT_EQ(Option::overrideFromSlot(2, false), S::TEXT_AA_OFF);
}

// A book's override from before stored the switch's 0 or 1: off stays Off, on reads as Fast, as the setting does.
TEST(TextAntiAliasingOption, AnOverrideFromTheSwitchReadsAsTheSettingDoes) {
  EXPECT_EQ(Option::overrideSlot(0, true), Option::overrideSlot(S::TEXT_AA_OFF, true));
  EXPECT_EQ(Option::overrideSlot(1, true), Option::overrideSlot(S::TEXT_AA_FAST, true));
  EXPECT_EQ(Option::overrideSlot(42, true), 0) << "a value no firmware stores follows the setting";
}

}  // namespace
