#pragma once

#include <Epub/LineSpacing.h>
#include <Epub/TextSpacing.h>

#include <cstdint>
#include <optional>

#include "CrossPointSettings.h"
#include "ReaderFontSizes.h"
#include "ReaderLayoutSheet.h"
#include "ReaderLayoutValues.h"
#include "ReadingProfileChoice.h"

// What a press on one of the Layout sheet's controls (ReaderLayout::Control, ReaderLayoutSheet.h) does to the values
// behind it (ReaderLayoutValues).
namespace ReaderLayout {

// Text darkness from lightest to darkest. The stored numbers are not in that order: Light came last
// (CrossPointSettings::TEXT_DARKNESS).
constexpr uint8_t kDarknessOrder[] = {CrossPointSettings::DARKNESS_LIGHT, CrossPointSettings::DARKNESS_NORMAL,
                                      CrossPointSettings::DARKNESS_DARK, CrossPointSettings::DARKNESS_EXTRA_DARK,
                                      CrossPointSettings::DARKNESS_MAXIMUM};
constexpr uint8_t kDarknessSteps = sizeof(kDarknessOrder);
static_assert(kDarknessSteps == CrossPointSettings::TEXT_DARKNESS_COUNT, "every darkness has its place in the order");

inline uint8_t darknessRank(const uint8_t darkness) {
  for (uint8_t i = 0; i < kDarknessSteps; ++i) {
    if (kDarknessOrder[i] == darkness) return i;
  }
  return 2;  // DARKNESS_DARK, the default, for a value no setting holds
}

// Changes `values` for one press on `control`: `delta` -1 or +1 on a stepper (stopping at either end), ignored on the
// others. `sizes` are the sizes the book's font offers (sdFontSystem.sizeListFor), which the size steps through as the
// reader's own size keys do; they also say whether it has weights. True when anything changed.
inline bool press(ReaderLayoutValues& values, const Control control, const int delta, const ReaderSizeList& sizes) {
  const ReaderLayoutValues before = values;
  switch (control) {
    case Control::Size:
      values.fontSize = sizes.step(sizes.snap(values.fontSize), delta);
      break;
    case Control::Line: {
      constexpr int kLast = static_cast<int>(LineSpacingStep::FromBook);
      const int next = static_cast<int>(values.lineSpacing) + delta;
      if (next >= 0 && next <= kLast) values.lineSpacing = static_cast<uint8_t>(next);
      break;
    }
    case Control::Margin: {
      const int next = static_cast<int>(values.marginHorizontal) + delta * CrossPointSettings::SCREEN_MARGIN_STEP;
      if (next >= CrossPointSettings::SCREEN_MARGIN_MIN && next <= CrossPointSettings::SCREEN_MARGIN_MAX) {
        values.marginHorizontal = static_cast<uint8_t>(next);
      }
      break;
    }
    case Control::Darkness: {
      const int next = static_cast<int>(darknessRank(values.textDarkness)) + delta;
      if (next >= 0 && next < kDarknessSteps) values.textDarkness = kDarknessOrder[next];
      break;
    }
    case Control::Weight: {
      if (!sizes.outlines) break;  // the cell says so in the value's place
      const int next = static_cast<int>(values.fontWeight) + delta;
      if (next >= 0 && next < CrossPointSettings::FONT_WEIGHT_COUNT) values.fontWeight = static_cast<uint8_t>(next);
      break;
    }
    case Control::Word: {
      const int next = static_cast<int>(values.wordSpacing) + delta;
      if (next >= 0 && next < kWordSpacingSteps) values.wordSpacing = static_cast<uint8_t>(next);
      break;
    }
    case Control::Letter: {
      const int next = static_cast<int>(values.letterSpacing) + delta;
      if (next >= 0 && next < kLetterSpacingSteps) values.letterSpacing = static_cast<uint8_t>(next);
      break;
    }
    case Control::Paragraph:
      values.extraParagraphSpacing = !values.extraParagraphSpacing;
      break;
    case Control::Align:
      values.paragraphAlignment =
          static_cast<uint8_t>((values.paragraphAlignment + 1) % CrossPointSettings::PARAGRAPH_ALIGNMENT_COUNT);
      break;
    case Control::Hyphenation:
      values.hyphenation = !values.hyphenation;
      break;
    case Control::BookStyle:
      values.embeddedStyle = !values.embeddedStyle;
      break;
    case Control::Count:
      break;
  }
  return !(values == before);
}

// The Layout sheet: the change on show, and where its font stands. The reader applies live() after a press, once the
// bars showing it are painted, and says so with applied(); when the bars close with owedAtClose(), `change` itself.
struct TabState {
  // As the tab shows it. Its `fontHeld` is live()'s to say.
  ReaderLayoutChange change;

  // `own`: the book's own values.
  void open(const LayoutScope scope, const ReaderLayoutValues& values, const uint16_t bookFont, const bool fontWaits,
            const BookReaderOverrides& own) {
    *this = {};
    change.scope = scope;
    change.values = values;
    bookFont_ = bookFont;
    fontWaits_ = fontWaits;
    scopeFont_ = entryFont_ = values.font;
    // Here and not at the first change, which makes every value on show the book's, its font among them.
    if (scope == LayoutScope::ThisBook && !fontWaits) fontAtEntry_ = ScopeFont::of(own);
  }

