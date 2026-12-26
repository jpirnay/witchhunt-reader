// The yes/no panel (src/components/ConfirmDialog.h) drawn at each kind of board's size, measured in the UI faces the
// device draws it in.
//
// What it holds: every question the firmware asks is read whole, in every language the built-in faces hold; an answer
// is never cut, the answers going one above the other where they do not fit side by side; and the panel stays on the
// screen and off the button hints, no two answers taking a tap at one place. The Murphy showed the first two going
// wrong: "Delete this folder and everything in...", "Confi...". What does not hold yet is named and counted at its
// test.
#include <Utf8.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "BidiUtils.h"
#include "EpdFont.h"
#include "builtinFonts/inter_ui_10_bold.h"
#include "builtinFonts/inter_ui_10_regular.h"
#include "builtinFonts/inter_ui_12_bold.h"
#include "builtinFonts/inter_ui_12_regular.h"
#include "builtinFonts/inter_ui_14_bold.h"
#include "builtinFonts/inter_ui_14_regular.h"
#include "builtinFonts/inter_ui_8_bold.h"
#include "builtinFonts/inter_ui_8_regular.h"
#include "builtinFonts/notosans_6_regular.h"
#include "builtinFonts/notosans_8_regular.h"
#include "components/ConfirmDialog.h"

namespace fui = freeink::ui;

namespace {

constexpr char ELLIPSIS[] = "\xE2\x80\xA6";

struct Face {
  const EpdFontData& regular;
  const EpdFontData& bold;
};

// One UI font size: what SMALL_FONT_ID, UI_10_FONT_ID and UI_12_FONT_ID are bound to (applyUiFontScale, main.cpp).
struct Faces {
  Face small;
  Face body;
  Face title;
};
const Faces MURPHY_NORMAL = {{notosans_6_regular, notosans_6_regular},
                             {inter_ui_8_regular, inter_ui_8_bold},
                             {inter_ui_10_regular, inter_ui_10_bold}};
// The Murphy's Large is every other board's Normal.
const Faces NORMAL = {{notosans_8_regular, notosans_8_regular},
                      {inter_ui_10_regular, inter_ui_10_bold},
                      {inter_ui_12_regular, inter_ui_12_bold}};
const Faces LARGE = {{inter_ui_10_regular, inter_ui_10_bold},
                     {inter_ui_12_regular, inter_ui_12_bold},
                     {inter_ui_14_regular, inter_ui_14_bold}};

struct Board {
  const char* name;
  int16_t width;
  int16_t height;
  fui::Orientation orientation;
  const Faces& faces;
  int16_t hintStrip;  // ThemeMetrics::buttonHintsHeight, with what the Large size adds

  // The bezel as GfxRenderer::getOrientedViewableTRBL turns it: BoardConfig::ViewableInsets' default, which these have.
  fui::Insets bezel() const {
    switch (orientation) {
      case fui::Orientation::LandscapeClockwise:
        return {3, 9, 3, 3};
      case fui::Orientation::PortraitInverted:
        return {3, 3, 9, 3};
      case fui::Orientation::LandscapeCounterClockwise:
        return {3, 3, 3, 9};
      default:
        return {9, 3, 3, 3};
    }
  }
  // Where a panel may be: off the bezel, and off the hints, which stay at the front buttons' edge.
  fui::Rect room() const {
    fui::Insets keep = bezel();
    int16_t& hints = orientation == fui::Orientation::LandscapeClockwise          ? keep.left
                     : orientation == fui::Orientation::PortraitInverted          ? keep.top
                     : orientation == fui::Orientation::LandscapeCounterClockwise ? keep.right
                                                                                  : keep.bottom;
    hints = std::max(hints, hintStrip);
    return fui::Rect{0, 0, width, height}.inset(keep);
  }
};
const Board MURPHY = {"Murphy", 240, 416, fui::Orientation::Portrait, MURPHY_NORMAL, 30};
const Board MURPHY_LARGE = {"Murphy Large", 240, 416, fui::Orientation::Portrait, NORMAL, 35};
const Board MURPHY_LANDSCAPE = {"Murphy landscape", 416, 240, fui::Orientation::LandscapeClockwise, MURPHY_NORMAL, 30};
const Board MURPHY_LANDSCAPE_LARGE = {
    "Murphy landscape Large", 416, 240, fui::Orientation::LandscapeCounterClockwise, NORMAL, 35};
const Board X4 = {"X4", 480, 800, fui::Orientation::Portrait, NORMAL, 40};
const Board X4_LARGE = {"X4 Large", 480, 800, fui::Orientation::Portrait, LARGE, 45};
const Board X4_LANDSCAPE_LARGE = {"X4 landscape Large", 800, 480, fui::Orientation::LandscapeClockwise, LARGE, 45};
const Board X4_INVERTED = {"X4 inverted", 480, 800, fui::Orientation::PortraitInverted, NORMAL, 40};

const Board BOARDS[] = {MURPHY, MURPHY_LARGE, MURPHY_LANDSCAPE,   MURPHY_LANDSCAPE_LARGE,
                        X4,     X4_LARGE,     X4_LANDSCAPE_LARGE, X4_INVERTED};

// Measures in the board's faces and records the lines it is asked to draw, wrapped by the SDK's layoutText(). The
// device draws a message with GfxRenderer::wrappedText(), which breaks a line at spaces only: a long name without any
// is one line with an ellipsis there, and several here.
class FaceTarget final : public fui::DrawTarget {
 public:
  explicit FaceTarget(const Faces& faces) : faces(faces) {}

