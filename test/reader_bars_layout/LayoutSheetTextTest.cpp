// Whether the reader's Layout sheet shows its labels and values whole: every control with every value it can have, in
// every translation, at every board's size, upright and sideways, in the faces the device draws them in.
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
constexpr fui::Insets MURPHY_COVERED{2, 2, 12, 2};
const Board BOARDS[] = {
    {"X4", 480, 800, false, 54, NORMAL, COVERED, 0},
    {"X4 Large", 480, 800, false, 54, LARGE, COVERED, 0},
    {"X4 Pro", 480, 800, true, 54, NORMAL, COVERED, 0},
    {"X4 Pro Large", 480, 800, true, 54, LARGE, COVERED, 0},
    {"X3", 528, 792, false, 54, NORMAL, COVERED, 0},
    {"EEGO A4 Large", 552, 768, true, 54, LARGE, A4_COVERED, 0},
    {"Murphy", 240, 416, true, 34, MURPHY_NORMAL, MURPHY_COVERED, 0},
    {"Murphy Large", 240, 416, true, 34, NORMAL, MURPHY_COVERED, 0},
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
  };
  std::vector<Text> written;
  void text(const fui::Rect rect, const char* text, const fui::TextStyle style) override {
    written.push_back({text, rect, style, measureText(style.font, text, style).width});
  }
};

// The texts of the sheet as the board draws it; none where the screen is too low for one (the Murphy held sideways).
std::vector<SheetTarget::Text> draw(const Board& board, const bool sideways, const ReaderLayoutSheet::Model& sheet) {
  SheetTarget target(board.faces, board.width < 400 ? MURPHY_NORMAL.small : NORMAL.small);
  const fui::ThemeTokens tokens = fui::themeTokensForLineHeight(target.lineHeight(fui::FONT_SLOT_BODY));
  fui::DeviceContext device;
  device.width = sideways ? board.height : board.width;
  device.height = sideways ? board.width : board.height;
  device.hasTouch = board.touch;
  const fui::Insets& covered = board.covered;
  device.safeArea = sideways ? fui::Insets{covered.left, covered.top, covered.right, covered.bottom} : covered;
  const fui::InputSnapshot input{};
  fui::InteractionBuffer<24> interactions;
  fui::Frame<24> frame(target, device, input, interactions);
  fui::Screen<24> screen(frame, tokens);
  const fui::Rect area = screen.contentRect();
  rb::Model model;
  model.panel = rb::Panel::Layout;
  model.layout = &sheet;
  const rb::Metrics metrics = rb::metricsFor(target, tokens, board.tabBar, board.touch, area.width, area.height);
  if (!rb::layoutFits(metrics, area.height)) return {};
  ReaderLayoutSheet::build(screen, rb::sheetRect(area, model, metrics), sheet, metrics.sheet);
  return target.written;
}

}  // namespace

TEST(LayoutSheetText, EveryLabelAndValueIsWholeInEveryLanguage) {
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    std::set<std::string> cut;
    int measured = 0;
    for (const bool sideways : {false, true}) {
      for (const Language& language : all) {
        const auto textOf = [&](const std::string& key) -> std::string {
          if (key.compare(0, 4, "STR_") != 0) return key;
          const auto found = language.strings.find(key);
          return found == language.strings.end() ? "" : found->second;
        };
        if (textOf("STR_ON").empty() || !inBuiltInFaces(textOf("STR_ON") + textOf("STR_LAYOUT_LINES"))) continue;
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
