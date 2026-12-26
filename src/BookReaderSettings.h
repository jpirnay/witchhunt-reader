#pragma once

#include <cstdint>
#include <string>

#include "BookReaderOverrides.h"
#include "ReadingProfiles.h"

class Epub;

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
  // That profile's id, 0 with none in effect. own.profileOverride is what was picked: with -1, or an id that no longer
  // exists, the profile in effect is the default for `traits`.
  uint8_t profileId = 0;
  // Its name, to show.
  std::string profileName;
  // What these were resolved for. Whoever resolves the book again hands them on.
  BookTraits traits;
  // The language is still pending (traits) and could decide which profile the book takes: the one here, or none, may
  // not be the one it is read with. What costs time to change later, such as an installed font, waits for the language.
  bool profileAwaitsLanguage = false;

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

// The settings of a book with the values `own`. The profile in effect, taken out of `profiles`, is none for None, else
// the one the book names, else the default for `traits`. A card font of the profile's that `familyOnCard` (nullptr: not
// asked) refuses counts as unset.
BookReaderSettings resolveBookReaderSettings(BookReaderOverrides own, const ReadingProfiles& profiles,
                                             const BookTraits& traits, bool (*familyOnCard)(const char*));

// `settings` with no profile in effect. Its own values and what it was resolved for stay.
BookReaderSettings withoutProfile(BookReaderSettings settings);

// The same as resolveBookReaderSettings() with the profiles read from the card, where they can matter
// (ReadingProfiles::neededFor()).
BookReaderSettings readBookReaderSettings(BookReaderOverrides own, const BookTraits& traits,
                                          bool (*familyOnCard)(const char*));

// True when a page laid out with `a` is laid out the same with `b`. Guide dots, text darkness and images in black and
// white only change how it is drawn.
bool sameLayout(const BookReaderSettings& a, const BookReaderSettings& b);

// The settings of the book at `path` (RecentBooksStore::readerOverrides), which is the open one or the one being
// opened: its file type is the path's, its language and direction are those the reader's fonts are chosen by
// (SdCardFontSystem::setReaderLanguage), pending while the load has yet to tell them. This and those below are defined
// apart from the rest (BookReaderSettingsLookup.cpp), which the host tests build without the card and the stores.
BookReaderSettings bookReaderSettings(const std::string& path);
// What it resolves them for.
BookTraits bookTraits(const std::string& path);

// Before the load of `epub`: gives sdFontSystem, and so bookReaderSettings(), the book's language and direction as
// book.bin has them. False, with both left pending, when only the load can tell: book.bin has none at a first open, and
// it never has the language of a metadata sidecar, which counts where it could decide the book's profile. The caller
// sets the loaded book's then. Only where SdCardFontSystem::setReaderLanguage() may be called.
bool setReaderLanguageBeforeLoad(const Epub& epub, std::string& language, bool& rightToLeft);

// The settings of a book with the values `own`, its profile read from the card and its card font checked there.
BookReaderSettings bookReaderSettings(BookReaderOverrides own, const BookTraits& traits);
// The same with profiles already read.
BookReaderSettings bookReaderSettings(BookReaderOverrides own, const ReadingProfiles& profiles,
                                      const BookTraits& traits);
