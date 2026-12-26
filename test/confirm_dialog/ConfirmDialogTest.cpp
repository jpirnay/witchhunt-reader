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
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "components/ConfirmDialog.h"
#include "ui_faces/UiFaces.h"

namespace fui = freeink::ui;
using namespace uifaces;

namespace {

constexpr char ELLIPSIS[] = "\xE2\x80\xA6";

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

// The width of `text` in a font from the card, which Chinese and Japanese need: each of their characters is a square as
// wide as the face is high, here five sixths of its line. What is left is measured in the built-in face.
int cardTextWidth(const Face& face, const char* text, const bool bold) {
  int squares = 0;
  std::string rest;
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  while (*p) {
    const auto* start = p;
    if (utf8IsUnspacedCjk(utf8NextCodepoint(&p))) {
      ++squares;
    } else {
      rest.append(reinterpret_cast<const char*>(start), p - start);
    }
  }
  return squares * (face.lineHeight() * 5 / 6) + face.textWidth(rest.c_str(), bold);
}

// Measures in the board's faces and records the lines it is asked to draw, wrapped by the SDK's layoutText(). The
// device draws a message with GfxRenderer::wrappedText(), which breaks a line at spaces only: a long name without any
// is one line with an ellipsis there, and several here.
class FaceTarget final : public fui::DrawTarget {
 public:
  explicit FaceTarget(const Faces& faces) : faces(faces) {}

  fui::Size measureText(const fui::FontId font, const char* text, const fui::TextStyle style) const override {
    return fui::Size{static_cast<int16_t>(cardTextWidth(face(font), text, style.bold)), lineHeight(font)};
  }
  int16_t lineHeight(const fui::FontId font) const override { return static_cast<int16_t>(face(font).lineHeight()); }
  void fill(const fui::Rect rect, fui::Paint, uint8_t, uint8_t) override {
    if (panel.empty()) panel = rect;  // the panel is filled before anything is drawn on it
  }
  void stroke(fui::Rect, fui::Paint, uint8_t, uint8_t, uint8_t) override {}
  void line(fui::Point, fui::Point, uint8_t, fui::Paint) override {}
  void triangle(fui::Point, fui::Point, fui::Point, fui::Paint) override {}
  void text(const fui::Rect rect, const char* text, const fui::TextStyle style) override {
    fui::layoutText(*this, rect, text, style, [&](const char* line, fui::Rect) {
      lines.emplace_back(line);
      fonts.push_back(style.font);
    });
  }
  void bitmap(fui::Rect, fui::BitmapRef, fui::BitmapMode, fui::Paint, fui::Rotation) override {}

