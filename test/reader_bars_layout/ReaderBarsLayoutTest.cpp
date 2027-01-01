// The reader bars (ReaderBarsController) laid out by ReaderBarsLayout at every board's size, held upright and sideways,
// with no panel and with each one open.
//
// What it holds: every control lies on a bar and on the screen; a strip of the page stays in view between the bars;
// each action is there once; the top bar's controls keep clear of each other; touch boards get finger-sized Progress
// buttons; and onBars() answers for exactly the bars, so a tap on the page between them closes them and a tap on a
// control does not. The touch boards are laid out with the light's button, which every lit board has. Folded to a row
// of the Layout sheet, the bars are that row where it was and nothing else.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "activities/reader/ReaderBarsLayout.h"

namespace fui = freeink::ui;
namespace rb = ReaderBarsLayout;

namespace {

struct DrawnText {
  std::string text;
  fui::Rect rect;
};

// Line heights are all the layout reads from the faces. What it writes is kept, with the box it is to stay in: the
// panel's target cuts a longer text to an ellipsis there.
class LineTarget final : public fui::DrawTarget {
 public:
  LineTarget(int16_t small, int16_t body, int16_t title) : lines{small, body, title} {}
  fui::Size measureText(const fui::FontId font, const char* text, fui::TextStyle) const override {
    return fui::Size{static_cast<int16_t>(std::strlen(text) * lineHeight(font) / 2), lineHeight(font)};
  }
  int16_t lineHeight(const fui::FontId font) const override { return lines[font < 3 ? font : 1]; }
  void fill(fui::Rect, fui::Paint, uint8_t, uint8_t) override {}
  void stroke(const fui::Rect rect, fui::Paint, uint8_t, uint8_t, uint8_t) override { framed.push_back(rect); }
  void line(fui::Point, fui::Point, uint8_t, fui::Paint) override {}
  void triangle(fui::Point, fui::Point, fui::Point, fui::Paint) override {}
  void text(const fui::Rect rect, const char* text, fui::TextStyle) override { written.push_back({text, rect}); }
  void bitmap(fui::Rect, fui::BitmapRef, fui::BitmapMode, fui::Paint, fui::Rotation) override {}

  std::vector<DrawnText> written;
  std::vector<fui::Rect> framed;

