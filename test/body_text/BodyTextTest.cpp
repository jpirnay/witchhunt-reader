// The texts screens write into their own body: statuses, hints, errors, System Information's rows, and their titles.
//
// The device draws them through BodyText.h. This wraps them with the device's own wrapping, in its faces, at each kind
// of board's size, and takes them from the sources: a new drawBodyText() is measured in every translation with no line
// added here, and so is a text drawn on one line by itself, which was the bug ("No Wi-Fi networks fou...").
#include <TextWrap.h>
#include <Utf8.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "components/themes/BodyText.h"
#include "components/themes/PopupLayout.h"
#include "ui_faces/UiFaces.h"

using namespace uifaces;

namespace {

enum class FontStyle { Regular, Bold };

// What BodyText asks of a renderer, in one board's faces.
struct FaceRenderer {
  const Faces& faces;
  struct Line {
    int fontId, x, y;
    std::string text;
  };
  mutable std::vector<Line> drawn;
  int width = 0;
  int height = 0;

  int getScreenWidth() const { return width; }
  int getScreenHeight() const { return height; }

  const Face& face(const int fontId) const {
    return fontId == SMALL_FONT_ID ? faces.small : fontId == UI_12_FONT_ID ? faces.title : faces.body;
  }
  int getLineHeight(const int fontId) const { return face(fontId).lineHeight(); }
  int getTextWidth(const int fontId, const char* text, const FontStyle style) const {
    return face(fontId).textWidth(text, style == FontStyle::Bold);
  }
  int getFontAscenderSize(const int fontId) const { return face(fontId).regular.ascender; }
  // As GfxRenderer::truncatedText and wrappedText, for text without syllables to mind.
  std::string truncatedText(const int fontId, const char* text, const int width, const FontStyle style) const {
    const auto measure = [&](const std::string& line) { return getTextWidth(fontId, line.c_str(), style); };
    std::string line = text;
    if (measure(line) <= width) return line;
    while (!line.empty() && measure(line + "\xE2\x80\xA6") > width) {
      do line.pop_back();
      while (!line.empty() && (static_cast<uint8_t>(line.back()) & 0xC0) == 0x80);
      if (!line.empty() && static_cast<uint8_t>(line.back()) >= 0xC0) line.pop_back();
    }
    return line + "\xE2\x80\xA6";
  }
  std::vector<std::string> wrappedText(const int fontId, const char* text, const int width, const int maxLines,
                                       const FontStyle style, bool* whole) const {
    const auto measure = [&](const std::string& line) { return getTextWidth(fontId, line.c_str(), style); };
    const auto truncate = [&](const std::string& line) { return truncatedText(fontId, line.c_str(), width, style); };
    return textWrap::wrapLines(text, width, maxLines, nullptr, measure, truncate, whole);
  }
  void drawText(const int fontId, const int x, const int y, const char* text, bool, FontStyle) const {
    drawn.push_back({fontId, x, y, text});
  }
};

struct Board {
  const char* name;
  int width;
  int height;
  const Faces& faces;
  int sidePadding;  // ThemeMetrics::contentSidePadding
};
const Board BOARDS[] = {
    {"Murphy", 240, 416, MURPHY_NORMAL, 8}, {"Murphy Large", 240, 416, NORMAL, 8}, {"X4", 480, 800, NORMAL, 20},
    {"X4 Large", 480, 800, LARGE, 20},      {"X3", 528, 792, NORMAL, 20},          {"X3 Large", 528, 792, LARGE, 20},
};
constexpr int BEZEL = 3;

// A text as a call in the sources draws it.
struct Text {
  std::string site;
  std::string key;
  int fontId;
  FontStyle style;
  bool operator<(const Text& other) const {
    return std::tie(key, fontId, style, site) < std::tie(other.key, other.fontId, other.style, other.site);
  }
};

int fontIn(const std::string& call, const int fallback) {
  const std::pair<const char*, int> faces[] = {{"SMALL_FONT_ID", SMALL_FONT_ID},
                                               {"UI_10_FONT_ID", UI_10_FONT_ID},
                                               {"UI_12_FONT_ID", UI_12_FONT_ID},
                                               {"FIT_BODY_FONT_ID", UI_10_FONT_ID},
                                               {"FIT_TITLE_FONT_ID", UI_12_FONT_ID}};
  for (const auto& [name, fontId] : faces) {
    if (call.find(name) != std::string::npos) return fontId;
  }
  return fallback;
}

// Every text of a translation given to a screen as `field`, for one that draws whichever it is given.
std::set<Text> textsGivenAs(const std::string& field, const int fontId, const FontStyle style) {
  const std::regex given("\\." + field + " = StrId::(STR_[A-Z0-9_]+)");
  std::set<Text> texts;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(std::string(SRC_DIR) + "/activities")) {
    if (entry.path().extension() != ".cpp" && entry.path().extension() != ".h") continue;
    std::ifstream file(entry.path(), std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(file), {}};
    for (std::sregex_iterator found(source.begin(), source.end(), given), none; found != none; ++found) {
      texts.insert({entry.path().filename().string(), found->str(1), fontId, style});
    }
  }
  return texts;
}