  fui::Rect panel{};
  std::vector<std::string> lines;
  std::vector<fui::FontId> fonts;  // each line's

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
  std::vector<fui::FontId> fonts;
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
  drawn.fonts = target.fonts;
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

// The first word of `text` that no line has whole. A question breaks at its spaces only: the device ends a line whose
// one word is too long in an ellipsis, or breaks it anywhere.
std::string brokenWord(const Drawn& drawn, const std::string& text) {
  std::string lines = " ";
  for (const std::string& line : drawn.lines) lines += line + " ";
  std::istringstream words(text);
  for (std::string word; words >> word;) {
    if (lines.find(" " + word + " ") == std::string::npos) return word;
  }
  return "";
}

std::string withoutSpaces(std::string text) {
  text.erase(std::remove(text.begin(), text.end(), ' '), text.end());
  return text;
}

}  // namespace

// What the firmware asks, by the keys of its texts: a ConfirmationActivity::Question as each caller fills it. A message
// of several keys is them joined by a space; one that is no key is drawn as it is (a name). A text with a place for a
// name or a number gets one.
struct Question {
  const char* headline;
  std::vector<const char*> message;
  const char* cancel = "STR_CANCEL";
  const char* accept = "STR_CONFIRM";
  const char* alternate = nullptr;
  const char* title = nullptr;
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
    {"STR_NEW_UPDATE", {"STR_CURRENT_VERSION", "2.58", "STR_NEW_VERSION", "2.60"}, "STR_CANCEL", "STR_UPDATE"},
    {"STR_PACK_UPDATES", {}, "STR_CANCEL", "STR_UPDATE"},
    {"Deutsch", {"STR_LANGUAGE_PACK_OFFER"}, "STR_NO", "STR_DOWNLOAD"},
    {"Deutsch", {"STR_LANGUAGE_HYPHENATION_OFFER"}, "STR_NO", "STR_DOWNLOAD"},
    {"Deutsch", {"STR_LANGUAGE_INTERFACE_PACK_OFFER"}, "STR_NO", "STR_DOWNLOAD"},
    {"Deutsch", {"STR_INTERFACE_PACK_OFFER"}, "STR_NO", "STR_DOWNLOAD"},
    {"STR_HYPHENATION", {"STR_HYPHENATION_PACK_OFFER"}, "STR_NO", "STR_DOWNLOAD"},
    {"Noto Sans", {"STR_READING_FONT_OFFER"}, "STR_NO", "STR_DOWNLOAD"},
    {"Noto Sans", {"STR_READING_FONT_HYPHENATION_OFFER"}, "STR_NO", "STR_DOWNLOAD"},
    {"STR_SCREEN_REPAIR", {"STR_SCREEN_REPAIR_BODY"}, "STR_CANCEL", "STR_START"},
    {"STR_SWITCH_TO_USB_DRIVE", {"STR_USB_DRIVE_CONFIRM_BODY"}, "STR_CANCEL", "STR_RESTART"},
    {"STR_SAVE_PASSWORD", {"home"}, "STR_NO", "STR_YES", nullptr, "STR_CONNECTED"},
    {"STR_KOREADER_SYNC", {"STR_SYNC_NOT_FOR_TXT"}, "STR_BACK", "STR_OK_BUTTON"},
    {"STR_PROTECTED_BOOK", {"STR_PROTECTED_NO_KEY"}, "STR_BACK", "STR_OK_BUTTON"},
    {"STR_PROTECTED_BOOK", {"STR_PROTECTED_OTHER_DEVICE"}, "STR_BACK", "STR_OK_BUTTON"},
    {"STR_PROTECTED_BOOK", {"STR_PROTECTED_EXPIRED"}, "STR_BACK", "STR_OK_BUTTON"},
    {"STR_PROTECTED_BOOK", {"STR_PROTECTED_NEEDS_TIME"}, "STR_BACK", "STR_OK_BUTTON"},
    {PROFILE_NAME, {"STR_DELETE_PROFILE"}, "STR_CANCEL", "STR_DELETE"},
    {PROFILE_NAME, {"STR_REPLACE_PROFILE"}, "STR_CANCEL", "STR_REPLACE"},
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
     "STR_CLEAR_CACHE_WARNING_1"},
    {"home",
     {"STR_RESET_INFO_BUTTON", "STR_RESET_INFO_DESC", "STR_FORGET_AND_REMOVE"},
     "STR_CANCEL",
     "STR_FORGET_BUTTON",
     "STR_RESET_INFO_BUTTON",
     "STR_NETWORK_OPTIONS"},
};

// A text of a question in `language`, "" where it has none.
std::string textOf(const Language& language, const char* key) {
  if (!key) return "";
  if (std::string(key).compare(0, 4, "STR_") != 0) return key;
  const auto found = language.strings.find(key);
  if (found == language.strings.end()) return "";
  std::string text = found->second;
  for (size_t at; (at = text.find("%s")) != std::string::npos;) text.replace(at, 2, "Deutsch");
  for (size_t at; (at = text.find("%d")) != std::string::npos;) text.replace(at, 2, "12");
  return text;
}

