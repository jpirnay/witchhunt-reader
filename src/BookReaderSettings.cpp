#include "BookReaderSettings.h"

#include <cstdio>
#include <cstring>
#include <utility>

#include "CrossPointSettings.h"
#include "ReadingProfiles.h"
#include "activities/reader/ReaderImageMode.h"

namespace {

// The setting behind `field`, null where there is none.
uint8_t CrossPointSettings::* settingOf(const BookReaderOverrides::Field field) {
  using Field = BookReaderOverrides::Field;
  switch (field) {
    case Field::EmbeddedStyle:
      return &CrossPointSettings::embeddedStyle;
    case Field::ImageRendering:
      return &CrossPointSettings::imageRendering;
    case Field::FontFamily:
      return &CrossPointSettings::fontFamily;
    case Field::FontSize:
      return &CrossPointSettings::fontPointSize;
    case Field::BionicReading:
      return &CrossPointSettings::bionicReading;
    case Field::ParagraphAlignment:
      return &CrossPointSettings::paragraphAlignment;
    case Field::TextAntiAliasing:
      return &CrossPointSettings::textAntiAliasing;
    case Field::Hyphenation:
      return &CrossPointSettings::hyphenationEnabled;
    case Field::FontSizeNormalization:
      return &CrossPointSettings::fontSizeNormalization;
    case Field::GuideDots:
      return &CrossPointSettings::guideDots;
    case Field::InlineFootnotePreviews:
      return &CrossPointSettings::inlineFootnotePreviews;
    case Field::LineSpacing:
      return &CrossPointSettings::lineSpacing;
    case Field::VerticalText:
      return &CrossPointSettings::verticalText;
    case Field::PublisherFonts:
      return &CrossPointSettings::publisherFonts;
    case Field::MarginHorizontal:
      return &CrossPointSettings::screenMarginHorizontal;
    case Field::ExtraParagraphSpacing:
      return &CrossPointSettings::extraParagraphSpacing;
    case Field::TextDarkness:
      return &CrossPointSettings::textDarkness;
    case Field::FontWeight:
      return &CrossPointSettings::fontWeight;
    case Field::WordSpacing:
      return &CrossPointSettings::wordSpacing;
    case Field::CharacterSpacing:
      return &CrossPointSettings::characterSpacing;
    case Field::Profile:  // no setting behind it
    case Field::Count:
      break;
  }
  return nullptr;
}

}  // namespace

int8_t globalReaderValue(const BookReaderOverrides::Field field) {
  const auto setting = settingOf(field);
  // Every value fits: the settings are small enum values, a point size and a margin in pixels.
  return setting != nullptr ? static_cast<int8_t>(SETTINGS.*setting) : int8_t{-1};
}

void setGlobalReaderValues(const BookReaderOverrides& values) {
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<BookReaderOverrides::Field>(i);
    const auto setting = settingOf(field);
    if (setting != nullptr && values.get(field) >= 0) SETTINGS.*setting = static_cast<uint8_t>(values.get(field));
  }
  // The font is a card font as long as it has a name, whatever the built-in family is.
  if (values.fontFamilyOverride >= 0 || !values.sdFontFamilyOverride.empty()) {
    snprintf(SETTINGS.sdFontFamilyName, sizeof(SETTINGS.sdFontFamilyName), "%s", values.sdFontFamilyOverride.c_str());
  }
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
                                             const BookTraits& traits, bool (*familyOnCard)(const char*)) {
  BookReaderSettings settings;
  settings.own = std::move(own);
  settings.traits = traits;
  const int8_t choice = settings.own.profileOverride;
  if (choice == 0) return settings;
  settings.profileAwaitsLanguage = traits.languagePending && profiles.languageCouldDecide(settings.own, traits.format);
  const ReadingProfile* picked = choice > 0 ? profiles.find(static_cast<uint8_t>(choice)) : nullptr;
  if (picked == nullptr) picked = profiles.defaultFor(traits);
  if (picked == nullptr) return settings;
  settings.profileId = picked->id;
  settings.profileName = picked->name;
  settings.profile = picked->values;
  std::string& card = settings.profile.sdFontFamilyOverride;
  if (familyOnCard != nullptr && !card.empty() && !familyOnCard(card.c_str())) card.clear();
  return settings;
}

BookReaderSettings withoutProfile(BookReaderSettings settings) {
  settings.profile = {};
  settings.profileId = 0;
  settings.profileName.clear();
  settings.profileAwaitsLanguage = false;
  return settings;
}

BookReaderSettings readBookReaderSettings(BookReaderOverrides own, const BookTraits& traits,
                                          bool (*familyOnCard)(const char*)) {
  if (!ReadingProfiles::neededFor(own.profileOverride, traits.format)) {
    BookReaderSettings settings;
    settings.own = std::move(own);
    settings.traits = traits;
    return settings;
  }
  return resolveBookReaderSettings(std::move(own), ReadingProfiles::load(), traits, familyOnCard);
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
