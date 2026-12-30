// The one question a pack offer is put as (src/PackOfferQuestion.h): the text for what the offer holds, the names that
// fill it, and whether No is remembered for the reading font.
#include <gtest/gtest.h>

#include <cstdio>
#include <string>
#include <vector>

#include "PackOfferQuestion.h"
#include "ui_faces/UiFaces.h"

namespace {

using PackOffer::Name;
using PackOffer::Offer;

// What the parts of an offer are called in the table below, in the order they are downloaded.
constexpr int LANGUAGE = 1, INTERFACE_PACK = 2, FONT = 4, HYPHENATION = 8;

Offer holding(const int parts) {
  Offer offer;
  if (parts & LANGUAGE) snprintf(offer.language, sizeof(offer.language), "zt");
  if (parts & INTERFACE_PACK) {
    snprintf(offer.interfacePack, sizeof(offer.interfacePack), "ChineseTradUI");
    snprintf(offer.interfaceLanguage, sizeof(offer.interfaceLanguage), "ZT");
  }
  if (parts & FONT) snprintf(offer.font, sizeof(offer.font), "NotoSansTC");
  if (parts & HYPHENATION) snprintf(offer.hyphenation, sizeof(offer.hyphenation), "de");
  return offer;
}

struct Asked {
  int parts;
  StrId text;
  const char* key;
  Name first;
  Name second;
  Name headline;
};
#define TEXT(name) StrId::name, #name
// Every offer that is made: UiLanguagePacks' for the interface language, then BookPackOffer's for a book.
const Asked ASKED[] = {
    {LANGUAGE, TEXT(STR_LANGUAGE_PACK_OFFER), Name::InterfaceLanguage, Name::None, Name::InterfaceLanguage},
    {LANGUAGE | HYPHENATION, TEXT(STR_LANGUAGE_HYPHENATION_OFFER), Name::InterfaceLanguage, Name::None,
     Name::InterfaceLanguage},
    {LANGUAGE | INTERFACE_PACK, TEXT(STR_LANGUAGE_INTERFACE_PACK_OFFER), Name::InterfaceLanguage, Name::None,
     Name::InterfaceLanguage},
    {LANGUAGE | FONT, TEXT(STR_LANGUAGE_FONT_OFFER), Name::InterfaceLanguage, Name::Font, Name::InterfaceLanguage},
    {LANGUAGE | INTERFACE_PACK | FONT, TEXT(STR_LANGUAGE_INTERFACE_FONT_OFFER), Name::InterfaceLanguage, Name::Font,
     Name::InterfaceLanguage},
    {INTERFACE_PACK, TEXT(STR_INTERFACE_PACK_OFFER), Name::InterfaceLanguage, Name::None, Name::InterfaceLanguage},
    {INTERFACE_PACK | FONT, TEXT(STR_INTERFACE_FONT_OFFER), Name::InterfaceLanguage, Name::Font,
     Name::InterfaceLanguage},
    {HYPHENATION, TEXT(STR_HYPHENATION_PACK_OFFER), Name::Hyphenation, Name::None, Name::None},
    {FONT, TEXT(STR_READING_FONT_OFFER), Name::Font, Name::None, Name::Font},
    {FONT | HYPHENATION, TEXT(STR_READING_FONT_HYPHENATION_OFFER), Name::Font, Name::Hyphenation, Name::Font},
};
#undef TEXT

TEST(PackOffer, AsksForWhatItHolds) {
  EXPECT_FALSE(Offer{});
  for (const Asked& asked : ASKED) {
    SCOPED_TRACE(asked.key);
    const Offer offer = holding(asked.parts);
    EXPECT_TRUE(offer);
    const PackOffer::Wording wording = PackOffer::wordingOf(offer);
    EXPECT_EQ(wording.text, asked.text);
    EXPECT_EQ(wording.first, asked.first);
    EXPECT_EQ(wording.second, asked.second);
    EXPECT_EQ(wording.headline, asked.headline);
  }
}

// The text is a snprintf() format: one with more places than names reads past its arguments.
TEST(PackOffer, EveryTranslationHasAPlaceForEachNameAndFits) {
  int measured = 0;
  for (const uifaces::Language& language : uifaces::languages()) {
    SCOPED_TRACE(language.name);
    for (const Asked& asked : ASKED) {
      const auto found = language.strings.find(asked.key);
      if (found == language.strings.end()) continue;
      SCOPED_TRACE(asked.key);
      const std::string& text = found->second;
      int places = 0;
      for (size_t at = text.find('%'); at != std::string::npos; at = text.find('%', at + 1)) {
        EXPECT_EQ(text.compare(at, 2, "%s"), 0);
        ++places;
      }
      const int names = asked.second == Name::None ? 1 : 2;
      EXPECT_EQ(places, names);
      // A family name is the longest that can stand there: the languages' own names stay below 32 bytes too.
      EXPECT_LT(text.size() + static_cast<size_t>(names) * PackOffer::kFamilyBytes, PackOffer::kMessageBytes);
      ++measured;
    }
  }
  EXPECT_GE(measured, 100);
}

// No to the interface language's packs leaves the font to be offered when a book needs it.
TEST(PackOffer, NoDeclinesTheFontOnlyWhereABookAskedForIt) {
  for (const Asked& asked : ASKED) {
    SCOPED_TRACE(asked.key);
    const bool byBook = asked.parts == FONT || asked.parts == (FONT | HYPHENATION);
    EXPECT_EQ(holding(asked.parts).noDeclinesFont(), byBook);
  }
}

}  // namespace
