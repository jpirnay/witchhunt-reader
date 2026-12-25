#include <Epub.h>

#include <utility>

#include "BookReaderSettings.h"
#include "RecentBookMetadata.h"
#include "RecentBooksStore.h"
#include "SdCardFontGlobals.h"

namespace {
bool familyOnCard(const char* family) { return sdFontSystem.hasFamily(family); }
}  // namespace

BookReaderSettings bookReaderSettings(BookReaderOverrides own, const ReadingProfiles& profiles,
                                      const BookTraits& traits) {
  return resolveBookReaderSettings(std::move(own), profiles, traits, familyOnCard);
}

BookReaderSettings bookReaderSettings(BookReaderOverrides own, const BookTraits& traits) {
  return readBookReaderSettings(std::move(own), traits, familyOnCard);
}

BookReaderSettings bookReaderSettings(const std::string& path) {
  // Also asked for an XTC, a picture and no file at all, which formatOf() would call an EPUB. They have no settings of
  // their own (RecentBooksStore::readerOverrides) and no default.
  if (!RecentBookMetadata::isBookOfEpubReader(path)) return {};
  return bookReaderSettings(
      RECENT_BOOKS.readerOverrides(path),
      BookTraits{Epub::formatOf(path), sdFontSystem.readerLanguage(), sdFontSystem.readerRightToLeft()});
}