 private:
  int16_t lines[3];
};

struct Board {
  const char* name;
  int16_t width;  // upright
  int16_t height;
  bool touch;
  int16_t tabBar;  // ListTabBar::HEIGHT: PanelMetrics::capped(54, 34)
  // UiFontLadder::STEPS: SMALL_FONT_ID, UI_10_FONT_ID, UI_12_FONT_ID line heights.
  int16_t small;
  int16_t body;
  int16_t title;
  // What the case covers of the screen's edges, upright: BoardConfig's viewableInsets, out of which the bars stay.
  fui::Insets covered{9, 3, 3, 3};
};

constexpr fui::Insets A4_COVERED{24, 12, 16, 12};
constexpr fui::Insets MURPHY_COVERED{2, 2, 12, 2};
constexpr Board BOARDS[] = {
    {"X3", 528, 792, false, 54, 23, 25, 30},
    {"X4", 480, 800, false, 54, 23, 25, 30},
    {"X4 Pro", 480, 800, true, 54, 23, 25, 30},
    {"X4 Pro Large", 480, 800, true, 54, 25, 30, 35},
    {"T5S3", 540, 960, true, 54, 23, 25, 30},
    {"EEGO A4", 552, 768, true, 54, 23, 25, 30, A4_COVERED},
    {"Murphy", 240, 416, true, 34, 17, 20, 25, MURPHY_COVERED},
    {"Murphy Large", 240, 416, true, 34, 23, 25, 30, MURPHY_COVERED},
};

// The longest name a reading profile can have (ReadingProfiles::kMaxNameBytes).
constexpr char kLongProfileName[] = "Large type for the evening train";
static_assert(sizeof(kLongProfileName) - 1 == 32);

struct Laid {
  fui::Rect screen;
  fui::Rect area;  // what the bars are drawn in: the screen less what the case covers
  rb::Model model;
  ReaderLayoutSheet::Model sheet;
  rb::Metrics metrics;
  std::vector<fui::Interaction> hits;
  std::vector<DrawnText> texts;
  std::vector<fui::Rect> framed;
  bool overflowed = false;
};

// `tapped`: the button whose tap this pass answers, which FreeInkApp marks for it (InteractionBuffer::setFlash).
Laid layOut(const Board& board, const bool sideways, const rb::Panel panel,
            const int8_t foldedRow = ReaderLayoutSheet::kAllRows,
            const std::optional<rb::Button> tapped = std::nullopt) {
  LineTarget target(board.small, board.body, board.title);
  const fui::ThemeTokens tokens = fui::themeTokensForLineHeight(board.body);
  fui::DeviceContext device;
  device.width = sideways ? board.height : board.width;
  device.height = sideways ? board.width : board.height;
  device.hasTouch = board.touch;
  const fui::Insets& covered = board.covered;
  device.safeArea = sideways ? fui::Insets{covered.left, covered.top, covered.right, covered.bottom} : covered;
  const fui::InputSnapshot input{};
  fui::InteractionBuffer<26> interactions;  // UiAppHost::UiApp's interaction cap
  if (tapped) interactions.setFlash(rb::ACTION_BAR, static_cast<int16_t>(*tapped));
  fui::Frame<26> frame(target, device, input, interactions);
  fui::Screen<26> screen(frame, tokens);

  Laid laid;
  laid.screen = device.screen();
  laid.area = screen.contentRect();
  laid.model.title = "A Rather Long Book Title That Will Not Fit";
  laid.model.showLight = board.touch;
  laid.model.panel = panel;
  laid.model.foldedRow = foldedRow;
  laid.model.unfoldHint = "Tap the page for all settings";
  laid.model.bookLabel = "Book";
  laid.model.bookValue = "47%";
  laid.model.chapterLabel = "Chapter";
  laid.model.chapterValue = "3 / 12";
  laid.model.timeLabel = "Total time";
  laid.model.timeValue = "2 h 15 min";
  laid.model.goToLabel = "Go to %";
  laid.model.syncPullLabel = "Pull";
  laid.model.syncPushLabel = "Push";
  // The longest lists the bars make: Navigation with a printed page, the four orientations, one marked, and the
  // Auto-Rotate switch of a board with an IMU.
  if (panel == rb::Panel::Navigation) {
    laid.model.list[0] = {"Select Chapter", rb::Button::Chapters, false};
    laid.model.list[1] = {"Starred Pages", rb::Button::StarredPages, false};
    laid.model.list[2] = {"Go to Printed Page", rb::Button::PrintedPage, false};
    laid.model.list[3] = {"Search", rb::Button::Search, false};
    laid.model.list[4] = {"Go Home", rb::Button::GoHome, false};
    laid.model.listCount = 5;
  } else if (panel == rb::Panel::Orientation) {
    laid.model.list[0] = {"Portrait", rb::Button::Portrait, true};
    laid.model.list[1] = {"Landscape CW", rb::Button::LandscapeCw, false};
    laid.model.list[2] = {"Inverted", rb::Button::Inverted, false};
    laid.model.list[3] = {"Landscape CCW", rb::Button::LandscapeCcw, false};
    laid.model.list[4] = {"Auto-Rotate: Off", rb::Button::AutoRotate, false};
    laid.model.listCount = 5;
  }
  laid.sheet.font = {"Font", "Literata"};
  laid.sheet.scope = {"Applies to", kLongProfileName};
  const char* controlLabels[ReaderLayout::kControlCount] = {"Size",       "Lines",     "Margin",  "Darkness",  "Weight",
                                                            "Paragraphs", "Alignment", "Hyphens", "Book style"};
  for (uint8_t i = 0; i < ReaderLayout::kControlCount; ++i) laid.sheet.controls[i] = {controlLabels[i], "Maximum"};
  laid.model.layout = &laid.sheet;
  laid.metrics = rb::metricsFor(target, tokens, board.tabBar, board.touch, laid.area.width, laid.area.height);

  fui::TabItem tabs[rb::kTabCount]{};
  const freeink::Icon* icons[rb::kTabCount] = {&icon_navigation_32, &icon_progress_32,    &icon_text_32,
                                               &icon_layout_32,     &icon_orientation_32, &icon_more_32};
  for (uint8_t i = 0; i < rb::kTabCount; ++i) {
    tabs[i].icon = fui::bitmapFromIcon(*icons[i]);
    tabs[i].value = i;
  }
  fui::TabBarProps props;
  props.tabs = tabs;
  props.count = rb::kTabCount;
  props.action = rb::ACTION_TAB;
  rb::build(screen, laid.model, laid.metrics, props);
  laid.hits.assign(interactions.data(), interactions.data() + interactions.count());
  laid.overflowed = interactions.overflowed();
  laid.texts = target.written;
  laid.framed = target.framed;
  return laid;
}

size_t countOf(const Laid& laid, const fui::ActionId action) {
  size_t n = 0;
  for (const auto& hit : laid.hits) n += hit.action == action ? 1 : 0;
  return n;
}

size_t countOf(const Laid& laid, const fui::ActionId action, const int16_t value) {
  size_t n = 0;
  for (const auto& hit : laid.hits) n += hit.action == action && hit.value == value ? 1 : 0;
  return n;
}

size_t countOf(const Laid& laid, const rb::Button button) {
  return countOf(laid, rb::ACTION_BAR, static_cast<int16_t>(button));
}

constexpr rb::Panel PANELS[] = {rb::Panel::None,   rb::Panel::Progress,   rb::Panel::Text,
                                rb::Panel::Layout, rb::Panel::Navigation, rb::Panel::Orientation};
// The two parts of the Layout sheet.
constexpr rb::Panel SHEETS[] = {rb::Panel::Text, rb::Panel::Layout};

std::string nameOf(const Board& board, const bool sideways, const rb::Panel panel) {
  const char* names[] = {"", ", Progress", ", Text", ", Layout", ", Navigation", ", Orientation"};
  return std::string(board.name) + (sideways ? " sideways" : " upright") + names[static_cast<int>(panel)];
}

bool fits(const Laid& laid) { return rb::panelFits(laid.model, laid.metrics, laid.area.height); }

// The sheet of `laid`: where it lies, its rows and its key targets.
fui::Rect sheetOf(const Laid& laid) { return rb::sheetRect(laid.area, laid.model, laid.metrics); }
std::span<const ReaderLayoutSheet::Row> rowsOf(const Laid& laid) {
  return ReaderLayoutSheet::rowsOf(rb::partOf(laid.model.panel), laid.metrics.sheet.form);
}
fui::Rect cellRect(const Laid& laid, const size_t row, const size_t column) {
  return ReaderLayoutSheet::cellRect(sheetOf(laid), laid.metrics.sheet, rb::partOf(laid.model.panel),
                                     static_cast<uint8_t>(row), static_cast<uint8_t>(column));
}
uint8_t targetsOf(const Laid& laid, ReaderLayoutSheet::Target (&all)[ReaderLayoutSheet::kMaxTargets]) {
  return ReaderLayoutSheet::targets(sheetOf(laid), laid.metrics.sheet, rb::partOf(laid.model.panel), all);
}

template <typename Check>
void forEveryLayout(Check check) {
  for (const Board& board : BOARDS) {
    for (const bool sideways : {false, true}) {
      for (const rb::Panel panel : PANELS) {
        SCOPED_TRACE(nameOf(board, sideways, panel));
        const Laid laid = layOut(board, sideways, panel);
        // A screen the panel does not fit has none: its tab hands over to the reader (panelFits).
        if (!fits(laid)) continue;
        check(board, laid);
      }
    }
  }
}

}  // namespace

