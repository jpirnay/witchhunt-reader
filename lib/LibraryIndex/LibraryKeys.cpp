#include "LibraryKeys.h"

#include <Utf8.h>

#include <cctype>
#include <string_view>

#include "LibraryFormat.h"

namespace {

constexpr uint32_t FNV_BASIS = 2166136261u;
constexpr uint32_t FNV_PRIME = 16777619u;

uint32_t fnv1a(uint32_t hash, const void* data, const size_t len) {
  const auto* bytes = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < len; ++i) {
    hash ^= bytes[i];
    hash *= FNV_PRIME;
  }
  return hash;
}

// The base letter of each code point U+00C0..U+017F. '*' marks one that folds to two letters
// (expansion() handles those first) or has no base letter at all (the multiplication and division
// signs), which is kept as it is.
constexpr char kLatinBase[] =
    "aaaaaa*ceeeeiiiidnooooo*ouuuuy**"                                     // U+00C0..U+00DF
    "aaaaaa*ceeeeiiiidnooooo*ouuuuy*y"                                     // U+00E0..U+00FF
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii**jjkkkllllllllll"  // U+0100..U+0142
    "nnnnnnnnnoooooo**rrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";       // U+0143..U+017F
static_assert(sizeof(kLatinBase) - 1 == 0x180 - 0xC0, "one entry per code point U+00C0..U+017F");

const char* expansion(const uint32_t cp) {
  switch (cp) {
    case 0xC6:
    case 0xE6:
      return "ae";
    case 0xDE:
    case 0xFE:
      return "th";
    case 0xDF:
      return "ss";
    case 0x132:
    case 0x133:
      return "ij";
    case 0x152:
    case 0x153:
      return "oe";
    default:
      return nullptr;
  }
}

// ASCII base letter for Vietnamese Latin Extended-B / Latin Extended Additional vowels,
// and ASCII equivalents for typographic apostrophes, dashes, and quotes. Returns 0 otherwise.
char asciiFold(const uint32_t cp) {
  if (cp == 0x01A0 || cp == 0x01A1) return 'o';  // Ơ ơ
  if (cp == 0x01AF || cp == 0x01B0) return 'u';  // Ư ư
  if (cp >= 0x1EA0 && cp <= 0x1EB7) return 'a';
  if (cp >= 0x1EB8 && cp <= 0x1EC7) return 'e';
  if (cp >= 0x1EC8 && cp <= 0x1ECB) return 'i';
  if (cp >= 0x1ECC && cp <= 0x1EE3) return 'o';
  if (cp >= 0x1EE4 && cp <= 0x1EF1) return 'u';
  if (cp >= 0x1EF2 && cp <= 0x1EF9) return 'y';
  if (cp == 0x2018 || cp == 0x2019 || cp == 0x02BC || cp == 0x2032) return '\'';
  if ((cp >= 0x2010 && cp <= 0x2015) || cp == 0x2212) return '-';
  if (cp == 0x201C || cp == 0x201D) return '"';
  return 0;
}

// Case and accent folding for Cyrillic and Greek so "ЛЕВ ТОЛСТОЙ" / "Лев Толстой" and
// "ΚΑΖΑΝΤΖΑΚΗΣ" / "Καζαντζάκης" group as one author and sort case-insensitively.
uint32_t foldCyrillicOrGreek(const uint32_t cp) {
  // Cyrillic
  if (cp >= 0x0410 && cp <= 0x042F) return cp + 0x20;  // А..Я -> а..я
  if (cp >= 0x0400 && cp <= 0x040F) return cp + 0x50;  // Ѐ..Џ (incl. Ё, Є, І, Ї, Ў) -> ѐ..џ
  if (cp == 0x0490) return 0x0491;                     // Ґ -> ґ
  // Greek
  if ((cp >= 0x0391 && cp <= 0x03A1) || (cp >= 0x03A3 && cp <= 0x03A9)) return cp + 0x20;  // Α..Ρ, Σ..Ω -> α..ω
  switch (cp) {
    case 0x0386:  // Ά
    case 0x03AC:  // ά
      return 0x03B1;
    case 0x0388:  // Έ
    case 0x03AD:  // έ
      return 0x03B5;
    case 0x0389:  // Ή
    case 0x03AE:  // ή
      return 0x03B7;
    case 0x038A:  // Ί
    case 0x0390:  // ΐ
    case 0x03AA:  // Ϊ
    case 0x03AF:  // ί
    case 0x03CA:  // ϊ
      return 0x03B9;
    case 0x038C:  // Ό
    case 0x03CC:  // ό
      return 0x03BF;
    case 0x038E:  // Ύ
    case 0x03AB:  // Ϋ
    case 0x03B0:  // ΰ
    case 0x03CD:  // ύ
    case 0x03CB:  // ϋ
      return 0x03C5;
    case 0x038F:  // Ώ
    case 0x03CE:  // ώ
      return 0x03C9;
    case 0x03C2:  // ς (final sigma)
      return 0x03C3;
    default:
      return cp;
  }
}