  fui::Size measureText(const fui::FontId font, const char* text, const fui::TextStyle style) const override {
    const std::string formed = BidiUtils::arabicUiForms(text);
    int w = 0, h = 0;
    EpdFont(style.bold ? &face(font).bold : &face(font).regular).getTextDimensions(formed.c_str(), &w, &h);
    return fui::Size{static_cast<int16_t>(w), lineHeight(font)};
  }
  int16_t lineHeight(const fui::FontId font) const override {
    return static_cast<int16_t>(face(font).regular.advanceY);
  }
  void fill(const fui::Rect rect, fui::Paint, uint8_t, uint8_t) override {
    if (panel.empty()) panel = rect;  // the panel is filled before anything is drawn on it
  }
  void stroke(fui::Rect, fui::Paint, uint8_t, uint8_t, uint8_t) override {}
  void line(fui::Point, fui::Point, uint8_t, fui::Paint) override {}
  void triangle(fui::Point, fui::Point, fui::Point, fui::Paint) override {}
  void text(const fui::Rect rect, const char* text, const fui::TextStyle style) override {
    fui::layoutText(*this, rect, text, style, [&](const char* line, fui::Rect) { lines.emplace_back(line); });
  }
  void bitmap(fui::Rect, fui::BitmapRef, fui::BitmapMode, fui::Paint, fui::Rotation) override {}

  fui::Rect panel{};
  std::vector<std::string> lines;

 private:
  const Face& face(const fui::FontId font) const {
    return font == fui::FONT_SLOT_SMALL ? faces.small : font == fui::FONT_SLOT_TITLE ? faces.title : faces.body;
  }
  const Faces& faces;
};

constexpr fui::ActionId CANCEL = 1;
constexpr fui::ActionId ACCEPT = 2;
constexpr fui::ActionId ALTERNATE = 3;

struct Drawn {
  fui::Rect panel{};
  std::vector<std::string> lines;
  std::map<fui::ActionId, fui::Rect> answers;