TEST(ReaderBarsLayout, EveryControlIsOnABarAndOnTheScreen) {
  forEveryLayout([](const Board&, const Laid& laid) {
    EXPECT_FALSE(laid.overflowed);
    const fui::Rect top = rb::topRect(laid.area, laid.model, laid.metrics);
    const fui::Rect bottom = rb::bottomRect(laid.area, laid.model, laid.metrics);
    for (const auto& hit : laid.hits) {
      SCOPED_TRACE(hit.action);
      EXPECT_GE(hit.rect.x, laid.screen.x);
      EXPECT_LE(hit.rect.right(), laid.screen.right());
      EXPECT_GE(hit.rect.y, laid.screen.y);
      EXPECT_LE(hit.rect.bottom(), laid.screen.bottom());
      const int16_t cy = static_cast<int16_t>(hit.rect.y + hit.rect.height / 2);
      EXPECT_TRUE(cy < top.bottom() || cy >= bottom.y) << "a control in the page between the bars";
    }
  });
}

// The page between the bars is what a tap closes them on, and what is left to read: at least a finger wide and a fifth
// of what the bars are laid out in. On the Murphy held sideways (236 px) that is all Progress leaves, with its values
// on one line: 56 px at the large UI font.
TEST(ReaderBarsLayout, TheBarsLeaveAStripOfThePage) {
  forEveryLayout([](const Board& board, const Laid& laid) {
    // The sheet and the lists: their own rule below.
    if (laid.model.panel != rb::Panel::None && laid.model.panel != rb::Panel::Progress) return;
    const int page = rb::bottomRect(laid.area, laid.model, laid.metrics).y -
                     rb::topRect(laid.area, laid.model, laid.metrics).bottom();
    EXPECT_GE(page, fui::themeTokensForLineHeight(board.body).minTouchSize);
    EXPECT_GE(page * 5, laid.area.height);
  });
}

// Both parts of the Layout sheet are there on every board, upright and sideways, and leave a finger's width of page to
// show their changes on, or, where they cannot, take the whole screen: on the Murphy held sideways (236 px), and the
// Text part also upright at the large UI font.
TEST(ReaderBarsLayout, TheLayoutSheetLeavesAStripOrCoversThePage) {
  for (const Board& board : BOARDS) {
    for (const bool sideways : {false, true}) {
      for (const rb::Panel panel : SHEETS) {
        SCOPED_TRACE(nameOf(board, sideways, panel));
        const Laid laid = layOut(board, sideways, panel);
        EXPECT_TRUE(fits(laid));
        const bool covers = rb::coversPage(laid.model, laid.metrics, laid.area.height);
        EXPECT_EQ(covers, board.width < 400 &&
                              (sideways || (std::string(board.name) == "Murphy Large" && panel == rb::Panel::Text)));
        if (covers) {
          EXPECT_EQ(rb::topRect(laid.area, laid.model, laid.metrics).height, 0);
          EXPECT_EQ(countOf(laid, rb::Button::Exit), 0u);
          continue;
        }
        const int page = rb::bottomRect(laid.area, laid.model, laid.metrics).y -
                         rb::topRect(laid.area, laid.model, laid.metrics).bottom();
        EXPECT_GE(page, laid.metrics.minPage);
      }
    }
  }
}

// The Navigation and Orientation lists are there on every board, upright and sideways (two columns where one would
// crowd the page), and leave a finger's width of page or take the whole screen.
TEST(ReaderBarsLayout, TheListsFitAndLeaveAStripOrCoverThePage) {
  for (const Board& board : BOARDS) {
    for (const bool sideways : {false, true}) {
      for (const rb::Panel panel : {rb::Panel::Navigation, rb::Panel::Orientation}) {
        SCOPED_TRACE(std::string(board.name) + (sideways ? " sideways" : " upright") +
                     (panel == rb::Panel::Navigation ? ", Navigation" : ", Orientation"));
        const Laid laid = layOut(board, sideways, panel);
        ASSERT_TRUE(fits(laid));
        if (rb::coversPage(laid.model, laid.metrics, laid.area.height)) {
          EXPECT_EQ(rb::topRect(laid.area, laid.model, laid.metrics).height, 0);
          continue;
        }
        const int page = rb::bottomRect(laid.area, laid.model, laid.metrics).y -
                         rb::topRect(laid.area, laid.model, laid.metrics).bottom();
        EXPECT_GE(page, laid.metrics.minPage);
      }
    }
  }
}

// KOReader sync's row is on Progress wherever a finger's width of page is left with it: on every board but the Murphy
// held sideways.
TEST(ReaderBarsLayout, TheSyncRowIsThereWhereThePageAllowsIt) {
  for (const Board& board : BOARDS) {
    for (const bool sideways : {false, true}) {
      SCOPED_TRACE(std::string(board.name) + (sideways ? " sideways" : " upright"));
      const Laid laid = layOut(board, sideways, rb::Panel::Progress);
      const bool murphySideways = std::string(board.name).rfind("Murphy", 0) == 0 && sideways;
      if (!murphySideways) EXPECT_TRUE(rb::showsSyncRow(laid.model, laid.metrics, laid.area.height));
    }
  }
}

// Every row of the sheet full, from one inset to the other, but for the pixels its columns' widths are rounded down by.
TEST(ReaderBarsLayout, TheLayoutSheetsRowsAreFull) {
  forEveryLayout([](const Board&, const Laid& laid) {
    if (!rb::isSheet(laid.model.panel)) return;
    const ReaderLayoutSheet::Metrics& m = laid.metrics.sheet;
    const fui::Rect sheet = sheetOf(laid);
    const auto rows = rowsOf(laid);
    int y = sheet.y + m.gap;
    for (size_t row = 0; row < rows.size(); ++row) {
      ASSERT_GE(rows[row].count, 1);
      int x = sheet.x + m.inset;
      for (size_t column = 0; column < rows[row].count; ++column) {
        const fui::Rect rect = cellRect(laid, row, column);
        EXPECT_EQ(rect.x, x) << "row " << row << ", column " << column;
        EXPECT_EQ(rect.y, y) << "row " << row << ", column " << column;
        x = rect.right() + m.gap;
      }
      const int shortOf = sheet.right() - m.inset - (x - m.gap);
      EXPECT_GE(shortOf, 0) << "row " << row;
      EXPECT_LT(shortOf, 4) << "row " << row;
      y = cellRect(laid, row, 0).bottom() + m.gap;
    }
    EXPECT_EQ(y, sheet.bottom());
  });
}

