#pragma once

#include <cstdint>

// What the reader bars' Layout sheet sets: the values a book is laid out and drawn with, in the numbering the settings
// store them in (CrossPointSettings). The reader fills in one set for each LayoutScope; the bars hand back the set they
// changed (ReaderLayoutChange). Kept to plain numbers, with no header of the firmware's, because every activity sees it
// through ActivityResult.h. The controls that change them are ReaderLayoutControls.h.
struct ReaderLayoutValues {
  // 0: the book's own fonts (Publisher Fonts, All Text); else 1 + a font-family option (fontFamilyOptionCount's
  // numbering: the built-in families, then the card's).
  uint16_t font = 0;
  uint8_t fontSize = 0;          // points
  uint8_t lineSpacing = 0;       // a LineSpacingStep
  uint8_t marginHorizontal = 0;  // pixels
  bool extraParagraphSpacing = false;
  uint8_t paragraphAlignment = 0;  // CrossPointSettings::PARAGRAPH_ALIGNMENT
  bool hyphenation = false;
  uint8_t textDarkness = 0;  // CrossPointSettings::TEXT_DARKNESS
  uint8_t fontWeight = 0;    // CrossPointSettings::FONT_WEIGHT
  uint8_t wordSpacing = 0;   // a step of TextSpacing.h, and so is the next
  uint8_t letterSpacing = 0;
  bool embeddedStyle = false;

  bool operator==(const ReaderLayoutValues& other) const = default;
};

namespace ReaderLayout {

// The tab's controls, steppers first: every value of ReaderLayoutValues but the font, which has a cell of its own.
enum class Control : uint8_t {
  Size,
  Line,
  Margin,
  Darkness,
  Weight,
  Word,
  Letter,
  Paragraph,
  Align,
  Hyphenation,
  BookStyle,
  Count
};
constexpr uint8_t kControlCount = static_cast<uint8_t>(Control::Count);

// True when `a` and `b` lay a book out differently. Darkness only changes how the page is drawn.
inline bool laysOutDifferently(const ReaderLayoutValues& a, const ReaderLayoutValues& b) {
  ReaderLayoutValues drawnAlike = b;
  drawnAlike.textDarkness = a.textDarkness;
  return !(a == drawnAlike);
}

}  // namespace ReaderLayout

// What the Layout sheet's values apply to, the ones it shows and the ones it changes.
enum class LayoutScope : uint8_t { ThisBook, AllBooks, Profile };

// The Layout sheet's values to store and lay the book out with (storesFor(), ReadingProfileChoice.h).
struct ReaderLayoutChange {
  static constexpr uint16_t bitOf(const ReaderLayout::Control control) {
    return static_cast<uint16_t>(1u << static_cast<uint8_t>(control));
  }
  static constexpr uint16_t kFontBit = 1u << ReaderLayout::kControlCount;

  ReaderLayoutValues values;
  LayoutScope scope = LayoutScope::AllBooks;
  // A bit per value changed since the scope was entered: all books and a profile take only these, so that what they
  // leave open stays open.
  uint16_t pressed = 0;
  // The font on show waits for the bars to close (HalCapabilities::defersLiveFontChange): until then the book is drawn
  // in the one it has, and the new one is stored nowhere.
  bool fontHeld = false;
  // LayoutScope::ThisBook: the font on show is that of the scope before, which the book was not drawn in yet. Once it
  // is not held, the book's own is what it has without one: its profile's, else the global one.
  bool fontOfBase = false;
  // The presses on the font came round to the one the scope was entered with: its settings are to be what they were
  // then (ScopeFont, ReadingProfileChoice.h), which `values.font` cannot say.
  bool fontOfEntry = false;

  // The changed values that are stored now.
  uint16_t toStore() const { return fontHeld ? static_cast<uint16_t>(pressed & ~kFontBit) : pressed; }
  bool takesFontOfBase() const { return fontOfBase && !fontHeld; }
};