TEST(ConfirmDialog, EveryQuestionIsReadWholeInEveryLanguage) {
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    int measured = 0;
    for (const Language& language : all) {
      SCOPED_TRACE(language.name);
      for (const Question& question : QUESTIONS) {
        const std::string headline = textOf(language, question.headline);
        const std::string title = textOf(language, question.title);
        const std::string cancel = textOf(language, question.cancel);
        const std::string accept = textOf(language, question.accept);
        const std::string alternate = textOf(language, question.alternate);
        std::string message;
        for (const char* part : question.message) message += (message.empty() ? "" : " ") + textOf(language, part);
        if (headline.empty() || !inBuiltInFaces(headline + title + message + cancel + accept + alternate)) continue;
        ConfirmDialog::Spec spec = ask(headline.c_str(), message.c_str(), cancel.c_str(), accept.c_str());
        if (question.title) spec.title = title.c_str();
        if (question.alternate) spec.alternateLabel = alternate.c_str();
        const Drawn drawn = draw(board, spec);
        std::string joined;
        for (const std::string& line : drawn.lines) joined += line;
        joined = withoutSpaces(joined);
        const bool whole = joined.find(withoutSpaces(title)) != std::string::npos &&
                           joined.find(withoutSpaces(headline)) != std::string::npos &&
                           joined.find(withoutSpaces(message)) != std::string::npos;
        EXPECT_TRUE(whole) << drawn.all();
        EXPECT_EQ(brokenWord(drawn, title + " " + headline + " " + message), "") << drawn.all();
        EXPECT_TRUE(drawn.inside(board.room())) << drawn.all();
        EXPECT_FALSE(drawn.answersOverlap()) << drawn.all();
        ++measured;
      }
    }
    EXPECT_GE(measured, 25 * 25);
  }
}

// Chinese and Japanese write no spaces, and a line of theirs may end nearly anywhere: a sentence is not one word that
// asks for a wider panel or a smaller face.
TEST(ConfirmDialog, ALongSentenceWithoutSpacesWrapsInItsOwnFace) {
  int measured = 0, wrapped = 0;
  for (const Language& language : languages()) {
    if (language.name != "chinese_simplified" && language.name != "chinese_traditional" && language.name != "japanese")
      continue;
    SCOPED_TRACE(language.name);
    for (const Board& board : {X4, X4_LARGE, X4_INVERTED}) {
      SCOPED_TRACE(board.name);
      const fui::Insets bezel = board.bezel();
      const int panelWidth = (board.width - bezel.left - bezel.right) * 4 / 5;  // Screen::dialog()'s
      for (const Question& question : QUESTIONS) {
        std::string message;
        for (const char* part : question.message) message += (message.empty() ? "" : " ") + textOf(language, part);
        const std::string headline = textOf(language, question.headline);
        const std::string cancel = textOf(language, question.cancel), accept = textOf(language, question.accept);
        if (headline.empty() || message.empty()) continue;
        const Drawn drawn = draw(board, ask(headline.c_str(), message.c_str(), cancel.c_str(), accept.c_str()));
        EXPECT_EQ(drawn.panel.width, panelWidth) << drawn.all();
        EXPECT_EQ(drawn.fonts.front(), fui::FONT_SLOT_TITLE) << drawn.all();
        EXPECT_EQ(std::count(drawn.fonts.begin(), drawn.fonts.end(), fui::FONT_SLOT_SMALL), 0) << drawn.all();
        ++measured;
        wrapped += drawn.lines.size() > 4 ? 1 : 0;  // more than the headline, the message and the two answers
      }
    }
  }
  EXPECT_GE(measured, 3 * 3 * 20);
  EXPECT_GE(wrapped, 3 * 3 * 10);
}