// A control that is set once in a while does not take a row to itself where two fit side by side: the font weight did
// on every screen held upright (2027-01-01).
TEST(ReaderBarsLayout, NoControlTakesARowToItselfWhereTwoFit) {
  forEveryLayout([](const Board&, const Laid& laid) {
    if (!rb::isSheet(laid.model.panel)) return;
    if (laid.metrics.sheet.form == ReaderLayoutSheet::Form::Narrow) return;
    const auto rows = rowsOf(laid);
    for (size_t row = 0; row < rows.size(); ++row) EXPECT_GE(rows[row].count, 2) << "row " << row;
  });
  // And two fit on every board but the Murphy held upright and, at the large UI font, the X4's width.
  for (const Board& board : BOARDS) {
    for (const bool sideways : {false, true}) {
      SCOPED_TRACE(nameOf(board, sideways, rb::Panel::Text));
      const Laid laid = layOut(board, sideways, rb::Panel::Text);
      const bool narrow = !sideways && (board.width < 400 || std::string(board.name) == "X4 Pro Large");
      EXPECT_EQ(laid.metrics.sheet.form == ReaderLayoutSheet::Form::Narrow, narrow);
    }
  }
}

// Each control on one of the two tabs, on every board; the scope, which both change values for, on both.
TEST(ReaderBarsLayout, TheLayoutSheetsTwoPartsHaveEachControlOnce) {
  using ReaderLayoutSheet::ACTION_SHEET;
  for (const Board& board : BOARDS) {
    for (const bool sideways : {false, true}) {
      SCOPED_TRACE(nameOf(board, sideways, rb::Panel::None));
      const Laid text = layOut(board, sideways, rb::Panel::Text);
      const Laid layout = layOut(board, sideways, rb::Panel::Layout);
      const auto expectOnce = [&](const int16_t value, const size_t wanted = 1) {
        EXPECT_EQ(countOf(text, ACTION_SHEET, value) + countOf(layout, ACTION_SHEET, value), wanted)
            << "value " << value;
      };
      expectOnce(ReaderLayoutSheet::kFontValue);
      for (const Laid* laid : {&text, &layout}) {
        EXPECT_EQ(countOf(*laid, ACTION_SHEET, ReaderLayoutSheet::kScopeValue), 1u);
      }
      for (uint8_t c = 0; c < ReaderLayout::kControlCount; ++c) {
        const auto control = static_cast<ReaderLayout::Control>(c);
        expectOnce(ReaderLayoutSheet::stepValue(control, true));
        expectOnce(ReaderLayoutSheet::stepValue(control, false), ReaderLayout::isStepper(control) ? 1u : 0u);
      }
    }
  }
  forEveryLayout([](const Board& board, const Laid& laid) {
    if (!board.touch || !rb::isSheet(laid.model.panel)) return;
    const int16_t minTouch = fui::themeTokensForLineHeight(board.body).minTouchSize;
    for (const auto& hit : laid.hits) {
      if (hit.action != ACTION_SHEET) continue;
      EXPECT_GE(hit.rect.height, minTouch) << "value " << hit.value;
      EXPECT_GE(hit.rect.width, minTouch * 3 / 4) << "value " << hit.value;
    }
  });
}

// The scope's cell has a profile's name in it, which can be longer than the cell is wide: it keeps to a box inside the
// cell, clear of the label and as high as its line.
TEST(ReaderBarsLayout, AProfilesNameStaysInItsCell) {
  forEveryLayout([](const Board& board, const Laid& laid) {
    if (!rb::isSheet(laid.model.panel)) return;
    // The scope ends the first row of both parts.
    const size_t column = rowsOf(laid)[0].count - 1;
    ASSERT_EQ(rowsOf(laid)[0].cells[column], ReaderLayoutSheet::kScopeCell);
    const fui::Rect cell = cellRect(laid, 0, column);
    const auto written = [&laid](const char* text) {
      return std::find_if(laid.texts.begin(), laid.texts.end(), [text](const DrawnText& t) { return t.text == text; });
    };
    const auto label = written("Applies to");
    const auto name = written(kLongProfileName);
    ASSERT_NE(label, laid.texts.end());
    ASSERT_NE(name, laid.texts.end());
    for (const fui::Rect& rect : {label->rect, name->rect}) {
      EXPECT_GE(rect.x, cell.x);
      EXPECT_LE(rect.right(), cell.right());
      EXPECT_GE(rect.y, cell.y);
      EXPECT_LE(rect.bottom(), cell.bottom());
    }
    EXPECT_GE(name->rect.height, board.body);
    EXPECT_LE(label->rect.bottom(), name->rect.y);
  });
}

TEST(ReaderBarsLayout, TheLayoutSheetsKeysGoBackTheWayTheyCame) {
  forEveryLayout([](const Board&, const Laid& laid) {
    if (!rb::isSheet(laid.model.panel)) return;
    ReaderLayoutSheet::Target all[ReaderLayoutSheet::kMaxTargets];
    const fui::Rect sheet = sheetOf(laid);
    const uint8_t count = targetsOf(laid, all);
    // None was left out for want of room in the array: as many as the sheet has under a finger.
    EXPECT_EQ(count, countOf(laid, ReaderLayoutSheet::ACTION_SHEET));
    for (int16_t i = 0; i < count; ++i) {
      // Every target lies inside the sheet.
      EXPECT_GE(all[i].rect.y, sheet.y);
      EXPECT_LE(all[i].rect.bottom(), sheet.bottom());
      const int16_t down = ReaderLayoutSheet::targetAcross(all, count, i, +1);
      if (down < 0) continue;
      EXPECT_EQ(all[down].row, all[i].row + 1);
      const int16_t back = ReaderLayoutSheet::targetAcross(all, count, down, -1);
      ASSERT_GE(back, 0);
      EXPECT_EQ(all[back].row, all[i].row);
    }
  });
}