bool isSpace(const uint32_t cp) { return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0xA0; }

void appendUtf8(std::string& out, const uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

// Runs of whitespace as one space, none at either end; nothing else changed.
std::string tidySpaces(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    if (std::isspace(static_cast<unsigned char>(c)) != 0) {
      if (!out.empty() && out.back() != ' ') out += ' ';
      continue;
    }
    out += c;
  }
  if (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

bool equalsIgnoreCaseAscii(const std::string_view a, const std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
  }
  return true;
}

// Generational name suffixes that follow a surname (e.g. "Martin Luther King Jr.",
// "Martin Luther King, Jr.", "King, Martin Luther, Jr.") and must not be mistaken for
// the surname itself or a given name after a comma.
bool isGenerationalSuffix(std::string_view token) {
  if (!token.empty() && token.back() == '.') token.remove_suffix(1);
  return equalsIgnoreCaseAscii(token, "jr") || equalsIgnoreCaseAscii(token, "sr") ||
         equalsIgnoreCaseAscii(token, "ii") || equalsIgnoreCaseAscii(token, "iii") ||
         equalsIgnoreCaseAscii(token, "iv");
}

// The surname and the given names of a name holding exactly one comma, both there: how a catalogue
// writes a name ("Abel,Barbara", "Adams, Douglas"), and many books do. False for any other name.
bool splitAtComma(const std::string& name, std::string& surname, std::string& given) {
  const size_t comma = name.find(',');
  if (comma == std::string::npos || name.find(',', comma + 1) != std::string::npos) return false;
  surname = tidySpaces(name.substr(0, comma));
  given = tidySpaces(name.substr(comma + 1));
  return !surname.empty() && !given.empty();
}

// Split "Surname, Given, Suffix" (exactly two commas with a generational suffix at the end).
bool splitTwoCommaSuffix(const std::string& name, std::string& surname, std::string& given, std::string& suffix) {
  const size_t first = name.find(',');
  if (first == std::string::npos) return false;
  const size_t second = name.find(',', first + 1);
  if (second == std::string::npos || name.find(',', second + 1) != std::string::npos) return false;
  surname = tidySpaces(name.substr(0, first));
  given = tidySpaces(name.substr(first + 1, second - first - 1));
  suffix = tidySpaces(name.substr(second + 1));
  return !surname.empty() && !given.empty() && isGenerationalSuffix(suffix);
}

// Tidied spacing, and one space after a single comma.
std::string tidyFiling(const std::string& text) {
  std::string surname;
  std::string given;
  if (splitAtComma(text, surname, given)) return surname + ", " + given;
  return tidySpaces(text);
}

}  // namespace