// Every text of a translation put into a variable that a screen draws a message from: `reason = tr(STR_...)`. A
// question's fields are ConfirmDialogTest's.
std::set<Text> textsOfMessages() {
  static const std::regex ASSIGNED(
      "[^.\\w](reason|detail|secondaryDetail|completeNote_|\\w*Msg|\\w*[mM]essage_?|\\w*Error_?|\\w*Message)\\s*=\\s*(["
      "^;]*);");
  static const std::regex KEY("STR_[A-Z0-9_]+");
  std::set<Text> texts;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(std::string(SRC_DIR) + "/activities")) {
    if (entry.path().extension() != ".cpp") continue;
    std::ifstream file(entry.path(), std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(file), {}};
    for (std::sregex_iterator found(source.begin(), source.end(), ASSIGNED), none; found != none; ++found) {
      const std::string value = found->str(2);
      for (std::sregex_iterator key(value.begin(), value.end(), KEY), last; key != last; ++key) {
        texts.insert({entry.path().filename().string(), key->str(), UI_10_FONT_ID, FontStyle::Regular});
      }
    }
  }
  return texts;
}

// Every text of a translation that a call of `function` names, with the face and style named in the call.
std::set<Text> textsDrawnBy(const std::string& function, const int fallbackFont, const bool fallbackBold = false) {
  static const std::regex KEY("STR_[A-Z0-9_]+");
  std::set<Text> texts;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(std::string(SRC_DIR) + "/activities")) {
    if (entry.path().extension() != ".cpp") continue;
    std::ifstream file(entry.path(), std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(file), {}};
    for (size_t at = 0; (at = source.find(function + "(", at)) != std::string::npos;) {
      size_t end = at + function.size() + 1;
      for (int depth = 1; depth > 0 && end < source.size(); ++end)
        depth += source[end] == '(' ? 1 : source[end] == ')' ? -1 : 0;
      const std::string call = source.substr(at, end - at);
      const auto line = std::count(source.begin(), source.begin() + static_cast<std::ptrdiff_t>(at), '\n') + 1;
      at = end;
      const bool bold = fallbackBold || call.find("BOLD") != std::string::npos ||
                        call.find(".bold = true") != std::string::npos || call.find("titleStyle") != std::string::npos;
      const int font = call.find("titleStyle") != std::string::npos ? UI_12_FONT_ID : fontIn(call, fallbackFont);
      for (std::sregex_iterator key(call.begin(), call.end(), KEY), none; key != none; ++key) {
        texts.insert({entry.path().filename().string() + ":" + std::to_string(line), key->str(), font,
                      bold ? FontStyle::Bold : FontStyle::Regular});
      }
    }
  }
  return texts;
}