// Left and Right run along a row and round its ends, as in every menu: `row` in order, from its first entry back to it.
TEST(ReaderBarsLayout, TheKeysRunRoundTheRowsOfControls) {
  using rb::Focus;
  const auto expectRing = [](const std::vector<Focus>& row, const bool hasLight) {
    for (size_t i = 0; i < row.size(); ++i) {
      const Focus next = row[(i + 1) % row.size()];
      EXPECT_EQ(rb::focusAlong(row[i], hasLight, +1), next) << "right from " << i << " of " << row.size();
      EXPECT_EQ(rb::focusAlong(next, hasLight, -1), row[i]) << "left to " << i << " of " << row.size();
      EXPECT_EQ(rb::focusAlong(row[i], hasLight, 0), row[i]);
    }
  };
  expectRing({Focus::Exit, Focus::Title, Focus::Star}, false);
  expectRing({Focus::Exit, Focus::Title, Focus::Light, Focus::Star}, true);
  expectRing({Focus::PrevChapter, Focus::GoTo, Focus::NextChapter}, false);
  expectRing({Focus::SyncPull, Focus::SyncPush}, false);
  // These keep their place in the row themselves.
  for (const Focus focus : {Focus::None, Focus::Tabs, Focus::Layout, Focus::List}) {
    EXPECT_EQ(rb::focusAlong(focus, false, +1), focus);
    EXPECT_EQ(rb::focusAlong(focus, false, -1), focus);
  }
}

TEST(ReaderBarsLayout, TheKeysRunRoundTheTabs) {
  EXPECT_EQ(ReaderLayoutSheet::alongRow(0, rb::kTabCount, -1), rb::kTabCount - 1);
  EXPECT_EQ(ReaderLayoutSheet::alongRow(rb::kTabCount - 1, rb::kTabCount, +1), 0);
  EXPECT_EQ(ReaderLayoutSheet::alongRow(1, rb::kTabCount, +1), 2);
  EXPECT_EQ(ReaderLayoutSheet::alongRow(1, rb::kTabCount, -1), 0);
}

TEST(ReaderBarsLayout, TheKeysRunRoundAListsRow) {
  // One column: nothing beside a row.
  for (uint8_t i = 0; i < 5; ++i) {
    EXPECT_EQ(rb::listAlong(i, 5, 1, +1), i);
    EXPECT_EQ(rb::listAlong(i, 5, 1, -1), i);
  }
  // Two columns, five entries: the last row holds one.
  EXPECT_EQ(rb::listAlong(0, 5, 2, +1), 1);
  EXPECT_EQ(rb::listAlong(1, 5, 2, +1), 0);
  EXPECT_EQ(rb::listAlong(2, 5, 2, -1), 3);
  EXPECT_EQ(rb::listAlong(4, 5, 2, +1), 4);
  EXPECT_EQ(rb::listAlong(4, 5, 2, -1), 4);
}

TEST(ReaderBarsLayout, TheKeysRunRoundTheLayoutSheetsRows) {
  forEveryLayout([](const Board&, const Laid& laid) {
    if (!rb::isSheet(laid.model.panel)) return;
    ReaderLayoutSheet::Target all[ReaderLayoutSheet::kMaxTargets];
    const uint8_t count = targetsOf(laid, all);
    for (int16_t i = 0; i < count; ++i) {
      // A full turn to the right visits each target of the row once and ends where it began.
      const auto rowSize =
          std::count_if(all, all + count, [&](const ReaderLayoutSheet::Target& t) { return t.row == all[i].row; });
      int16_t at = i;
      for (int n = 0; n < rowSize; ++n) {
        EXPECT_TRUE(n == 0 || at != i);
        const int16_t next = ReaderLayoutSheet::targetAlong(all, count, at, +1);
        EXPECT_EQ(all[next].row, all[i].row);
        EXPECT_EQ(ReaderLayoutSheet::targetAlong(all, count, next, -1), at);
        at = next;
      }
      EXPECT_EQ(at, i);
    }
  });
}

TEST(ReaderBarsLayout, EachActionIsThereOnce) {
  forEveryLayout([](const Board& board, const Laid& laid) {
    const size_t topBar = rb::coversPage(laid.model, laid.metrics, laid.area.height) ? 0u : 1u;
    EXPECT_EQ(countOf(laid, rb::Button::Exit), topBar);
    EXPECT_EQ(countOf(laid, rb::Button::Star), topBar);
    EXPECT_EQ(countOf(laid, rb::Button::Info), topBar);
    EXPECT_EQ(countOf(laid, rb::Button::Light), board.touch ? topBar : 0u);
    EXPECT_EQ(countOf(laid, rb::ACTION_TAB), rb::kTabCount);
    const size_t progress = laid.model.panel == rb::Panel::Progress ? 1u : 0u;
    EXPECT_EQ(countOf(laid, rb::Button::PrevChapter), progress);
    EXPECT_EQ(countOf(laid, rb::Button::GoTo), progress);
    EXPECT_EQ(countOf(laid, rb::Button::NextChapter), progress);
    const size_t sync = progress != 0 && rb::showsSyncRow(laid.model, laid.metrics, laid.area.height) ? 1u : 0u;
    EXPECT_EQ(countOf(laid, rb::Button::SyncPull), sync);
    EXPECT_EQ(countOf(laid, rb::Button::SyncPush), sync);
    const size_t navigation = laid.model.panel == rb::Panel::Navigation ? 1u : 0u;
    for (const rb::Button button :
         {rb::Button::Chapters, rb::Button::StarredPages, rb::Button::PrintedPage, rb::Button::GoHome}) {
      EXPECT_EQ(countOf(laid, button), navigation) << "button " << static_cast<int>(button);
    }
    const size_t orientation = laid.model.panel == rb::Panel::Orientation ? 1u : 0u;
    for (const rb::Button button : {rb::Button::Portrait, rb::Button::LandscapeCw, rb::Button::Inverted,
                                    rb::Button::LandscapeCcw, rb::Button::AutoRotate}) {
      EXPECT_EQ(countOf(laid, button), orientation) << "button " << static_cast<int>(button);
    }
    // Three actions in all: FreeInkApp keeps 8 handlers a screen and drops any past that without a sign.
    for (const auto& hit : laid.hits) {
      EXPECT_TRUE(hit.action == rb::ACTION_BAR || hit.action == rb::ACTION_TAB ||
                  hit.action == ReaderLayoutSheet::ACTION_SHEET)
          << "action " << hit.action;
    }
  });
}

