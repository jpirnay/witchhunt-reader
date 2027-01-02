// Whether the reader bars show their texts whole: the buttons and rows of every panel, and the Layout sheet with every
// value each control can have, in every translation, at every board's size, upright and sideways, in the faces the
// device draws them in.
#include <FreeInkApp.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "activities/reader/ReaderBarsLayout.h"
#include "ui_faces/FaceTarget.h"
#include "ui_faces/UiFaces.h"

namespace fui = freeink::ui;
namespace rb = ReaderBarsLayout;
using namespace uifaces;

namespace {

struct Board {
  const char* name;
  int16_t width;  // upright
  int16_t height;
  bool touch;
  int16_t tabBar;  // ListTabBar::HEIGHT
  const Faces& faces;
  fui::Insets covered;  // what the case covers, upright (BoardConfig's viewableInsets)
  int knownCut;         // texts still cut over all languages, held upright and sideways
};
constexpr fui::Insets COVERED{9, 3, 3, 3};
constexpr fui::Insets A4_COVERED{24, 12, 16, 12};
const Board BOARDS[] = {
    {"X4", 480, 800, false, 54, NORMAL, COVERED, 0},
    {"X4 Large", 480, 800, false, 54, LARGE, COVERED, 0},
    {"X4 Pro", 480, 800, true, 54, NORMAL, COVERED, 0},
    {"X4 Pro Large", 480, 800, true, 54, LARGE, COVERED, 0},
    {"X3", 528, 792, false, 54, NORMAL, COVERED, 0},
    {"EEGO A4 Large", 552, 768, true, 54, LARGE, A4_COVERED, 0},
    {"Murphy", 240, 416, true, 34, MURPHY_NORMAL, COVERED, 0},
    {"Murphy Large", 240, 416, true, 34, NORMAL, COVERED, 0},
};

// The controls in ReaderLayout::Control's order, and every value ReaderBarsController::cellValue() gives each.
struct ControlTexts {
  const char* label;
  std::vector<const char*> values;
};
const ControlTexts CONTROLS[ReaderLayout::kControlCount] = {
    {"STR_LAYOUT_SIZE", {"24"}},
    {"STR_LAYOUT_LINES", {"100%", "STR_BOOK_S_STYLE"}},
    {"STR_LAYOUT_MARGIN", {"100"}},
    {"STR_LAYOUT_DARKNESS", {"STR_NORMAL", "STR_DARK", "STR_EXTRA_DARK", "STR_MAX_DARK", "STR_LIGHT"}},
    {"STR_LAYOUT_WEIGHT", {"STR_NORMAL", "+½", "+1", "+1½", "STR_LAYOUT_WEIGHT_NONE"}},
    {"STR_LAYOUT_WORDS", {"60%", "100%", "200%"}},
    {"STR_LAYOUT_LETTERS", {"-0.10", "0", "+0.02", "+0.08", "+0.10"}},
    {"STR_LAYOUT_PARAGRAPH_GAP", {"STR_ON", "STR_OFF"}},
    {"STR_LAYOUT_ALIGN", {"STR_JUSTIFY", "STR_ALIGN_LEFT", "STR_CENTER", "STR_ALIGN_RIGHT", "STR_BOOK_S_STYLE"}},
    {"STR_LAYOUT_HYPHENS", {"STR_ON", "STR_OFF"}},
    {"STR_LAYOUT_BOOK_STYLE", {"STR_ON", "STR_OFF"}},
};

struct SheetTarget final : FaceTarget {
  using FaceTarget::FaceTarget;
  struct Text {
    std::string text;
    fui::Rect rect;
    fui::TextStyle style;
    int width;
    rb::Panel panel;
  };
  std::vector<Text> written;
  rb::Panel panel = rb::Panel::None;  // being drawn
  std::vector<fui::Rect> dots;        // the mark of the orientation the book is read in
  void text(const fui::Rect rect, const char* text, const fui::TextStyle style) override {
    const int oneLine = measureText(style.font, text, style).width;
    const bool wraps = oneLine > rect.width && drawnWhole(*this, rect, text, style);
    written.push_back(
        {text, rect, style, wraps ? fui::measureWrappedText(*this, text, style, rect.width).width : oneLine, panel});
  }
  void fill(const fui::Rect rect, fui::Paint, const uint8_t radius, uint8_t) override {
    if (rect.width == rect.height && radius == rect.width / 2) dots.push_back(rect);
  }
};

// Where a text's ink starts and ends in its rect.
int inkLeft(const SheetTarget::Text& text) {
  const int spare = text.rect.width - text.width;
  return text.rect.x + (text.style.align == fui::TextAlign::Center  ? spare / 2
                        : text.style.align == fui::TextAlign::Right ? spare
                                                                    : 0);
}

// Whether the ink of a stepper's sign meets that of `text`. The sign's lies around the middle of its rect.
bool meets(const SheetTarget::Text& sign, const SheetTarget::Text& text, const int signHeight) {
  const int middle = sign.rect.y + sign.rect.height / 2;
  return sign.panel == text.panel && middle + signHeight / 2 > text.rect.y &&
         middle - signHeight / 2 < text.rect.bottom() && inkLeft(sign) + sign.width > inkLeft(text) &&
         inkLeft(text) + text.width > inkLeft(sign);
}

// A screen of the board, for `draw` to put the bars on.
template <typename Draw>
void onScreen(const Board& board, const bool sideways, SheetTarget& target, const Draw& draw) {
  const fui::ThemeTokens tokens = fui::themeTokensForLineHeight(target.lineHeight(fui::FONT_SLOT_BODY));
  fui::DeviceContext device;
  device.width = sideways ? board.height : board.width;
  device.height = sideways ? board.width : board.height;
  device.hasTouch = board.touch;
  const fui::Insets& covered = board.covered;
  device.safeArea = sideways ? fui::Insets{covered.left, covered.top, covered.right, covered.bottom} : covered;
  const fui::InputSnapshot input{};
  fui::InteractionBuffer<26> interactions;
  fui::Frame<26> frame(target, device, input, interactions);
  fui::Screen<26> screen(frame, tokens);
  const fui::Rect area = screen.contentRect();
  draw(screen, area, rb::metricsFor(target, tokens, board.tabBar, board.touch, area.width, area.height));
}

// The texts of both parts of the sheet as the board draws them.
std::vector<SheetTarget::Text> draw(const Board& board, const bool sideways, const ReaderLayoutSheet::Model& sheet) {
  SheetTarget target(board.faces, board.width < 400 ? MURPHY_NORMAL.small : NORMAL.small);
  for (const rb::Panel panel : {rb::Panel::Text, rb::Panel::Layout}) {
    target.panel = panel;
    onScreen(board, sideways, target, [&](fui::Screen<26>& screen, const fui::Rect& area, const rb::Metrics& metrics) {
      rb::Model model;
      model.panel = panel;
      model.layout = &sheet;
      ASSERT_TRUE(rb::panelFits(model, metrics, area.height));
      ReaderLayoutSheet::build(screen, rb::sheetRect(area, model, metrics), sheet, metrics.sheet, rb::partOf(panel));
    });
  }
  return target.written;
}

}  // namespace

