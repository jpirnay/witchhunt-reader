#pragma once

#include <cstdint>
#include <string>

#include "BookReaderOverrides.h"

class ReadingProfiles;

// The order in which the values an open book is read with are resolved: the book's own, else the base. The base is the
// value of the book's reading profile, else the global setting. Everything that reads such a value for a book asks
// here.

// The global setting behind `field`, read from SETTINGS at each call. -1 for Field::Profile and Field::Count.
int8_t globalReaderValue(BookReaderOverrides::Field field);
// Every value set in `values`, a card font among them, as the global setting behind it.
void setGlobalReaderValues(const BookReaderOverrides& values);

// Asked per page or per build, not per glyph.
//
// The font is not one field: a built-in family and a card font exclude each other, and a card font is a name. So ask it
// through hasOwnFont(), baseSdFontFamily() and baseFontFamily(), not through value(Field::FontFamily).
struct BookReaderSettings {
  BookReaderOverrides own;
  // The values of the profile in effect, all unset without one. A copy: the profiles are not kept in RAM.
  BookReaderOverrides profile;
  // That profile's id, 0 with none in effect. own.profileOverride is what was picked, which may no longer exist.
  uint8_t profileId = 0;
  // Its name, to show.
  std::string profileName;

  // What the book has without a value of its own.
  int8_t base(BookReaderOverrides::Field field) const;
  // The book's own value, else base().
  int8_t value(BookReaderOverrides::Field field) const;
  // The book has a font of its own: a built-in family or a card font. Publisher Fonts is not one.
  bool hasOwnFont() const;
  // CrossPointSettings::PUBLISHER_FONTS for the book. A font of its own comes before them.
  uint8_t publisherFonts() const;
  // The base's card font, "" when its font is baseFontFamily(), a built-in one. Points into this object or into
  // SETTINGS, so use it before either changes.
  const char* baseSdFontFamily() const;
  // The base's built-in family, also under a card font: it draws when that font cannot be loaded.
  uint8_t baseFontFamily() const;
};

// The settings of a book with the values `own`: the profile it names, taken out of `profiles`. A card font of the
// profile's that `familyOnCard` (nullptr: not asked) refuses counts as unset.
BookReaderSettings resolveBookReaderSettings(BookReaderOverrides own, const ReadingProfiles& profiles,
                                             bool (*familyOnCard)(const char*));

// True when a page laid out with `a` is laid out the same with `b`. Guide dots, text darkness and images in black and
// white only change how it is drawn.
bool sameLayout(const BookReaderSettings& a, const BookReaderSettings& b);

// The settings of the book at `path` (RecentBooksStore::readerOverrides). This and the two below are defined apart
// from the rest (BookReaderSettingsLookup.cpp), which the host tests build without the card and the stores.
BookReaderSettings bookReaderSettings(const std::string& path);

// The settings of a book with the values `own`, its profile read from the card and its card font checked there.
BookReaderSettings bookReaderSettings(BookReaderOverrides own);
// The same with profiles already read.
BookReaderSettings bookReaderSettings(BookReaderOverrides own, const ReadingProfiles& profiles);