// The title, back, the star and the light share the top bar: none lies over another, so a tap there hits one.
TEST(ReaderBarsLayout, TheTopBarsControlsKeepClearOfEachOther) {
  forEveryLayout([](const Board&, const Laid& laid) {
    const fui::Rect top = rb::topRect(laid.area, laid.model, laid.metrics);
    std::vector<fui::Rect> controls;
    for (const auto& hit : laid.hits) {
      if (hit.action == rb::ACTION_BAR && hit.rect.y < top.bottom()) controls.push_back(hit.rect);
    }
    for (size_t i = 0; i < controls.size(); ++i) {
      for (size_t j = i + 1; j < controls.size(); ++j) {
        const fui::Rect& a = controls[i];
        const fui::Rect& b = controls[j];
        const bool apart = a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y;
        EXPECT_TRUE(apart) << "controls " << i << " and " << j << " overlap";
      }
    }
  });
}

TEST(ReaderBarsLayout, TouchBoardsGetFingerSizedPanelButtons) {
  forEveryLayout([](const Board& board, const Laid& laid) {
    if (!board.touch || laid.model.panel == rb::Panel::None || rb::isSheet(laid.model.panel)) return;
    const int16_t minTouch = fui::themeTokensForLineHeight(board.body).minTouchSize;
    for (const auto& hit : laid.hits) {
      if (hit.action != rb::ACTION_BAR) continue;
      const auto button = static_cast<rb::Button>(hit.value);
      if (button == rb::Button::Exit || button == rb::Button::Star || button == rb::Button::Info ||
          button == rb::Button::Light) {
        continue;
      }
      EXPECT_GE(hit.rect.height, minTouch) << "button " << hit.value;
      EXPECT_GE(hit.rect.width, minTouch) << "button " << hit.value;
    }
  });
}

TEST(ReaderBarsLayout, OnBarsAnswersForTheBarsAndNotThePage) {
  forEveryLayout([](const Board&, const Laid& laid) {
    for (const auto& hit : laid.hits) {
      const int cx = hit.rect.x + hit.rect.width / 2;
      const int cy = hit.rect.y + hit.rect.height / 2;
      EXPECT_TRUE(rb::onBars(laid.area, laid.model, laid.metrics, cx, cy)) << "action " << hit.action;
    }
    const fui::Rect top = rb::topRect(laid.area, laid.model, laid.metrics);
    const fui::Rect bottom = rb::bottomRect(laid.area, laid.model, laid.metrics);
    if (bottom.y <= top.bottom()) return;  // the Layout sheet covers the page: there is none to tap
    const int pageMiddle = (top.bottom() + bottom.y) / 2;
    EXPECT_FALSE(rb::onBars(laid.area, laid.model, laid.metrics, laid.area.width / 2, pageMiddle));
  });
}

// A touch driver reports a finger beside its calibrated range as the outermost pixel (the Murphy's CHSC6x: raw 24 to
// 224 of the 240 px width), and the case hides the sheet's side gaps. So the cells at the screen's sides take a tap out
// there, whole or folded.
TEST(ReaderBarsLayout, TheLayoutSheetTakesTapsAtTheScreensSides) {
  const auto pressed = [](const Laid& laid, const int x, const int y) -> int {
    for (auto hit = laid.hits.rbegin(); hit != laid.hits.rend(); ++hit) {
      if (hit->rect.contains(static_cast<int16_t>(x), static_cast<int16_t>(y))) {
        return hit->action == ReaderLayoutSheet::ACTION_SHEET ? hit->value : -1;
      }
    }
    return -1;
  };
  forEveryLayout([&](const Board& board, const Laid& whole) {
    if (!board.touch || !rb::isSheet(whole.model.panel)) return;
    const bool sideways = whole.screen.width > whole.screen.height;
    const int16_t minTouch = fui::themeTokensForLineHeight(board.body).minTouchSize;
    for (const auto& hit : whole.hits) {
      if (hit.action != ReaderLayoutSheet::ACTION_SHEET) continue;
      EXPECT_GE(hit.rect.width, minTouch) << "value " << hit.value;
    }
    ReaderLayoutSheet::Target all[ReaderLayoutSheet::kMaxTargets];
    const uint8_t count = targetsOf(whole, all);
    for (int16_t i = 0; i < count; ++i) {
      const Laid folded = layOut(board, sideways, whole.model.panel, static_cast<int8_t>(all[i].row));
      const int y = all[i].rect.y + all[i].rect.height / 2;
      const bool first = i == 0 || all[i - 1].row != all[i].row;
      const bool last = i + 1 == count || all[i + 1].row != all[i].row;
      for (const Laid* laid : {&whole, &folded}) {
        // Every target still answers in its own middle.
        EXPECT_EQ(pressed(*laid, all[i].rect.x + all[i].rect.width / 2, y), all[i].value);
        if (first) EXPECT_EQ(pressed(*laid, 0, y), all[i].value);
        if (last) EXPECT_EQ(pressed(*laid, laid->screen.right() - 1, y), all[i].value);
      }
    }
  });
}

