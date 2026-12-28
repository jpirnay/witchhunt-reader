#include "KeyboardEntryActivity.h"

#include <BidiUtils.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstring>

#include "EntryFieldLine.h"
#include "KeyboardLayoutSet.h"
#include "MappedInputManager.h"
#include "PasswordMask.h"
#include "TouchUi.h"
#include "components/UITheme.h"
#include "components/themes/HeaderLayout.h"
#include "components/themes/PanelMetrics.h"
#include "components/themes/TapTargets.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {

constexpr fui::ActionId ACTION_KEY = 1;
constexpr int KEYBOARD_MIN_GAP = PanelMetrics::capped(6, 2);
constexpr int KEYBOARD_PANEL_PADDING = 4;
constexpr int BUTTON_KEY_HEIGHT = 42;
constexpr int BUTTON_KEYBOARD_HINT_GAP = 4;

int keyboardGap(const ThemeMetrics& metrics) { return std::max(metrics.keyboardKeySpacing, KEYBOARD_MIN_GAP); }

// A compact panel held sideways: field and keys share 240 px. The digit row goes, since the symbols
// layer has the digits, the keys get shorter, and the field moves up under the header.
constexpr int SHORT_PANEL_KEY_HEIGHT = 28;

int inputTop(const Rect& content, const ThemeMetrics& metrics) {
  const int bodyTop = HeaderLayout::body(content, metrics).y;
  return PanelMetrics::isShort(content.height) ? bodyTop
                                               : bodyTop + metrics.verticalSpacing * 4 + metrics.keyboardVerticalOffset;
}

int keyboardKeysHeight(const ThemeMetrics& metrics, const int rows, const bool hasTouch, const bool shortPanel) {
  const int keyHeight = shortPanel ? SHORT_PANEL_KEY_HEIGHT : hasTouch ? metrics.keyboardKeyHeight : BUTTON_KEY_HEIGHT;
  return rows * keyHeight + (rows > 1 ? (rows - 1) * keyboardGap(metrics) : 0) + KEYBOARD_PANEL_PADDING * 2;
}

// Where a line of the field starts: centred in the theme that centres it, else at the edge its text starts from -- the
// right one when the field's text runs right to left.
int lineLeft(const int fieldLeft, const int maxLineWidth, const int textWidth, const bool centered, const bool rtl) {
  if (centered) return fieldLeft + (maxLineWidth - textWidth) / 2;
  return rtl ? fieldLeft + maxLineWidth - textWidth : fieldLeft;
}

// EntryFieldLine measures a line as the field draws it.
int measureFieldText(const void* renderer, const char* utf8) {
  return static_cast<const GfxRenderer*>(renderer)->getTextAdvanceX(UI_12_FONT_ID, utf8, EpdFontFamily::REGULAR);
}

// The screen area outside the button hints. The hints move with the orientation
// (the top edge upside down, a side in landscape), so every edge below is taken
// from here rather than from the screen. The side column is kept on every board, since every board draws
// the side hints here: an X4 in landscape had them across the space bar, and in portrait under the tips
// (found by syfq91, witchling-reader ad9e1d4f2).
Rect keyboardContentRect(const GfxRenderer& renderer) { return UITheme::getContentRect(renderer, true, true); }

// ---------------------------------------------------------------------------
// URL layers. A URL layer is the English letter layer with its bottom row
// swapped for this one: URLs have no spaces, so the space slot goes to ":",
// "/", "." and the snippet-panel toggle (the old keyboard did the same with its
// "URL" key). The snippet panel is a layer of its own.
// ---------------------------------------------------------------------------

constexpr uint8_t URL_KEY_WIDTH = 2;
constexpr uint8_t URL_WIDE_CONTROL_WIDTH = 3;

#define UK(label, output, value) \
  fui::KeyboardKey { label, output, fui::KeyKind::Normal, fui::StateNormal, value, URL_KEY_WIDTH, true, nullptr }
#define UKW(label, output, value, units) \
  fui::KeyboardKey { label, output, fui::KeyKind::Normal, fui::StateNormal, value, units *URL_KEY_WIDTH, true, nullptr }
#define UKS(label, kind, value, units) \
  fui::KeyboardKey { label, nullptr, kind, fui::StateNormal, value, units *URL_KEY_WIDTH, true, nullptr }
#define UK15(label, kind, value) \
  fui::KeyboardKey { label, nullptr, kind, fui::StateNormal, value, URL_WIDE_CONTROL_WIDTH, true, nullptr }

constexpr int16_t URL_PANEL_VALUE = -3;  // mirrors KeyboardEntryActivity::URL_PANEL_KEY

const fui::KeyboardKey URL_BOTTOM[] = {UKS("?123", fui::KeyKind::Mode, fui::QWERTY_KEY_MODE, 2),
                                       UK(":", ":", ':'),
                                       UK("/", "/", '/'),
                                       UK(".", ".", '.'),
                                       UKW("URL", nullptr, URL_PANEL_VALUE, 3),
                                       UKS("OK", fui::KeyKind::Ok, fui::QWERTY_KEY_ENTER, 2)};

// Snippet keys: multi-character outputs, with stable ids above the localized-key
// range so they never collide with layout key ids.
const fui::KeyboardKey URL_SNIP_ROW1[] = {UK("https://", "https://", 2001), UK("www.", "www.", 2002),
                                          UK(".com", ".com", 2003)};
const fui::KeyboardKey URL_SNIP_ROW2[] = {UK("http://", "http://", 2004), UK("192.168.", "192.168.", 2005),
                                          UK(".org", ".org", 2006)};
const fui::KeyboardKey URL_SNIP_ROW3[] = {UK("/opds", "/opds", 2007), UK(":8080", ":8080", 2008),
                                          UK(".net", ".net", 2009)};
const fui::KeyboardKey URL_SNIP_BOTTOM[] = {UKS("abc", fui::KeyKind::Mode, fui::QWERTY_KEY_MODE, 2),
                                            UKW("URL", nullptr, URL_PANEL_VALUE, 3),
                                            UK15("Del", fui::KeyKind::Delete, fui::QWERTY_KEY_BACKSPACE),
                                            UKS("OK", fui::KeyKind::Ok, fui::QWERTY_KEY_ENTER, 2)};

#undef UK
#undef UKW
#undef UKS
#undef UK15

const fui::KeyboardRow URL_SNIP_ROWS[] = {
    {URL_SNIP_ROW1, 3, 0}, {URL_SNIP_ROW2, 3, 0}, {URL_SNIP_ROW3, 3, 0}, {URL_SNIP_BOTTOM, 4, 0}};
