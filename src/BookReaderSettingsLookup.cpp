#include <Epub.h>
#include <SidecarFiles.h>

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
  return bookReaderSettings(RECENT_BOOKS.readerOverrides(path), bookTraits(path));
}

BookTraits bookTraits(const std::string& path) {
  return {Epub::formatOf(path), sdFontSystem.readerLanguage(), sdFontSystem.readerRightToLeft(),
          sdFontSystem.readerLanguagePending()};
}

bool setReaderLanguageBeforeLoad(const Epub& epub, std::string& language, bool& rightToLeft) {
  sdFontSystem.setReaderLanguagePending();
  if (!epub.readCachedLanguage(language, rightToLeft)) return false;
  // The settings are resolved while the language is pending, to learn whether it could decide. The first question keeps
  // both them and the sidecar's lookup from a reader without a default for a language.
  if (ReadingProfiles::hasLanguageDefaultFor(epub.format()) &&
      bookReaderSettings(epub.getPath()).profileAwaitsLanguage && !SidecarFiles::metadataPath(epub.getPath()).empty()) {
    return false;
  }
  sdFontSystem.setReaderLanguage(language, rightToLeft);
  return true;
}