// A stepper takes a tap anywhere in its cell: the half it lands in says which way, also over the label and the value.
TEST(ReaderBarsLayout, EachHalfOfAStepperStepsItsWay) {
  const auto check = [](const Laid& laid, const size_t row) {
    for (size_t column = 0; column < rowsOf(laid)[row].count; ++column) {
      const uint8_t shown = rowsOf(laid)[row].cells[column];
      if (!ReaderLayoutSheet::isStepper(shown)) continue;
      const fui::Rect cell = cellRect(laid, row, column);
      const int16_t y = static_cast<int16_t>(cell.y + cell.height / 2);
      for (int16_t x = cell.x; x < cell.right(); ++x) {
        const int16_t wanted =
            ReaderLayoutSheet::stepValue(ReaderLayoutSheet::controlOf(shown), x >= cell.x + cell.width / 2);
        int taking = 0;
        for (const auto& hit : laid.hits) {
          if (!hit.rect.contains(x, y)) continue;
          ++taking;
          EXPECT_EQ(hit.action, ReaderLayoutSheet::ACTION_SHEET);
          EXPECT_EQ(hit.value, wanted) << "cell " << int{shown} << " at " << x - cell.x << " of " << cell.width;
        }
        EXPECT_EQ(taking, 1) << "cell " << int{shown} << " at " << x - cell.x << " of " << cell.width;
      }
    }
  };
  forEveryLayout([&](const Board& board, const Laid& whole) {
    if (!rb::isSheet(whole.model.panel)) return;
    const bool sideways = whole.screen.width > whole.screen.height;
    for (size_t row = 0; row < rowsOf(whole).size(); ++row) {
      check(whole, row);
      check(layOut(board, sideways, whole.model.panel, static_cast<int8_t>(row)), row);
    }
  });
}

// The same tap beside a control is on the bar, not on the page: it does not close the bars.
TEST(ReaderBarsLayout, TheScreensEdgesBelongToTheBarsAlongThem) {
  forEveryLayout([](const Board&, const Laid& laid) {
    for (int y = laid.area.y; y < laid.area.bottom(); ++y) {
      const bool inside = rb::onBars(laid.area, laid.model, laid.metrics, laid.area.width / 2, y);
      EXPECT_EQ(rb::onBars(laid.area, laid.model, laid.metrics, laid.screen.x, y), inside) << y;
      EXPECT_EQ(rb::onBars(laid.area, laid.model, laid.metrics, laid.screen.right() - 1, y), inside) << y;
    }
    EXPECT_TRUE(rb::onBars(laid.area, laid.model, laid.metrics, laid.area.width / 2, laid.screen.y));
    EXPECT_TRUE(rb::onBars(laid.area, laid.model, laid.metrics, laid.area.width / 2, laid.screen.bottom() - 1));
  });
}

// A switch of tab paints the new bars over the old ones only where they hide all of them (covers()), and has the page
// drawn again under them otherwise. Row by row, since the bars span the screen's width: covers() says yes exactly when
// every row the old bars took the new ones take too. And on every board some switch does owe the page, so the check
// would catch a covers() that always said yes.
TEST(ReaderBarsLayout, CoversAnswersForEveryRowOfTheOldBars) {
  const auto onRow = [](const Laid& laid, const int y) {
    return rb::onBars(laid.area, laid.model, laid.metrics, laid.area.x, y);
  };
  for (const Board& board : BOARDS) {
    for (const bool sideways : {false, true}) {
      bool pageOwed = false;
      for (const rb::Panel under : PANELS) {
        const Laid before = layOut(board, sideways, under);
        if (!fits(before)) continue;
        for (const rb::Panel over : PANELS) {
          const Laid after = layOut(board, sideways, over);
          if (!fits(after)) continue;
          SCOPED_TRACE(std::string(board.name) + (sideways ? " sideways, panel " : " upright, panel ") +
                       std::to_string(static_cast<int>(under)) + " to " + std::to_string(static_cast<int>(over)));
          bool hidden = true;
          for (int y = before.area.y; y < before.area.bottom(); ++y) {
            if (onRow(before, y) && !onRow(after, y)) hidden = false;
          }
          EXPECT_EQ(rb::covers(after.model, before.model, after.metrics, after.area.height), hidden);
          if (!hidden) pageOwed = true;
        }
      }
      SCOPED_TRACE(std::string(board.name) + (sideways ? " sideways" : " upright"));
      EXPECT_TRUE(pageOwed);
    }
  }
}

namespace {

// Every row of both parts of the Layout sheet on every board that has them: the bars whole, and folded to that row.
template <typename Check>
void forEveryFold(Check check) {
  forEveryLayout([&](const Board& board, const Laid& whole) {
    if (!rb::isSheet(whole.model.panel)) return;
    const bool sideways = whole.screen.width > whole.screen.height;
    for (uint8_t row = 0; row < rowsOf(whole).size(); ++row) {
      SCOPED_TRACE("row " + std::to_string(row));
      check(whole, layOut(board, sideways, whole.model.panel, static_cast<int8_t>(row)), row);
    }
  });
}

}  // namespace

// The finger that pressed a control finds it where it was, and nothing else of the bars takes a tap.
TEST(ReaderBarsLayout, AFoldedSheetKeepsItsRowInPlace) {
  forEveryFold([](const Laid& whole, const Laid& folded, const uint8_t row) {
    ReaderLayoutSheet::Target all[ReaderLayoutSheet::kMaxTargets];
    const uint8_t count = targetsOf(whole, all);
    std::vector<ReaderLayoutSheet::Target> wanted;
    std::copy_if(all, all + count, std::back_inserter(wanted), [&](const auto& t) { return t.row == row; });
    ASSERT_FALSE(wanted.empty());
    ASSERT_EQ(folded.hits.size(), wanted.size());
    for (size_t i = 0; i < wanted.size(); ++i) {
      EXPECT_EQ(folded.hits[i].action, ReaderLayoutSheet::ACTION_SHEET);
      EXPECT_EQ(folded.hits[i].value, wanted[i].value);
      const fui::Rect& taps = folded.hits[i].rect;
      const auto before = std::find_if(whole.hits.begin(), whole.hits.end(), [&](const auto& hit) {
        return hit.action == ReaderLayoutSheet::ACTION_SHEET && hit.value == wanted[i].value;
      });
      ASSERT_NE(before, whole.hits.end());
      EXPECT_EQ(taps.x, before->rect.x);
      EXPECT_EQ(taps.y, before->rect.y);
      EXPECT_EQ(taps.width, before->rect.width);
      EXPECT_EQ(taps.height, before->rect.height);
      // All of the control as drawn, its row and no more in height (touchRect).
      EXPECT_LE(taps.x, wanted[i].rect.x);
      EXPECT_GE(taps.right(), wanted[i].rect.right());
      EXPECT_EQ(taps.y, wanted[i].rect.y);
      EXPECT_EQ(taps.height, wanted[i].rect.height);
    }
  });
}

