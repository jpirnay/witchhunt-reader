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
    // If this is a combining diacritic (e.g., U+0301 = acute) and there's
    // a previous base character that can be composed into a single
    // precomposed Unicode scalar (Latin-1 / Latin-Extended), do that
    // composition here. This provides lightweight NFC-like behavior for
    // common Western European diacritics (acute, grave, circumflex, tilde,
    // diaeresis, cedilla) without pulling in a full Unicode normalization
    // library.
    if (!cps.empty()) {
      uint32_t prev = cps.back().value;
      uint32_t composed = 0;
      switch (cp) {
        case 0x0300:  // grave
          switch (prev) {
            case 0x0041:
              composed = 0x00C0;
              break;  // A -> À
            case 0x0061:
              composed = 0x00E0;
              break;  // a -> à
            case 0x0045:
              composed = 0x00C8;
              break;  // E -> È
            case 0x0065:
              composed = 0x00E8;
              break;  // e -> è
            case 0x0049:
              composed = 0x00CC;
              break;  // I -> Ì
            case 0x0069:
              composed = 0x00EC;
              break;  // i -> ì
            case 0x004F:
              composed = 0x00D2;
              break;  // O -> Ò
            case 0x006F:
              composed = 0x00F2;
              break;  // o -> ò
            case 0x0055:
              composed = 0x00D9;
              break;  // U -> Ù
            case 0x0075:
              composed = 0x00F9;
              break;  // u -> ù
            default:
              break;
          }
          break;
        case 0x0301:  // acute
          switch (prev) {
            case 0x0041:
              composed = 0x00C1;
              break;  // A -> Á
            case 0x0061:
              composed = 0x00E1;
              break;  // a -> á
            case 0x0045:
              composed = 0x00C9;
              break;  // E -> É
            case 0x0065:
              composed = 0x00E9;
              break;  // e -> é
            case 0x0049:
              composed = 0x00CD;
              break;  // I -> Í
            case 0x0069:
              composed = 0x00ED;
              break;  // i -> í
            case 0x004F:
              composed = 0x00D3;
              break;  // O -> Ó
            case 0x006F:
              composed = 0x00F3;
              break;  // o -> ó
            case 0x0055:
              composed = 0x00DA;
              break;  // U -> Ú
            case 0x0075:
              composed = 0x00FA;
              break;  // u -> ú
            case 0x0059:
              composed = 0x00DD;
              break;  // Y -> Ý
            case 0x0079:
              composed = 0x00FD;
              break;  // y -> ý
            case 0x0043:
              composed = 0x0106;
              break;  // C -> Ć
            case 0x0063:
              composed = 0x0107;
              break;  // c -> ć
            case 0x004E:
              composed = 0x0143;
              break;  // N -> Ń
            case 0x006E:
              composed = 0x0144;
              break;  // n -> ń
            case 0x0053:
              composed = 0x015A;
              break;  // S -> Ś
            case 0x0073:
              composed = 0x015B;
              break;  // s -> ś
            case 0x005A:
              composed = 0x0179;
              break;  // Z -> Ź
            case 0x007A:
              composed = 0x017A;
              break;  // z -> ź
            default:
              break;
          }
          break;
        case 0x0302:  // circumflex
          switch (prev) {
            case 0x0041:
              composed = 0x00C2;
              break;  // A -> Â
            case 0x0061:
              composed = 0x00E2;
              break;  // a -> â
            case 0x0045:
              composed = 0x00CA;
              break;  // E -> Ê
            case 0x0065:
              composed = 0x00EA;
              break;  // e -> ê
            case 0x0049:
              composed = 0x00CE;
              break;  // I -> Î
            case 0x0069:
              composed = 0x00EE;
              break;  // i -> î
            case 0x004F:
              composed = 0x00D4;
              break;  // O -> Ô
            case 0x006F:
              composed = 0x00F4;
              break;  // o -> ô
            case 0x0055:
              composed = 0x00DB;
              break;  // U -> Û
            case 0x0075:
              composed = 0x00FB;
              break;  // u -> û
            default:
              break;
          }
          break;
        case 0x0303:  // tilde
          switch (prev) {
            case 0x0041:
              composed = 0x00C3;
              break;  // A -> Ã
            case 0x0061:
              composed = 0x00E3;
              break;  // a -> ã
            case 0x004E:
              composed = 0x00D1;
              break;  // N -> Ñ
            case 0x006E:
              composed = 0x00F1;
              break;  // n -> ñ
            default:
              break;
          }
          break;
        case 0x0308:  // diaeresis/umlaut
          switch (prev) {
            case 0x0041:
              composed = 0x00C4;
              break;  // A -> Ä
            case 0x0061:
              composed = 0x00E4;
              break;  // a -> ä
            case 0x0045:
              composed = 0x00CB;
              break;  // E -> Ë
            case 0x0065:
              composed = 0x00EB;
              break;  // e -> ë
            case 0x0049:
              composed = 0x00CF;
              break;  // I -> Ï
            case 0x0069:
              composed = 0x00EF;
              break;  // i -> ï
            case 0x004F:
              composed = 0x00D6;
              break;  // O -> Ö
            case 0x006F:
              composed = 0x00F6;
              break;  // o -> ö
            case 0x0055:
              composed = 0x00DC;
              break;  // U -> Ü
            case 0x0075:
              composed = 0x00FC;
              break;  // u -> ü
            case 0x0059:
              composed = 0x0178;
              break;  // Y -> Ÿ
            case 0x0079:
              composed = 0x00FF;
              break;  // y -> ÿ
            default:
              break;
          }
          break;
        case 0x0307:  // dot above (Polish Ż)
          switch (prev) {
            case 0x005A:
              composed = 0x017B;
              break;  // Z -> Ż
            case 0x007A:
              composed = 0x017C;
              break;  // z -> ż
            default:
              break;
          }
          break;
        case 0x0327:  // cedilla
          switch (prev) {
            case 0x0043:
              composed = 0x00C7;
              break;  // C -> Ç
            case 0x0063:
              composed = 0x00E7;
              break;  // c -> ç
            default:
              break;
          }
          break;
        case 0x0328:  // ogonek (Polish Ą, Ę)
          switch (prev) {
            case 0x0041:
              composed = 0x0104;
              break;  // A -> Ą
            case 0x0061:
              composed = 0x0105;
              break;  // a -> ą
            case 0x0045:
              composed = 0x0118;
              break;  // E -> Ę
            case 0x0065:
              composed = 0x0119;
              break;  // e -> ę
            default:
              break;
          }
          break;
        default:
          break;
      }

      if (composed != 0) {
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