  bool shows(const std::string& line) const { return std::find(lines.begin(), lines.end(), line) != lines.end(); }
  bool cut() const {
    return std::any_of(lines.begin(), lines.end(),
                       [](const std::string& line) { return line.find(ELLIPSIS) != std::string::npos; });
  }
  std::string all() const {
    std::string joined;
    for (const std::string& line : lines) joined += line + " | ";
    return joined;
  }
  bool inside(const fui::Rect& room) const {
    return panel.x >= room.x && panel.y >= room.y && panel.right() <= room.right() && panel.bottom() <= room.bottom();
  }
  // Two answers that both take a tap at one place.
  bool answersOverlap() const {
    for (auto a = answers.begin(); a != answers.end(); ++a) {
      for (auto b = std::next(a); b != answers.end(); ++b) {
        if (a->second.x < b->second.right() && b->second.x < a->second.right() && a->second.y < b->second.bottom() &&
            b->second.y < a->second.bottom()) {
          return true;
        }
      }
    }
    return false;
  }
};

Drawn draw(const Board& board, ConfirmDialog::Spec spec) {
  spec.cancelAction = CANCEL;
  spec.acceptAction = ACCEPT;
  spec.alternateAction = ALTERNATE;
  FaceTarget target(board.faces);
  // uiThemeTokens(): the SDK's tokens for the body line height, the footer as high as the hint strip.
  fui::ThemeTokens tokens = fui::themeTokensForLineHeight(target.lineHeight(fui::FONT_SLOT_BODY));
  tokens.footerHeight = board.hintStrip;
  fui::DeviceContext device;
  device.width = board.width;
  device.height = board.height;
  device.orientation = board.orientation;
  device.safeArea = board.bezel();
  device.hasTouch = true;
  const fui::InputSnapshot input{};
  fui::InteractionBuffer<24> interactions;
  fui::Frame<24> frame(target, device, input, interactions);
  fui::Screen<24> screen(frame, tokens);
  ConfirmDialog::draw(screen, spec);

  Drawn drawn;
  drawn.panel = target.panel;
  drawn.lines = target.lines;
  for (uint16_t i = 0; i < interactions.count(); ++i) {
    const auto& hit = interactions.data()[i];
    drawn.answers[hit.action] = hit.rect;
  }
  return drawn;
}

ConfirmDialog::Spec ask(const char* headline, const char* message, const char* cancel, const char* accept) {
  ConfirmDialog::Spec spec;
  spec.headline = headline;
  spec.message = message;
  spec.cancelLabel = cancel;
  spec.acceptLabel = accept;
  return spec;
}

std::string withoutSpaces(std::string text) {
  text.erase(std::remove(text.begin(), text.end(), ' '), text.end());
  return text;
}

struct Language {
  std::string name;
  std::map<std::string, std::string> strings;
};

// KEY: "value" lines, which is all a translation file has. A key a language lacks falls back to English there and is
// covered by it.
std::vector<Language> languages() {
  std::vector<Language> all;
  for (const auto& entry : std::filesystem::directory_iterator(TRANSLATIONS_DIR)) {
    if (entry.path().extension() != ".yaml") continue;
    Language language{entry.path().stem().string(), {}};
    std::ifstream file(entry.path());
    std::string line;
    while (std::getline(file, line)) {
      const size_t open = line.find(": \"");
      const size_t close = line.rfind('"');
      if (line.compare(0, 4, "STR_") != 0 || open == std::string::npos || close <= open + 2) continue;
      language.strings[line.substr(0, open)] = line.substr(open + 3, close - open - 3);
    }
    all.push_back(std::move(language));
  }
  return all;
}

// False for a language drawn from a card font (Chinese, Japanese, Korean): its text cannot be measured here.
bool inBuiltInFaces(const std::string& text) {
  const std::string formed = BidiUtils::arabicUiForms(text.c_str());
  const auto* p = reinterpret_cast<const uint8_t*>(formed.c_str());
  while (const uint32_t cp = utf8NextCodepoint(&p)) {
    if (!EpdFont(&inter_ui_10_bold).findGlyph(cp)) return false;
  }
  return true;
}

}  // namespace

