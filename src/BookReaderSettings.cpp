#include "BookReaderSettings.h"

#include "CrossPointSettings.h"

int8_t globalReaderValue(const BookReaderOverrides::Field field) {
  using Field = BookReaderOverrides::Field;
  // Every value fits: the settings are small enum values, a point size and a margin in pixels.
  switch (field) {
    case Field::EmbeddedStyle:
      return static_cast<int8_t>(SETTINGS.embeddedStyle);
    case Field::ImageRendering:
      return static_cast<int8_t>(SETTINGS.imageRendering);
    case Field::FontFamily:
      return static_cast<int8_t>(SETTINGS.fontFamily);
    case Field::FontSize:
      return static_cast<int8_t>(SETTINGS.fontPointSize);
    case Field::BionicReading:
      return static_cast<int8_t>(SETTINGS.bionicReading);
    case Field::ParagraphAlignment:
      return static_cast<int8_t>(SETTINGS.paragraphAlignment);
    case Field::TextAntiAliasing:
      return static_cast<int8_t>(SETTINGS.textAntiAliasing);
    case Field::Hyphenation:
      return static_cast<int8_t>(SETTINGS.hyphenationEnabled);
    case Field::FontSizeNormalization:
      return static_cast<int8_t>(SETTINGS.fontSizeNormalization);
    case Field::GuideDots:
      return static_cast<int8_t>(SETTINGS.guideDots);
    case Field::InlineFootnotePreviews:
      return static_cast<int8_t>(SETTINGS.inlineFootnotePreviews);
    case Field::LineSpacing:
      return static_cast<int8_t>(SETTINGS.lineSpacing);
    case Field::VerticalText:
      return static_cast<int8_t>(SETTINGS.verticalText);
    case Field::PublisherFonts:
      return static_cast<int8_t>(SETTINGS.publisherFonts);
    case Field::MarginHorizontal:
      return static_cast<int8_t>(SETTINGS.screenMarginHorizontal);
    case Field::ExtraParagraphSpacing:
      return static_cast<int8_t>(SETTINGS.extraParagraphSpacing);
    case Field::TextDarkness:
      return static_cast<int8_t>(SETTINGS.textDarkness);
    case Field::Profile:  // no setting behind it
    case Field::Count:
      break;
  }
  return -1;
}

int8_t BookReaderSettings::base(const BookReaderOverrides::Field field) const { return globalReaderValue(field); }

int8_t BookReaderSettings::value(const BookReaderOverrides::Field field) const {
  // The book's profile id is its choice, not a value it is read with.
  if (field == BookReaderOverrides::Field::Profile) return -1;
  const int8_t ownValue = own.get(field);
  return ownValue >= 0 ? ownValue : base(field);
}

bool BookReaderSettings::hasOwnFont() const { return own.fontFamilyOverride >= 0 || !own.sdFontFamilyOverride.empty(); }

const char* BookReaderSettings::baseSdFontFamily() const { return SETTINGS.sdFontFamilyName; }

uint8_t BookReaderSettings::baseFontFamily() const {
  return static_cast<uint8_t>(base(BookReaderOverrides::Field::FontFamily));
}