const fui::KeyboardLayout URL_SNIPPET_LAYOUT{URL_SNIP_ROWS, 4};

}  // namespace

void KeyboardEntryActivity::onEnter() {
  Activity::onEnter();
  cursorPos = text.length();
  typedEnd = std::string::npos;
  // URL layers are English; everything else opens on the UI language's layout.
  layoutId = inputType == InputType::Url ? fui::KeyboardLayoutId::QwertyEn : keyboard_layouts::startingLayout();
  // The key only earns its slot in the bottom row with somewhere to go.
  const uint16_t enabledLayouts = keyboard_layouts::enabled();
  showLangKey = (enabledLayouts & (enabledLayouts - 1)) != 0;
  shifted = false;
  symbols = false;
  urlPanel = false;
  inputLayerKey = UINT16_MAX;
  cursorMode = false;
  togglePos = false;
  passwordVisible = false;
  selRow = 0;
  selCol = 0;
  hintVisible = false;
  rightHeld = false;
  rightLongHandled = false;
  savedCursorPos = 0;
  rightStartCursorPos = 0;
  touchRouter.reset();
  touchRouter.holdMs = TOUCH_LONG_PRESS_MS;
  touchRouter.overrideHoldMs = TOUCH_DEL_LONG_PRESS_MS;
  interactionsReady = false;
  requestUpdate();
}

void KeyboardEntryActivity::onExit() { Activity::onExit(); }

const fui::KeyboardLayout& KeyboardEntryActivity::buildLayer(fui::KeyboardLayoutBuffer& buffer) const {
  if (symbols) return fui::buildKeyboardLayout(buffer, layoutId, shifted, true);
  const bool numberRow = !PanelMetrics::isShort(keyboardContentRect(renderer).height);
  if (inputType != InputType::Url) {
    return fui::buildKeyboardLayout(buffer, layoutId, shifted, false, numberRow, showLangKey);
  }
  if (urlPanel) return URL_SNIPPET_LAYOUT;
  // The English layer with a digit row, its bottom row swapped for the URL one.
  // The rows live in `buffer`, so the swap edits this build and nothing shared.
  const fui::KeyboardLayout& layer =
      fui::buildKeyboardLayout(buffer, fui::KeyboardLayoutId::QwertyEn, shifted, false, numberRow);
  buffer.rows[layer.rowCount - 1] = fui::KeyboardRow{URL_BOTTOM, sizeof(URL_BOTTOM) / sizeof(URL_BOTTOM[0]), 0};
  return layer;
}

const fui::KeyboardLayout& KeyboardEntryActivity::currentLayout() const {
  const auto key = static_cast<uint16_t>(static_cast<uint16_t>(layoutId) << 4 | (shifted ? 1 : 0) | (symbols ? 2 : 0) |
                                         (urlPanel ? 4 : 0));
  // The snippet panel is a static table, not a build: nothing to cache.
  if (inputType == InputType::Url && urlPanel && !symbols) return URL_SNIPPET_LAYOUT;
  if (key != inputLayerKey) {
    buildLayer(inputLayer);
    inputLayerKey = key;
  }
  return inputLayer.layout;
}

const fui::KeyboardKey* KeyboardEntryActivity::selectedKey() const {
  const fui::KeyboardLayout& layout = currentLayout();
  if (selRow < 0 || selRow >= layout.rowCount) return nullptr;
  const fui::KeyboardRow& row = layout.rows[selRow];
  if (selCol < 0 || selCol >= row.count) return nullptr;
  return &row.keys[selCol];
}

int KeyboardEntryActivity::selectedLogicalIndex() const {
  const fui::KeyboardLayout& layout = currentLayout();
  int index = 0;
  for (int r = 0; r < selRow && r < layout.rowCount; r++) {
    index += layout.rows[r].count;
  }
  return index + selCol;
}

void KeyboardEntryActivity::clampSelection() {
  const fui::KeyboardLayout& layout = currentLayout();
  if (layout.rowCount == 0) {
    selRow = 0;
    selCol = 0;
    return;
  }
  if (selRow < 0) selRow = 0;
  if (selRow >= layout.rowCount) selRow = layout.rowCount - 1;
  const int cols = layout.rows[selRow].count;
  if (selCol < 0) selCol = 0;
  if (selCol >= cols) selCol = cols > 0 ? cols - 1 : 0;
}

void KeyboardEntryActivity::moveSelectionRow(const int delta) {
  const fui::KeyboardLayout& layout = currentLayout();
  if (layout.rowCount == 0) return;
  const int oldCols = selRow < layout.rowCount ? layout.rows[selRow].count : 1;
  selRow = (selRow + delta + layout.rowCount) % layout.rowCount;
  const int newCols = layout.rows[selRow].count;
  // Proportional column mapping keeps vertical travel intuitive between rows
  // of different key counts (e.g. a 10-key letter row over a 6-key bottom row).
  if (oldCols > 0 && newCols > 0 && oldCols != newCols) {
    selCol = selCol * newCols / oldCols;
  }
  clampSelection();
}

void KeyboardEntryActivity::moveSelectionCol(const int delta) {
  const fui::KeyboardLayout& layout = currentLayout();
  if (selRow < 0 || selRow >= layout.rowCount) return;
  const int cols = layout.rows[selRow].count;
  if (cols <= 0) return;
  selCol = (selCol + delta + cols) % cols;
}

bool KeyboardEntryActivity::syncSelectionToValue(const int16_t value) {
  const fui::KeyboardLayout& layout = currentLayout();
  for (int r = 0; r < layout.rowCount; r++) {
    for (int c = 0; c < layout.rows[r].count; c++) {
      if (layout.rows[r].keys[c].value == value) {
        selRow = r;
        selCol = c;
        return true;
      }
    }
  }
  return false;
}

size_t KeyboardEntryActivity::utf8Prev(const std::string& s, const size_t pos) { return utf8PrevCharStart(s, pos); }

size_t KeyboardEntryActivity::utf8Next(const std::string& s, size_t pos) {
  if (pos >= s.length()) return s.length();
  pos++;
  while (pos < s.length() && (static_cast<uint8_t>(s[pos]) & 0xC0) == 0x80) pos++;
  return pos;
}

void KeyboardEntryActivity::insertUtf8(const char* out) {
  if (!out || !*out) return;
  const size_t n = strlen(out);
  if (maxLength != 0 && text.length() + n > maxLength) return;
  if (cursorPos > text.length()) cursorPos = text.length();
  text.insert(cursorPos, out, n);
  cursorPos += n;
  typedEnd = cursorPos;
}