// What the firmware asks, by the keys of its texts: a ConfirmationActivity::Question as each caller fills it. A message
// of several keys is them joined by a space; one that is no key is drawn as it is (a name).
struct Question {
  const char* headline;
  std::vector<const char*> message;
  const char* cancel = "STR_CANCEL";
  const char* accept = "STR_CONFIRM";
  const char* alternate = nullptr;
  const char* title = nullptr;
  uint8_t titleMaxLines = 1;
  uint8_t messageMaxLines = 4;
};
// As long as a reading profile's name can be (ReadingProfiles::kMaxNameBytes).
constexpr char PROFILE_NAME[] = "Chinese novels, vertical, large";
const Question QUESTIONS[] = {
    {"STR_DELETE_FOLDER_QUESTION", {"Books"}},
    {"STR_DELETE_QUESTION", {"Books"}},
    {"STR_REMOVE_FROM_RECENTS_QUESTION", {"Moby Dick"}},
    {"STR_READING_STATS_REMOVE_BOOK", {"Moby Dick"}},
    {"STR_FIRMWARE_UPDATE_PROMPT", {"firmware.bin"}},
    {"STR_SET_SLEEP_SCREEN_QUESTION", {"sleep.bmp"}, "STR_CANCEL", "STR_SET_SLEEP_SCREEN"},
    {"STR_NO_REMOTE_MSG", {"STR_UPLOAD_PROMPT"}, "STR_CANCEL", "STR_UPLOAD"},
    {"STR_NEW_UPDATE", {"2.60"}, "STR_CANCEL", "STR_UPDATE"},
    {"STR_SCREEN_REPAIR", {"STR_SCREEN_REPAIR_BODY"}, "STR_CANCEL", "STR_START"},
    {"STR_SWITCH_TO_USB_DRIVE", {"STR_USB_DRIVE_CONFIRM_BODY"}, "STR_CANCEL", "STR_RESTART"},
    {"STR_SAVE_PASSWORD", {"home"}, "STR_NO", "STR_YES", nullptr, "STR_CONNECTED"},
    {"STR_KOREADER_SYNC", {"STR_SYNC_NOT_FOR_TXT"}, "STR_BACK", "STR_OK_BUTTON"},
    {"STR_PROTECTED_BOOK", {"STR_PROTECTED_NEEDS_TIME"}, "STR_BACK", "STR_OK_BUTTON"},
    {PROFILE_NAME, {"STR_DELETE_PROFILE"}, "STR_CANCEL", "STR_DELETE", nullptr, nullptr, 1, 8},
    {PROFILE_NAME, {"STR_REPLACE_PROFILE"}, "STR_CANCEL", "STR_REPLACE", nullptr, nullptr, 1, 8},
    {"STR_KEEP_PROGRESS_QUESTION",
     {"Moby Dick"},
     "STR_CANCEL",
     "STR_KEEP_BUTTON",
     "STR_RESET_BUTTON",
     "STR_DELETE_CACHE"},
    {"STR_KEEP_PROGRESS_QUESTION",
     {"STR_CLEAR_CACHE_WARNING_3", "STR_CLEAR_CACHE_WARNING_4"},
     "STR_CANCEL",
     "STR_KEEP_BUTTON",
     "STR_RESET_BUTTON",
     "STR_CLEAR_CACHE_WARNING_1",
     3},
};

// One question is cut, on the Murphy alone: keeping the reading state has three answers, which stacked leave the texts
// about 60 px of the 240 it is high held sideways. That happens in some languages there, and in Hungarian upright at
// the Large size. Held sideways, a panel whose answers do not fit in one row also ends below the screen, the last
// answer with it, whose tap area then moves up: at the Large size over the answer above. The counts may only go down.
TEST(ConfirmDialog, EveryQuestionIsReadWholeInEveryLanguage) {
  constexpr int KNOWN_CUT = 23;
  constexpr int KNOWN_OUTSIDE = 26;
  int cut = 0;
  int outside = 0;
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    int measured = 0;
    for (const Language& language : all) {
      SCOPED_TRACE(language.name);
      const auto textOf = [&](const char* key) -> std::string {
        if (!key) return "";
        if (std::string(key).compare(0, 4, "STR_") != 0) return key;
        const auto found = language.strings.find(key);
        return found == language.strings.end() ? "" : found->second;
      };
      for (const Question& question : QUESTIONS) {
        const std::string headline = textOf(question.headline);
        const std::string title = textOf(question.title);
        const std::string cancel = textOf(question.cancel);
        const std::string accept = textOf(question.accept);
        const std::string alternate = textOf(question.alternate);
        std::string message;
        for (const char* part : question.message) message += (message.empty() ? "" : " ") + textOf(part);
        if (headline.empty() || !inBuiltInFaces(headline + title + message + cancel + accept + alternate)) continue;
        ConfirmDialog::Spec spec = ask(headline.c_str(), message.c_str(), cancel.c_str(), accept.c_str());
        if (question.title) spec.title = title.c_str();
        if (question.alternate) spec.alternateLabel = alternate.c_str();
        spec.titleMaxLines = question.titleMaxLines;
        spec.messageMaxLines = question.messageMaxLines;
        const Drawn drawn = draw(board, spec);
        std::string joined;
        for (const std::string& line : drawn.lines) joined += line;
        const bool whole = withoutSpaces(joined).find(withoutSpaces(headline)) != std::string::npos;
        const bool roomy = &board.faces == &MURPHY_NORMAL ? board.height > board.width : board.width >= 480;
        const bool inside = drawn.inside(board.room());
        if (question.alternate && !roomy) {
          cut += !whole;
          outside += !inside;
        } else {
          EXPECT_TRUE(whole) << drawn.all();
          EXPECT_TRUE(inside) << drawn.all();
        }
        if (inside) {
          EXPECT_FALSE(drawn.answersOverlap()) << drawn.all();
        }
        ++measured;
      }
    }
    EXPECT_GE(measured, 25 * 14);
  }
  EXPECT_LE(cut, KNOWN_CUT);
  EXPECT_LE(outside, KNOWN_OUTSIDE);
}

