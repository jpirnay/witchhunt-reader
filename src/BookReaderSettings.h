#pragma once

#include <cstdint>
#include <string>

#include "BookReaderOverrides.h"

// The order in which the values an open book is read with are resolved: the book's own, else the base. The base is the
// global setting. Everything that reads such a value for a book asks here.

// The global setting behind `field`, read from SETTINGS at each call. -1 for Field::Profile and Field::Count.
int8_t globalReaderValue(BookReaderOverrides::Field field);

// Asked per page or per build, not per glyph.
//
// The font is not one field: a built-in family and a card font exclude each other, and a card font is a name. So ask it
// through hasOwnFont(), baseSdFontFamily() and baseFontFamily(), not through value(Field::FontFamily).
struct BookReaderSettings {
  BookReaderOverrides own;

  // What the book has without a value of its own.
  int8_t base(BookReaderOverrides::Field field) const;
  // The book's own value, else base().
  int8_t value(BookReaderOverrides::Field field) const;
  // The book has a font of its own: a built-in family or a card font. Publisher Fonts is not one.
  bool hasOwnFont() const;
  // The base's card font, "" when its font is baseFontFamily(), a built-in one. Points into SETTINGS.
  const char* baseSdFontFamily() const;
  // The base's built-in family, also under a card font: it draws when that font cannot be loaded.
  uint8_t baseFontFamily() const;
};

// The settings of the book at `path` (RecentBooksStore::readerOverrides). Defined apart from the rest
// (BookReaderSettingsLookup.cpp), which the host tests build without the card and the stores.
BookReaderSettings bookReaderSettings(const std::string& path);