// Every title of a translation: named in a drawHeader() call, given by a list screen's headerTitle(), asked for on the
// keyboard, or the name of the setting whose submenu or list of values it is.
std::set<Text> titles() {
  std::set<Text> texts = textsDrawnBy("GUI.drawHeader", UI_12_FONT_ID, /*fallbackBold=*/true);
  texts.merge(textsDrawnBy("make_unique<KeyboardEntryActivity>", UI_12_FONT_ID, /*fallbackBold=*/true));
  const std::regex elsewhere[] = {
      std::regex("headerTitle\\(\\) const \\{([^}]*)\\}"), std::regex("withSubmenu\\((StrId::STR_[A-Z0-9_]+)"),
      std::regex("SettingInfo::\\w*\\(\\s*(StrId::STR_[A-Z0-9_]+)[^;]*?withSelectorActivity")};
  static const std::regex KEY("STR_[A-Z0-9_]+");
  for (const auto& entry : std::filesystem::recursive_directory_iterator(SRC_DIR)) {
    if (entry.path().extension() != ".cpp" && entry.path().extension() != ".h") continue;
    std::ifstream file(entry.path(), std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(file), {}};
    for (const std::regex& place : elsewhere) {
      for (std::sregex_iterator found(source.begin(), source.end(), place), none; found != none; ++found) {
        const std::string named = found->str(1);
        for (std::sregex_iterator key(named.begin(), named.end(), KEY), last; key != last; ++key) {
          texts.insert({entry.path().filename().string(), key->str(), UI_12_FONT_ID, FontStyle::Bold});
        }
      }
    }
  }
  return texts;
}

// Calls `check(board, renderer, text, string)` for each text in every language it can be measured in.
template <typename Check>
void inEveryLanguage(const std::set<Text>& texts, const Check& check) {
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    const FaceRenderer renderer{board.faces, {}, board.width, board.height};
    int measured = 0;
    for (const Language& language : all) {
      SCOPED_TRACE(language.name);
      for (const Text& text : texts) {
        const auto found = language.strings.find(text.key);
        if (found == language.strings.end() || !inBuiltInFaces(found->second)) continue;
        ++measured;
        check(board, renderer, text, found->second);
      }
    }
    EXPECT_GE(measured, 25 * static_cast<int>(texts.size()));
  }
}

std::string joined(const BodyText::Fitted& text) {
  std::string all;
  for (const std::string& line : text.lines) all += line + " | ";
  return all;
}

}  // namespace

// A screen that draws a translated text on one line itself has to be sure of its length: drawCenteredText() cuts it at
// the screen's edges. Where this fails, the call wants to be GUI.drawBodyText().
TEST(BodyText, ATextDrawnOnOneLineFitsIt) {
  const std::set<Text> texts = textsDrawnBy("renderer.drawCenteredText", UI_12_FONT_ID);
  ASSERT_GE(texts.size(), 10u);
  inEveryLanguage(texts, [](const Board& board, const FaceRenderer& renderer, const Text& text, const std::string& s) {
    EXPECT_LE(renderer.getTextWidth(text.fontId, s.c_str(), text.style), board.width) << text.site << " " << s;
  });
}

// A third of the screen's height is less than any of them has: most start in the middle of the screen, over a hint.
TEST(BodyText, EveryBodyTextIsWholeInEveryLanguage) {
  std::set<Text> texts = textsDrawnBy("GUI.drawBodyText", UI_10_FONT_ID);
  texts.merge(textsDrawnBy("GUI.fitBodyText", UI_10_FONT_ID));
  texts.merge(textsGivenAs("hintId", SMALL_FONT_ID, FontStyle::Regular));  // SliderPickerActivity
  texts.merge(textsOfMessages());
  ASSERT_GE(texts.size(), 100u);
  inEveryLanguage(texts, [&](const Board& board, const FaceRenderer& renderer, const Text& text, const std::string& s) {
    const int width = board.width - 2 * BEZEL - 2 * board.sidePadding;
    const BodyText::Fitted fitted =
        BodyText::fit(renderer, s.c_str(), text.fontId, text.style, width, board.height / 3);
    EXPECT_TRUE(fitted.whole) << text.site << " " << joined(fitted);
  });
}