TEST(LayoutSheetText, EveryLabelAndValueIsWholeInEveryLanguage) {
  const std::vector<Language> all = languages();
  const auto english = std::find_if(all.begin(), all.end(), [](const Language& l) { return l.name == "english"; });
  ASSERT_NE(english, all.end());
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    std::set<std::string> cut;
    int measured = 0;
    for (const bool sideways : {false, true}) {
      for (const Language& language : all) {
        const auto textOf = [&](const std::string& key) -> std::string {
          if (key.compare(0, 4, "STR_") != 0) return key;
          const auto found = language.strings.find(key);
          if (found != language.strings.end()) return found->second;
          // As the device shows a text with no translation.
          const auto fallback = english->strings.find(key);
          if (fallback != english->strings.end()) return fallback->second;
          ADD_FAILURE() << "no such text: " << key;
          return "";
        };
        if (textOf("STR_ON").empty() || !measurable(textOf("STR_ON") + textOf("STR_LAYOUT_LINES"))) continue;
        // Each control's next value with every pass, until the longest list of them is through.
        for (size_t pass = 0; pass < 5; ++pass) {
          std::vector<std::string> texts;
          texts.reserve(4 + 2 * ReaderLayout::kControlCount);
          const auto keep = [&](const std::string& text) { return texts.emplace_back(text).c_str(); };
          ReaderLayoutSheet::Model sheet;
          // The family's name, or that the book's own fonts are used (ReaderBarsController::fontOptionLabel()).
          sheet.font = {keep(textOf("STR_LAYOUT_FONT")), keep(pass % 2 ? "Literata" : textOf("STR_BOOK_FONTS"))};
          sheet.scope = {keep(textOf("STR_LAYOUT_SCOPE")),
                         keep(textOf(pass % 2 ? "STR_LAYOUT_SCOPE_ALL" : "STR_LAYOUT_SCOPE_BOOK"))};
          for (uint8_t c = 0; c < ReaderLayout::kControlCount; ++c) {
            const std::vector<const char*>& values = CONTROLS[c].values;
            sheet.controls[c] = {keep(textOf(CONTROLS[c].label)), keep(textOf(values[pass % values.size()]))};
          }
          const std::vector<SheetTarget::Text> drawn = draw(board, sideways, sheet);
          for (const SheetTarget::Text& text : drawn) {
            ++measured;
            if (text.width > text.rect.width) {
              cut.insert(language.name + (sideways ? " sideways: " : " upright: ") + text.text + ": " +
                         std::to_string(text.width) + " px, room for " + std::to_string(text.rect.width));
            }
            if (text.text != "-" && text.text != "+") continue;
            // A third of its line: what a "+" has in the faces here.
            const int height = board.faces.body.lineHeight() / 3;
            for (const SheetTarget::Text& other : drawn) {
              if (&other != &text && meets(text, other, height)) {
                cut.insert(language.name + (sideways ? " sideways: " : " upright: ") + text.text + " on " + other.text);
              }
            }
          }
        }
      }
    }
    std::string list;
    for (const std::string& text : cut) list += "\n  " + text;
    EXPECT_EQ(static_cast<int>(cut.size()), board.knownCut) << list;
    EXPECT_GE(measured, 25 * 5 * 20);
  }
}

