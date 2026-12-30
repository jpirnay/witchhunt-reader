// Cover for how subcategory headings and submenus interact in the settings list.
//
// Two list transformations run over the same rows and each assumes something about the other:
// prepareSubmenus() lifts every row carrying a submenu out into that submenu, leaving one row
// behind that opens it, and insertSubcategorySeparators() walks a list inserting a heading row
// wherever the subcategory changes. Run in the wrong order they disagree, and the disagreement is
// invisible from either function on its own.
//
// That is what the gesture rows hit. Twenty of them share one submenu ("Gesture actions") and
// carry four different headings between them (swipes, taps, long taps, multi-touch). Headings
// were being inserted into the Controls tab first; then all twenty rows moved into the submenu,
// leaving three of the four headings behind with nothing underneath, a fourth sitting above the
// row that opens the submenu as though it described it, and the submenu itself -- the list the
// rows are actually in -- with no headings at all.
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "Epub/FlowContext.h"
#include "activities/settings/SettingInfo.h"

namespace {

// The two id groups used below. Any distinct StrIds would do; these read as what they stand for.
constexpr StrId kSubmenu = StrId::STR_MENU_GESTURE_ACTIONS;
constexpr StrId kGroupA = StrId::STR_GEST_SWIPE_GROUP;
constexpr StrId kGroupB = StrId::STR_GEST_TAP_GROUP;
constexpr StrId kGroupC = StrId::STR_GEST_LONG_TAP_GROUP;
constexpr StrId kOther = StrId::STR_MENU_DISP_REFRESH;

SettingInfo row(const StrId label, const StrId submenu, const StrId subcategory) {
  auto s = SettingInfo::Action(label, SettingAction::None);
  if (submenu != StrId::STR_NONE_OPT) s.withSubmenu(submenu);
  if (subcategory != StrId::STR_NONE_OPT) s.withSubcategory(subcategory);
  return s;
}

// What SettingsActivity::onEnter and MenuListActivity::onEnter do to a list of rows: the same
// SettingInfo::groupRows, so the order of the two passes is the firmware's.
void buildLikeTheSettingsScreen(std::vector<SettingInfo>& tab, std::vector<SettingInfo::SubmenuData>& submenus) {
  SettingInfo::groupRows(tab, submenus);
}

std::vector<SettingInfo>& submenuItems(std::vector<SettingInfo::SubmenuData>& submenus, const StrId id) {
  for (auto& d : submenus) {
    if (d.id == id) return d.items;
  }
  ADD_FAILURE() << "submenu was never created";
  static std::vector<SettingInfo> empty;
  return empty;
}

// A heading with no row under it before the next heading (or the end of the list). This is the
// shape the bug left behind, and it is worth naming: a reader sees a section title introducing
// nothing.
int strandedHeadings(const std::vector<SettingInfo>& items) {
  int stranded = 0;
  for (size_t i = 0; i < items.size(); ++i) {
    if (!items[i].isSeparator) continue;
    const bool hasRowUnder = i + 1 < items.size() && !items[i + 1].isSeparator;
    if (!hasRowUnder) ++stranded;
  }
  return stranded;
}

int countSeparators(const std::vector<SettingInfo>& items) {
  int n = 0;
  for (const auto& i : items) {
    if (i.isSeparator) ++n;
  }
  return n;
}

}  // namespace