// Over its line there are 15 px (HeaderLayout::OVERLAY_TITLE_TOP) and the bezel for the second one a long title takes.
TEST(BodyText, AnOverlaysTitleIsWholeInItsPlace) {
  constexpr int ABOVE = 15 + BEZEL;
  std::set<Text> texts = textsDrawnBy("GUI.drawOverlayTitle", UI_12_FONT_ID, /*fallbackBold=*/true);
  texts.merge(textsGivenAs("titleId", UI_12_FONT_ID, FontStyle::Bold));  // SliderPickerActivity
  ASSERT_GE(texts.size(), 6u);
  inEveryLanguage(texts, [&](const Board& board, const FaceRenderer& renderer, const Text& text, const std::string& s) {
    const BodyText::Fitted fitted =
        BodyText::fitTitle(renderer, s.c_str(), text.fontId, text.style, board.width - 2 * BEZEL);
    EXPECT_TRUE(fitted.whole) << text.site << " " << joined(fitted);
    EXPECT_LE(BodyText::heightOf(renderer, fitted), renderer.getLineHeight(text.fontId) + ABOVE);
  });
}

// A title's room in Lyra's header, and Tiles' and Carousel's: the screen inside its margins, and one more margin
// between it and a subtitle.
int headerWidth(const Board& board, const char* subtitle) {
  return board.width - (subtitle ? 3 : 2) * board.sidePadding;
}

BodyText::Header headerFor(const Board& board, const FaceRenderer& renderer, const std::string& title,
                           const char* subtitle) {
  return BodyText::fitHeader(renderer, title.c_str(), UI_12_FONT_ID, FontStyle::Bold, subtitle, SMALL_FONT_ID,
                             FontStyle::Regular, headerWidth(board, subtitle));
}

// Known: some of the longest at the Murphy's Large size, whose smallest face is the other boards' ("Netzwerknamen
// eingeben (SSID)"), and one in Portuguese on every board. Classic's title stands between the clock and the battery,
// which leaves it a third less of that panel: not measured here (docs/future_work/murphy-small-screen.md).
TEST(BodyText, EveryScreensTitleIsWholeInItsHeader) {
  const std::set<Text> texts = titles();
  ASSERT_GE(texts.size(), 80u);
  constexpr int KNOWN_CUT = 66;
  int cut = 0;
  inEveryLanguage(texts, [&](const Board& board, const FaceRenderer& renderer, const Text& text, const std::string& s) {
    const BodyText::Header header = headerFor(board, renderer, s, nullptr);
    if ((board.width == 240 && &board.faces != &MURPHY_NORMAL) || text.key == "STR_SLEEP_COVER_OVERLAY") {
      cut += !header.title.whole;
    } else {
      EXPECT_TRUE(header.title.whole) << text.site << " " << joined(header.title);
    }
  });
  EXPECT_LE(cut, KNOWN_CUT);
}

// The headers of every board and theme share this: only a title that was cut may look different.
TEST(BodyText, AHeaderWhoseTitleFitsIsDrawnAsItAlwaysWas) {
  const std::set<Text> texts = titles();
  int kept = 0, smaller = 0;
  inEveryLanguage(texts, [&](const Board& board, const FaceRenderer& renderer, const Text&, const std::string& s) {
    for (const char* subtitle : {"3 / 12", "2.60-murphy", "0 Wi-Fi networks found"}) {
      const int width = headerWidth(board, subtitle);
      const int titleNeeds = renderer.getTextWidth(UI_12_FONT_ID, s.c_str(), FontStyle::Bold);
      const int subtitleNeeds = renderer.getTextWidth(SMALL_FONT_ID, subtitle, FontStyle::Regular);
      // What the title was given: all it needs, unless the two do not fit and it is the wider, or over half as well.
      const bool titleFitted = titleNeeds + subtitleNeeds <= width ||
                               (titleNeeds <= subtitleNeeds && !(titleNeeds > width / 2 && subtitleNeeds > width / 2));
      const BodyText::Header header = headerFor(board, renderer, s, subtitle);
      if (!titleFitted) {
        ++smaller;
        EXPECT_NE(header.title.fontId, UI_12_FONT_ID) << s;
        continue;
      }
      ++kept;
      EXPECT_EQ(header.title.fontId, UI_12_FONT_ID) << s;
      EXPECT_EQ(header.title.lines, std::vector<std::string>{s});
      EXPECT_EQ(header.subtitle.lines,
                std::vector<std::string>{renderer.truncatedText(
                    SMALL_FONT_ID, subtitle, std::min(subtitleNeeds, width - titleNeeds), FontStyle::Regular)});
    }
  });
  EXPECT_GT(kept, 10000);
  EXPECT_GT(smaller, 1000);
}