  // The scope's font settings as they were when it was entered, as a font that goes in at once replaces them at each
  // press. storesFor() fills them in with the scope's first change. Null where a font waits: only the one on show at
  // the close is stored there. Loop task.
  std::optional<ScopeFont>* fontAtEntry() { return fontWaits_ ? nullptr : &fontAtEntry_; }

  // True when anything changed.
  bool press(const Control control, const int delta, const ReaderSizeList& sizes) {
    if (!ReaderLayout::press(change.values, control, delta, sizes)) return false;
    change.pressed |= ReaderLayoutChange::bitOf(control);
    return true;
  }

  // One press on the font only goes on to the next, so round again to the one the scope has, nothing was chosen. Nor
  // round to the one it was entered with, where others went in since. True when the font goes in at once.
  bool pressFont(const uint16_t font) {
    change.values.font = font;
    const bool scopes = font == scopeFont_;
    if (scopes) {
      change.pressed &= static_cast<uint16_t>(~ReaderLayoutChange::kFontBit);
    } else {
      change.pressed |= ReaderLayoutChange::kFontBit;
    }
    change.fontOfBase = scopes && scopeFontOfBase_;
    change.fontOfEntry = font == entryFont_;
    return !fontWaits_;
  }

  // Asked with a change that is not applied yet when the scope is pressed. All books and the profile keep what was
  // pressed for them, which the tab forgets with the scope. And This book takes what the scope before gave the book:
  // storesFor() reads there what the tab does not show, as Body Text or All Text.
  bool appliesBeforeNextScope(const bool hasProfile) const {
    if (change.scope == LayoutScope::ThisBook) return false;
    return live().toStore() != 0 || nextScope(change.scope, hasProfile) == LayoutScope::ThisBook;
  }

  // The next scope, with nothing pressed in it yet. All books and the profile show the values they have, `global` and
  // `profile`; This book takes the ones on show.
  void enterNextScope(const bool hasProfile, const ReaderLayoutValues& global, const ReaderLayoutValues& profile) {
    const uint16_t fontPressed = change.pressed & ReaderLayoutChange::kFontBit;
    change.scope = nextScope(change.scope, hasProfile);
    change.pressed = 0;
    change.fontOfBase = change.fontOfEntry = false;
    fontAtEntry_.reset();
    switch (change.scope) {
      case LayoutScope::ThisBook:
        scopeFont_ = bookFont_;
        if (change.values.font == bookFont_) break;
        // It waits: pressed, it is the book's to be; else it is what the scope before gave the book.
        change.pressed = fontPressed;
        if (fontPressed == 0) {
          change.fontOfBase = true;
          scopeFont_ = change.values.font;
        }
        break;
      case LayoutScope::AllBooks:
        change.values = global;
        scopeFont_ = global.font;
        break;
      case LayoutScope::Profile:
        change.values = profile;
        scopeFont_ = profile.font;
        break;
    }
    scopeFontOfBase_ = change.fontOfBase;
    entryFont_ = scopeFont_;
  }

  // The font on show is not the book's yet and waits for the bars to close: another one than the book is drawn in, or
  // that one, chosen for all books or for the profile.
  bool fontOwed() const {
    return fontWaits_ && ((change.pressed & ReaderLayoutChange::kFontBit) != 0 || change.values.font != bookFont_);
  }
  // The bars close with something to apply: that font, or the scope for the font the book was held in, where the font
  // on show has come round to it since.
  bool owedAtClose() const { return fontOwed() || heldFontLeft_; }

  // The change to apply now: with a font that waits, the book keeps the one it is drawn in.
  ReaderLayoutChange live() const {
    ReaderLayoutChange now = change;
    now.fontHeld = fontOwed();
    if (now.fontHeld) now.values.font = bookFont_;
    return now;
  }

  // live() was applied, and the book is drawn in `bookFont` now. A font that went in is the scope's from here on.
  void applied(const uint16_t bookFont) {
    heldFontLeft_ = fontOwed();
    bookFont_ = bookFont;
    if (!heldFontLeft_) scopeHasFontOnShow();
  }

  // After applied(): the profile could not be written, and has the values it had.
  void refused(const ReaderLayoutValues& profile) {
    change.values = profile;
    change.pressed = 0;
    scopeHasFontOnShow();
  }

 private:
  // The font the book is drawn in.
  uint16_t bookFont_ = 0;
  // The font the scope has, and ReaderLayoutChange::fontOfBase for it.
  uint16_t scopeFont_ = 0;
  bool scopeFontOfBase_ = false;
  // The one it had when it was entered, and what was stored for that (fontAtEntry()).
  uint16_t entryFont_ = 0;
  std::optional<ScopeFont> fontAtEntry_;
  // A new font waits for the bars to close (HalCapabilities::defersLiveFontChange).
  bool fontWaits_ = false;
  // The last change went in with the font held (ReaderLayoutChange::fontHeld).
  bool heldFontLeft_ = false;

  void scopeHasFontOnShow() {
    scopeFont_ = change.values.font;
    scopeFontOfBase_ = change.fontOfBase = change.fontOfEntry = false;
    change.pressed &= static_cast<uint16_t>(~ReaderLayoutChange::kFontBit);
  }
};

}  // namespace ReaderLayout