bool KeyboardEntryActivity::backspaceUtf8() {
  if (text.empty() || cursorPos == 0) return false;
  const size_t prev = utf8Prev(text, cursorPos);
  text.erase(prev, cursorPos - prev);
  cursorPos = prev;
  typedEnd = std::string::npos;
  return true;
}

bool KeyboardEntryActivity::activateValue(const int16_t value, const bool longPress) {
  switch (value) {
    case fui::QWERTY_KEY_SHIFT:
      hintVisible = false;
      // Letters: case toggle. Symbols: page one or two.
      shifted = !shifted;
      clampSelection();
      return true;
    case fui::QWERTY_KEY_MODE:
      hintVisible = false;
      if (urlPanel) {
        urlPanel = false;
      } else {
        symbols = !symbols;
        shifted = false;
      }
      clampSelection();
      return true;
    case fui::QWERTY_KEY_LANG: {
      hintVisible = false;
      const fui::KeyboardLayoutId nextId = keyboard_layouts::next(layoutId);
      // The Cyrillic layers draw the key even with one layout enabled; a
      // full-screen e-ink repaint for an unchanged keyboard costs a second.
      if (nextId == layoutId) return false;
      layoutId = nextId;
      // Shift is per layer: carrying it across would strand the new layout in
      // upper case. Row widths differ between scripts (Cyrillic runs 12/11/11
      // against Latin's 10/9/9), so the selection has to be re-clamped.
      shifted = false;
      clampSelection();
      return true;
    }
    case URL_PANEL_KEY:
      hintVisible = false;
      urlPanel = !urlPanel;
      symbols = false;
      shifted = false;
      clampSelection();
      return true;
    case fui::QWERTY_KEY_ENTER:
      onComplete(text);
      return false;
    case fui::QWERTY_KEY_BACKSPACE:
      if (longPress) {
        text.clear();
        cursorPos = 0;
        typedEnd = std::string::npos;
        return true;
      }
      backspaceUtf8();
      return true;
    default: {
      hintVisible = false;
      const fui::KeyboardLayout& layer = currentLayout();
      // keyboardAltOutputFor covers explicit alternates and the letter case flip.
      const char* out = longPress ? fui::keyboardAltOutputFor(layer, value) : nullptr;
      if (!out) out = fui::keyboardOutputFor(layer, value);
      if (!out) return false;
      insertUtf8(out);
      if (shifted && !symbols) {
        shifted = false;  // shift auto-releases after one character
        clampSelection();
      }
      return true;
    }
  }
}

bool KeyboardEntryActivity::clearAllOrAltOnSelected() {
  const fui::KeyboardKey* key = selectedKey();
  if (!key) return false;
  if (key->value == fui::QWERTY_KEY_BACKSPACE) {
    text.clear();
    cursorPos = 0;
    typedEnd = std::string::npos;
    return true;
  }
  // Explicit alternates and the letter case flip, same as a touch long-press.
  const char* alt = fui::keyboardAltOutputFor(currentLayout(), key->value);
  if (alt) {
    insertUtf8(alt);
    return true;
  }
  return false;
}

bool KeyboardEntryActivity::masked() const { return inputType == InputType::Password && !passwordVisible; }

size_t KeyboardEntryActivity::revealEnd() const {
  // Only what was just typed (typedEnd): never a character of the value the field opened with. In
  // cursor mode nothing shows here; the block draws the actual char.
  return !cursorMode && cursorPos == typedEnd ? cursorPos : std::string::npos;
}

bool KeyboardEntryActivity::formsArabic(const std::string& shown) const {
  return BidiUtils::hasArabic(shown.data(), shown.size()) && renderer.formsArabicUi(UI_12_FONT_ID);
}

std::string KeyboardEntryActivity::displayTextForCurrentState() const {
  std::string shown = masked() ? maskPassword(text, revealEnd()) : text;
  // Formed in logical order before it is wrapped, measured and ordered, as drawText forms the rest of the UI's text.
  return formsArabic(shown) ? BidiUtils::arabicUiForms(shown) : shown;
}

size_t KeyboardEntryActivity::displayOffset(const size_t textPos) const {
  if (!masked()) return formsArabic(text) ? BidiUtils::arabicUiFormsOffset(text, textPos) : textPos;
  const std::string shown = maskPassword(text, revealEnd());
  const size_t pos = maskedOffset(text, revealEnd(), textPos);
  return formsArabic(shown) ? BidiUtils::arabicUiFormsOffset(shown, pos) : pos;
}

size_t KeyboardEntryActivity::textOffset(const size_t displayPos) const {
  if (!masked()) return formsArabic(text) ? BidiUtils::arabicUiFormsSource(text, displayPos) : displayPos;
  const std::string shown = maskPassword(text, revealEnd());
  const size_t pos = formsArabic(shown) ? BidiUtils::arabicUiFormsSource(shown, displayPos) : displayPos;
  return unmaskedOffset(text, revealEnd(), pos);
}

int KeyboardEntryActivity::fieldLevel(const std::string& shown) const {
  if (inputType == InputType::Password) return 0;
  return BidiUtils::detectParagraphLevel(shown.c_str(), 0);
}

bool KeyboardEntryActivity::stepCursor(const bool right) {
  const bool rtlField = BidiUtils::hasRtlClass(text.data(), text.size()) && fieldLevel(text) == 1;
  if (right != rtlField) {
    if (cursorPos >= text.length()) return false;
    cursorPos = utf8Next(text, cursorPos);
    return true;
  }
  if (cursorPos == 0) return false;
  cursorPos = utf8Prev(text, cursorPos);
  return true;
}

int KeyboardEntryActivity::measureRange(std::string& s, const int start, const int end) const {
  if (end <= start) return 0;
  // s[end] is writable even at s.length() (the terminator slot); only '\0' may
  // be written there, which is exactly what the measurement needs.
  const char saved = s[end];
  s[end] = '\0';
  const int width = renderer.getTextAdvanceX(UI_12_FONT_ID, s.c_str() + start, EpdFontFamily::REGULAR);
  s[end] = saved;
  return width;
}