TEST(BodyText, ALineInASmallerFaceStandsOnTheFullOnesBaseline) {
  const FaceRenderer renderer{NORMAL, {}};
  for (const int fontId : {UI_12_FONT_ID, UI_10_FONT_ID, SMALL_FONT_ID}) {
    const BodyText::Fitted line = BodyText::cutLine(renderer, "Title", fontId, FontStyle::Bold, 200);
    BodyText::drawLine(renderer, line, UI_12_FONT_ID, FontStyle::Bold, 8, 23);
    EXPECT_EQ(renderer.drawn.back().y + renderer.getFontAscenderSize(fontId),
              23 + renderer.getFontAscenderSize(UI_12_FONT_ID));
    EXPECT_EQ(renderer.drawn.back().x, 8);
  }
  EXPECT_EQ(renderer.drawn.front().y, 23);  // the full face: where it was asked to
  BodyText::drawLine(renderer, BodyText::Fitted{}, UI_12_FONT_ID, FontStyle::Bold, 8, 23);
  EXPECT_EQ(renderer.drawn.size(), 3u);  // nothing to draw
}

// Upright, and held sideways, where the box starts as far down and the Murphy's screen ends at 240.
TEST(BodyText, EveryPopupIsWholeAndOnTheScreenInEveryLanguage) {
  std::set<Text> texts;
  for (const char* shows : {"drawPopup", "ToggleNotice::showMessage", "showMessage", "message_.show"}) {
    texts.merge(textsDrawnBy(shows, UI_12_FONT_ID));
  }
  ASSERT_GE(texts.size(), 15u);
  inEveryLanguage(texts, [](const Board& board, const FaceRenderer& renderer, const Text& text, const std::string& s) {
    const FaceRenderer sideways{board.faces, {}, board.height, board.width};
    for (const PopupLayout::Look& look : {PopupLayout::CLASSIC, PopupLayout::LYRA}) {
      for (const FaceRenderer* held : {&renderer, &sideways}) {
        for (const FontStyle style : {FontStyle::Regular, FontStyle::Bold}) {
          const PopupLayout::Box box = PopupLayout::layOut(*held, s.c_str(), look, style);
          EXPECT_TRUE(box.text.whole) << text.site << " " << joined(box.text);
          EXPECT_GE(box.x, look.frame) << text.site;
          EXPECT_LE(box.y + box.height + look.frame, held->height) << text.site << " " << joined(box.text);
        }
      }
    }
  });
}

// A message with a name in it can be any length.
TEST(BodyText, APopupStaysOnTheScreenHoweverLongItsMessage) {
  std::string text = "Saved to /Books/";
  for (int i = 0; i < 40; ++i) text += "a long name ";
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    for (const PopupLayout::Look& look : {PopupLayout::CLASSIC, PopupLayout::LYRA}) {
      for (const FaceRenderer& held : {FaceRenderer{board.faces, {}, board.width, board.height},
                                       FaceRenderer{board.faces, {}, board.height, board.width}}) {
        const PopupLayout::Box box = PopupLayout::layOut(held, text.c_str(), look, FontStyle::Bold);
        EXPECT_LE(box.y + box.height + look.frame, held.height) << joined(box.text);
        EXPECT_FALSE(box.text.whole);
      }
    }
  }
}

TEST(BodyText, AnEmptyPopupKeepsItsOneLine) {
  const FaceRenderer renderer{NORMAL, {}, 480, 800};
  const PopupLayout::Box box = PopupLayout::layOut(renderer, "", PopupLayout::LYRA, FontStyle::Regular);
  EXPECT_EQ(box.width, 2 * PopupLayout::LYRA.marginX);
  EXPECT_EQ(box.height, 2 * PopupLayout::LYRA.marginY + renderer.getLineHeight(UI_12_FONT_ID));
}

