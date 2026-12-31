#pragma once

#include <cstdint>

// Which font draws a book in a script that the reader's font may not draw, and which one its open offers to download:
// the rule SdCardFontSystem::languageFamilyFor() applies to the fonts on the card. Apart from it for the host tests.
//
// The Indic scripts, Arabic and Myanmar are shaped, and only a TrueType or OpenType family is (docs/text-shaping.md).
// A .cpfont family has their letters all the same: CrossPoint installs one for each Indic script, in its own fonts
// folder and under the names of our TrueType families. With one on the card a Bengali book came out with its conjuncts
// broken although our family was installed beside it (X3, 2026-12-31), and where it was not, nothing offered it. So a
// .cpfont family draws these scripts only while no TrueType one is there, and the book offers that one.
namespace LanguageFontChoice {

// What the reader's own font has of the script.
enum class ReaderFont : uint8_t {
  Lacks,    // none of its letters
  Cpfont,   // its letters, in a .cpfont family
  Outline,  // its letters, in a TrueType or OpenType family
};

// What the card holds under the name of one of the script's two Noto families. A download goes to our own fonts folder,
// which is asked before CrossPoint's, and the Font Manager takes a folder of that name there for the family installed.
enum class Held : uint8_t {
  Nothing,
  Outline,    // a TrueType or OpenType family
  Cpfont,     // a .cpfont family in one of CrossPoint's folders
  OwnCpfont,  // a .cpfont family, and the name is taken in our folder: a download would replace the reader's files
  Refused,    // the name is taken in our folder by one the reader cannot use, such as one too large for its font area
  Unread,     // the card gave an error: it may be there
};

// One of the script's two Noto families, in the order they are preferred in.
enum class Family : uint8_t { None, First, Second };

struct Choice {
  Family drawnIn = Family::None;  // None: the reader's own font
  Family offer = Family::None;    // to download; None: nothing
};

// `shapes`: the script is one of those shaped. `held(family)` tells what the card holds of each; the second is asked
// for only when the first does not settle it.
template <typename HeldFn>
Choice choose(const ReaderFont reader, const bool shapes, const HeldFn& held) {
  if (reader == ReaderFont::Outline || (reader == ReaderFont::Cpfont && !shapes)) return {};
  Choice choice;
  bool unread = false;
  for (const Family family : {Family::First, Family::Second}) {
    bool draws = false;  // the script's letters
    bool offers = false;
    switch (held(family)) {
      case Held::Outline:
        return {family, Family::None};
      case Held::Cpfont:
        draws = offers = true;
        break;
      case Held::OwnCpfont:
        draws = true;
        break;
      case Held::Nothing:
        offers = true;
        break;
      case Held::Refused:
        break;
      case Held::Unread:
        unread = true;
        break;
    }
    if (draws && !shapes) return {family, Family::None};
    // The reader's own .cpfont font stays before another: it draws the script no worse.
    if (draws && reader == ReaderFont::Lacks && choice.drawnIn == Family::None) choice.drawnIn = family;
    if (offers && choice.offer == Family::None) choice.offer = family;
  }
  if (unread) choice.offer = Family::None;
  return choice;
}

}  // namespace LanguageFontChoice