int KeyboardEntryActivity::lineBreakEnd(std::string& s, const int start, const int maxWidth) const {
  const int len = static_cast<int>(s.length());
  if (measureRange(s, start, len) <= maxWidth) return len;
  int lo = start + 1;
  int hi = len - 1;
  int best = start + 1;
  while (lo <= hi) {
    const int mid = lo + (hi - lo) / 2;
    if (measureRange(s, start, mid) <= maxWidth) {
      best = mid;
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }

  // The byte-index search can stop inside a character; snap back to a boundary,
  // keeping one whole character so the wrap loop always advances.
  const int firstCharEnd = static_cast<int>(utf8Next(s, static_cast<size_t>(start)));
  while (best > start && (static_cast<uint8_t>(s[best]) & 0xC0) == 0x80) best--;
  // Widths measured mid-character are unreliable, so the search can overshoot.
  while (best > firstCharEnd && measureRange(s, start, best) > maxWidth) {
    best = static_cast<int>(utf8Prev(s, static_cast<size_t>(best)));
  }
  return best < firstCharEnd ? firstCharEnd : best;
}

bool KeyboardEntryActivity::cursorPositionFromPoint(const int x, const int y, size_t& position) const {
  // Key taps are the overwhelmingly common case; they land on the keyboard,
  // never the text field, so skip the wrap/measure work entirely.
  if (y >= keyboardRect(currentLayout().rowCount).y) return false;

  const Rect content = keyboardContentRect(renderer);
  const auto& metrics = UITheme::getInstance().getMetrics();

  const int lineHeight = renderer.getLineHeight(UI_12_FONT_ID);
  const int inputStartY = inputTop(content, metrics);

  const int effectiveMargin = (content.width - content.width * metrics.keyboardTextFieldWidthPercent / 100) / 2;
  const int toggleGap = inputType == InputType::Password ? 4 : 0;
  const int toggleReserve = inputType == InputType::Password ? std::max(renderer.getTextWidth(UI_12_FONT_ID, "[abc]"),
                                                                        renderer.getTextWidth(UI_12_FONT_ID, "[***]")) +
                                                                   toggleGap
                                                             : 0;
  const int maxLineWidth = content.width - 2 * effectiveMargin - toggleReserve;
  const bool centerText = metrics.keyboardCenteredText;
  std::string displayText = displayTextForCurrentState();
  // Laid out as render() lays it out. Positions on it are the displayed text's; the caller gets the text's.
  const auto found = [&](const size_t displayPos) {
    position = textOffset(displayPos);
    return true;
  };
  const bool bidi = BidiUtils::hasRtlClass(displayText.data(), displayText.size());
  const int level = bidi ? fieldLevel(displayText) : 0;

  int lineStartIdx = 0;
  int lineY = inputStartY;
  int lastLineStartIdx = 0;
  int lastLineEndIdx = static_cast<int>(displayText.length());
  int lastLineStartX = content.x + effectiveMargin;
  int lastLineWidth = 0;

  while (true) {
    const int lineEndIdx = lineBreakEnd(displayText, lineStartIdx, maxLineWidth);
    const std::string lineText = bidi ? displayText.substr(lineStartIdx, lineEndIdx - lineStartIdx) : std::string();
    const int textWidth =
        bidi ? renderer.getTextAdvanceX(UI_12_FONT_ID, BidiUtils::visualUiLine(lineText, level).c_str(),
                                        EpdFontFamily::REGULAR)
             : measureRange(displayText, lineStartIdx, lineEndIdx);
    const int lineStartX = lineLeft(content.x + effectiveMargin, maxLineWidth, textWidth, centerText, level == 1);
    lastLineStartIdx = lineStartIdx;
    lastLineEndIdx = lineEndIdx;
    lastLineStartX = lineStartX;
    lastLineWidth = textWidth;

    if (y >= lineY - metrics.verticalSpacing && y < lineY + lineHeight + metrics.verticalSpacing) {
      if (bidi) {
        // A tap lands before or after the character drawn under it, whichever half it hit.
        const auto line = makeUniqueNoThrow<EntryFieldLine>();
        if (line && line->build(lineText.data(), lineText.size(), level, measureFieldText, &renderer)) {
          return found(static_cast<size_t>(lineStartIdx) + line->positionAt(x - lineStartX));
        }
      }
      if (x <= lineStartX) {
        return found(static_cast<size_t>(lineStartIdx));
      }
      if (x >= lineStartX + textWidth) {
        return found(static_cast<size_t>(lineEndIdx));
      }

      int previousWidth = 0;
      for (int i = lineStartIdx; i < lineEndIdx;) {
        const int next = static_cast<int>(utf8Next(displayText, static_cast<size_t>(i)));
        const int nextWidth = measureRange(displayText, lineStartIdx, next);
        const int midpoint = lineStartX + previousWidth + (nextWidth - previousWidth) / 2;
        if (x < midpoint) {
          return found(static_cast<size_t>(i));
        }
        previousWidth = nextWidth;
        i = next;
      }
      return found(static_cast<size_t>(lineEndIdx));
    }

    if (lineEndIdx == static_cast<int>(displayText.length())) {
      break;
    }

    lineY += lineHeight;
    lineStartIdx = lineEndIdx;
  }

  const int underlineBottom = lineY + lineHeight + metrics.verticalSpacing + 8;
  const int fieldLeft = content.x + effectiveMargin;
  if (y >= inputStartY - metrics.verticalSpacing && y < underlineBottom && x >= fieldLeft &&
      x < fieldLeft + maxLineWidth + toggleReserve) {
    // Short of where the last line ends, its start; past it, the end of the text. A right-to-left line ends on its
    // left.
    const bool beforeEnd = level == 1 ? x > lastLineStartX : x < lastLineStartX + lastLineWidth;
    return found(static_cast<size_t>(beforeEnd ? lastLineStartIdx : lastLineEndIdx));
  }

  return false;
}

fui::Rect KeyboardEntryActivity::keyboardRect(const int rows) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = keyboardContentRect(renderer);
  const bool hasTouch = mappedInput.hasTouch();
  const int height = keyboardKeysHeight(metrics, rows, hasTouch, PanelMetrics::isShort(content.height));
  const int hintGap = hasTouch ? metrics.verticalSpacing - metrics.keyboardVerticalOffset : BUTTON_KEYBOARD_HINT_GAP;
  const int bottom = content.y + content.height;
  const int y = bottom - height - hintGap;
  return fui::Rect{static_cast<int16_t>(content.x), static_cast<int16_t>(y), static_cast<int16_t>(content.width),
                   static_cast<int16_t>(hasTouch ? bottom - y : height)};
}