// The longest values a row of System Information shows, beside every label it has.
TEST(BodyText, ARowShowsItsLabelAndItsValueWhole) {
  std::set<Text> labels = textsDrawnBy("drawRow", UI_10_FONT_ID, /*fallbackBold=*/true);
  ASSERT_GE(labels.size(), 15u);
  inEveryLanguage(
      labels, [](const Board& board, const FaceRenderer& renderer, const Text& label, const std::string& s) {
        const int width = board.width - (board.sidePadding + 10) - board.sidePadding;  // SystemInformationActivity
        for (const char* value : {"85%", "118.2 KB / 96.4 KB / 71.0 KB", "EEGO Reader A4 (768 x 552 px)"}) {
          const BodyText::Row row = BodyText::fitRow(renderer, s.c_str(), value, UI_10_FONT_ID, FontStyle::Bold,
                                                     FontStyle::Regular, board.width / 2, width);
          EXPECT_TRUE(row.label.whole) << label.site << " " << joined(row.label);
          EXPECT_TRUE(row.value.whole) << label.site << " " << joined(row.value);
          if (row.beside) {
            EXPECT_LE(renderer.getTextWidth(UI_10_FONT_ID, s.c_str(), FontStyle::Bold), board.width / 2);
          }
        }
      });
}

TEST(BodyText, ATextKeepsItsFaceWhileTheRoomTakesIt) {
  const FaceRenderer renderer{NORMAL, {}};
  const int line = renderer.getLineHeight(UI_12_FONT_ID);
  const char* text = "The network was not found. Move closer to it, or choose another one.";
  EXPECT_EQ(BodyText::fit(renderer, text, UI_12_FONT_ID, FontStyle::Regular, 240, 8 * line).fontId, UI_12_FONT_ID);
  const BodyText::Fitted smaller = BodyText::fit(renderer, text, UI_12_FONT_ID, FontStyle::Regular, 240, 3 * line);
  EXPECT_NE(smaller.fontId, UI_12_FONT_ID);
  EXPECT_TRUE(smaller.whole) << joined(smaller);
  EXPECT_LE(BodyText::heightOf(renderer, smaller), 3 * line);
}

TEST(BodyText, OnlyTheSmallestFaceIsCutAndSaysSo) {
  const FaceRenderer renderer{NORMAL, {}};
  std::string text;
  for (int i = 0; i < 40; ++i) text += "a long text ";
  const BodyText::Fitted fitted = BodyText::fit(renderer, text.c_str(), UI_12_FONT_ID, FontStyle::Regular, 240, 60);
  EXPECT_EQ(fitted.fontId, SMALL_FONT_ID);
  EXPECT_FALSE(fitted.whole);
  EXPECT_NE(fitted.lines.back().find("\xE2\x80\xA6"), std::string::npos);
  EXPECT_LE(BodyText::heightOf(renderer, fitted), 60);
  // However low the room: one line, not none.
  EXPECT_EQ(BodyText::fit(renderer, "Text", UI_10_FONT_ID, FontStyle::Regular, 240, -5).lines.size(), 1u);
}

TEST(BodyText, NothingToDrawTakesNoRoom) {
  const FaceRenderer renderer{NORMAL, {}};
  const BodyText::Fitted nothing = BodyText::fit(renderer, "", UI_10_FONT_ID, FontStyle::Regular, 240, 100);
  EXPECT_EQ(BodyText::heightOf(renderer, nothing), 0);
  EXPECT_EQ(BodyText::draw(renderer, nothing, FontStyle::Regular, true, 0, 240, 77), 77);
  EXPECT_TRUE(renderer.drawn.empty());
}