namespace LibraryKeys {

std::string fold(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  bool space = false;
  const auto* p = reinterpret_cast<const unsigned char*>(text.c_str());
  for (uint32_t cp = utf8NextCodepoint(&p); cp != 0; cp = utf8NextCodepoint(&p)) {
    if (isSpace(cp)) {
      space = !out.empty();
      continue;
    }
    if (cp >= 0x300 && cp <= 0x36F) continue;  // combining marks
    if (space) {
      out += ' ';
      space = false;
    }
    if (cp < 0x80) {
      out += static_cast<char>(std::tolower(static_cast<int>(cp)));
    } else if (const char* letters = expansion(cp)) {
      out += letters;
    } else if (cp >= 0xC0 && cp < 0x180 && kLatinBase[cp - 0xC0] != '*') {
      out += kLatinBase[cp - 0xC0];
    } else if (const char mapped = asciiFold(cp)) {
      out += mapped;
    } else {
      appendUtf8(out, foldCyrillicOrGreek(cp));
    }
  }
  return out;
}

std::string authorFilingName(const std::string& name, const std::string& fileAs) {
  std::string filing = tidyFiling(fileAs);
  if (!filing.empty()) return filing;
  filing = tidyFiling(name);
  std::string left;
  std::string right;
  if (splitAtComma(filing, left, right)) {
    if (isGenerationalSuffix(right)) {
      // "Martin Luther King, Jr." -> "King, Martin Luther, Jr."
      const size_t lastSpace = left.rfind(' ');
      if (lastSpace == std::string::npos) return filing;
      return left.substr(lastSpace + 1) + ", " + left.substr(0, lastSpace) + ", " + right;
    }
    return filing;
  }
  if (filing.find(',') != std::string::npos) return filing;
  const size_t lastSpace = filing.rfind(' ');
  if (lastSpace == std::string::npos) return filing;
  const std::string tail = filing.substr(lastSpace + 1);
  const std::string head = filing.substr(0, lastSpace);
  if (isGenerationalSuffix(tail)) {
    // "Martin Luther King Jr." -> "King, Martin Luther, Jr." (never "Jr., Martin Luther King").
    const size_t prevSpace = head.rfind(' ');
    if (prevSpace == std::string::npos) return filing;
    return head.substr(prevSpace + 1) + ", " + head.substr(0, prevSpace) + ", " + tail;
  }
  return tail + ", " + head;
}

std::string filingKey(const std::string& filing) {
  const std::string key = fold(filing);
  std::string out;
  out.reserve(key.size());
  for (const char c : key) {
    if (c == ',' || c == '.') continue;
    if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
    out += c;
  }
  if (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

uint32_t authorHash(const std::string& name) {
  std::string surname;
  std::string given;
  std::string suffix;
  std::string canonical;
  if (splitTwoCommaSuffix(name, surname, given, suffix)) {
    canonical = given + " " + surname + " " + suffix;
  } else if (splitAtComma(name, surname, given)) {
    canonical = isGenerationalSuffix(given) ? (surname + " " + given) : (given + " " + surname);
  } else {
    canonical = name;
  }
  const std::string folded = fold(canonical);
  std::string key;
  key.reserve(folded.size());
  for (const char c : folded) {
    const auto byte = static_cast<unsigned char>(c);
    if (byte >= 0x80 || std::isalnum(byte) != 0) key += c;  // other scripts pass whole
  }
  if (key.empty()) return library::AUTHOR_UNKNOWN;
  uint32_t hash = fnv1a(FNV_BASIS, key.data(), key.size());
  if (hash == library::AUTHOR_UNKNOWN) hash = 1;
  if (hash == library::AUTHOR_PENDING) hash = library::AUTHOR_PENDING - 1;
  return hash;
}

uint32_t bookIdentity(const char* fileName, const uint32_t size) {
  uint32_t hash = FNV_BASIS;
  for (const char* c = fileName; *c != '\0'; ++c) {
    const auto lower = static_cast<uint8_t>(std::tolower(static_cast<unsigned char>(*c)));
    hash = fnv1a(hash, &lower, 1);
  }
  const uint8_t sizeBytes[4] = {static_cast<uint8_t>(size), static_cast<uint8_t>(size >> 8),
                                static_cast<uint8_t>(size >> 16), static_cast<uint8_t>(size >> 24)};
  return fnv1a(hash, sizeBytes, sizeof(sizeBytes));
}

}  // namespace LibraryKeys
