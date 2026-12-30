#include "UiLanguagePacks.h"

#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <SdCardFontRegistry.h>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

#include "BookReaderSettings.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "FontInstaller.h"
#include "HyphenationPacks.h"
#include "ReadingFontScript.h"
#include "SdCardFontGlobals.h"
#include "util/FontCatalog.h"

namespace UiLanguagePacks {

namespace {

// What each interface language needs from the card. The hyphenation pack of the languages whose patterns come from one
// (Romanian and Kazakh have no patterns; English is built in; Vietnamese is not hyphenated), the CJK interface pack of
// Simplified and Traditional Chinese, Japanese and Korean, which hyphenate none, and, for a script the built-in reading
// fonts lack, the language of the books that need a font for it.
struct LanguagePack {
  const char* uiCode;  // the translation's _language_code
  const char* hyphenation;
  const char* interfaceFamily = nullptr;
  const char* bookLanguage = nullptr;  // as a book's metadata names it
};
constexpr LanguagePack kPacks[] = {{"DE", "de"},
                                   {"FR", "fr"},
                                   {"ES", "es"},
                                   {"IT", "it"},
                                   {"PT", "pt"},
                                   {"PO", "pt"},
                                   {"PL", "pl"},
                                   {"RU", "ru"},
                                   {"UK", "uk"},
                                   {"SV", "sv"},
                                   {"NL", "nl"},
                                   {"CS", "cs"},
                                   {"DA", "da"},
                                   {"SI", "sl"},
                                   {"LT", "lt"},
                                   {"CA", "ca"},
                                   {"BE", "be"},
                                   {"FI", "fi"},
                                   {"TR", "tr"},
                                   {"HU", "hu"},
                                   {"EL", "el"},
                                   {"ZH", nullptr, "ChineseUI", "zh-Hans"},
                                   {"ZT", nullptr, "ChineseTradUI", "zh-Hant"},
                                   {"JA", nullptr, "JapaneseUI", "ja"},
                                   {"KO", nullptr, "KoreanUI", "ko"},
                                   {"HE", nullptr, nullptr, "he"},
                                   {"AR", nullptr, nullptr, "ar"},
                                   {"FA", nullptr, nullptr, "fa"}};

const char* uiCode() { return I18N.getLanguageCode(I18N.getLanguage()); }

bool interfacePackOnCard(const char* family) {
  char path[64];
  snprintf(path, sizeof(path), "%s/%s", SdCardFontRegistry::FONTS_DIR, family);
  return Storage.exists(path);
}

// The font a new EPUB in `language` would lack, "" for none: with the reader font it would take, its reading profile's
// if one is the default for the language.
std::string readingFontMissingFor(const char* language) {
  BookTraits traits;
  traits.language = language;
  const BookReaderSettings settings = bookReaderSettings(BookReaderOverrides{}, traits);
  const std::string missing = sdFontSystem.familyMissingFor(language, settings.baseSdFontFamily());
  return missing.empty() ? missing : ReadingFontScript::sansOf(missing);
}

Language homeAsked = Language::_COUNT;

}  // namespace

const char* languageDeclineKey(const char* code, char (&key)[3]) {
  key[0] = static_cast<char>(code && code[0] ? std::toupper(static_cast<unsigned char>(code[0])) : 0);
  key[1] = static_cast<char>(key[0] && code[1] ? std::tolower(static_cast<unsigned char>(code[1])) : 0);
  key[2] = '\0';
  return key;
}

PackOffer::Offer due(const bool chosen) {
  PackOffer::Offer offer;
  const char* ui = uiCode();
  // The language's own strings: without them the rest of the interface is English.
  char path[48];
  const Language language = I18N.getLanguage();
  if (I18n::packPath(language, path, sizeof(path)) && !I18n::packOnCard(language)) {
    // "/.crosspoint/lang/de.cplang" -> "de"
    const char* file = path + strlen(I18n::PACK_DIR) + 1;
    const size_t len = strcspn(file, ".");
    char key[3];
    if (len < sizeof(offer.language) && (chosen || !HyphenationPacks::declined(languageDeclineKey(file, key)))) {
      memcpy(offer.language, file, len);
      offer.language[len] = '\0';
    }
  }
  // A language picked again asks the whole question again: No to it declined every pack in it.
  const bool again = chosen && offer.language[0] != '\0';
  for (const auto& pack : kPacks) {
    if (!ui || std::strcmp(ui, pack.uiCode) != 0) continue;
    if (pack.hyphenation && SETTINGS.hyphenationEnabled && HyphenationPacks::offerDue(pack.hyphenation, again)) {
      snprintf(offer.hyphenation, sizeof(offer.hyphenation), "%s", pack.hyphenation);
    }
    // An interface pack's offer is declined under the interface language's code, upper case: "ZH".
    if (pack.interfaceFamily && (again || !HyphenationPacks::declined(pack.uiCode)) &&
        !interfacePackOnCard(pack.interfaceFamily)) {
      snprintf(offer.interfacePack, sizeof(offer.interfacePack), "%s", pack.interfaceFamily);
      snprintf(offer.interfaceLanguage, sizeof(offer.interfaceLanguage), "%s", pack.uiCode);
    }
    // Only along with a pack: a book in the script asks for the font alone (BookPackOffer).
    if (pack.bookLanguage && offer.forInterface()) {
      const std::string font = readingFontMissingFor(pack.bookLanguage);
      if (!font.empty() &&
          (chosen || !ReadingFontScript::listed(APP_STATE.fontOffersDeclined, ReadingFontScript::of(font.c_str())))) {
        snprintf(offer.font, sizeof(offer.font), "%s", font.c_str());
      }
    }
  }
  if (offer) {
    LOG_INF("LNG", "%s: offering language pack '%s', interface pack '%s', reading font '%s', hyphenation '%s'", ui,
            offer.language, offer.interfacePack, offer.font, offer.hyphenation);
  }
  return offer;
}

bool usedByInterface(const FontCatalog& families, const size_t family) {
  const char* ui = uiCode();
  if (!ui) return false;
  if (families.languagePack(family)) {
    // The language's strings: a file of the pack where I18n reads the language from.
    char own[48];
    if (!I18n::packPath(I18N.getLanguage(), own, sizeof(own))) return false;
    for (size_t j = 0; j < families.fileCount(family); ++j) {
      char path[128];
      FontInstaller::buildPackPath(families, family, families.fileLocalName(family, j), path, sizeof(path));
      if (strcasecmp(path, own) == 0) return true;
    }
    return false;
  }
  for (const auto& pack : kPacks) {
    if (std::strcmp(ui, pack.uiCode) != 0) continue;
    if (pack.interfaceFamily) return std::strcmp(families.name(family), pack.interfaceFamily) == 0;
    if (!pack.hyphenation || !families.hyphenation(family)) return false;
    for (size_t j = 0; j < families.fileCount(family); ++j) {
      char code[3];
      if (HyphenationPacks::codeOfPackFile(families.fileLocalName(family, j), code) &&
          std::strcmp(code, pack.hyphenation) == 0) {
        return true;
      }
    }
    return false;
  }
  return false;
}

PackOffer::Offer takeHomeOffer() {
  if (I18N.getLanguage() == homeAsked) return {};
  homeAsked = I18N.getLanguage();
  return due();
}

}  // namespace UiLanguagePacks
