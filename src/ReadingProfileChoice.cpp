#include "ReadingProfileChoice.h"

#include <utility>

#include "BookReaderSettings.h"
#include "CrossPointSettings.h"
#include "ReadingProfiles.h"

void dropValuesSetBy(BookReaderOverrides& own, const BookReaderOverrides& profile) {
  using Field = BookReaderOverrides::Field;
  const bool setsFont =
      profile.fontFamilyOverride >= 0 || !profile.sdFontFamilyOverride.empty() || profile.publisherFontsOverride >= 0;
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile) continue;  // the pick itself
    const bool isFont = field == Field::FontFamily || field == Field::PublisherFonts;
    if (isFont ? setsFont : profile.get(field) >= 0) own.setFromStored(field, -1, BookReaderOverrides::current());
  }
  if (setsFont) own.sdFontFamilyOverride.clear();
}

BookReaderOverrides withChoice(BookReaderOverrides own, const int8_t choice, const ReadingProfiles& profiles) {
  own.profileOverride = choice;
  if (choice > 0) {
    if (const ReadingProfile* picked = profiles.find(static_cast<uint8_t>(choice))) {
      dropValuesSetBy(own, picked->values);
    }
  }
  return own;
}

int8_t nextChoice(const BookReaderSettings& settings, const ReadingProfiles& profiles) {
  const auto all = profiles.all();
  if (all.empty()) return 0;
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].id != settings.profileId) continue;
    return i + 1 < all.size() ? static_cast<int8_t>(all[i + 1].id) : int8_t{0};
  }
  return static_cast<int8_t>(all.front().id);
}

uint8_t profileSlot(const int8_t choice, const ReadingProfiles& profiles) {
  if (choice == 0) return 1;
  const auto all = profiles.all();
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].id == choice) return static_cast<uint8_t>(2 + i);
  }
  return 0;
}

int8_t profileChoice(const uint8_t slot, const ReadingProfiles& profiles) {
  if (slot == 1) return 0;
  const auto all = profiles.all();
  if (slot < 2 || static_cast<size_t>(slot - 2) >= all.size()) return -1;
  return static_cast<int8_t>(all[slot - 2].id);
}

BookReaderOverrides valuesToSave(const BookReaderSettings& settings) {
  using Field = BookReaderOverrides::Field;
  BookReaderOverrides values;
  for (uint8_t i = 0; i < BookReaderOverrides::kFieldCount; ++i) {
    const auto field = static_cast<Field>(i);
    if (field == Field::Profile || field == Field::FontFamily) continue;
    const int8_t own = settings.own.get(field);
    values.setFromStored(field, own >= 0 ? own : settings.profile.get(field), BookReaderOverrides::current());
  }
  // The two kinds of font are taken from one side together: they exclude each other.
  const bool ownFont = settings.hasOwnFont();
  const BookReaderOverrides& font = ownFont ? settings.own : settings.profile;
  values.fontFamilyOverride = font.fontFamilyOverride;
  values.sdFontFamilyOverride = font.sdFontFamilyOverride;
  // A book's own font comes before Publisher Fonts and a profile's does not, so they must be off with it.
  if (ownFont) values.publisherFontsOverride = CrossPointSettings::PUBLISHER_FONTS_OFF;
  return values;
}

bool takeSavedProfile(BookReaderOverrides& own, const uint8_t id, const std::string& bookPath,
                      bool (*const store)(const std::string&, BookReaderOverrides&)) {
  BookReaderOverrides taken;
  taken.profileOverride = static_cast<int8_t>(id);
  if (!store(bookPath, taken)) return false;
  own = std::move(taken);
  return true;
}

std::string_view trimmedProfileName(const std::string_view typed) {
  const size_t first = typed.find_first_not_of(' ');
  if (first == std::string_view::npos) return {};
  return typed.substr(first, typed.find_last_not_of(' ') - first + 1);
}

