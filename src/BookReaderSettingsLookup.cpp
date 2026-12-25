#include <utility>

#include "BookReaderSettings.h"
#include "ReadingProfiles.h"
#include "RecentBooksStore.h"
#include "SdCardFontGlobals.h"

BookReaderSettings bookReaderSettings(BookReaderOverrides own, const ReadingProfiles& profiles) {
  return resolveBookReaderSettings(std::move(own), profiles,
                                   [](const char* family) { return sdFontSystem.hasFamily(family); });
}

BookReaderSettings bookReaderSettings(BookReaderOverrides own) {
  // Only a book that names a profile pays for reading the profiles.
  if (own.profileOverride <= 0) {
    BookReaderSettings settings;
    settings.own = std::move(own);
    return settings;
  }
  return bookReaderSettings(std::move(own), ReadingProfiles::load());
}

BookReaderSettings bookReaderSettings(const std::string& path) {
  return bookReaderSettings(RECENT_BOOKS.readerOverrides(path));
}
