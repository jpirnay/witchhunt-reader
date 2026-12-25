#include <utility>

#include "BookReaderSettings.h"
#include "ReadingProfiles.h"
#include "RecentBooksStore.h"
#include "SdCardFontGlobals.h"

BookReaderSettings bookReaderSettings(const std::string& path) {
  BookReaderOverrides own = RECENT_BOOKS.readerOverrides(path);
  // Only a book that names a profile pays for reading the profiles.
  if (own.profileOverride <= 0) {
    BookReaderSettings settings;
    settings.own = std::move(own);
    return settings;
  }
  return resolveBookReaderSettings(std::move(own), ReadingProfiles::load(),
                                   [](const char* family) { return sdFontSystem.hasFamily(family); });
}