void KeyboardEntryActivity::loop() {
  int tx = 0;
  int ty = 0;

#if CP_TOUCH_UI
  // The label beside a password shows or hides it. Asked before the field, which takes a tap beside its text as one
  // for the cursor.
  if (mappedInput.wasScreenTapped(tx, ty) && TapTargets::screenActions().hitTest(tx, ty) == PASSWORD_TOGGLE_TARGET) {
    {
      RenderLock lock(*this);
      passwordVisible = !passwordVisible;
    }
    touchRouter.reset();
    requestUpdate();
    return;
  }
#endif

  size_t touchedCursorPos = 0;
  if (mappedInput.wasScreenTapped(tx, ty) && cursorPositionFromPoint(tx, ty, touchedCursorPos)) {
    cursorPos = std::min(touchedCursorPos, text.length());
    // Never inside a multi-byte character, whatever the field mapped the tap to.
    while (cursorPos > 0 && cursorPos < text.length() && (static_cast<uint8_t>(text[cursorPos]) & 0xC0) == 0x80) {
      cursorPos--;
    }
    cursorMode = false;
    togglePos = false;
    hintVisible = false;
    touchRouter.reset();
    requestUpdate();
    return;
  }

  if (!cursorMode && interactionsReady) {
    const bool pressedDown = mappedInput.wasScreenTouchDown(tx, ty);
    int tapX = 0;
    int tapY = 0;
    const bool tapped = mappedInput.wasScreenTapped(tapX, tapY);
    int hx = 0;
    int hy = 0;
    const bool inContact = mappedInput.isScreenTouchHeld(hx, hy);

    const fui::TouchHoldRouter::Result result =
        touchRouter.update(interactions, pressedDown, static_cast<int16_t>(tx), static_cast<int16_t>(ty), tapped,
                           static_cast<int16_t>(tapX), static_cast<int16_t>(tapY), inContact, millis());
    if (result.event) {
      syncSelectionToValue(result.event.value);
      if (activateValue(result.event.value, result.event.longPress)) {
        requestUpdate();
      }
      return;
    }
    if (result.activeChanged) {
      requestUpdate();
    }
    if (pressedDown || tapped) {
      return;
    }
  }

  using Direction = MappedInputManager::Direction;

  if (!cursorMode && mappedInput.wasLogicalPressed(Direction::Up)) {
    upHeld = true;
    upLongHandled = false;
  }

  if (upHeld && !upLongHandled && mappedInput.isLogicalPressed(Direction::Up) &&
      mappedInput.getHeldTime() > LONG_PRESS_MS) {
    cursorMode = true;
    upLongHandled = true;
    hintVisible = true;
    requestUpdate();
  }

  if (mappedInput.wasLogicalReleased(Direction::Up)) {
    if (upHeld && !upLongHandled && !cursorMode) {
      moveSelectionRow(-1);
      requestUpdate();
    }
    upHeld = false;
    upLongHandled = false;
  }

  if (mappedInput.wasLogicalPressed(Direction::Down)) {
    downHeld = true;
    if (cursorMode) {
      togglePos = false;
      passwordVisible = false;
      cursorMode = false;
      hintVisible = false;
      downLongHandled = true;
      requestUpdate();
    } else {
      downLongHandled = false;
    }
  }

  if (mappedInput.wasLogicalReleased(Direction::Down)) {
    if (downHeld && !downLongHandled && !cursorMode) {
      moveSelectionRow(1);
      requestUpdate();
    }
    downHeld = false;
    downLongHandled = false;
  }

  buttonNavigator.onPressAndContinuous({MappedInputManager::buttonFor(Direction::Left)}, [this] {
    if (cursorMode) return;
    moveSelectionCol(-1);
    requestUpdate();
  });

  if (mappedInput.wasLogicalReleased(Direction::Left)) {
    if (cursorMode) {
      if (togglePos) {
        cursorPos = savedCursorPos;
        togglePos = false;
        requestUpdate();
      } else if (stepCursor(false)) {
        requestUpdate();
      }
    }
  }

  if (mappedInput.wasLogicalPressed(Direction::Right)) {
    if (cursorMode && inputType == InputType::Password && !togglePos) {
      rightHeld = true;
      rightLongHandled = false;
      rightStartCursorPos = cursorPos;
    }
  }

  buttonNavigator.onPressAndContinuous({MappedInputManager::buttonFor(Direction::Right)}, [this] {
    if (cursorMode) return;
    moveSelectionCol(1);
    requestUpdate();
  });

  if (rightHeld && !rightLongHandled && mappedInput.isLogicalPressed(Direction::Right) &&
      mappedInput.getHeldTime() > LONG_PRESS_MS) {
    if (cursorMode && inputType == InputType::Password && !togglePos) {
      savedCursorPos = rightStartCursorPos;
      togglePos = true;
      rightLongHandled = true;
      requestUpdate();
    }
  }

  if (mappedInput.wasLogicalReleased(Direction::Right)) {
    if (cursorMode && inputType == InputType::Password) {
      rightHeld = false;
      rightLongHandled = false;
    }
    if (cursorMode && !togglePos && stepCursor(true)) {
      requestUpdate();
    }
    if (cursorMode) return;
    rightHeld = false;
    rightLongHandled = false;
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    confirmHeld = true;
    confirmLongHandled = false;
  }

  const fui::KeyboardKey* selKey = selectedKey();
  const bool selectedDel = selKey && selKey->value == fui::QWERTY_KEY_BACKSPACE;

  // Neither hold in cursor mode, as the short press below: a key is still selected there, but the keys steer the
  // cursor.
  if (confirmHeld && !confirmLongHandled && !cursorMode && mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      mappedInput.getHeldTime() > DEL_LONG_PRESS_MS && selectedDel) {
    clearAllOrAltOnSelected();
    confirmLongHandled = true;
    requestUpdate();
  }

  if (confirmHeld && !confirmLongHandled && !cursorMode && mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      mappedInput.getHeldTime() > LONG_PRESS_MS) {
    if (!selectedDel && clearAllOrAltOnSelected()) {
      requestUpdate();
      confirmLongHandled = true;
    }
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (confirmHeld && !confirmLongHandled && !cursorMode) {
      if (selKey && activateValue(selKey->value, false)) {
        requestUpdate();
      }
    } else if (confirmHeld && !confirmLongHandled && cursorMode && inputType == InputType::Password && togglePos) {
      passwordVisible = !passwordVisible;
      requestUpdate();
    }
    confirmHeld = false;
    confirmLongHandled = false;
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    onCancel();
  }
}

void KeyboardEntryActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const Rect content = keyboardContentRect(renderer);
  const auto& metrics = UITheme::getInstance().getMetrics();

  // In the content area, like the field under it: opened over the reader (search, renaming a starred
  // page), the keyboard is in the book's orientation, where the hint strip can hold the logical top.
  GUI.drawHeader(renderer, HeaderLayout::header(content, metrics), title.c_str());

  const int lineHeight = renderer.getLineHeight(UI_12_FONT_ID);
  const int inputStartY = inputTop(content, metrics);
  int inputHeight = 0;

  std::string displayText = displayTextForCurrentState();

  const bool isPassword = (inputType == InputType::Password);
  const int effectiveMargin = (content.width - content.width * metrics.keyboardTextFieldWidthPercent / 100) / 2;
  const int toggleGap = isPassword ? 4 : 0;
  const int toggleReserve = isPassword ? std::max(renderer.getTextWidth(UI_12_FONT_ID, "[abc]"),
                                                  renderer.getTextWidth(UI_12_FONT_ID, "[***]")) +
                                             toggleGap
                                       : 0;
  const int maxLineWidth = content.width - 2 * effectiveMargin - toggleReserve;
  const bool centerText = metrics.keyboardCenteredText;

  // The cursor spans a whole code point: a lone byte of it renders as a replacement glyph.
  // displayText is the text as shown: a password's stars, a star per character, and Arabic in its
  // presentation forms where the font has them. displayCursor and displayCharBytes are the cursor
  // and the character under it there.
  const size_t cursorCharBytes = (cursorPos < text.length()) ? utf8Next(text, cursorPos) - cursorPos : 0;
  const size_t displayCursor = displayOffset(cursorPos);
  const size_t displayCharBytes = cursorCharBytes > 0 ? displayOffset(cursorPos + cursorCharBytes) - displayCursor : 0;
  char cursorChar[8] = {};         // the character under the cursor
  char displayCursorChar[8] = {};  // the same character in displayText: a star, an Arabic form
  if (cursorCharBytes > 0) {
    memcpy(cursorChar, text.data() + cursorPos, std::min(cursorCharBytes, sizeof(cursorChar) - 1));
    memcpy(displayCursorChar, displayText.data() + displayCursor,
           std::min(displayCharBytes, sizeof(displayCursorChar) - 1));
  }

  // The block shows the character itself: in its form, or in the clear for a password. An Alef a
  // Lam-Alef took is drawn in the ligature before it and has none of its own.
  const char* blockChar = masked() ? cursorChar : displayCursorChar;
  const bool blockHasChar = masked() ? cursorCharBytes > 0 : displayCharBytes > 0;
  int cursorCharWidth = 6;
  if (blockHasChar) {
    int w = renderer.getTextWidth(UI_12_FONT_ID, blockChar);
    if (w > cursorCharWidth) cursorCharWidth = w;
  }

  // Text with a right-to-left character in it is kept in the order it was typed and drawn in visual order, each line at
  // the field's direction; the cursor is placed through its line's order (EntryFieldLine). Other text is laid out left
  // to right, as it always was.
  const bool bidi = BidiUtils::hasRtlClass(displayText.data(), displayText.size());
  const int level = bidi ? fieldLevel(displayText) : 0;
  // The cursor's line, ordered: about 2.8 KB while this render runs, and only for such text.
  std::unique_ptr<EntryFieldLine> cursorLine;

  int lineStartIdx = 0;
  int textWidth = 0;
  int cursorPixelX = content.x + effectiveMargin;
  int cursorLineY = inputStartY;
  bool cursorDrawn = false;

  while (true) {
    const int lineEndIdx = lineBreakEnd(displayText, lineStartIdx, maxLineWidth);
    const std::string lineText = displayText.substr(lineStartIdx, lineEndIdx - lineStartIdx);
    const std::string drawnLine = bidi ? BidiUtils::visualUiLine(lineText, level) : std::string();
    textWidth = renderer.getTextAdvanceX(UI_12_FONT_ID, (bidi ? drawnLine : lineText).c_str(), EpdFontFamily::REGULAR);
    const int lineStartX = lineLeft(content.x + effectiveMargin, maxLineWidth, textWidth, centerText, level == 1);
    const bool isLastLine = (lineEndIdx == static_cast<int>(displayText.length()));
    bool isCursorLine = false;
    if (!cursorDrawn && displayCursor >= static_cast<size_t>(lineStartIdx) &&
        (isLastLine ? displayCursor <= static_cast<size_t>(lineEndIdx)
                    : displayCursor < static_cast<size_t>(lineEndIdx))) {
      cursorLineY = inputStartY + inputHeight;
      cursorDrawn = true;
      isCursorLine = true;
      if (bidi) {
        cursorLine = makeUniqueNoThrow<EntryFieldLine>();
        if (!cursorLine) LOG_ERR("KBD", "No memory to order the cursor's line");
      }
    }
    if (isCursorLine && cursorLine &&
        cursorLine->build(lineText.data(), lineText.size(), level, measureFieldText, &renderer)) {
      // The caret goes with the character before it; the block covers the one after it, wherever that is drawn.
      const size_t pos = displayCursor - lineStartIdx;
      bool caretRtl = false;
      const int caretX = lineStartX + cursorLine->caretX(pos, &caretRtl);
      if (!cursorMode) {
        cursorPixelX = caretX;
      } else if (displayCharBytes > 0) {
        int charX = 0;
        int charAdvance = 0;
        cursorLine->charSpan(pos, charX, charAdvance);
        cursorPixelX = lineStartX + charX;
      } else {
        cursorPixelX = caretRtl ? caretX - cursorCharWidth : caretX;
      }
    } else if (isCursorLine) {
      std::string beforeCursor;
      if (isPassword && !passwordVisible && cursorMode) {
        beforeCursor = std::string(displayCursor - lineStartIdx, '*');
      } else {
        beforeCursor = displayText.substr(lineStartIdx, displayCursor - lineStartIdx);
      }
      const int beforeWidth = renderer.getTextAdvanceX(UI_12_FONT_ID, beforeCursor.c_str(), EpdFontFamily::REGULAR);
      int kernOffset = 0;
      if (displayCharBytes > 0) {
        const std::string beforeAndCursor = beforeCursor + displayCursorChar;
        const int throughCursorWidth =
            renderer.getTextAdvanceX(UI_12_FONT_ID, beforeAndCursor.c_str(), EpdFontFamily::REGULAR);
        const int charAdvance = renderer.getTextAdvanceX(UI_12_FONT_ID, displayCursorChar, EpdFontFamily::REGULAR);
        kernOffset = throughCursorWidth - beforeWidth - charAdvance;
      }
      cursorPixelX = lineStartX + beforeWidth + kernOffset;
    }

    if (isCursorLine && cursorMode && isPassword && !passwordVisible && !togglePos) {
      // Draw text in 3 parts to avoid block cursor overflowing onto next char.
      // displayText uses '*' for all chars; actual char may be wider than '*'.
      // Part 1: chars before cursor position
      const std::string part1 = displayText.substr(lineStartIdx, displayCursor - lineStartIdx);
      renderer.drawText(UI_12_FONT_ID, lineStartX, inputStartY + inputHeight, part1.c_str());
      // Part 2: skip cursor slot (block + actual char drawn later)
      // Part 3: chars after cursor position (skip char under cursor), starting at cursorPixelX + cursorCharWidth
      const int afterStart = static_cast<int>(displayCursor + displayCharBytes);
      const int afterEnd = lineEndIdx;
      if (afterStart < afterEnd) {
        const std::string part3 = displayText.substr(afterStart, afterEnd - afterStart);
        renderer.drawText(UI_12_FONT_ID, cursorPixelX + cursorCharWidth, inputStartY + inputHeight, part3.c_str());
      }
    } else if (bidi) {
      // Through the UI text path's own ordering, at the field's direction rather than the line's.
      renderer.drawFormedText(UI_12_FONT_ID, lineStartX, inputStartY + inputHeight, drawnLine.c_str());
    } else {
      renderer.drawText(UI_12_FONT_ID, lineStartX, inputStartY + inputHeight, lineText.c_str());
    }
    if (isLastLine) {
      break;
    }

    inputHeight += lineHeight;
    lineStartIdx = lineEndIdx;
  }
  cursorLine.reset();

  const int fieldWidth = (inputHeight > 0) ? maxLineWidth : textWidth;
  GUI.drawTextField(renderer, Rect{content.x, inputStartY, content.width, inputHeight}, fieldWidth, cursorMode,
                    effectiveMargin, content.width - 2 * effectiveMargin);

  if (cursorMode && !togglePos && displayCursor <= displayText.length()) {
    static constexpr int blockPadding = 1;
    renderer.fillRect(cursorPixelX - blockPadding, cursorLineY, cursorCharWidth + blockPadding * 2, lineHeight, true);
    if (blockHasChar) {
      renderer.drawText(UI_12_FONT_ID, cursorPixelX, cursorLineY, blockChar, false);
    }
  } else if (displayCursor <= displayText.length()) {
    static constexpr int serifW = 3;
    const int cX = cursorPixelX;
    const int cY = cursorLineY;
    const int cBottom = cursorLineY + lineHeight - 1;
    renderer.fillRect(cX, cY, 2, lineHeight, true);
    renderer.drawLine(cX - serifW, cY, cX - 1, cY, 2, true);
    renderer.drawLine(cX + 1, cY, cX + serifW, cY, 2, true);
    renderer.drawLine(cX - serifW, cBottom, cX - 1, cBottom, 2, true);
    renderer.drawLine(cX + 1, cBottom, cX + serifW, cBottom, 2, true);
  }

  if (isPassword) {
    const char* toggleLabel = passwordVisible ? "[***]" : "[abc]";
    const int toggleWidth = renderer.getTextWidth(UI_12_FONT_ID, toggleLabel);
    const int toggleX = content.x + content.width - effectiveMargin - toggleWidth;
    const int toggleY = inputStartY + inputHeight;
    const bool toggleSelected = cursorMode && togglePos;

    if (toggleSelected) {
      renderer.fillRect(toggleX - 2, toggleY, toggleWidth + 5, lineHeight + 3, true);
      renderer.drawText(UI_12_FONT_ID, toggleX, toggleY, toggleLabel, false);
    } else {
      renderer.drawText(UI_12_FONT_ID, toggleX, toggleY, toggleLabel, true);
    }
  }

  const fui::KeyboardLayout& layout = buildLayer(renderLayer);
  const bool hasTouch = mappedInput.hasTouch();
  const fui::Rect kbRect = keyboardRect(layout.rowCount);
  const int keysHeight = keyboardKeysHeight(metrics, layout.rowCount, hasTouch, PanelMetrics::isShort(content.height));
  const fui::Rect keysRect{kbRect.x, static_cast<int16_t>(kbRect.y + (kbRect.height - keysHeight) / 2), kbRect.width,
                           static_cast<int16_t>(keysHeight)};

  if (isPassword) {
    // One line of text is a small target: it reaches a spacing above and below, short of the keys, and out to the
    // content's edge.
    const int targetX = content.x + content.width - effectiveMargin - toggleReserve;
    const int targetY = inputStartY + inputHeight - metrics.verticalSpacing;
    const int targetBottom = std::min(targetY + lineHeight + metrics.verticalSpacing * 2, static_cast<int>(kbRect.y));
    TapTargets::Recorder::Builder targets;
    targets.add(targetX, targetY, content.x + content.width - targetX, targetBottom - targetY, PASSWORD_TOGGLE_TARGET);
    TapTargets::screenActions().record(targets);
  }

  const int tipsLh = renderer.getLineHeight(SMALL_FONT_ID);
  const int underlineBottom = inputStartY + inputHeight + lineHeight + metrics.verticalSpacing + 4;

  // What the cursor can do where it is, right under the field: in the text, or on a password's toggle. The tips start
  // below the longer of the two whether or not it is drawn, so they stay in place when the cursor moves there or the
  // field is empty.
  int cursorHintRows = 0;
  if (cursorMode) {
    const BodyText::Style hintStyle{.fontId = SMALL_FONT_ID};
    const int room = (kbRect.y - underlineBottom) / (isPassword ? 2 : 1);
    const auto fitHint = [&](const char* hint) { return GUI.fitBodyText(renderer, content, hint, room, hintStyle); };
    BodyText::Fitted inText[2] = {fitHint(tr(STR_KB_HINT_MOVE_CURSOR)), {}};
    BodyText::Fitted onToggle[2];
    if (isPassword) {
      inText[1] = fitHint(passwordVisible ? tr(STR_KB_HINT_HIDE_PASSWORD) : tr(STR_KB_HINT_SHOW_PASSWORD));
      onToggle[0] =
          fitHint(passwordVisible ? tr(STR_KB_HINT_TOGGLE_HIDE_PASSWORD) : tr(STR_KB_HINT_TOGGLE_SHOW_PASSWORD));
      onToggle[1] = fitHint(tr(STR_KB_HINT_RETURN_CURSOR));
    }
    cursorHintRows = static_cast<int>(
        std::max(inText[0].lines.size() + inText[1].lines.size(), onToggle[0].lines.size() + onToggle[1].lines.size()));
    if (hintVisible && !text.empty()) {
      const BodyText::Fitted(&shown)[2] = isPassword && togglePos ? onToggle : inText;
      const int below = GUI.drawFittedText(renderer, content, underlineBottom, shown[0], hintStyle);
      GUI.drawFittedText(renderer, content, below, shown[1], hintStyle);
    }
  }

  // Ported from crosspoint-reader PR #3863 ("fix: stable tip positions in keyboard activity",
  // Uri Tauber / @Uri-Tauber). Theirs: the fixed row counts, the cursor-hint reservation, the
  // fit check and "Hold UP to edit entry" as a standing tip. Different here: the double-DEL
  // trigger that used to flash that tip for 4 s is gone too, with its timed repaint, which
  // upstream keeps although the repaint no longer changes anything on screen.
  //
  // Every row a mode can show counts, drawn or not: the Clear Text row is
  // blank while the field is empty, and counting it only once there was text
  // re-centred the whole block, visibly, on the first keystroke and again
  // whenever the field emptied.
  struct Tip {
    const char* text;
    bool drawn;
  };
  Tip tips[5];
  int tipCount = 0;
  const auto addTip = [&](const char* tip, const bool drawn = true) { tips[tipCount++] = {tip, drawn}; };
  addTip(tr(STR_KB_TIPS));
  if (cursorMode) {
    addTip(tr(STR_KB_HINT_RETURN_KEYBOARD));
  } else {
    addTip(tr(STR_KB_HINT_EDIT_ENTRY));
    if (urlPanel) {
      addTip(tr(STR_KB_HINT_EXIT_URL_MODE));
    } else if (!symbols) {
      if (inputType == InputType::Url) {
        addTip(tr(STR_KB_HINT_SECONDARY_CHAR));
        addTip(tr(STR_KB_HINT_URL_SNIPPETS));
      } else {
        addTip(shifted ? tr(STR_KB_HINT_LOWER_SECONDARY) : tr(STR_KB_HINT_UPPER_SECONDARY));
      }
    }
    addTip(tr(STR_KB_HINT_CLEAR_TEXT), !text.empty());
  }
  // A tip wraps to the content's width and centres in it, clear of the side hints: a long one (the German
  // secondary-character tip) ran under them in portrait.
  std::vector<std::string> tipLines[5];
  int tipRows = 0;
  for (int i = 0; i < tipCount; ++i) {
    tipLines[i] = renderer.wrappedText(SMALL_FONT_ID, tips[i].text, content.width, 2);
    tipRows += static_cast<int>(tipLines[i].size());
  }
  const int tipsHeight = tipRows * tipsLh;
  const int tipsTop = underlineBottom + cursorHintRows * tipsLh;

  // Without the room (landscape, where the keys start just under the field,
  // or a long wrapped entry) the block would be drawn over the field and the
  // keys; leave it out instead.
  if (kbRect.y - tipsTop >= tipsHeight) {
    int y = tipsTop + (kbRect.y - tipsTop - tipsHeight) / 2;
    for (int i = 0; i < tipCount; ++i) {
      for (const std::string& line : tipLines[i]) {
        if (tips[i].drawn) {
          const int lineWidth = renderer.getTextWidth(SMALL_FONT_ID, line.c_str());
          renderer.drawText(SMALL_FONT_ID, content.x + (content.width - lineWidth) / 2, y, line.c_str(), true);
        }
        y += tipsLh;
      }
    }
  }

  // The FreeInkUI keyboard draws the keys and registers their hit rects into
  // `interactions`; loop() routes touch against that table through
  // TouchHoldRouter, which reads the published generation. beginPublishCycle()
  // makes this render build into the OTHER generation, so loop() never sees a
  // half-rebuilt table whenever it runs relative to this.
  interactions.beginPublishCycle();
  fui::GfxRendererTarget target(renderer);
  target.setFont(fui::GfxRendererTarget::FONT_SMALL, SMALL_FONT_ID);
  // Ten keys share a compact panel's 240 px: at the usual size a wide letter does not fit its key
  // and the widget shows an ellipsis in its place.
  target.setFont(fui::GfxRendererTarget::FONT_BODY, PanelMetrics::COMPACT ? UI_10_FONT_ID : UI_12_FONT_ID);
  const fui::DeviceContext device = target.deviceContext();
  const fui::InputSnapshot noInput{};
  fui::Frame<56> frame(target, device, noInput, interactions);

  fui::KeyboardProps props;
  props.layout = &layout;
  props.keyAction = ACTION_KEY;  // one action id; loop() dispatches on the key value
  props.okLabel = tr(STR_OK_BUTTON);
  // Match the label to the layer the mode key leads back from: the symbols
  // layer and the URL snippet panel both lead back to "abc".
  props.modeLabel =
      (symbols || (inputType == InputType::Url && urlPanel)) ? tr(STR_KEY_MODE_ABC) : tr(STR_KEY_MODE_SYMBOLS);
  props.inputMask = static_cast<uint16_t>(fui::InputTouch | fui::InputLongPress);
  props.selectedIndex = (cursorMode || hasTouch) ? -1 : static_cast<int16_t>(selectedLogicalIndex());
  props.labelText.font = fui::GfxRendererTarget::FONT_BODY;
  props.altText.font = fui::GfxRendererTarget::FONT_SMALL;
  props.gap = props.rowGap = static_cast<int16_t>(keyboardGap(metrics));
  if (PanelMetrics::COMPACT) {
    // Every default here is sized for keys twice this wide. The digit offset alone left a digit 5 px.
    props.keyPadding = fui::Insets{2, 1, 2, 1};
    props.digitLabelOffsetX = -2;
    props.altHintRightPadding = 2;
    props.altLabelGap = 0;
    props.controlText.font = fui::GfxRendererTarget::FONT_SMALL;
  }
  if (urlPanel) props.uniformKeyWidth = false;  // shortcut rows stretch independently
  if (!hasTouch) props.background = fui::Paint::none();
  frame.target().fill(kbRect, props.background);
  props.bottomHitOverflow = static_cast<int16_t>(std::max(0, kbRect.bottom() - keysRect.bottom()));
  fui::keyboard(frame, keysRect, props);
  interactions.publish();
  interactionsReady = true;

  const auto hints = mappedInput.mapHints(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT), ">", "<");
  GUI.drawButtonHints(renderer, hints.front.btn1, hints.front.btn2, hints.front.btn3, hints.front.btn4);
  GUI.drawSideButtonHints(renderer, hints.side.up, hints.side.down);

  renderer.displayBuffer();
}

void KeyboardEntryActivity::onComplete(std::string text) {
  setResult(KeyboardResult{std::move(text)});
  finish();
}

void KeyboardEntryActivity::onCancel() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}