// The other panels: the Navigation list, the four orientations with each one marked and Auto-Rotate on and off, and
// Progress with the longest values it gets. The title above them is a book's, and may be cut.
TEST(ReaderBarsText, EveryButtonAndRowIsWholeInEveryLanguage) {
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    std::set<std::string> cut;
    int measured = 0;
    for (const bool sideways : {false, true}) {
      for (const Language& language : all) {
        bool drawable = true;
        const auto textOf = [&](const char* key) -> std::string {
          const auto found = language.strings.find(key);
          if (found == language.strings.end() || !measurable(found->second)) drawable = false;
          return found == language.strings.end() ? "" : found->second;
        };
        // As ReaderBarsController::fillList() and model() put them.
        const std::string navigation[] = {textOf("STR_SELECT_CHAPTER"), textOf("STR_STARRED_PAGES"),
                                          textOf("STR_GO_TO_PRINTED_PAGE"), textOf("STR_SEARCH"),
                                          textOf("STR_GO_HOME_BUTTON")};
        const std::string rotate[] = {textOf("STR_AUTO_ROTATE") + ": " + textOf("STR_ON"),
                                      textOf("STR_AUTO_ROTATE") + ": " + textOf("STR_OFF")};
        const std::string orientations[] = {textOf("STR_PORTRAIT"), textOf("STR_LANDSCAPE_CW"), textOf("STR_INVERTED"),
                                            textOf("STR_LANDSCAPE_CCW")};
        const std::string book = textOf("STR_BOOK"), chapter = textOf("STR_CHAPTER"),
                          time = textOf("STR_READING_STATS_TOTAL_TIME"), goTo = textOf("STR_GO_TO_PERCENT"),
                          pull = textOf("STR_SYNC_PULL"), push = textOf("STR_SYNC_PUSH");
        if (!drawable) continue;
        const auto check = [&](rb::Model model) {
          model.title = "";
          SheetTarget target(board.faces, board.width < 400 ? MURPHY_NORMAL.small : NORMAL.small);
          onScreen(board, sideways, target,
                   [&](fui::Screen<26>& screen, const fui::Rect& area, const rb::Metrics& metrics) {
                     if (!rb::panelFits(model, metrics, area.height)) return;
                     rb::build(screen, model, metrics, fui::TabBarProps{});
                   });
          const std::string where = language.name + (sideways ? " sideways: " : " upright: ");
          for (size_t i = 0; i < target.written.size(); ++i) {
            const SheetTarget::Text& text = target.written[i];
            ++measured;
            if (text.width > text.rect.width) {
              cut.insert(where + text.text + ": " + std::to_string(text.width) + " px, room for " +
                         std::to_string(text.rect.width));
            }
            // A value in its label's rect starts after the label ends.
            if (i > 0 && target.written[i - 1].rect.y == text.rect.y && target.written[i - 1].rect.x == text.rect.x &&
                inkLeft(text) <= inkLeft(target.written[i - 1]) + target.written[i - 1].width) {
              cut.insert(where + target.written[i - 1].text + " runs into " + text.text);
            }
            for (const fui::Rect& dot : target.dots) {
              if (dot.y >= text.rect.y && dot.bottom() <= text.rect.bottom() && dot.x >= text.rect.x - 40 &&
                  dot.x < text.rect.right() && inkLeft(text) <= dot.right()) {
                cut.insert(where + text.text + " runs into its mark");
              }
            }
          }
        };
        rb::Model model;
        model.panel = rb::Panel::Navigation;
        for (const std::string& label : navigation) model.list[model.listCount++] = {label.c_str()};
        check(model);
        for (int marked = 0; marked < 4; ++marked) {
          model = {};
          model.panel = rb::Panel::Orientation;
          for (int i = 0; i < 4; ++i)
            model.list[model.listCount++] = {orientations[i].c_str(), rb::Button::Portrait, i == marked};
          model.list[model.listCount++] = {rotate[marked % 2].c_str()};
          check(model);
        }
        model = {};
        model.panel = rb::Panel::Progress;
        model.bookLabel = book.c_str();
        model.bookValue = "100%";
        model.chapterLabel = chapter.c_str();
        model.chapterValue = "1000 / ~1000";
        model.timeLabel = time.c_str();
        model.timeValue = "1000h 59m";
        model.goToLabel = goTo.c_str();
        model.syncPullLabel = pull.c_str();
        model.syncPushLabel = push.c_str();
        check(model);
      }
    }
    std::string list;
    for (const std::string& text : cut) list += "\n  " + text;
    EXPECT_TRUE(cut.empty()) << list;
    EXPECT_GE(measured, 25 * 20);
  }
}
