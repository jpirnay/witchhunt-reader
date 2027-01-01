#include "HyphenationCommon.h"

#include <IndicScripts.h>
#include <Utf8.h>

namespace {

// Greek Extended (U+1F00-1FFF), polytonic Greek: the monotonic lowercase letter each one stands for, '.' where the
// block has no letter (unassigned, or an accent standing alone). From Unicode's decompositions; HyphenationStoreTest
// checks it against them.
constexpr char16_t kGreekExtended[] =
    u"ααάάάάάάααάάάάάά"   // U+1F00
    u"εεέέέέ..εεέέέέ.."   // U+1F10
    u"ηηήήήήήήηηήήήήήή"   // U+1F20
    u"ιιίίίίίίιιίίίίίί"   // U+1F30
    u"οοόόόό..οοόόόό.."   // U+1F40
    u"υυύύύύύύ.υ.ύ.ύ.ύ"   // U+1F50
    u"ωωώώώώώώωωώώώώώώ"   // U+1F60
    u"άάέέήήίίόόύύώώ.."   // U+1F70
    u"ααάάάάάάααάάάάάά"   // U+1F80
    u"ηηήήήήήήηηήήήήήή"   // U+1F90
    u"ωωώώώώώώωωώώώώώώ"   // U+1FA0
    u"ααάαά.άάααάάα.ι."   // U+1FB0
    u"..ήηή.ήήέέήήη..."   // U+1FC0
    u"ιιΐΐ..ίΐιιίί...."   // U+1FD0
    u"υυΰΰρρύΰυυύύρ..."   // U+1FE0
    u"..ώωώ.ώώόόώώω...";  // U+1FF0
constexpr uint32_t kGreekExtendedFirst = 0x1F00;
constexpr uint32_t kGreekExtendedLast = 0x1FFF;
static_assert(sizeof(kGreekExtended) / sizeof(kGreekExtended[0]) == kGreekExtendedLast - kGreekExtendedFirst + 2);

bool isGreekExtended(const uint32_t cp) { return cp >= kGreekExtendedFirst && cp <= kGreekExtendedLast; }

}  // namespace

// The scripts with case share the one mapping in lib/Utf8. Each hyphenator feeds it only
// codepoints its own isLetter accepted, so sharing it changes no hyphenation.
uint32_t toLowerLatin(const uint32_t cp) { return utf8LowerCodepoint(cp); }

uint32_t toLowerCyrillic(const uint32_t cp) { return utf8LowerCodepoint(cp); }

uint32_t toLowerGreek(const uint32_t cp) {
  return isGreekExtended(cp) ? kGreekExtended[cp - kGreekExtendedFirst] : utf8LowerCodepoint(cp);
}

uint32_t toLowerIndic(const uint32_t cp) { return cp; }

bool isLatinLetter(const uint32_t cp) {
  if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) {
    return true;
  }

  if (((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00F6) || (cp >= 0x00F8 && cp <= 0x00FF)) &&
      cp != 0x00D7 && cp != 0x00F7) {
    return true;
  }

  // Latin Extended-A (U+0100..U+017F): Polish, Czech, Hungarian, Turkish, etc.
  if (cp >= 0x0100 && cp <= 0x017F) {
    return true;
  }

  switch (cp) {
    case 0x0152:  // Œ
    case 0x0153:  // œ
    case 0x0178:  // Ÿ
    case 0x1E9E:  // ẞ
      return true;
    default:
      return false;
  }
}

bool isCatalanLetter(const uint32_t cp) { return cp == 0x00B7 || isLatinLetter(cp); }

bool isCyrillicLetter(const uint32_t cp) { return (cp >= 0x0400 && cp <= 0x052F); }

bool isGreekLetter(const uint32_t cp) {
  if (isGreekExtended(cp)) return kGreekExtended[cp - kGreekExtendedFirst] != u'.';
  // Ά, then Έ to ώ past the ano teleia (U+0387), and the lunate sigma the patterns hold.
  return cp == 0x0386 || (cp >= 0x0388 && cp <= 0x03CE) || cp == 0x03F2;
}

bool isIndicLetter(const uint32_t cp) {
  if (cp == indic::ZWJ || cp == indic::ZWNJ) return true;
  if (!indic::scriptOf(cp)) return false;
  const uint32_t inBlock = cp & 0x7F;
  return inBlock < 0x66 || inBlock > 0x6F;  // each block's digits sit at 0x66-0x6F
}

bool isAlphabetic(const uint32_t cp) { return isLatinLetter(cp) || isCyrillicLetter(cp) || isGreekLetter(cp); }