// A profile's name is no question: what is asked is the text under it, with the answer's word.
TEST(ConfirmDialog, WhatIsAskedAboutAProfileIsReadWhole) {
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    int measured = 0;
    for (const Language& language : all) {
      SCOPED_TRACE(language.name);
      for (const auto& [text, answer] :
           {std::pair{"STR_DELETE_PROFILE", "STR_DELETE"}, std::pair{"STR_REPLACE_PROFILE", "STR_REPLACE"}}) {
        const auto message = language.strings.find(text);
        const auto accept = language.strings.find(answer);
        const auto cancel = language.strings.find("STR_CANCEL");
        if (message == language.strings.end() || accept == language.strings.end() || cancel == language.strings.end() ||
            !inBuiltInFaces(message->second + accept->second + cancel->second)) {
          continue;
        }
        ConfirmDialog::Spec spec =
            ask(PROFILE_NAME, message->second.c_str(), cancel->second.c_str(), accept->second.c_str());
        spec.messageMaxLines = 8;
        const Drawn drawn = draw(board, spec);
        std::string joined;
        for (const std::string& line : drawn.lines) joined += line;
        EXPECT_NE(withoutSpaces(joined).find(withoutSpaces(message->second)), std::string::npos) << drawn.all();
        ++measured;
      }
    }
    EXPECT_GE(measured, 25 * 2);
  }
}

// The answers questions are given: Cancel's side, accept, and the one between them where there is one.
struct Answers {
  const char* cancel;
  const char* accept;
  const char* alternate = nullptr;
};
constexpr Answers ANSWERS[] = {
    {"STR_CANCEL", "STR_CONFIRM"},
    {"STR_CANCEL", "STR_SET_SLEEP_SCREEN"},
    {"STR_CANCEL", "STR_UPLOAD"},
    {"STR_CANCEL", "STR_UPDATE"},
    {"STR_CANCEL", "STR_START"},
    {"STR_CANCEL", "STR_RESTART"},
    {"STR_CANCEL", "STR_DELETE"},
    {"STR_CANCEL", "STR_REPLACE"},
    {"STR_NO", "STR_YES"},
    {"STR_NO", "STR_DOWNLOAD"},
    {"STR_BACK", "STR_OK_BUTTON"},
    {"STR_CANCEL", "STR_KEEP_BUTTON", "STR_RESET_BUTTON"},
    {"STR_CANCEL", "STR_FORGET_BUTTON", "STR_RESET_INFO_BUTTON"},
};

