#include "BookReaderSettings.h"

#include <cstring>
#include <utility>

#include "CrossPointSettings.h"
#include "ReadingProfiles.h"
#include "activities/reader/ReaderImageMode.h"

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

int8_t BookReaderSettings::base(const BookReaderOverrides::Field field) const {
  if (field == BookReaderOverrides::Field::Profile) return -1;
  const int8_t profileValue = profile.get(field);
  return profileValue >= 0 ? profileValue : globalReaderValue(field);
}

int8_t BookReaderSettings::value(const BookReaderOverrides::Field field) const {
  // The book's profile id is its choice, not a value it is read with.
  if (field == BookReaderOverrides::Field::Profile) return -1;
  const int8_t ownValue = own.get(field);
  return ownValue >= 0 ? ownValue : base(field);
}

bool BookReaderSettings::hasOwnFont() const { return own.fontFamilyOverride >= 0 || !own.sdFontFamilyOverride.empty(); }

uint8_t BookReaderSettings::publisherFonts() const {
  return CrossPointSettings::publisherFontsFor(own.publisherFontsOverride,
                                               static_cast<uint8_t>(base(BookReaderOverrides::Field::PublisherFonts)));
}

const char* BookReaderSettings::baseSdFontFamily() const {
  // The font is one value: a profile that sets either kind of it hides both of the global setting's.
  if (profile.fontFamilyOverride >= 0) return "";
  if (!profile.sdFontFamilyOverride.empty()) return profile.sdFontFamilyOverride.c_str();
  return SETTINGS.sdFontFamilyName;
}

uint8_t BookReaderSettings::baseFontFamily() const {
  return static_cast<uint8_t>(base(BookReaderOverrides::Field::FontFamily));
}

BookReaderSettings resolveBookReaderSettings(BookReaderOverrides own, const ReadingProfiles& profiles,
                                             bool (*familyOnCard)(const char*)) {
  BookReaderSettings settings;
  settings.own = std::move(own);
  if (settings.own.profileOverride <= 0) return settings;
  const ReadingProfile* picked = profiles.find(static_cast<uint8_t>(settings.own.profileOverride));
  if (picked == nullptr) return settings;
  settings.profileId = picked->id;
  settings.profile = picked->values;
  std::string& card = settings.profile.sdFontFamilyOverride;
  if (familyOnCard != nullptr && !card.empty() && !familyOnCard(card.c_str())) card.clear();
  return settings;
}

namespace {

// hasOwnFont() counts beside the family's name: a font of the book's own also switches off Publisher Fonts and the
// language's stand-in.
bool sameFont(const BookReaderSettings& a, const BookReaderSettings& b) {
  if (a.hasOwnFont() != b.hasOwnFont() || a.own.fontFamilyOverride != b.own.fontFamilyOverride) return false;
  // A built-in family of the book's own is drawn whatever the base is.
  if (a.own.fontFamilyOverride >= 0) return true;
  // The base's two count also under a card font: they draw when that one cannot be loaded.
  return a.own.sdFontFamilyOverride == b.own.sdFontFamilyOverride &&
         strcmp(a.baseSdFontFamily(), b.baseSdFontFamily()) == 0 && a.baseFontFamily() == b.baseFontFamily();
}

}  // namespace

bool sameLayout(const BookReaderSettings& a, const BookReaderSettings& b) {
  using Field = BookReaderOverrides::Field;
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    switch (field) {
      case Field::GuideDots:
      case Field::TextDarkness:
      case Field::Profile:     // a choice, not a value
      case Field::FontFamily:  // sameFont()
        break;
      case Field::ImageRendering:
        if (ReaderImageMode::forLayout(static_cast<uint8_t>(a.value(field))) !=
            ReaderImageMode::forLayout(static_cast<uint8_t>(b.value(field)))) {
          return false;
        }
        break;
      case Field::PublisherFonts:
        if (a.publisherFonts() != b.publisherFonts()) return false;
        break;
      default:  // a new field counts until it is listed as drawn only
        if (a.value(field) != b.value(field)) return false;
        break;
    }
  }
  return sameFont(a, b);
}
