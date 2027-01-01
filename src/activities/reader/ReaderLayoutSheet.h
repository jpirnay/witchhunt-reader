#pragma once

#include <FreeInkApp.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>

#include "ReaderLayoutValues.h"
#include "components/UiFontSlots.h"
#include "components/UiTextRoom.h"

// The reader bars' Layout tab, laid out: FreeInkUI only, like ReaderBarsLayout, which draws it above its tab bar, and
// laid out by test/reader_bars_layout at every board's size.
//
// A grid of cells, each a label over its value:
//  - first a row of two: the font, one press a family, and what the values apply to (LayoutScope);
//  - then the five steppers (size, line spacing, margin, darkness, the font's weight), each [-] label/value [+];
//  - then the four that change with one press (paragraph spacing, alignment, hyphenation, the book's style).
// As many cells a row as the width takes: two steppers and four of the others on a portrait X4, one stepper a row on
// the Murphy. A last row with fewer cells than the ones above shares the width among them. A screen too low for all of
// them (the Murphy) does without the last stepper, the weight: the reader menu has it too.

namespace ReaderLayout {

constexpr uint8_t kStepperCount = 5;
constexpr bool isStepper(const Control control) { return static_cast<uint8_t>(control) < kStepperCount; }

}  // namespace ReaderLayout