TEST(BodyText, LinesStandUnderEachOtherAndTheNextTextBelowThem) {
  const FaceRenderer renderer{MURPHY_NORMAL, {}};
  const BodyText::Fitted fitted = BodyText::fit(renderer, "Hold the device still while it looks for networks",
                                                UI_10_FONT_ID, FontStyle::Regular, 150, 300);
  ASSERT_GE(fitted.lines.size(), 2u);
  const int below = BodyText::draw(renderer, fitted, FontStyle::Regular, /*centered=*/true, 20, 150, 100);
  EXPECT_EQ(below, 100 + BodyText::heightOf(renderer, fitted));
  for (size_t i = 0; i < renderer.drawn.size(); ++i) {
    const FaceRenderer::Line& line = renderer.drawn[i];
    EXPECT_EQ(line.y, 100 + static_cast<int>(i) * renderer.getLineHeight(UI_10_FONT_ID));
    const int width = renderer.getTextWidth(UI_10_FONT_ID, line.text.c_str(), FontStyle::Regular);
    EXPECT_NEAR(line.x + width / 2, 20 + 75, 1);
    EXPECT_GE(line.x, 20);
  }
}

TEST(BodyText, AValueTooWideForItsColumnGoesBelowItsLabel) {
  const FaceRenderer renderer{MURPHY_NORMAL, {}};
  const auto rowFor = [&](const char* label, const char* value) {
    return BodyText::fitRow(renderer, label, value, UI_10_FONT_ID, FontStyle::Bold, FontStyle::Regular, 110, 220);
  };
  const BodyText::Row beside = rowFor("Battery", "85%");
  EXPECT_TRUE(beside.beside);
  EXPECT_EQ(beside.height, renderer.getLineHeight(UI_10_FONT_ID));
  const BodyText::Row below = rowFor("Memory", "118.2 KB / 96.4 KB / 71.0 KB");
  EXPECT_FALSE(below.beside);
  EXPECT_EQ(below.height, 2 * renderer.getLineHeight(UI_10_FONT_ID));

  BodyText::drawRow(renderer, below, FontStyle::Bold, FontStyle::Regular, 12, 120, 50);
  ASSERT_EQ(renderer.drawn.size(), 2u);
  EXPECT_EQ(renderer.drawn[0].x, 12);
  EXPECT_EQ(renderer.drawn[1].x, 12);
  EXPECT_EQ(renderer.drawn[1].y, 50 + renderer.getLineHeight(UI_10_FONT_ID));
}

TEST(BodyText, ARowsValueHasTheRoomItsTitleLeaves) {
  // The keys on the screen that remaps them, in Lyra's rows on a 480 px panel. "Confirm (2nd button)" was cut at 200
  // px.
  constexpr int WIDTH = 419, GAP = 8;
  for (const Faces& faces : {NORMAL, LARGE}) {
    const FaceRenderer renderer{faces, {}};
    for (const Language& language : languages()) {
      for (const char* titleKey : {"STR_BACK", "STR_CONFIRM", "STR_DIR_LEFT", "STR_DIR_RIGHT"}) {
        for (const char* valueKey : {"STR_HW_BACK_LABEL", "STR_HW_CONFIRM_LABEL", "STR_HW_LEFT_LABEL",
                                     "STR_HW_RIGHT_LABEL", "STR_UNASSIGNED"}) {
          const auto title = language.strings.find(titleKey), value = language.strings.find(valueKey);
          if (title == language.strings.end() || value == language.strings.end() ||
              !inBuiltInFaces(title->second + value->second))
            continue;
          const int titleWidth = renderer.getTextWidth(UI_10_FONT_ID, title->second.c_str(), FontStyle::Regular);
          const BodyText::Fitted fitted = BodyText::fitRowValue(renderer, value->second.c_str(), UI_10_FONT_ID,
                                                                FontStyle::Regular, titleWidth, GAP, WIDTH);
          EXPECT_TRUE(fitted.whole) << language.name << ": " << title->second << " / " << value->second;
          EXPECT_LE(
              titleWidth + GAP + renderer.getTextWidth(fitted.fontId, fitted.lines.front().c_str(), FontStyle::Regular),
              WIDTH)
              << language.name << ": " << title->second << " / " << value->second;
        }
      }
    }
  }
  // Beside a long title it keeps half the row.
  const FaceRenderer renderer{NORMAL, {}};
  const BodyText::Fitted fitted =
      BodyText::fitRowValue(renderer, "Page 1234 of 5678", UI_10_FONT_ID, FontStyle::Regular, 1000, GAP, WIDTH);
  EXPECT_TRUE(fitted.whole);
  EXPECT_EQ(fitted.fontId, UI_10_FONT_ID);
}
