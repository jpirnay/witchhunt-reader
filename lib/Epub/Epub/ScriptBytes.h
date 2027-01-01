#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

// Which bytes of the scripts a paragraph's layout pass looks for its tokens have held: a bit per class of lead byte,
// kept as the tokens go in (ParsedText::scriptBytes_). A pass then scans its tokens for right-to-left letters, bidi
// controls, Indic, Arabic or Myanmar text only where a byte of them went in. Each layout pass used to walk every byte
// of every token five times for these (decideBidi, dropBidiControls, decideShaping twice, the Myanmar line-end check),
// and a Latin paragraph, curly quotes and dashes included, holds none of them.
//
// The classes are a superset of what each probe matches, at any byte, in any bytes, valid UTF-8 or not:
// - BidiUtils::hasRtlClass: a lead D6-DF, E0, EF, or E2 80 8F/AB/AE, E2 81 A7/A8.
// - BidiLine::isControl (dropControls): U+061C (D8 9C), U+200E-200F, 202A-202E (E2 80 8E-8F, AA-AE), 2066-2069
//   (E2 81 A6-A9).
// - indic::startsIndic (IndicShaper::holdsIndic, indic::containsIndic): a lead E0.
// - arabic::findBismillah: a lead EF.
// - arabic::holdsArabic (and holdsRunMember, holdsNumberSignWithDigit, which need it): a lead D8-DB, DD or E0.
// - myanmar::holdsMyanmar: a lead E1 or EA.
// Every class but kControl is the lead byte alone, so a token cut from another, or two joined, hold no byte the classes
// of the pieces miss. kControl looks at the two bytes after an E2 as well, and takes an E2 the token ends before them:
// joined to the token after it, its tail may make a control. ScriptBytesTest checks all of this over every code point
// and every three bytes.
namespace ScriptBytes {

enum : uint8_t {
  kRtlLead = 1u << 0,  // D6-DF: U+0580-07FF, Hebrew, Arabic, Syriac, Thaana, NKo
  kE0 = 1u << 1,       // E0: U+0800-0FFF, Samaritan to Tibetan, Arabic Extended and the Indic scripts among them
  kE1 = 1u << 2,       // E1: U+1000-1FFF, Myanmar first
  kEA = 1u << 3,       // EA: U+A000-AFFF, the Myanmar Extended blocks among them
  kEF = 1u << 4,       // EF: U+F000-FFFF, the Hebrew and Arabic presentation forms among them
  kControl = 1u << 5,  // E2 80 8E-8F, E2 80 AA-AE, E2 81 A6-A9: the bidi controls in General Punctuation
};

// Whether the two bytes after an E2 make one of the bidi controls kControl stands for.
constexpr bool isControlTail(const unsigned char b1, const unsigned char b2) {
  return (b1 == 0x80 && (b2 == 0x8E || b2 == 0x8F || (b2 >= 0xAA && b2 <= 0xAE))) ||
         (b1 == 0x81 && b2 >= 0xA6 && b2 <= 0xA9);
}

// The classes of `bytes`. An ASCII byte, and every byte below D6, costs one compare.
inline uint8_t of(const std::string_view bytes) {
  const auto* const p = reinterpret_cast<const unsigned char*>(bytes.data());
  const size_t n = bytes.size();
  uint8_t found = 0;
  for (size_t i = 0; i < n; ++i) {
    const unsigned char b = p[i];
    if (b < 0xD6) continue;
    if (b <= 0xDF) {
      found |= kRtlLead;
    } else if (b == 0xE0) {
      found |= kE0;
    } else if (b == 0xE1) {
      found |= kE1;
    } else if (b == 0xE2) {
      if (i + 2 >= n || isControlTail(p[i + 1], p[i + 2])) found |= kControl;
    } else if (b == 0xEA) {
      found |= kEA;
    } else if (b == 0xEF) {
      found |= kEF;
    }
  }
  return found;
}

constexpr bool mayHoldRtl(const uint8_t s) { return (s & (kRtlLead | kE0 | kEF | kControl)) != 0; }
constexpr bool mayHoldControl(const uint8_t s) { return (s & (kRtlLead | kControl)) != 0; }
constexpr bool mayHoldIndic(const uint8_t s) { return (s & kE0) != 0; }
constexpr bool mayHoldArabic(const uint8_t s) { return (s & (kRtlLead | kE0)) != 0; }
constexpr bool mayHoldBismillah(const uint8_t s) { return (s & kEF) != 0; }
constexpr bool mayHoldMyanmar(const uint8_t s) { return (s & (kE1 | kEA)) != 0; }

}  // namespace ScriptBytes
