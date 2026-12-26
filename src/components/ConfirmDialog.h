#pragma once

#include <FreeInkApp.h>

#include <algorithm>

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
// what the panel reserves is what gets drawn. The headline's leaves room for any question of ours:
// at 3 lines the Murphy asked "Delete this folder and everything in...".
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
  // Default 1 keeps `title` a caption, which is what optionDialog assumes. A caller whose title is
  // really a sentence (the clear-cache warning) raises it.
  uint8_t titleMaxLines = 1;
  uint8_t headlineMaxLines = 8;
  uint8_t messageMaxLines = 4;
};

// The width of a button that shows the longest answer whole.
inline int widestAnswer(const freeink::ui::DrawTarget& target, const freeink::ui::OptionDialogProps& props) {
  int widest = 0;
  for (uint8_t i = 0; i < props.optionCount; ++i) {
    const char* label = props.options[i].label;
    widest = std::max<int>(widest, target.measureText(props.buttonText.font, label, props.buttonText).width);
  }
  const freeink::ui::Insets inset = freeink::ui::ButtonProps{}.padding;
  return widest + inset.left + inset.right;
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

  const int answer = widestAnswer(screen.target(), props);
  const int sides = props.padding.left + props.padding.right;
  const auto fitOneRow = [&](const int width) {
    return optionCount * answer + (optionCount - 1) * props.gap <= width - sides;
  };
  const auto tooTall = [&](const int width) {
    return fui::optionDialogHeight(screen.target(), props, static_cast<int16_t>(width)) > area.height;
  };

  // Three answers are stacked, one full-width button each: side by side they get a third of the
  // panel, and translated labels ("Réinitialiser les infos") do not fit in that. Two are stacked
  // where half a panel is too little: "Bestätigen" on the Murphy, "Standby-Bild setzen" on an X4.
  // The panel is as wide as Screen::dialog()'s default; a stacked answer longer than that widens it.
  const fui::Rect safe = screen.frame().safeRect();
  int width = safe.width * 4 / 5;
  props.verticalOptions = optionCount > 2 || !fitOneRow(width);
  if (props.verticalOptions) width = std::min<int>(area.width, std::max(width, answer + sides));

  // The panel is sized to its text and is not clipped, so a long text could push it off the screen
  // or under the hints. Before a word is cut it takes all the width there is, with the answers in
  // one row where they fit it, three as well, and then the headline goes down to the message's
  // size. After that the message gives up lines first, and the headline after it, the last one
  // ending in an ellipsis.
  if (tooTall(width)) {
    width = area.width;
    props.verticalOptions = !fitOneRow(width);
  }
  if (tooTall(width)) props.headlineText.font = props.messageText.font;
  while (props.message && props.messageText.maxLines > 1 && tooTall(width)) --props.messageText.maxLines;
  while (props.headline && props.headlineText.maxLines > 1 && tooTall(width)) --props.headlineText.maxLines;

  // Centred on the screen, moved only as far as the hints ask.
  const auto panelWidth = static_cast<int16_t>(width);
  const fui::Size size{panelWidth, fui::optionDialogHeight(screen.target(), props, panelWidth)};
  fui::Rect panel = fui::centeredRect(safe, size);
  panel.x = std::max(area.x, std::min<int16_t>(panel.x, area.right() - size.width));
  panel.y = std::max(area.y, std::min<int16_t>(panel.y, area.bottom() - size.height));
  fui::optionDialog(screen.frame(), panel, props);
}

}  // namespace ConfirmDialog