// The gesture shape: one submenu, several headings among its rows.
TEST(SettingsGrouping, SubmenuRowsCarryTheirHeadingsIntoTheSubmenu) {
  std::vector<SettingInfo> tab;
  tab.push_back(row(StrId::STR_GEST_SWIPE_LEFT, kSubmenu, kGroupA));
  tab.push_back(row(StrId::STR_GEST_SWIPE_RIGHT, kSubmenu, kGroupA));
  tab.push_back(row(StrId::STR_GEST_TAP_LEFT, kSubmenu, kGroupB));
  tab.push_back(row(StrId::STR_GEST_TAP_RIGHT, kSubmenu, kGroupB));
  tab.push_back(row(StrId::STR_GEST_LONG_TAP_LEFT, kSubmenu, kGroupC));
  std::vector<SettingInfo::SubmenuData> submenus;
  buildLikeTheSettingsScreen(tab, submenus);

  // The submenu holds every row, each group introduced once, in order.
  const auto& items = submenuItems(submenus, kSubmenu);
  ASSERT_EQ(countSeparators(items), 3) << "the submenu should introduce each of its three groups";
  EXPECT_EQ(strandedHeadings(items), 0);
  ASSERT_EQ(items.size(), 8u);  // 5 rows + 3 headings
  EXPECT_TRUE(items[0].isSeparator);
  EXPECT_EQ(items[0].nameId, kGroupA);
  EXPECT_TRUE(items[3].isSeparator);
  EXPECT_EQ(items[3].nameId, kGroupB);
  EXPECT_TRUE(items[6].isSeparator);
  EXPECT_EQ(items[6].nameId, kGroupC);
}

// ...and the tab it left keeps only the row that opens it, with none of those headings.
TEST(SettingsGrouping, TheTabKeepsNoHeadingForRowsThatMovedAway) {
  std::vector<SettingInfo> tab;
  tab.push_back(row(StrId::STR_GEST_SWIPE_LEFT, kSubmenu, kGroupA));
  tab.push_back(row(StrId::STR_GEST_TAP_LEFT, kSubmenu, kGroupB));
  tab.push_back(row(StrId::STR_GEST_LONG_TAP_LEFT, kSubmenu, kGroupC));
  std::vector<SettingInfo::SubmenuData> submenus;
  buildLikeTheSettingsScreen(tab, submenus);

  EXPECT_EQ(strandedHeadings(tab), 0) << "headings were left behind by the rows they described";
  ASSERT_EQ(tab.size(), 1u) << "only the row that opens the submenu belongs in the tab";
  EXPECT_FALSE(tab[0].isSeparator);
  EXPECT_EQ(tab[0].subcategory, StrId::STR_NONE_OPT)
      << "the row that opens the submenu took a heading that describes only some of what is behind it";
}

// The other shape, which must keep working: a submenu whose rows all sit under one heading, where
// the heading really is about the row that opens it (Refresh, Front light).
TEST(SettingsGrouping, ASubmenuWhoseRowsAgreeStillHeadsItsOwnRow) {
  std::vector<SettingInfo> tab;
  tab.push_back(row(StrId::STR_GEST_SWIPE_LEFT, kOther, kOther));
  tab.push_back(row(StrId::STR_GEST_SWIPE_RIGHT, kOther, kOther));
  std::vector<SettingInfo::SubmenuData> submenus;
  buildLikeTheSettingsScreen(tab, submenus);

  ASSERT_EQ(tab.size(), 2u) << "one heading and the row that opens the submenu";
  EXPECT_TRUE(tab[0].isSeparator);
  EXPECT_EQ(tab[0].nameId, kOther);
  EXPECT_EQ(tab[1].subcategory, kOther);
  EXPECT_EQ(strandedHeadings(tab), 0);
  EXPECT_EQ(countSeparators(submenuItems(submenus, kOther)), 0) << "the heading was repeated inside the submenu";
}