// Cut only where the screen itself is narrower than the answer in a button: a few long ones on the Murphy at the
// Large size ("Standby-Bild setzen"), and nowhere else.
TEST(ConfirmDialog, NoAnswerIsCutInAnyLanguage) {
  constexpr int AROUND_THE_LABEL = 2 * 16 + 2 * 4;  // the panel's padding and the button's
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    const FaceTarget target(board.faces);
    fui::TextStyle bold;
    bold.bold = true;
    bold.font = fui::FONT_SLOT_BODY;
    int measured = 0;
    for (const Language& language : all) {
      SCOPED_TRACE(language.name);
      for (const Answers& answers : ANSWERS) {
        std::vector<std::string> labels;
        for (const char* key : {answers.cancel, answers.accept, answers.alternate}) {
          if (!key) continue;
          const auto found = language.strings.find(key);
          if (found != language.strings.end() && inBuiltInFaces(found->second)) labels.push_back(found->second);
        }
        if (labels.size() != (answers.alternate ? 3u : 2u)) continue;
        ConfirmDialog::Spec spec = ask("?", nullptr, labels[0].c_str(), labels[1].c_str());
        if (answers.alternate) spec.alternateLabel = labels[2].c_str();
        const Drawn drawn = draw(board, spec);
        for (const std::string& label : labels) {
          ++measured;
          const int needed = target.measureText(fui::FONT_SLOT_BODY, label.c_str(), bold).width + AROUND_THE_LABEL;
          if (needed > board.room().width) {
            EXPECT_STREQ(board.name, MURPHY_LARGE.name) << label;
            continue;
          }
          EXPECT_TRUE(drawn.shows(label)) << label << " in " << drawn.all();
        }
        EXPECT_TRUE(drawn.inside(board.room()));
      }
    }
    EXPECT_GE(measured, 25 * 24);
  }
}

TEST(ConfirmDialog, AnswersThatFitSideBySideStayThere) {
  const Drawn drawn = draw(X4, ask("Delete?", "Books", "Cancel", "Confirm"));
  EXPECT_EQ(drawn.answers.at(CANCEL).y, drawn.answers.at(ACCEPT).y);
  EXPECT_LT(drawn.answers.at(CANCEL).x, drawn.answers.at(ACCEPT).x);
}

TEST(ConfirmDialog, AnswersTooWideForThatGoOneAboveTheOther) {
  const Drawn drawn = draw(MURPHY, ask("Löschen?", "Bücher", "Abbrechen", "Bestätigen"));
  const fui::Rect cancel = drawn.answers.at(CANCEL);
  const fui::Rect accept = drawn.answers.at(ACCEPT);
  EXPECT_EQ(cancel.x, accept.x);
  EXPECT_EQ(cancel.width, accept.width);
  EXPECT_GE(accept.y, cancel.bottom());  // Cancel first, as the three-answer dialog has it
}

// A panel too tall for the screen gives lines back, the name before the question.
TEST(ConfirmDialog, APanelStaysOnTheScreenAndOffTheHints) {
  std::string name;
  for (int i = 0; i < 60; ++i) name += "a long name ";
  std::string question;
  for (int i = 0; i < 60; ++i) question += "a long question ";
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    for (const char* headline : {"Delete this folder and everything in it?", question.c_str()}) {
      ConfirmDialog::Spec spec = ask(headline, name.c_str(), "Abbrechen", "Herunterladen");
      spec.messageMaxLines = 10;
      const Drawn drawn = draw(board, spec);
      EXPECT_TRUE(drawn.inside(board.room()));
      EXPECT_FALSE(drawn.answersOverlap());
      EXPECT_TRUE(drawn.shows("Abbrechen")) << drawn.all();
      EXPECT_TRUE(drawn.shows("Herunterladen")) << drawn.all();
    }
  }
}

TEST(ConfirmDialog, TheNameGivesWayBeforeTheQuestion) {
  std::string name;
  for (int i = 0; i < 60; ++i) name += "a long name ";
  ConfirmDialog::Spec spec = ask("Delete this folder and everything in it?", name.c_str(), "Cancel", "Confirm");
  spec.messageMaxLines = 16;
  const Drawn drawn = draw(MURPHY_LARGE, spec);
  std::string joined;
  for (const std::string& line : drawn.lines) joined += line;
  EXPECT_EQ(withoutSpaces(joined).find("Deletethisfolderandeverythinginit?"), 0u) << drawn.all();
}