// The offer of an update, as OtaUpdateActivity::askToUpdate() words it: the release's name, both versions, and the
// opening of its notes, which is as much as there is room for. A name as long as 2.57's and the versions are read
// whole, and the answers are on the screen, however long the notes.
TEST(ConfirmDialog, AnUpdateWithNotesShowsItsNameItsVersionsAndItsAnswers) {
  const std::string name = "2.57 - X4 Classic and EEGO A4, sharper TrueType text and a cleaner X4 screen";
  const std::string notes =
      "Questions, titles and messages are shown in full on small screens. Reading profiles keep a set of layout "
      "values for several books, for a file type or for a language. Text and Markdown files open faster.\n\n"
      "Every reader needs one full install for this release, see the instructions on the release page.";
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
    int measured = 0;
    for (const Language& language : all) {
      SCOPED_TRACE(language.name);
      const auto textOf = [&](const char* key) {
        const auto found = language.strings.find(key);
        return found == language.strings.end() ? std::string() : found->second;
      };
      const std::string title = textOf("STR_NEW_UPDATE"), cancel = textOf("STR_CANCEL"), accept = textOf("STR_UPDATE");
      const std::string versions[] = {textOf("STR_CURRENT_VERSION") + "2.58-murphy",
                                      textOf("STR_NEW_VERSION") + "2.60"};
      if (title.empty() || cancel.empty() || accept.empty() ||
          !inBuiltInFaces(title + cancel + accept + versions[0] + versions[1])) {
        continue;
      }
      const std::string message = versions[0] + "\n" + versions[1] + "\n\n" + notes;
      ConfirmDialog::Spec spec = ask(name.c_str(), message.c_str(), cancel.c_str(), accept.c_str());
      spec.title = title.c_str();
      spec.messageMaxLines = 8;
      const Drawn drawn = draw(board, spec);
      std::string joined;
      for (const std::string& line : drawn.lines) joined += line;
      joined = withoutSpaces(joined);
      for (const std::string& version : versions) {
        EXPECT_NE(joined.find(withoutSpaces(version)), std::string::npos) << drawn.all();
      }
      EXPECT_NE(joined.find(withoutSpaces(title)), std::string::npos) << drawn.all();
      EXPECT_EQ(brokenWord(drawn, title + " " + name + " " + versions[0] + " " + versions[1]), "") << drawn.all();
      EXPECT_NE(joined.find(withoutSpaces(name)), std::string::npos) << drawn.all();
      EXPECT_TRUE(drawn.shows(cancel) && drawn.shows(accept)) << drawn.all();
      EXPECT_TRUE(drawn.inside(board.room())) << drawn.all();
      EXPECT_FALSE(drawn.answersOverlap()) << drawn.all();
      ++measured;
    }
    EXPECT_GE(measured, 25);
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

// One wider than the screen is drawn in the small face: "Standby-Bild setzen" on the Murphy at the Large size.
TEST(ConfirmDialog, NoAnswerIsCutInAnyLanguage) {
  const std::vector<Language> all = languages();
  for (const Board& board : BOARDS) {
    SCOPED_TRACE(board.name);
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

// Stacked, three answers take most of a panel held sideways, so where the texts need the height they go side by side,
// each as wide as its own label asks.
TEST(ConfirmDialog, ThreeAnswersShareARowWhereTheTextsNeedTheHeight) {
  ConfirmDialog::Spec spec =
      ask("Lesezeichen und Lesefortschritt behalten?",
          "Alle Bücher müssen beim nächsten Öffnen neu eingelesen werden, das dauert.", "Abbrechen", "Behalten");
  spec.alternateLabel = "Infos zurücksetzen";
  const Drawn drawn = draw(MURPHY_LANDSCAPE_LARGE, spec);
  EXPECT_EQ(drawn.answers.at(CANCEL).y, drawn.answers.at(ACCEPT).y);
  EXPECT_LT(drawn.answers.at(CANCEL).x, drawn.answers.at(ALTERNATE).x);
  EXPECT_LT(drawn.answers.at(ALTERNATE).x, drawn.answers.at(ACCEPT).x);
  EXPECT_GT(drawn.answers.at(ALTERNATE).width, drawn.answers.at(ACCEPT).width);
  EXPECT_FALSE(drawn.cut()) << drawn.all();
  EXPECT_TRUE(drawn.inside(MURPHY_LANDSCAPE_LARGE.room()));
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