// The shape the real lists use for that (Reader Font, Front light, the Back button's actions): only the first row
// names the heading, which is also how the web page reads a heading -- the row that starts the section. The heading
// still belongs above the row that opens the submenu. Taking one only when every row named it left the Reader tab's
// "Reader Font" heading below both font submenus, over Font Manager, the first row of the section still in the tab.
TEST(SettingsGrouping, ASubmenuWhoseFirstRowAloneNamesAHeadingHeadsItsOwnRow) {
  std::vector<SettingInfo> tab;
  tab.push_back(row(StrId::STR_GEST_SWIPE_LEFT, kSubmenu, kGroupA));
  tab.push_back(row(StrId::STR_GEST_SWIPE_RIGHT, kSubmenu, StrId::STR_NONE_OPT));
  tab.push_back(row(StrId::STR_GEST_TAP_LEFT, kSubmenu, StrId::STR_NONE_OPT));
  tab.push_back(row(StrId::STR_GEST_TAP_RIGHT, StrId::STR_NONE_OPT, kGroupA));
  std::vector<SettingInfo::SubmenuData> submenus;
  buildLikeTheSettingsScreen(tab, submenus);

  ASSERT_EQ(tab.size(), 3u) << "one heading, the row that opens the submenu, and the row after it";
  EXPECT_TRUE(tab[0].isSeparator);
  EXPECT_EQ(tab[0].nameId, kGroupA);
  EXPECT_FALSE(tab[1].isSeparator);
  EXPECT_EQ(tab[1].subcategory, kGroupA);
  EXPECT_EQ(tab[2].nameId, StrId::STR_GEST_TAP_RIGHT) << "the section's next row went under a second heading";
  EXPECT_EQ(strandedHeadings(tab), 0);

  // The heading went above the row that opens the submenu, so it is not repeated inside, under the submenu's own
  // title ("Reader Font" over the Reader Font rows, "Button Actions" over the Back button's three presses).
  const auto& items = submenuItems(submenus, kSubmenu);
  EXPECT_EQ(countSeparators(items), 0) << "the submenu repeated the heading its row already sits under";
  EXPECT_EQ(items.size(), 3u);
}

// Rows that stay in the tab are grouped there exactly as before.
TEST(SettingsGrouping, PlainRowsAreStillGroupedInTheTab) {
  std::vector<SettingInfo> tab;
  tab.push_back(row(StrId::STR_GEST_SWIPE_LEFT, StrId::STR_NONE_OPT, kGroupA));
  tab.push_back(row(StrId::STR_GEST_SWIPE_RIGHT, StrId::STR_NONE_OPT, kGroupA));
  tab.push_back(row(StrId::STR_GEST_TAP_LEFT, StrId::STR_NONE_OPT, kGroupB));
  std::vector<SettingInfo::SubmenuData> submenus;
  buildLikeTheSettingsScreen(tab, submenus);

  ASSERT_EQ(tab.size(), 5u);  // 3 rows + 2 headings
  EXPECT_EQ(countSeparators(tab), 2);
  EXPECT_EQ(strandedHeadings(tab), 0);
  EXPECT_TRUE(tab[0].isSeparator);
  EXPECT_EQ(tab[0].nameId, kGroupA);
  EXPECT_TRUE(tab[3].isSeparator);
  EXPECT_EQ(tab[3].nameId, kGroupB);
}

// A heading already in the list (the Controls tab puts one in by hand) is respected rather than
// duplicated, and it introduces the rows that follow it.
TEST(SettingsGrouping, AnExistingHeadingIsNotDuplicated) {
  std::vector<SettingInfo> tab;
  tab.push_back(SettingInfo::Separator(kGroupA));
  tab.push_back(row(StrId::STR_GEST_SWIPE_LEFT, StrId::STR_NONE_OPT, kGroupA));
  tab.push_back(row(StrId::STR_GEST_TAP_LEFT, StrId::STR_NONE_OPT, kGroupB));
  std::vector<SettingInfo::SubmenuData> submenus;
  buildLikeTheSettingsScreen(tab, submenus);

  EXPECT_EQ(countSeparators(tab), 2) << "the hand-placed heading was repeated";
  EXPECT_EQ(strandedHeadings(tab), 0);
}

TEST(SettingsGrouping, ExtractedSubmenuRowsRemainFlatWhenPreparedAgain) {
  std::vector<SettingInfo> tab;
  tab.push_back(row(StrId::STR_GEST_SWIPE_LEFT, kSubmenu, StrId::STR_NONE_OPT));
  tab.push_back(row(StrId::STR_GEST_SWIPE_RIGHT, kSubmenu, StrId::STR_NONE_OPT));
  std::vector<SettingInfo::SubmenuData> submenus;
  SettingInfo::prepareSubmenus(tab, submenus);

  auto items = submenuItems(submenus, kSubmenu);
  std::vector<SettingInfo::SubmenuData> nestedSubmenus;
  SettingInfo::prepareSubmenus(items, nestedSubmenus);

  EXPECT_TRUE(nestedSubmenus.empty()) << "opening a prepared submenu must not recreate itself";
  ASSERT_EQ(items.size(), 2u);
  EXPECT_EQ(items[0].nameId, StrId::STR_GEST_SWIPE_LEFT);
  EXPECT_EQ(items[1].nameId, StrId::STR_GEST_SWIPE_RIGHT);
}