bool isPunctuation(const uint32_t cp) {
  switch (cp) {
    case '-':
    case '.':
    case ',':
    case '!':
    case '?':
    case ';':
    case ':':
    case '"':
    case '\'':
    case ')':
    case '(':
    case 0x00AB:  // «
    case 0x00BB:  // »
    case 0x2018:  // ‘
    case 0x2019:  // ’
    case 0x201A:  // ‚
    case 0x201C:  // “
    case 0x201D:  // ”
    case 0x201E:  // „
    case 0x00A0:  // no-break space
    case 0x00B7:  // middle dot, as Unicode normalises the ano teleia
    case 0x0387:  // Greek ano teleia
    case 0x037E:  // Greek question mark
    case 0x1FBD:  // koronis: an elision in polytonic Greek
    case 0x1FBF:  // psili, written for it
    case '{':
    case '}':
    case '[':
    case ']':
    case '/':
    case 0x2039:  // ‹
    case 0x203A:  // ›
    case 0x2026:  // …
      return true;
    default:
      return false;
  }
}

bool isAsciiDigit(const uint32_t cp) { return cp >= '0' && cp <= '9'; }

bool isApostrophe(const uint32_t cp) {
  switch (cp) {
    case '\'':
    case 0x2018:  // left single quotation mark
    case 0x2019:  // right single quotation mark
      return true;
    default:
      return false;
  }
}

bool isExplicitHyphen(const uint32_t cp) {
  switch (cp) {
    case '-':
    case 0x00AD:  // soft hyphen
    case 0x058A:  // Armenian hyphen
    case 0x2010:  // hyphen
    case 0x2011:  // non-breaking hyphen
    case 0x2012:  // figure dash
    case 0x2013:  // en dash
    case 0x2014:  // em dash
    case 0x2015:  // horizontal bar
    case 0x2043:  // hyphen bullet
    case 0x207B:  // superscript minus
    case 0x208B:  // subscript minus
    case 0x2212:  // minus sign
    case 0x2E17:  // double oblique hyphen
    case 0x2E3A:  // two-em dash
    case 0x2E3B:  // three-em dash
    case 0xFE58:  // small em dash
    case 0xFE63:  // small hyphen-minus
    case 0xFF0D:  // fullwidth hyphen-minus
    case 0x005F:  // Underscore
    case 0x2026:  // Ellipsis
      return true;
    default:
      return false;
  }
}

bool isSoftHyphen(const uint32_t cp) { return cp == 0x00AD; }

void trimSurroundingPunctuationAndFootnote(std::vector<CodepointInfo>& cps) {
  if (cps.empty()) {
    return;
  }

  // Remove trailing footnote references like [12], even if punctuation trails after the closing bracket.
  if (cps.size() >= 3) {
    int end = static_cast<int>(cps.size()) - 1;
    while (end >= 0 && isPunctuation(cps[end].value)) {
      --end;
    }
    int pos = end;
    if (pos >= 0 && isAsciiDigit(cps[pos].value)) {
      while (pos >= 0 && isAsciiDigit(cps[pos].value)) {
        --pos;
      }
      if (pos >= 0 && cps[pos].value == '[' && end - pos > 1) {
        cps.erase(cps.begin() + pos, cps.end());
      }
    }
  }

  while (!cps.empty() && isPunctuation(cps.front().value)) {
    cps.erase(cps.begin());
  }
  while (!cps.empty() && isPunctuation(cps.back().value)) {
    cps.pop_back();
  }
}

void collectCodepoints(const std::string& word, std::vector<CodepointInfo>& cps) {
  cps.clear();
  cps.reserve(word.size());

  const unsigned char* base = reinterpret_cast<const unsigned char*>(word.c_str());
  const unsigned char* ptr = base;
  while (*ptr != 0) {
    const unsigned char* current = ptr;
    const uint32_t cp = utf8NextCodepoint(&ptr);
    // A combining mark goes into the letter before it where the two compose, so that a word reads the same whichever
    // way its accents are written.
    if (!cps.empty()) {
      if (const uint32_t composed = utf8ComposePair(cps.back().value, cp); composed != 0) {
        cps.back().value = composed;
        continue;  // skip pushing the combining mark itself
      }
    }

    cps.push_back({cp, static_cast<size_t>(current - base)});
  }
}

std::vector<CodepointInfo> collectCodepoints(const std::string& word) {
  std::vector<CodepointInfo> cps;
  collectCodepoints(word, cps);
  return cps;
}