namespace {

using ReaderLayout::Control;

// Where a set of settings keeps the value of `control`.
int8_t& settingOf(BookReaderOverrides& values, const Control control) {
  switch (control) {
    case Control::Size:
      return values.fontSizeOverride;
    case Control::Line:
      return values.lineSpacingOverride;
    case Control::Margin:
      return values.marginHorizontalOverride;
    case Control::Darkness:
      return values.textDarknessOverride;
    case Control::Weight:
      return values.fontWeightOverride;
    case Control::Word:
      return values.wordSpacingOverride;
    case Control::Letter:
      return values.characterSpacingOverride;
    case Control::Paragraph:
      return values.extraParagraphSpacingOverride;
    case Control::Align:
      return values.paragraphAlignmentOverride;
    case Control::Hyphenation:
      return values.hyphenationOverride;
    case Control::BookStyle:
    case Control::Count:
      break;
  }
  return values.embeddedStyleOverride;
}

int8_t valueOf(const ReaderLayoutValues& values, const Control control) {
  switch (control) {
    case Control::Size:
      return static_cast<int8_t>(values.fontSize);
    case Control::Line:
      return static_cast<int8_t>(values.lineSpacing);
    case Control::Margin:
      return static_cast<int8_t>(values.marginHorizontal);
    case Control::Darkness:
      return static_cast<int8_t>(values.textDarkness);
    case Control::Weight:
      return static_cast<int8_t>(values.fontWeight);
    case Control::Word:
      return static_cast<int8_t>(values.wordSpacing);
    case Control::Letter:
      return static_cast<int8_t>(values.letterSpacing);
    case Control::Paragraph:
      return values.extraParagraphSpacing ? 1 : 0;
    case Control::Align:
      return static_cast<int8_t>(values.paragraphAlignment);
    case Control::Hyphenation:
      return values.hyphenation ? 1 : 0;
    case Control::BookStyle:
    case Control::Count:
      break;
  }
  return values.embeddedStyle ? 1 : 0;
}

void setFamily(BookReaderOverrides& values, const LayoutFont& font) {
  values.fontFamilyOverride = font.family;
  values.sdFontFamilyOverride = font.card;
}

bool isBooksOwn(const LayoutFont& font) { return font.family < 0 && font.card.empty(); }

// A font of the book's own comes before Publisher Fonts, so they need no value beside it.
void setOwnFont(BookReaderOverrides& own, const LayoutFont& font) {
  setFamily(own, font);
  own.publisherFontsOverride = isBooksOwn(font) ? int8_t{CrossPointSettings::PUBLISHER_FONTS_ALL} : int8_t{-1};
}

void clearOwnFont(BookReaderOverrides& own) {
  setFamily(own, {});
  own.publisherFontsOverride = -1;
}

// The font a book with `settings` is drawn in, as its own, by its real value: the tab shows Body Text, Accents and All
// Text alike.
void keepFontInEffect(BookReaderOverrides& own, const BookReaderSettings& settings, const bool languageFontStandsIn) {
  if (settings.hasOwnFont() || languageFontStandsIn) return;
  own.publisherFontsOverride = static_cast<int8_t>(settings.publisherFonts());
  if (own.publisherFontsOverride != CrossPointSettings::PUBLISHER_FONTS_OFF) return;
  own.sdFontFamilyOverride = settings.baseSdFontFamily();
  if (own.sdFontFamilyOverride.empty()) own.fontFamilyOverride = static_cast<int8_t>(settings.baseFontFamily());
}

void setScopeFont(BookReaderOverrides& values, const ScopeFont& font) {
  setFamily(values, font.font);
  values.publisherFontsOverride = font.publisherFonts;
}

ScopeFont globalFont() {
  return {{globalReaderValue(BookReaderOverrides::Field::FontFamily), SETTINGS.sdFontFamilyName},
          globalReaderValue(BookReaderOverrides::Field::PublisherFonts)};
}

// The pressed values into a set that other books are read with, too. `atEntry`: storesFor()'s, filled in.
void storePressed(BookReaderOverrides& values, const ReaderLayoutChange& change, const LayoutFont& font,
                  const std::optional<ScopeFont>* const atEntry) {
  for (uint8_t i = 0; i < ReaderLayout::kControlCount; ++i) {
    const auto control = static_cast<Control>(i);
    if ((change.toStore() & ReaderLayoutChange::bitOf(control)) != 0) {
      settingOf(values, control) = valueOf(change.values, control);
    }
  }
  if ((change.toStore() & ReaderLayoutChange::kFontBit) == 0) return;
  if (change.fontOfEntry && atEntry != nullptr) {
    setScopeFont(values, **atEntry);
    return;
  }
  // Under the books' own fonts the family stays: it draws where a book has none. With a family they must be off, as
  // they come before one that is not the book's own.
  if (!isBooksOwn(font)) setFamily(values, font);
  values.publisherFontsOverride =
      isBooksOwn(font) ? CrossPointSettings::PUBLISHER_FONTS_ALL : CrossPointSettings::PUBLISHER_FONTS_OFF;
}

}  // namespace