// The rows are grouped in the list they are in: a second list beside it was a block the X3's heap did not have, and a
// restart, when Settings was opened with 24 KB free. A list with room for its headings keeps its block.
TEST(SettingsGrouping, TheRowsStayInTheirOwnBlock) {
  std::vector<SettingInfo> tab;
  tab.reserve(8);
  tab.push_back(row(StrId::STR_GEST_SWIPE_LEFT, StrId::STR_NONE_OPT, kGroupA));
  tab.push_back(row(StrId::STR_GEST_TAP_LEFT, kSubmenu, kGroupB));
  tab.push_back(row(StrId::STR_GEST_TAP_RIGHT, kSubmenu, StrId::STR_NONE_OPT));
  tab.push_back(row(StrId::STR_GEST_LONG_TAP_LEFT, StrId::STR_NONE_OPT, kGroupC));
  const SettingInfo* const block = tab.data();
  std::vector<SettingInfo::SubmenuData> submenus;
  buildLikeTheSettingsScreen(tab, submenus);

  EXPECT_EQ(tab.data(), block);
  ASSERT_EQ(tab.size(), 6u);  // three rows, one of them the submenu's, each under a heading
  EXPECT_EQ(tab[1].nameId, StrId::STR_GEST_SWIPE_LEFT);
  EXPECT_EQ(tab[3].nameId, kSubmenu);
  EXPECT_EQ(tab[5].nameId, StrId::STR_GEST_LONG_TAP_LEFT);
  EXPECT_EQ(submenuItems(submenus, kSubmenu).capacity(), 2u) << "a submenu takes the room its rows need";
}

// Without that room it grows to the size it needs, not to twice its own.
TEST(SettingsGrouping, AListWithoutRoomForItsHeadingsGrowsByThem) {
  std::vector<SettingInfo> tab;
  tab.reserve(3);
  tab.push_back(row(StrId::STR_GEST_SWIPE_LEFT, StrId::STR_NONE_OPT, kGroupA));
  tab.push_back(row(StrId::STR_GEST_SWIPE_RIGHT, StrId::STR_NONE_OPT, kGroupA));
  tab.push_back(row(StrId::STR_GEST_TAP_LEFT, StrId::STR_NONE_OPT, kGroupB));
  SettingInfo::insertSubcategorySeparators(tab);
  EXPECT_EQ(tab.size(), 5u);
  EXPECT_EQ(tab.capacity(), 5u);
}

// Rows of a submenu that already has some, from another list: each list's own rows decide about its heading.
TEST(SettingsGrouping, ASubmenuCanTakeRowsFromTwoLists) {
  std::vector<SettingInfo::SubmenuData> submenus;
  std::vector<SettingInfo> first{row(StrId::STR_GEST_SWIPE_LEFT, kSubmenu, kGroupA),
                                 row(StrId::STR_GEST_TAP_LEFT, kSubmenu, kGroupB)};
  buildLikeTheSettingsScreen(first, submenus);
  std::vector<SettingInfo> second{row(StrId::STR_GEST_LONG_TAP_LEFT, kSubmenu, kGroupC)};
  buildLikeTheSettingsScreen(second, submenus);

  ASSERT_EQ(first.size(), 1u);
  ASSERT_EQ(second.size(), 2u);
  EXPECT_EQ(second[0].nameId, kGroupC);
  ASSERT_EQ(submenus.size(), 1u);
  EXPECT_EQ(submenus[0].items.size(), 5u);  // two headings with a row each, and the second list's row
}

