#pragma once

#include <FreeInkApp.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "ReaderLayoutValues.h"
#include "components/UiFontSlots.h"
#include "components/UiTextRoom.h"

// The reader bars' Layout sheet, laid out: FreeInkUI only, like ReaderBarsLayout, which draws it above its tab bar, and
// laid out by test/reader_bars_layout at every board's size.
//
// Two tabs of the bars share it, a part of it each:
//  - Text ("Aa"): the font, the size, the spacing of lines, words and letters, the font's weight and the darkness;
//  - Layout: the margin, the paragraph spacing, the alignment, the hyphenation and the book's style.
// Both say what the values apply to (LayoutScope), and both show the same one.
//
// A part is a grid of cells, each a label over its value: a stepper is [-] label/value [+], any other cell changes with
// one press. Which cells share a row is written down for each width (rowsOf), so that none stands alone in a row. The
// two parts have rows of one height.

namespace ReaderLayout {

constexpr uint8_t kStepperCount = 7;
constexpr bool isStepper(const Control control) { return static_cast<uint8_t>(control) < kStepperCount; }

}  // namespace ReaderLayout

namespace ReaderLayoutSheet {
namespace fui = freeink::ui;
using ReaderLayout::Control;
using ReaderLayout::kControlCount;

// One action for the whole sheet, its value naming the target: FreeInkApp keeps 8 handlers a screen and drops any past
// that without a sign, so the bars and the sheet share three (ReaderBarsLayout).
constexpr fui::ActionId ACTION_SHEET = 4;
// The font cell (the next family) and the scope's (the next LayoutScope).
constexpr int16_t kFontValue = 0x40;
constexpr int16_t kScopeValue = 0x41;
// A control: its number, with kUpFlag for a step up. A one-press control fires its step up.
constexpr int16_t kUpFlag = 0x20;
constexpr int16_t stepValue(const Control control, const bool up) {
  return static_cast<int16_t>(static_cast<uint8_t>(control) | (up ? kUpFlag : 0));
}

struct Cell {
  const char* label = nullptr;
  const char* value = nullptr;
};

// What the sheet shows. The strings are the caller's, translated and formatted, alive until build() returns.
struct Model {
  Cell font;
  Cell scope;
  Cell controls[kControlCount];
  // The key target (targets()) the cursor is on, -1 for none.
  int16_t focus = -1;
};

// The cells: the font, the scope, then each Control.
constexpr uint8_t kFontCell = 0;
constexpr uint8_t kScopeCell = 1;
constexpr uint8_t kCellCount = 2 + kControlCount;
constexpr uint8_t cellOf(const Control control) { return static_cast<uint8_t>(2 + static_cast<uint8_t>(control)); }
constexpr bool isControl(const uint8_t cell) { return cell >= 2 && cell < kCellCount; }
constexpr Control controlOf(const uint8_t cell) { return static_cast<Control>(cell - 2); }
constexpr bool isStepper(const uint8_t cell) { return isControl(cell) && ReaderLayout::isStepper(controlOf(cell)); }

// The sheet's two parts, a tab of the bars each.
enum class Part : uint8_t { Text, Layout };

// How many steppers the screen takes side by side: two held upright, three held sideways, four on the T5S3 sideways.
enum class Form : uint8_t { Two, Three, Four };
constexpr int columnsOf(const Form form) { return 2 + static_cast<int>(form); }

// A row's cells, left to right, as wide as each other. They fill the row.
struct Row {
  static constexpr uint8_t kMaxCells = 4;
  uint8_t cells[kMaxCells];
  uint8_t count;
};

template <typename... Cells>
constexpr Row rowOf(const Cells... cells) {
  return Row{{cells...}, sizeof...(cells)};
}

// The rows of `part`, from the top.
inline std::span<const Row> rowsOf(const Part part, const Form form) {
  constexpr uint8_t kSize = cellOf(Control::Size);
  constexpr uint8_t kLine = cellOf(Control::Line);
  constexpr uint8_t kMargin = cellOf(Control::Margin);
  constexpr uint8_t kDarkness = cellOf(Control::Darkness);
  constexpr uint8_t kWeight = cellOf(Control::Weight);
  constexpr uint8_t kWord = cellOf(Control::Word);
  constexpr uint8_t kLetter = cellOf(Control::Letter);
  constexpr uint8_t kParagraph = cellOf(Control::Paragraph);
  constexpr uint8_t kAlign = cellOf(Control::Align);
  constexpr uint8_t kHyphens = cellOf(Control::Hyphenation);
  constexpr uint8_t kBookStyle = cellOf(Control::BookStyle);
  static constexpr Row kTextTwo[] = {rowOf(kFontCell, kScopeCell), rowOf(kSize, kLine), rowOf(kWord, kLetter),
                                     rowOf(kWeight, kDarkness)};
  static constexpr Row kTextThree[] = {rowOf(kFontCell, kScopeCell), rowOf(kSize, kWeight, kDarkness),
                                       rowOf(kLine, kWord, kLetter)};
  static constexpr Row kTextFour[] = {rowOf(kFontCell, kSize, kLine, kScopeCell),
                                      rowOf(kWord, kLetter, kWeight, kDarkness)};
  // Its one-press cells read better two to a row than three: also where three steppers fit.
  static constexpr Row kLayoutTwo[] = {rowOf(kMargin, kScopeCell), rowOf(kParagraph, kAlign),
                                       rowOf(kHyphens, kBookStyle)};
  static constexpr Row kLayoutFour[] = {rowOf(kMargin, kScopeCell), rowOf(kParagraph, kAlign, kHyphens, kBookStyle)};
  const bool isText = part == Part::Text;
  switch (form) {
    case Form::Two:
      break;
    case Form::Three:
      return isText ? std::span<const Row>(kTextThree) : std::span<const Row>(kLayoutTwo);
    case Form::Four:
      return isText ? std::span<const Row>(kTextFour) : std::span<const Row>(kLayoutFour);
  }
  return isText ? std::span<const Row>(kTextTwo) : std::span<const Row>(kLayoutTwo);
}

struct Metrics {
  int16_t row = 0;    // a row of cells
  int16_t step = 0;   // the width of a stepper's [-] and [+]
  int16_t gap = 0;    // between rows, and above and below them
  int16_t inset = 0;  // between the screen's sides and the cells
  Form form = Form::Two;
};

// Where row `row` of cells starts, down from the top of `sheet`: a gap above each row.
inline int16_t rowTop(const fui::Rect& sheet, const Metrics& m, const size_t row) {
  return static_cast<int16_t>(sheet.y + m.gap + static_cast<int>(row) * (m.row + m.gap));
}

// The height `part` takes above the tab bar: its rows, the gaps between them and one gap above and below.
inline int16_t height(const Metrics& m, const Part part) { return rowTop(fui::Rect{}, m, rowsOf(part, m.form).size()); }

namespace detail {
constexpr int16_t kBorder = 2;  // around a cell
constexpr int16_t kClear = 2;   // at either end of a text, unless it has no smaller face to go to
}  // namespace detail

// `available` is the height the sheet may take: the screen's, less the tab bar and its rule.
inline Metrics metricsFor(const fui::DrawTarget& target, const fui::ThemeTokens& theme, const int16_t width,
                          const int16_t available, const bool touch) {
  Metrics metrics;
  const int small = target.lineHeight(theme.smallText.font);
  const int body = target.lineHeight(theme.bodyText.font);
  const int minRow = touch ? static_cast<int>(theme.minTouchSize) : 0;
  const bool narrow = width < 400;
  metrics.gap = static_cast<int16_t>(narrow ? theme.spaceSm : theme.spaceMd);
  metrics.inset = static_cast<int16_t>(narrow ? theme.spaceSm : theme.spaceLg);
  const int room = width - 2 * metrics.inset;
  const auto setRow = [&](const int row) {
    metrics.row = static_cast<int16_t>(std::max(row, minRow));
    metrics.step = static_cast<int16_t>(metrics.row * 3 / 4);
    // A stepper wants its two buttons and about four characters of value between them.
    const int stepper = 2 * metrics.step + 4 * body;
    const auto cellWidth = [&](const Form form) {
      return (room - (columnsOf(form) - 1) * metrics.gap) / columnsOf(form);
    };
    metrics.form = cellWidth(Form::Four) >= stepper    ? Form::Four
                   : cellWidth(Form::Three) >= stepper ? Form::Three
                                                       : Form::Two;
    // No height for the rows of two (the Murphy held sideways): three, which are no narrower than its two upright.
    if (metrics.form == Form::Two && height(metrics, Part::Text) > available) metrics.form = Form::Three;
    // Side by side without the width a stepper wants (the Murphy; the X4's width at the large UI font): the texts get
    // it from the buttons. A tap has half the cell for each all the same (touchRect).
    const int cell = cellWidth(metrics.form);
    if (cell < stepper) metrics.step = static_cast<int16_t>(cell * 3 / 20);
  };
  setRow(small + body + theme.spaceSm * 3);
  // Too tall: a label over its value between the cell's borders and no more. Both parts alike, as the taller one needs
  // it: a cell keeps its size from one tab to the other.
  if (std::max(height(metrics, Part::Text), height(metrics, Part::Layout)) > available) {
    setRow(small + body + 2 * detail::kBorder);
  }
  return metrics;
}

// Cell `column` of row `row` of `part`, in `sheet`.
inline fui::Rect cellRect(const fui::Rect& sheet, const Metrics& m, const Part part, const uint8_t row,
                          const uint8_t column) {
  const int count = rowsOf(part, m.form)[row].count;
  const int width = (sheet.width - 2 * m.inset - (count - 1) * m.gap) / count;
  return fui::Rect{static_cast<int16_t>(sheet.x + m.inset + column * (width + m.gap)), rowTop(sheet, m, row),
                   static_cast<int16_t>(width), m.row};
}

// What a key press can land on, in reading order: what Confirm there fires, the row it sits in, and its centre across
// the screen in permille, by which Up and Down pick the nearest in the next row.
struct Target {
  fui::ActionId action = fui::NO_ACTION;
  int16_t value = 0;
  uint8_t row = 0;
  int16_t centre = 0;
  fui::Rect rect{};
};
// What the part with the most has, Text: the font, the scope and two for each of its six steppers.
constexpr uint8_t kMaxTargets = 14;

inline uint8_t targets(const fui::Rect& sheet, const Metrics& m, const Part part, Target (&out)[kMaxTargets]) {
  uint8_t count = 0;
  const std::span<const Row> rows = rowsOf(part, m.form);
  for (uint8_t row = 0; row < rows.size(); ++row) {
    const auto add = [&](const int16_t value, const fui::Rect& rect) {
      if (count >= kMaxTargets) return;
      Target& target = out[count++];
      target.action = ACTION_SHEET;
      target.value = value;
      target.rect = rect;
      target.row = row;
      target.centre = static_cast<int16_t>((rect.x + rect.width / 2 - sheet.x) * 1000 / std::max<int>(sheet.width, 1));
    };
    for (uint8_t column = 0; column < rows[row].count; ++column) {
      const uint8_t cell = rows[row].cells[column];
      const fui::Rect rect = cellRect(sheet, m, part, row, column);
      if (cell == kFontCell) {
        add(kFontValue, rect);
      } else if (cell == kScopeCell) {
        add(kScopeValue, rect);
      } else if (isStepper(cell)) {
        add(stepValue(controlOf(cell), false), fui::Rect{rect.x, rect.y, m.step, rect.height});
        add(stepValue(controlOf(cell), true),
            fui::Rect{static_cast<int16_t>(rect.right() - m.step), rect.y, m.step, rect.height});
      } else {
        add(stepValue(controlOf(cell), true), rect);
      }
    }
  }
  return count;
}

// The target that fires `value`, -1 for none.
inline int16_t targetOf(const Target (&all)[kMaxTargets], const uint8_t count, const int16_t value) {
  for (uint8_t i = 0; i < count; ++i) {
    if (all[i].value == value) return static_cast<int16_t>(i);
  }
  return -1;
}

// The target to go to from `from` on a press of Up (-1) or Down (+1): the one nearest across in the row above or
// below. -1 when there is no such row: the cursor leaves the sheet, for the top bar or the tab bar.
inline int16_t targetAcross(const Target (&all)[kMaxTargets], const uint8_t count, const int16_t from,
                            const int direction) {
  if (from < 0 || from >= count) return -1;
  const int row = all[from].row + direction;
  int16_t best = -1;
  int bestDistance = 0;
  for (uint8_t i = 0; i < count; ++i) {
    if (all[i].row != row) continue;
    const int distance = std::abs(all[i].centre - all[from].centre);
    if (best < 0 || distance < bestDistance) {
      best = static_cast<int16_t>(i);
      bestDistance = distance;
    }
  }
  return best;
}

// The place `step` (-1 left, +1 right) along a row of `size` from `place`, round the row's ends as in every menu.
constexpr int alongRow(const int place, const int size, const int step) { return (place + step + size) % size; }

// The target along the row from `from`, `step` -1 or +1.
inline int16_t targetAlong(const Target (&all)[kMaxTargets], const uint8_t count, const int16_t from, const int step) {
  if (from < 0 || from >= count) return -1;
  int first = from;
  while (first > 0 && all[first - 1].row == all[from].row) --first;
  int end = from + 1;
  while (end < count && all[end].row == all[from].row) ++end;
  return static_cast<int16_t>(first + alongRow(from - first, end - first, step));
}

namespace detail {

inline void drawText(fui::DrawTarget& target, const fui::Rect& rect, const char* text, fui::TextStyle style,
                     const bool inverted) {
  if (!text) return;
  style.align = fui::TextAlign::Center;
  style.color = inverted ? fui::Color::White : fui::Color::Black;
  target.text(rect, text, style);
}

// A label over its value, centred in `rect` less `side` at either end, which a stepper's buttons take. A text with no
// room goes down a face. One with none in the smallest takes the ends too, and the buttons go beside the other line:
// the longest of the texts in all languages is nearly as wide as the Murphy's cells ("Foarte întunecat"). With both
// that long they are cut. The two lines stay where they are in the cells beside this one, whatever face a text takes.
// Returns where the buttons go, from top to bottom: all of `rect`, or one line of it.
inline fui::Rect drawLabelAndValue(fui::DrawTarget& target, const fui::ThemeTokens& theme, const fui::Rect& rect,
                                   const int16_t side, const Cell& cell, const bool inverted) {
  fui::TextStyle label = theme.smallText;
  fui::TextStyle value = theme.bodyText;
  label.color = value.color = inverted ? fui::Color::White : fui::Color::Black;
  label.align = value.align = fui::TextAlign::Center;
  const fui::Rect between = rect.inset(fui::Insets{0, side, 0, side});
  fui::Rect labelRect = between;
  fui::Rect valueRect = between;
  labelRect.height = target.lineHeight(label.font);
  valueRect.height = target.lineHeight(value.font);
  labelRect.y = static_cast<int16_t>(rect.y + (rect.height - labelRect.height - valueRect.height) / 2);
  valueRect.y = static_cast<int16_t>(labelRect.y + labelRect.height);
  const fui::FontId small = theme.smallText.font;
  const int room = between.width - 2 * kClear;
  label.font = UiTextRoom::fitFont(target, cell.label, label, room, {small, FONT_SLOT_FIT});
  value.font = UiTextRoom::fitFont(target, cell.value, value, room, {value.font, small, FONT_SLOT_FIT});
  const auto tooLong = [&](const char* text, const fui::TextStyle& style) {
    return text && target.measureText(style.font, text, style).width > between.width;
  };
  const bool longLabel = tooLong(cell.label, label);
  const bool longValue = tooLong(cell.value, value);
  fui::Rect buttons = rect;
  if (longLabel != longValue) {
    fui::Rect& wide = longLabel ? labelRect : valueRect;
    const fui::Rect& other = longLabel ? valueRect : labelRect;
    wide.x = rect.x;
    wide.width = rect.width;
    buttons.y = other.y;
    buttons.height = other.height;
  }
  if (cell.label) target.text(labelRect, cell.label, label);
  if (cell.value) target.text(valueRect, cell.value, value);
  return buttons;
}

}  // namespace detail

// Where a tap fires the target drawn at `rect`, a part of `cell`. A cell at the side of the sheet takes the taps out to
// the screen's edge: a touch driver reports a finger beside its calibrated range as the outermost pixel (the Murphy's
// CHSC6x), and those missed [-] and [+] and closed the bars. A stepper's buttons take half the cell each, label and
// value included: with only the drawn [-] and [+] to hit, most of the cell did nothing.
inline fui::Rect touchRect(const fui::Rect& rect, const fui::Rect& cell, const fui::Rect& sheet, const Metrics& m,
                           const fui::Rect& screen) {
  int left = rect.x;
  int right = rect.right();
  if (rect.width < cell.width) {
    const int middle = cell.x + cell.width / 2;
    if (rect.x == cell.x) {
      right = middle;
    } else {
      left = middle;
    }
  }
  // The columns' widths are rounded down: the last one ends up to a column's rounding short of the inset.
  if (rect.x == sheet.x + m.inset) left = screen.x;
  if (rect.right() == cell.right() && cell.right() + cell.width > sheet.right()) right = screen.right();
  return fui::Rect{static_cast<int16_t>(left), rect.y, static_cast<int16_t>(right - left), rect.height};
}

// Every row of a part, for build().
constexpr int8_t kAllRows = -1;

// Draws `part` into `sheet` (its background is the caller's) and registers its targets: all of its rows, or the one
// `onlyRow` names, where it lies among them.
template <typename ScreenT>
void build(ScreenT& screen, const fui::Rect& sheet, const Model& model, const Metrics& m, const Part part,
           const int8_t onlyRow = kAllRows) {
  const fui::ThemeTokens& theme = screen.theme();
  fui::DrawTarget& target = screen.target();
  const fui::Paint black = fui::Paint::solid(fui::Color::Black);
  constexpr uint8_t kRadius = 8;
  Target all[kMaxTargets];
  targets(sheet, m, part, all);
  const std::span<const Row> rows = rowsOf(part, m.form);
  uint8_t index = 0;  // of the next target, in the order targets() lists them
  for (uint8_t row = 0; row < rows.size(); ++row) {
    const bool isDrawn = onlyRow == kAllRows || row == onlyRow;
    for (uint8_t column = 0; column < rows[row].count; ++column) {
      const uint8_t cell = rows[row].cells[column];
      const bool stepper = isStepper(cell);
      const Target* const buttons = &all[index];
      const int16_t cursor = static_cast<int16_t>(model.focus - index);  // on one of this cell's targets, or not
      index = static_cast<uint8_t>(index + (stepper ? 2 : 1));
      if (!isDrawn) continue;
      const fui::Rect rect = cellRect(sheet, m, part, row, column);
      const auto hit = [&](const Target& button) {
        screen.frame().hit(touchRect(button.rect, rect, sheet, m, screen.frame().screen()), button.action,
                           button.value);
      };
      const Cell& content = cell == kFontCell    ? model.font
                            : cell == kScopeCell ? model.scope
                                                 : model.controls[static_cast<uint8_t>(controlOf(cell))];
      const fui::Rect inside = rect.inset(fui::Insets{0, detail::kBorder, 0, detail::kBorder});
      if (!stepper) {
        const bool inverted = cursor == 0;
        if (inverted) target.fill(rect, black, kRadius);
        target.stroke(rect, black, detail::kBorder, kRadius);
        detail::drawLabelAndValue(target, theme, inside, 0, content, inverted);
        hit(buttons[0]);
        continue;
      }
      target.stroke(rect, black, detail::kBorder, kRadius);
      const fui::Rect beside = detail::drawLabelAndValue(
          target, theme, inside, static_cast<int16_t>(m.step - detail::kBorder), content, false);
      // The sign, and the cursor behind it, between the border and the texts.
      const int16_t ends = beside.height < rect.height ? 0 : 3;
      for (const int side : {0, 1}) {
        const bool inverted = cursor == side;
        const int16_t left = side == 0 ? 3 : 0;
        const fui::Rect button = fui::Rect{buttons[side].rect.x, beside.y, m.step, beside.height}.inset(
            fui::Insets{ends, static_cast<int16_t>(3 - left), ends, left});
        if (inverted) target.fill(button, black, kRadius - 2);
        fui::TextStyle sign = theme.titleText;
        for (const fui::FontId font : {theme.titleText.font, theme.bodyText.font, theme.smallText.font}) {
          sign.font = font;
          const fui::Size size = target.measureText(font, "+", sign);
          if (size.width <= button.width && size.height <= button.height) break;
        }
        detail::drawText(target, button, side == 0 ? "-" : "+", sign, inverted);
        hit(buttons[side]);
      }
    }
  }
}

}  // namespace ReaderLayoutSheet