TEST(ReaderBarsLayout, AFoldedSheetLeavesThePageAroundItsRow) {
  forEveryFold([](const Laid&, const Laid& folded, uint8_t) {
    const fui::Rect band = rb::foldRect(folded.area, folded.model, folded.metrics);
    EXPECT_GE(band.y, 0);
    EXPECT_LE(band.bottom(), folded.area.bottom());
    for (const auto& hit : folded.hits) {
      EXPECT_GT(hit.rect.y, band.y + folded.metrics.rule);
      EXPECT_LT(hit.rect.bottom(), band.bottom() - folded.metrics.rule);
    }
    // Two thirds of the screen at the least, and more than half of the lowest (the Murphy held sideways, 236 px), where
    // the whole sheet leaves none.
    EXPECT_LE(band.height * (folded.area.height < 300 ? 2 : 3), folded.area.height);
    for (int y = 0; y < folded.area.height; ++y) {
      EXPECT_EQ(rb::onBars(folded.area, folded.model, folded.metrics, folded.area.width / 2, y),
                y >= band.y && y < band.bottom())
          << y;
    }
  });
}

// The line that says how to get the bars back: under the row, clear of it and of the rule, a line of text high.
TEST(ReaderBarsLayout, AFoldedSheetSaysUnderItsRowHowToUnfold) {
  forEveryFold([](const Laid& whole, const Laid& folded, const uint8_t row) {
    const fui::Rect band = rb::foldRect(folded.area, folded.model, folded.metrics);
    const fui::Rect hint = rb::hintRect(band, folded.metrics);
    EXPECT_GT(hint.y, cellRect(whole, row, 0).bottom());
    EXPECT_LT(hint.bottom(), band.bottom() - folded.metrics.rule);
    EXPECT_EQ(hint.height, folded.metrics.hint);
    EXPECT_GT(hint.height, 0);
    EXPECT_GE(hint.x, band.x);
    EXPECT_LE(hint.right(), band.right());
  });
}

// Folding uncovers the page, which is then drawn again; unfolding paints over it.
TEST(ReaderBarsLayout, TheWholeSheetCoversTheFoldedOne) {
  forEveryFold([](const Laid& whole, const Laid& folded, const uint8_t row) {
    const int16_t height = whole.area.height;
    EXPECT_TRUE(rb::covers(whole.model, folded.model, whole.metrics, height));
    EXPECT_FALSE(rb::covers(folded.model, whole.model, whole.metrics, height));
    EXPECT_TRUE(rb::covers(folded.model, folded.model, whole.metrics, height));
    rb::Model other = folded.model;
    other.foldedRow = static_cast<int8_t>(row == 0 ? 1 : 0);
    EXPECT_FALSE(rb::covers(folded.model, other, whole.metrics, height));
    const fui::Rect band = rb::foldRect(folded.area, folded.model, folded.metrics);
    const fui::Rect bottom = rb::bottomRect(whole.area, whole.model, whole.metrics);
    EXPECT_GE(band.y, bottom.y);
    EXPECT_LE(band.bottom(), bottom.bottom());
  });
}

// The fold opens on the row of the press, found by what the press fired.
TEST(ReaderBarsLayout, EveryPressOfTheSheetHasItsTarget) {
  for (const rb::Panel panel : SHEETS) {
    const Laid laid = layOut(BOARDS[0], false, panel);
    ReaderLayoutSheet::Target all[ReaderLayoutSheet::kMaxTargets];
    const uint8_t count = targetsOf(laid, all);
    for (int16_t i = 0; i < count; ++i) EXPECT_EQ(ReaderLayoutSheet::targetOf(all, count, all[i].value), i);
    EXPECT_EQ(ReaderLayoutSheet::targetOf(all, count, ReaderLayoutSheet::stepValue(ReaderLayout::Control::Count, true)),
              -1);
  }
}

// Each tab but More opens a panel of its own, and the sheet's two tabs a part of it each.
TEST(ReaderBarsLayout, EachTabOpensAPanelOfItsOwn) {
  std::vector<rb::Panel> opened;
  for (uint8_t tab = 0; tab < rb::kTabCount; ++tab) {
    const rb::Panel panel = rb::panelOf(static_cast<rb::Tab>(tab));
    EXPECT_EQ(panel == rb::Panel::None, static_cast<rb::Tab>(tab) == rb::Tab::More);
    EXPECT_EQ(std::count(opened.begin(), opened.end(), panel), 0);
    opened.push_back(panel);
  }
  EXPECT_EQ(opened.size(), std::size(PANELS));
  EXPECT_EQ(rb::partOf(rb::Panel::Text), ReaderLayoutSheet::Part::Text);
  EXPECT_EQ(rb::partOf(rb::Panel::Layout), ReaderLayoutSheet::Part::Layout);
}

// Auto-Rotate switches in place, and the pass that shows its new state left the button without its frame (Picco,
// 2026-12-30).
TEST(ReaderBarsLayout, AButtonJustTappedKeepsItsFrame) {
  for (const Board& board : BOARDS) {
    if (!board.touch) continue;  // no taps
    SCOPED_TRACE(board.name);
    const auto frames = [&](const std::optional<rb::Button> tapped) {
      const Laid laid = layOut(board, false, rb::Panel::Orientation, ReaderLayoutSheet::kAllRows, tapped);
      const auto button = std::find_if(laid.hits.begin(), laid.hits.end(), [](const fui::Interaction& hit) {
        return hit.action == rb::ACTION_BAR && hit.value == static_cast<int16_t>(rb::Button::AutoRotate);
      });
      if (button == laid.hits.end()) return std::ptrdiff_t{-1};
      return std::count_if(laid.framed.begin(), laid.framed.end(), [&](const fui::Rect& rect) {
        return rect.x == button->rect.x && rect.y == button->rect.y && rect.width == button->rect.width;
      });
    };
    EXPECT_EQ(frames(std::nullopt), 1);
    EXPECT_EQ(frames(rb::Button::AutoRotate), 1);
  }
}