// What a screen that copies the rows says it needs.
TEST(SettingsGrouping, TheHeapOfRowsCountsTheirOptions) {
  std::vector<SettingInfo> rows;
  EXPECT_EQ(SettingInfo::heapOfRows(rows).total, 0u);
  rows.push_back(row(StrId::STR_GEST_SWIPE_LEFT, StrId::STR_NONE_OPT, kGroupA));
  rows.push_back(SettingInfo::Enum(StrId::STR_GEST_TAP_LEFT, nullptr, {kGroupA, kGroupB, kGroupC}));
  const auto need = SettingInfo::heapOfRows(rows);
  EXPECT_EQ(need.block, 2 * sizeof(SettingInfo));
  EXPECT_EQ(need.total, need.block + 3 * sizeof(StrId));
}

// The Vertical Text setting is stored by number and handed to FlowContext::requestFor as a VerticalText: a reordering
// of either enum would silently turn Automatic into On.
TEST(VerticalTextSetting, IsStoredInVerticalTextsOrder) {
  EXPECT_EQ(static_cast<uint8_t>(VerticalText::Automatic), CrossPointSettings::VERTICAL_TEXT_AUTOMATIC);
  EXPECT_EQ(static_cast<uint8_t>(VerticalText::On), CrossPointSettings::VERTICAL_TEXT_ON);
  EXPECT_EQ(static_cast<uint8_t>(VerticalText::Off), CrossPointSettings::VERTICAL_TEXT_OFF);
  EXPECT_EQ(CrossPointSettings::VERTICAL_TEXT_COUNT, 3);
}

TEST(VerticalTextSetting, ABookOverrideInTheStoredRangeResolvesToItsRequest) {
  for (int8_t o = 0; o < CrossPointSettings::VERTICAL_TEXT_COUNT; ++o) {
    EXPECT_EQ(FlowContext::requestFor(VerticalText::Off, o, true), static_cast<VerticalText>(o));
  }
  EXPECT_EQ(FlowContext::requestFor(VerticalText::On, -1, true), VerticalText::On);
  EXPECT_EQ(FlowContext::requestFor(VerticalText::On, 1, false), VerticalText::Off);
}

// A book's Publisher Fonts override beats the setting both ways: a book of its own fonts while they are off, a book in
// the reader's font while they are on. -1, and anything a hand-edited recent.json leaves out of range, follows it.
TEST(PublisherFontsSetting, ABookOverrideBeatsTheSetting) {
  using S = CrossPointSettings;
  EXPECT_EQ(S::publisherFontsFor(S::PUBLISHER_FONTS_ALL, S::PUBLISHER_FONTS_OFF), S::PUBLISHER_FONTS_ALL);
  EXPECT_EQ(S::publisherFontsFor(S::PUBLISHER_FONTS_OFF, S::PUBLISHER_FONTS_BODY), S::PUBLISHER_FONTS_OFF);
  EXPECT_EQ(S::publisherFontsFor(-1, S::PUBLISHER_FONTS_ACCENTS), S::PUBLISHER_FONTS_ACCENTS);
  EXPECT_EQ(S::publisherFontsFor(S::PUBLISHER_FONTS_COUNT, S::PUBLISHER_FONTS_BODY), S::PUBLISHER_FONTS_BODY);
}

// A power-on wake (the X3, the X4 with its latch cut) is timed from the press that powered the device, against the
// sleep gesture's own duration: the ROM and the bootloader it lasted through count.
TEST(WakeHold, APowerOnWakeIsTimedFromPowerOnLikeTheSleepGesture) {
  using S = CrossPointSettings;
  constexpr auto cold = S::wakeHoldFor(1026);
  EXPECT_EQ(cold.requiredMs, S::getPowerButtonDuration());
  EXPECT_EQ(cold.heldBeforeAppMs, 1026);
}

// A deep-sleep wake (the S3 boards, the X4 with its latch kept) counts only app time, and asks for the whole sleep
// gesture there: at 300 ms an X4 Pro woke on a double tap (#1123).
TEST(WakeHold, ADeepSleepWakeAsksForTheSleepGestureInAppTime) {
  using S = CrossPointSettings;
  constexpr auto warm = S::wakeHoldFor(0);
  EXPECT_EQ(warm.requiredMs, S::getPowerButtonDuration());
  EXPECT_EQ(warm.heldBeforeAppMs, 0);
}