LayoutScope firstScope(const BookReaderSettings& book) {
  BookReaderOverrides own = book.own;
  bool any = book.hasOwnFont() || own.publisherFontsOverride >= 0;
  for (uint8_t i = 0; i < ReaderLayout::kControlCount; ++i) any |= settingOf(own, static_cast<Control>(i)) >= 0;
  if (any) return LayoutScope::ThisBook;
  return book.profileId != 0 ? LayoutScope::Profile : LayoutScope::AllBooks;
}

const char* baseCardFont(const LayoutScope scope, const OfferedProfile& offered) {
  return scope == LayoutScope::AllBooks ? SETTINGS.sdFontFamilyName : offered.settings.baseSdFontFamily();
}

LayoutStores storesFor(const ReaderLayoutChange& change, const LayoutFont& font, const BookReaderSettings& before,
                       const OfferedProfile& offered, const ReadingProfile* const onCard,
                       const bool languageFontStandsIn, std::optional<ScopeFont>* const atEntry) {
  LayoutStores stores;
  stores.own = before.own;
  BookReaderOverrides& own = stores.own;
  const bool thisBook = change.scope == LayoutScope::ThisBook;
  const bool entryUnknown = atEntry != nullptr && !atEntry->has_value();
  for (uint8_t i = 0; i < ReaderLayout::kControlCount; ++i) {
    const auto control = static_cast<Control>(i);
    settingOf(own, control) = thisBook ? valueOf(change.values, control) : int8_t{-1};
  }

  switch (change.scope) {
    case LayoutScope::ThisBook:
      own.profileOverride = offered.choice;
      break;
    case LayoutScope::AllBooks:
      // In its profile the book would not show the values it shares with all books.
      if (before.profileId != 0) own.profileOverride = 0;
      if (entryUnknown) *atEntry = globalFont();
      storePressed(stores.globals, change, font, atEntry);
      stores.writeGlobals = change.toStore() != 0;
      break;
    case LayoutScope::Profile:
      own.profileOverride = offered.choice;
      if (onCard == nullptr) break;
      stores.profile = onCard->values;
      if (entryUnknown) *atEntry = ScopeFont::of(onCard->values);
      storePressed(stores.profile, change, font, atEntry);
      stores.writeProfile = !(stores.profile == onCard->values);
      break;
  }

  if (change.fontHeld) {
    // The page keeps its font until the bars close: as the book's own, where the book leaves the profile or the
    // settings the font came from. One held already stays.
    if (own.profileOverride != before.own.profileOverride) keepFontInEffect(own, before, languageFontStandsIn);
  } else if (!thisBook) {
    clearOwnFont(own);
  } else {
    // The book's with the scope, before a font is pressed.
    if (change.fontOfBase) {
      clearOwnFont(own);
      keepFontInEffect(own, offered.settings, languageFontStandsIn);
    } else {
      keepFontInEffect(own, before, languageFontStandsIn);
    }
    if (entryUnknown) *atEntry = ScopeFont::of(own);
    if (change.fontOfEntry && atEntry != nullptr) {
      setScopeFont(own, **atEntry);
    } else if ((change.pressed & ReaderLayoutChange::kFontBit) != 0) {
      setOwnFont(own, font);
    }
  }
  return stores;
}

Relayout relayoutAfter(const LaidOutWith& before, const BookReaderSettings& after, const ReaderLayoutValues& values) {
  // That the font the book was drawn in has become its own changes nothing.
  BookReaderSettings kept = before.settings;
  if (after.hasOwnFont()) keepFontInEffect(kept.own, before.settings, before.languageFontStandsIn);
  const bool shown = ReaderLayout::laysOutDifferently(before.values, values);
  const bool samePublisherFonts = before.publisherFonts == after.publisherFonts();
  if (!shown && samePublisherFonts && sameLayout(kept, after)) return Relayout::None;

  // The preview tells one layout from another by the tab's values, where all of a book's own fonts are font 0, and
  // neither a profile's other values nor a language's font shows.
  const bool fontTold = values.font == before.values.font ? samePublisherFonts : values.font != 0;
  const bool told =
      shown && fontTold && before.settings.profileId == after.profileId && kept.hasOwnFont() == after.hasOwnFont();
  return told ? Relayout::PageFirst : Relayout::Chapter;
}
