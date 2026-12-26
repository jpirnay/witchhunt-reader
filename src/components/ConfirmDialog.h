#pragma once

#include <FreeInkApp.h>
#include <Utf8.h>

#include <algorithm>
#include <initializer_list>
#include <string>

// One dialog, themed once, for every screen that asks a yes/no question -- or a question with a
// third answer between those two.
//
// ConfirmationActivity draws it, and every question goes through that activity -- including the
// ones that are one step of a screen's own work (Check for Updates, Clear Cache), which push it and
// act on the result. So the keys, the hints and the touch targets are the same on every question.
//
// Kept apart from the activity because it is the part with a trap in it: Screen::dialog() passes
// OptionDialogProps straight through WITHOUT substituting text styles, so a caller would otherwise
// have to remember that an unset TextStyle measures against font slot 0 and theme all five slots
// by hand.
namespace ConfirmDialog {

// optionDialog's three text slots, top to bottom. Any may be null.
//
// `title` is a small caption, `headline` a prominent bold line (a book title, "New update"),
// `message` a body line. The wrap caps are deliberate rather than unbounded: a book title or a
// cache warning is not guaranteed short, and optionDialogHeight() honours the same maxLines, so
// what the panel reserves is what gets drawn. They leave room for any text of ours: with one line the
// Murphy captioned an update "Nova actualització...", with 3 it asked "Delete this folder and
// everything in...", and with 10 its offer of a language pack ended before it said what declining means.
struct Spec {
  const char* title = nullptr;
  const char* headline = nullptr;
  const char* message = nullptr;
  const char* cancelLabel = nullptr;
  const char* acceptLabel = nullptr;
  // Optional: null draws the plain two-answer dialog.
  const char* alternateLabel = nullptr;
  freeink::ui::ActionId cancelAction = freeink::ui::NO_ACTION;
  freeink::ui::ActionId acceptAction = freeink::ui::NO_ACTION;
  freeink::ui::ActionId alternateAction = freeink::ui::NO_ACTION;
  uint8_t titleMaxLines = 3;
  uint8_t headlineMaxLines = 8;
  uint8_t messageMaxLines = 16;
};

// The width of a button that shows `label` whole.
inline int answerWidth(const freeink::ui::DrawTarget& target, const freeink::ui::OptionDialogProps& props,
                       const char* label) {
  const freeink::ui::Insets inset = freeink::ui::ButtonProps{}.padding;
  return target.measureText(props.buttonText.font, label, props.buttonText).width + inset.left + inset.right;
}

// The width of the widest word of `text`, which no line may break. Chinese and Japanese are written without spaces and
// a line of theirs ends nearly anywhere (CjkLineBreak), so their characters are in no word: taken for one, a sentence
// asked for a panel as wide as the screen, or for a smaller face.
inline int widestWord(const freeink::ui::DrawTarget& target, const char* text, const freeink::ui::TextStyle& style) {
  int widest = 0;
  std::string word;
  const auto measure = [&] {
    if (!word.empty()) widest = std::max<int>(widest, target.measureText(style.font, word.c_str(), style).width);
    word.clear();
  };
  const auto* next = reinterpret_cast<const unsigned char*>(text ? text : "");
  while (*next) {
    const auto* const start = next;
    const uint32_t cp = utf8NextCodepoint(&next);
    if (cp == ' ' || cp == '\n' || utf8IsUnspacedCjk(cp)) {
      measure();
    } else {
      word.append(reinterpret_cast<const char*>(start), next - start);
    }
  }
  measure();
  return widest;
}

// Takes the first of `fonts`, the largest first, that has every word of `text` in `width`. Where none has, as for a
// long file name, the text keeps its own.
inline void fitWords(const freeink::ui::DrawTarget& target, const char* text, freeink::ui::TextStyle& style,
                     const int width, const std::initializer_list<freeink::ui::FontId> fonts) {
  if (widestWord(target, text, style) <= width) return;
  for (const freeink::ui::FontId font : fonts) {
    freeink::ui::TextStyle smaller = style;
    smaller.font = font;
    if (widestWord(target, text, smaller) > width) continue;
    style = smaller;
    return;
  }
}

// Cancel left, accept right (stacked: Cancel above), fixed, and the alternate between them. The hint strip's order DOES
// follow the orientation (mapLabels swaps the pair when the front strip runs bottom-to-top), but
// these are a different control in a different frame: a reader aims at the button that says Clear,
// not at the one that happens to sit under a physical key. Keeping one order means the destructive
// answer is never where the safe one was a moment ago.
//
// Any fui::Screen, so a host test draws it without a renderer (test/confirm_dialog).
template <typename ScreenT>
void draw(ScreenT& screen, const Spec& spec) {
  namespace fui = freeink::ui;
  const auto& theme = screen.theme();

  fui::DialogOption options[3];
  uint8_t optionCount = 0;
  options[optionCount].label = spec.cancelLabel;
  options[optionCount++].action = spec.cancelAction;
  if (spec.alternateLabel) {
    options[optionCount].label = spec.alternateLabel;
    options[optionCount++].action = spec.alternateAction;
  }
  options[optionCount].label = spec.acceptLabel;
  options[optionCount++].action = spec.acceptAction;

  fui::OptionDialogProps props;
  props.title = spec.title;
  props.headline = spec.headline;
  props.message = spec.message;
  props.options = options;
  props.optionCount = optionCount;
  props.titleText = theme.smallText;
  props.titleText.align = fui::TextAlign::Center;
  props.titleText.maxLines = spec.titleMaxLines;
  props.headlineText = theme.titleText;
  props.headlineText.bold = true;
  props.headlineText.align = fui::TextAlign::Center;
  props.headlineText.maxLines = spec.headlineMaxLines;
  props.messageText = theme.bodyText;
  props.messageText.align = fui::TextAlign::Center;
  props.messageText.maxLines = spec.messageMaxLines;
  props.buttonText = theme.bodyText;
  props.buttonText.bold = true;
  props.buttonText.align = fui::TextAlign::Center;
  props.buttonHeight = theme.minTouchSize;
  props.gap = theme.spaceMd;

  // As Screen::dialog() gives a dialog that names no styles.
  props.styles = theme.popup;
  props.buttonStyles = theme.button;

  // Where the panel may be: the screen without its bezel and the button hints, which stay on the
  // edge the front buttons are at (UITheme::getContentRect).
  const fui::DeviceContext& device = screen.frame().device();
  fui::Insets keep = device.safeArea;
  int16_t* hintEdge = &keep.bottom;
  switch (device.orientation) {
    case fui::Orientation::Portrait:
      break;
    case fui::Orientation::PortraitInverted:
      hintEdge = &keep.top;
      break;
    case fui::Orientation::LandscapeClockwise:
      hintEdge = &keep.left;
      break;
    case fui::Orientation::LandscapeCounterClockwise:
      hintEdge = &keep.right;
      break;
  }
  *hintEdge = std::max(*hintEdge, theme.footerHeight);
  const fui::Rect area = device.screen().inset(keep);

  int answers[3] = {};
  int answer = 0;      // the widest one's button
  int allAnswers = 0;  // each in a button of its own width
  const auto measureAnswers = [&] {
    answer = allAnswers = 0;
    for (uint8_t i = 0; i < optionCount; ++i) {
      answers[i] = answerWidth(screen.target(), props, options[i].label);
      answer = std::max(answer, answers[i]);
      allAnswers += answers[i];
    }
  };
  measureAnswers();
  const auto sides = [&] { return props.padding.left + props.padding.right; };
  const int gaps = (optionCount - 1) * props.gap;
  const auto fitOneRow = [&](const int width) { return optionCount * answer + gaps <= width - sides(); };
  // The answers side by side, each as wide as its own label asks where they do not fit in equal parts.
  const auto toOneRow = [&](const int width) {
    const int spare = width - sides() - gaps - allAnswers;
    if (spare < 0) return false;
    for (uint8_t i = 0; i < optionCount && !fitOneRow(width); ++i) {
      options[i].width = static_cast<int16_t>(answers[i] + spare / optionCount);
    }
    props.verticalOptions = false;
    return true;
  };
  const auto tooTall = [&](const int width) {
    return fui::optionDialogHeight(screen.target(), props, static_cast<int16_t>(width)) > area.height;
  };

  // Three answers are stacked, one full-width button each: side by side they get a third of the
  // panel, and translated labels ("Réinitialiser les infos") do not fit in that. Two are stacked
  // where half a panel is too little: "Bestätigen" on the Murphy, "Standby-Bild setzen" on an X4.
  // The panel is as wide as Screen::dialog()'s default; a stacked answer longer than that widens it,
  // and one longer than the screen goes down to the caption's size. So does a text's widest word:
  // lines end at spaces only, and a word with no room was broken anywhere, "Silbentrennun" / "g".
  const fui::Rect safe = screen.frame().safeRect();
  int width = safe.width * 4 / 5;
  constexpr fui::Insets TIGHT{6, 6, 6, 6};
  const int word = std::max({widestWord(screen.target(), props.title, props.titleText),
                             widestWord(screen.target(), props.headline, props.headlineText),
                             widestWord(screen.target(), props.message, props.messageText)});
  if (word + sides() > width) {
    if (word + sides() > area.width) props.padding = TIGHT;
    width = std::min<int>(area.width, word + sides());
    fitWords(screen.target(), props.headline, props.headlineText, width - sides(),
             {props.messageText.font, props.titleText.font});
    fitWords(screen.target(), props.message, props.messageText, width - sides(), {props.titleText.font});
  }
  props.verticalOptions = optionCount > 2 || !fitOneRow(width);
  if (props.verticalOptions && answer + sides() > area.width) {
    props.buttonText.font = props.titleText.font;
    measureAnswers();
  }
  if (props.verticalOptions) width = std::min<int>(area.width, std::max(width, answer + sides()));

  // The panel is sized to its text and is not clipped, so a long text could push it off the screen
  // or under the hints. Before a word is cut it takes all the room there is, with the answers in
  // one row where they fit it, three as well, each as wide as its own label asks if need be. Then
  // the headline goes down to the message's size, the message to the caption's, and at the end the
  // headline too. After that the message gives up lines first, and the headline after it, the last
  // one ending in an ellipsis.
  if (tooTall(width)) {
    width = area.width;
    props.padding = TIGHT;
    props.verticalOptions = !toOneRow(width);
  }
  const auto goDownTo = [&](fui::TextStyle& style, const fui::FontId font) {
    if (screen.target().lineHeight(font) < screen.target().lineHeight(style.font)) style.font = font;
  };
  if (tooTall(width)) goDownTo(props.headlineText, props.messageText.font);
  if (tooTall(width)) goDownTo(props.messageText, props.titleText.font);
  if (tooTall(width) && props.verticalOptions) {
    const fui::FontId font = props.buttonText.font;
    props.buttonText.font = props.titleText.font;
    measureAnswers();
    if (!toOneRow(width)) props.buttonText.font = font;
  }
  // Lower buttons. Their tap areas keep their height, so stacked ones give only the gap between them.
  if (tooTall(width)) {
    const fui::Insets inset = fui::ButtonProps{}.padding;
    int lowest = screen.target().lineHeight(props.buttonText.font) + inset.top + inset.bottom;
    if (props.verticalOptions) lowest = std::max(lowest, props.buttonHeight - props.gap);
    props.buttonHeight = std::min(props.buttonHeight, static_cast<int16_t>(lowest));
  }
  if (tooTall(width)) goDownTo(props.headlineText, props.titleText.font);
  while (props.message && props.messageText.maxLines > 1 && tooTall(width)) --props.messageText.maxLines;
  while (props.headline && props.headlineText.maxLines > 1 && tooTall(width)) --props.headlineText.maxLines;
  while (props.title && props.titleText.maxLines > 1 && tooTall(width)) --props.titleText.maxLines;

  // Centred on the screen, moved only as far as the hints ask.
  const auto panelWidth = static_cast<int16_t>(width);
  const fui::Size size{panelWidth, fui::optionDialogHeight(screen.target(), props, panelWidth)};
  fui::Rect panel = fui::centeredRect(safe, size);
  panel.x = std::max(area.x, std::min<int16_t>(panel.x, area.right() - size.width));
  panel.y = std::max(area.y, std::min<int16_t>(panel.y, area.bottom() - size.height));
  fui::optionDialog(screen.frame(), panel, props);
}

}  // namespace ConfirmDialog
