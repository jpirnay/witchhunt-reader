#pragma once

#include <I18nKeys.h>

#include <cstddef>
#include <cstdint>

// What an offer to download packs holds, and how it is put to the reader. Apart from PackOffer, which asks it on a
// screen, so that the host tests can go through every offer.
namespace PackOffer {

// A font family's name with its NUL (FontInstaller::MAX_FAMILY_NAME_LEN).
constexpr size_t kFamilyBytes = 32;

struct Offer {
  // The interface language whose pack (LangPack.h) is not on the card, as the pack's file names it ("de"); "" for none.
  // Asked with what its language needs besides: its hyphenation pack, a CJK language's interface pack, a reading font.
  char language[4] = {};
  char hyphenation[3] = {};               // the hyphenation pack's language, "" for none
  char interfacePack[kFamilyBytes] = {};  // the CJK interface pack, "" for none
  char interfaceLanguage[3] = {};         // its interface language's code ("ZH"), under which No declines it
  char font[kFamilyBytes] = {};           // the reading font, "" for none
  explicit operator bool() const { return forInterface() || hyphenation[0] != '\0' || font[0] != '\0'; }
  // Asked for the interface language, by Home or the language picker. Else for a book, or for hyphenation alone.
  constexpr bool forInterface() const { return language[0] != '\0' || interfacePack[0] != '\0'; }
  // Whether No is remembered for the reading font, by its script. Not where the font came along with the interface
  // language's packs: that No says nothing of the books, and one in the script would open in boxes without a word.
  constexpr bool noDeclinesFont() const { return font[0] != '\0' && !forInterface(); }
};

// Room for a question's text with its names in it and the NUL (test/pack_offer measures every translation).
constexpr size_t kMessageBytes = 400;

// The names a question's text has a place for.
enum class Name : uint8_t { None, InterfaceLanguage, Font, Hyphenation };

struct Wording {
  StrId text;
  Name first;                  // for the text's first %s
  Name second = Name::None;    // for its second
  Name headline = Name::None;  // None: STR_HYPHENATION
};

constexpr Wording wordingOf(const Offer& offer) {
  const bool font = offer.font[0] != '\0';
  const bool hyphenation = offer.hyphenation[0] != '\0';
  if (offer.forInterface()) {
    const bool interfacePack = offer.interfacePack[0] != '\0';
    StrId text = StrId::STR_LANGUAGE_PACK_OFFER;
    if (offer.language[0] == '\0') {
      text = font ? StrId::STR_INTERFACE_FONT_OFFER : StrId::STR_INTERFACE_PACK_OFFER;
    } else if (font) {
      text = interfacePack ? StrId::STR_LANGUAGE_INTERFACE_FONT_OFFER : StrId::STR_LANGUAGE_FONT_OFFER;
    } else if (interfacePack) {
      text = StrId::STR_LANGUAGE_INTERFACE_PACK_OFFER;
    } else if (hyphenation) {
      text = StrId::STR_LANGUAGE_HYPHENATION_OFFER;
    }
    return {text, Name::InterfaceLanguage, font ? Name::Font : Name::None, Name::InterfaceLanguage};
  }
  if (!font) return {StrId::STR_HYPHENATION_PACK_OFFER, Name::Hyphenation};
  if (!hyphenation) return {StrId::STR_READING_FONT_OFFER, Name::Font, Name::None, Name::Font};
  return {StrId::STR_READING_FONT_HYPHENATION_OFFER, Name::Font, Name::Hyphenation, Name::Font};
}

}  // namespace PackOffer