namespace ReaderLayoutSheet {
namespace fui = freeink::ui;
using ReaderLayout::Control;
using ReaderLayout::kControlCount;
using ReaderLayout::kStepperCount;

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

struct Metrics {
  int16_t row = 0;                   // a row of cells
  int16_t stepperRow = 0;            // a row of steppers
  int16_t step = 0;                  // the width of a stepper's [-] and [+]
  int16_t gap = 0;                   // between rows, and above and below them
  int16_t inset = 0;                 // between the screen's sides and the cells
  uint8_t steppers = kStepperCount;  // the controls up to this one have a cell, and those after the steppers
  uint8_t stepperColumns = 2;
  uint8_t pressColumns = 4;
  // A stepper's label and value on one line, label left and value right, where a label over its value leaves the sheet
  // too tall for the screen (the Murphy at the large UI font). A stepper is as wide as the screen there; the other
  // cells are half as wide and keep two lines.
  bool singleLine = false;
};

inline uint8_t stepperRows(const Metrics& m);
inline uint8_t pressRows(const Metrics& m);
inline int16_t height(const Metrics& m);

namespace detail {
constexpr int16_t kBorder = 2;  // around a cell
}

// `available` is the height the sheet may take: the screen's, less the tab bar and its rule.
inline Metrics metricsFor(const fui::DrawTarget& target, const fui::ThemeTokens& theme, const int16_t width,
                          const int16_t available, const bool touch) {
  Metrics metrics;
  const int small = target.lineHeight(theme.smallText.font);
  const int body = target.lineHeight(theme.bodyText.font);
  const int minRow = touch ? static_cast<int>(theme.minTouchSize) : 0;
  const auto setRows = [&](const int row, const int stepperRow) {
    metrics.row = static_cast<int16_t>(std::max(row, minRow));
    metrics.stepperRow = static_cast<int16_t>(std::max(stepperRow, minRow));
    metrics.step = static_cast<int16_t>(std::max(metrics.stepperRow * 3 / 4, minRow * 3 / 4));
  };
  const int spacious = small + body + theme.spaceSm * 3;
  setRows(spacious, spacious);
  const bool narrow = width < 400;
  metrics.gap = static_cast<int16_t>(narrow ? theme.spaceSm : theme.spaceMd);
  metrics.inset = static_cast<int16_t>(narrow ? theme.spaceSm : theme.spaceLg);
  const int room = width - 2 * metrics.inset;
  // A stepper wants its two buttons and about four characters of value between them; a one-press cell its label
  // ("Paragraph gap" was cut short in a quarter of a portrait X4).
  const int stepperCell = 2 * metrics.step + 4 * body;
  const int pressCell = body * 11 / 2;
  // As many a row as fit, then spread evenly: four cells with room for three a row make two rows of two, not three and
  // a lone one across the whole of its row.
  const auto balanced = [](const int count, const int fit) {
    const int rows = (count + fit - 1) / fit;
    return static_cast<uint8_t>((count + rows - 1) / rows);
  };
  metrics.pressColumns = balanced(kControlCount - kStepperCount, std::clamp(room / std::max(pressCell, 1), 2, 4));
  // Too tall: the rows lower, a label over its value between the cell's borders and no more. Where that is still too
  // tall, the steppers on one line; and then the same without the last of them.
  const int tight = small + body + 2 * detail::kBorder;
  for (const uint8_t steppers : {kStepperCount, static_cast<uint8_t>(kStepperCount - 1)}) {
    metrics.steppers = steppers;
    metrics.stepperColumns = balanced(steppers, std::clamp(room / std::max(stepperCell, 1), 1, 4));
    metrics.singleLine = false;
    setRows(spacious, spacious);
    if (height(metrics) > available) setRows(tight, tight);
    if (height(metrics) > available) {
      metrics.singleLine = true;
      setRows(tight, body + theme.spaceSm * 2);
    }
    if (height(metrics) <= available) break;
  }
  return metrics;
}

inline uint8_t stepperRows(const Metrics& m) {
  return static_cast<uint8_t>((m.steppers + m.stepperColumns - 1) / m.stepperColumns);
}
inline uint8_t pressRows(const Metrics& m) {
  constexpr uint8_t kPressCount = kControlCount - kStepperCount;
  return static_cast<uint8_t>((kPressCount + m.pressColumns - 1) / m.pressColumns);
}
inline uint8_t rowCount(const Metrics& m) { return static_cast<uint8_t>(1 + stepperRows(m) + pressRows(m)); }

// The steppers' rows come after the first one.
inline int16_t rowHeight(const Metrics& m, const uint8_t row) {
  return row >= 1 && row <= stepperRows(m) ? m.stepperRow : m.row;
}

// Where row `row` of cells starts, down from the top of `sheet`: a gap above each row.
inline int16_t rowTop(const fui::Rect& sheet, const Metrics& m, const uint8_t row) {
  int top = sheet.y + m.gap;
  for (uint8_t above = 0; above < row; ++above) top += rowHeight(m, above) + m.gap;
  return static_cast<int16_t>(top);
}

// The height the sheet takes above the tab bar: its rows, the gaps between them and one gap above and below.
inline int16_t height(const Metrics& m) { return rowTop(fui::Rect{}, m, rowCount(m)); }

// The cells: 0 the font, 1 the scope, then 2 + each Control.
constexpr uint8_t kCellCount = 2 + kControlCount;
// Not for a stepper the screen has no room for (Metrics::steppers).
inline bool hasCell(const Metrics& m, const uint8_t cell) { return cell < 2 + m.steppers || cell >= 2 + kStepperCount; }

inline uint8_t cellRow(const Metrics& m, const uint8_t cell) {
  if (cell < 2) return 0;
  const uint8_t control = static_cast<uint8_t>(cell - 2);
  if (control < kStepperCount) return static_cast<uint8_t>(1 + control / m.stepperColumns);
  return static_cast<uint8_t>(1 + stepperRows(m) + (control - kStepperCount) / m.pressColumns);
}

inline fui::Rect cellRect(const fui::Rect& sheet, const Metrics& m, const uint8_t cell) {
  const uint8_t row = cellRow(m, cell);
  uint8_t column = cell;
  uint8_t columns = 2;
  // Cell `index` of `count`, up to `fit` a row: the last row has what is left.
  const auto place = [&](const int index, const int count, const int fit) {
    column = static_cast<uint8_t>(index % fit);
    columns = static_cast<uint8_t>(std::min(fit, count - index + column));
  };
  if (cell >= 2) {
    const int control = cell - 2;
    if (control < kStepperCount) {
      place(control, m.steppers, m.stepperColumns);
    } else {
      place(control - kStepperCount, kControlCount - kStepperCount, m.pressColumns);
    }
  }
  const int room = sheet.width - 2 * m.inset;
  const int width = (room - (columns - 1) * m.gap) / columns;
  return fui::Rect{static_cast<int16_t>(sheet.x + m.inset + column * (width + m.gap)), rowTop(sheet, m, row),
                   static_cast<int16_t>(width), rowHeight(m, row)};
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
constexpr uint8_t kMaxTargets = 2 + 2 * kStepperCount + (kControlCount - kStepperCount);

inline uint8_t targets(const fui::Rect& sheet, const Metrics& m, Target (&out)[kMaxTargets]) {
  uint8_t count = 0;
  const auto add = [&](const uint8_t cell, const int16_t value, const fui::Rect& rect) {
    Target& target = out[count++];
    target.action = ACTION_SHEET;
    target.value = value;
    target.rect = rect;
    target.row = cellRow(m, cell);
    target.centre = static_cast<int16_t>((rect.x + rect.width / 2 - sheet.x) * 1000 / std::max<int>(sheet.width, 1));
  };
  add(0, kFontValue, cellRect(sheet, m, 0));
  add(1, kScopeValue, cellRect(sheet, m, 1));
  for (uint8_t control = 0; control < kControlCount; ++control) {
    const auto index = static_cast<uint8_t>(2 + control);
    if (!hasCell(m, index)) continue;
    const fui::Rect cell = cellRect(sheet, m, index);
    const auto c = static_cast<Control>(control);
    if (ReaderLayout::isStepper(c)) {
      add(index, stepValue(c, false), fui::Rect{cell.x, cell.y, m.step, cell.height});
      add(index, stepValue(c, true),
          fui::Rect{static_cast<int16_t>(cell.right() - m.step), cell.y, m.step, cell.height});
    } else {
      add(index, stepValue(c, true), cell);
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

// A label over its value, centred in `rect`; or on one line, the label left and the value right, each with the room the
// other leaves. A text with no room goes down a face, and is cut in the smallest.
inline void drawLabelAndValue(fui::DrawTarget& target, const fui::ThemeTokens& theme, const fui::Rect& rect,
                              const Cell& cell, const bool inverted, const bool singleLine) {
  fui::TextStyle label = theme.smallText;
  fui::TextStyle value = theme.bodyText;
  label.color = value.color = inverted ? fui::Color::White : fui::Color::Black;
  fui::Rect labelRect = rect;
  fui::Rect valueRect = rect;
  if (singleLine) {
    // Up to the [-] and [+] on either side: the signs stand well inside their boxes.
    const int room = rect.width - theme.spaceSm;
    const fui::FontId faces[][2] = {{label.font, value.font}, {label.font, label.font}, {FONT_SLOT_FIT, FONT_SLOT_FIT}};
    int labelNeeds = 0;
    int valueNeeds = 0;
    for (const auto& face : faces) {
      label.font = face[0];
      value.font = face[1];
      labelNeeds = cell.label ? target.measureText(label.font, cell.label, label).width : 0;
      valueNeeds = cell.value ? target.measureText(value.font, cell.value, value).width : 0;
      if (labelNeeds + valueNeeds <= room) break;
    }
    // Still too wide: half each, or what the other has no need of.
    const int valueWidth = std::min(valueNeeds, std::max(room / 2, room - labelNeeds));
    labelRect.width = static_cast<int16_t>(room - valueWidth);
    valueRect.x = static_cast<int16_t>(rect.right() - valueWidth);
    valueRect.width = static_cast<int16_t>(valueWidth);
    value.align = fui::TextAlign::Right;
  } else {
    labelRect.height = target.lineHeight(label.font);
    valueRect.height = target.lineHeight(value.font);
    labelRect.y = static_cast<int16_t>(rect.y + (rect.height - labelRect.height - valueRect.height) / 2);
    valueRect.y = static_cast<int16_t>(labelRect.y + labelRect.height);
    label.align = value.align = fui::TextAlign::Center;
    // The two lines stay where they are in the cells beside this one, whatever face a text takes.
    const fui::FontId small = theme.smallText.font;
    label.font = UiTextRoom::fitFont(target, cell.label, label, labelRect.width, {small, FONT_SLOT_FIT});
    value.font = UiTextRoom::fitFont(target, cell.value, value, valueRect.width, {value.font, small, FONT_SLOT_FIT});
  }
  if (cell.label) target.text(labelRect, cell.label, label);
  if (cell.value) target.text(valueRect, cell.value, value);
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

// Every row of the sheet, for build().
constexpr int8_t kAllRows = -1;

// Draws the sheet into `sheet` (its background is the caller's) and registers its targets: all of its rows, or the one
// `onlyRow` names, where it lies among them.
template <typename ScreenT>
void build(ScreenT& screen, const fui::Rect& sheet, const Model& model, const Metrics& m,
           const int8_t onlyRow = kAllRows) {
  const fui::ThemeTokens& theme = screen.theme();
  fui::DrawTarget& target = screen.target();
  const fui::Paint black = fui::Paint::solid(fui::Color::Black);
  constexpr uint8_t kRadius = 8;
  Target all[kMaxTargets];
  const uint8_t count = targets(sheet, m, all);
  const auto hit = [&](const Target& button, const fui::Rect& cell) {
    screen.frame().hit(touchRect(button.rect, cell, sheet, m, screen.frame().screen()), button.action, button.value);
  };
  const auto focused = [&](const uint8_t index) { return model.focus == static_cast<int16_t>(index); };

  uint8_t index = 0;
  for (uint8_t cell = 0; cell < kCellCount; ++cell) {
    if (!hasCell(m, cell)) continue;
    const fui::Rect rect = cellRect(sheet, m, cell);
    const Cell& content = cell == 0 ? model.font : cell == 1 ? model.scope : model.controls[cell - 2];
    const bool stepper = cell >= 2 && ReaderLayout::isStepper(static_cast<Control>(cell - 2));
    if (onlyRow != kAllRows && all[index].row != onlyRow) {
      index = static_cast<uint8_t>(index + (stepper ? 2 : 1));
      continue;
    }
    if (!stepper) {
      const bool inverted = focused(index);
      if (inverted) target.fill(rect, black, kRadius);
      target.stroke(rect, black, detail::kBorder, kRadius);
      const fui::Rect inside = rect.inset(fui::Insets{0, detail::kBorder, 0, detail::kBorder});
      detail::drawLabelAndValue(target, theme, inside, content, inverted, /*singleLine=*/false);
      hit(all[index], rect);
      ++index;
      continue;
    }
    target.stroke(rect, black, detail::kBorder, kRadius);
    for (const char* sign : {"-", "+"}) {
      const Target& button = all[index];
      const bool inverted = focused(index);
      if (inverted) target.fill(button.rect.inset(fui::Insets{3, 3, 3, 3}), black, kRadius - 2);
      detail::drawText(target, button.rect, sign, theme.titleText, inverted);
      hit(button, rect);
      ++index;
    }
    const fui::Rect middle{static_cast<int16_t>(rect.x + m.step), rect.y, static_cast<int16_t>(rect.width - 2 * m.step),
                           rect.height};
    detail::drawLabelAndValue(target, theme, middle, content, false, m.singleLine);
  }
  (void)count;
}

}  // namespace ReaderLayoutSheet
