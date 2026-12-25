#include "Utf8.h"

#include "SearchFoldTable.h"

int utf8CodepointLen(const unsigned char c) {
  if (c < 0x80) return 1;          // 0xxxxxxx
  if ((c >> 5) == 0x6) return 2;   // 110xxxxx
  if ((c >> 4) == 0xE) return 3;   // 1110xxxx
  if ((c >> 3) == 0x1E) return 4;  // 11110xxx
  return 1;                        // fallback for invalid
}

uint32_t utf8NextCodepoint(const unsigned char** string) {
  if (**string == 0) {
    return 0;
  }

  const unsigned char lead = **string;
  const int bytes = utf8CodepointLen(lead);
  const uint8_t* chr = *string;

  // Invalid lead byte (stray continuation byte 0x80-0xBF, or 0xFE/0xFF)
  if (bytes == 1 && lead >= 0x80) {
    (*string)++;
    return REPLACEMENT_GLYPH;
  }

  if (bytes == 1) {
    (*string)++;
    return chr[0];
  }

  // Validate continuation bytes before consuming them
  for (int i = 1; i < bytes; i++) {
    if ((chr[i] & 0xC0) != 0x80) {
      // Missing or invalid continuation byte — skip all bytes consumed so far
      *string += i;
      return REPLACEMENT_GLYPH;
    }
  }

  uint32_t cp = chr[0] & ((1 << (7 - bytes)) - 1);  // mask header bits

  for (int i = 1; i < bytes; i++) {
    cp = (cp << 6) | (chr[i] & 0x3F);
  }

  // Reject overlong encodings, surrogates, and out-of-range values
  const bool overlong = (bytes == 2 && cp < 0x80) || (bytes == 3 && cp < 0x800) || (bytes == 4 && cp < 0x10000);
  const bool surrogate = (cp >= 0xD800 && cp <= 0xDFFF);
  if (overlong || surrogate || cp > 0x10FFFF) {
    (*string)++;
    return REPLACEMENT_GLYPH;
  }

  *string += bytes;

  return cp;
}

int utf8SafeTruncateBuffer(const char* buf, int len) {
  if (len <= 0) return 0;

  // Walk back past continuation bytes (10xxxxxx) to find the lead byte
  int leadPos = len - 1;
  while (leadPos > 0 && (static_cast<uint8_t>(buf[leadPos]) & 0xC0) == 0x80) {
    leadPos--;
  }

  // Determine expected length of the sequence starting at leadPos
  int expectedLen = utf8CodepointLen(static_cast<unsigned char>(buf[leadPos]));
  int actualLen = len - leadPos;

  if (actualLen < expectedLen && leadPos > 0) {
    // Incomplete UTF-8 sequence at the end — exclude it
    return leadPos;
  }
  return len;
}

size_t utf8RemoveLastChar(std::string& str) {
  if (str.empty()) return 0;
  size_t pos = str.size() - 1;
  while (pos > 0 && (static_cast<unsigned char>(str[pos]) & 0xC0) == 0x80) {
    --pos;
  }
  str.resize(pos);
  return pos;
}

// Truncate string by removing N UTF-8 characters from the end
void utf8TruncateChars(std::string& str, const size_t numChars) {
  for (size_t i = 0; i < numChars && !str.empty(); ++i) {
    utf8RemoveLastChar(str);
  }
}

// ---------------------------------------------------------------------------
// NFC composition
// ---------------------------------------------------------------------------

// Encode a Unicode codepoint as UTF-8 bytes appended to `out`.
void utf8AppendCodepoint(std::string& out, const uint32_t cp) {
  if (cp < 0x80u) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800u) {
    out += static_cast<char>(0xC0u | (cp >> 6));
    out += static_cast<char>(0x80u | (cp & 0x3Fu));
  } else if (cp < 0x10000u) {
    out += static_cast<char>(0xE0u | (cp >> 12));
    out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out += static_cast<char>(0x80u | (cp & 0x3Fu));
  } else {
    out += static_cast<char>(0xF0u | (cp >> 18));
    out += static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
    out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out += static_cast<char>(0x80u | (cp & 0x3Fu));
  }
}

// A letter and the mark after it, and the letter they make: the accented letters of Latin-1, Latin Extended-A,
// Romanian, Vietnamese (U+1EA0-U+1EF9 and what they are made of), Greek and Cyrillic (U+0400-045F). Vietnamese comes in
// both orders, the "natural" one (structural modifier before tone) and the canonical NFD one (dot-below before
// circumflex and breve, the rows of the composed letters with a dot). Sorted ascending by letter, then mark, for the
// binary search below.
struct ComposeEntry {
  uint16_t base;
  uint16_t mark;
  uint16_t result;
  constexpr uint32_t key() const { return (static_cast<uint32_t>(base) << 16) | mark; }
};

static constexpr ComposeEntry kComposeTable[] = {
    // A: À Á Â Ã Ā Ă Ä Ả Å Ạ Ą
    {0x0041, 0x0300, 0x00C0},
    {0x0041, 0x0301, 0x00C1},
    {0x0041, 0x0302, 0x00C2},
    {0x0041, 0x0303, 0x00C3},
    {0x0041, 0x0304, 0x0100},
    {0x0041, 0x0306, 0x0102},
    {0x0041, 0x0308, 0x00C4},
    {0x0041, 0x0309, 0x1EA2},
    {0x0041, 0x030A, 0x00C5},
    {0x0041, 0x0323, 0x1EA0},
    {0x0041, 0x0328, 0x0104},
    // C: Ć Ĉ Ċ Č Ç
    {0x0043, 0x0301, 0x0106},
    {0x0043, 0x0302, 0x0108},
    {0x0043, 0x0307, 0x010A},
    {0x0043, 0x030C, 0x010C},
    {0x0043, 0x0327, 0x00C7},
    // D: Ď
    {0x0044, 0x030C, 0x010E},
    // E: È É Ê Ẽ Ē Ĕ Ė Ë Ẻ Ě Ẹ Ę
    {0x0045, 0x0300, 0x00C8},
    {0x0045, 0x0301, 0x00C9},
    {0x0045, 0x0302, 0x00CA},
    {0x0045, 0x0303, 0x1EBC},
    {0x0045, 0x0304, 0x0112},
    {0x0045, 0x0306, 0x0114},
    {0x0045, 0x0307, 0x0116},
    {0x0045, 0x0308, 0x00CB},
    {0x0045, 0x0309, 0x1EBA},
    {0x0045, 0x030C, 0x011A},
    {0x0045, 0x0323, 0x1EB8},
    {0x0045, 0x0328, 0x0118},
    // G: Ĝ Ğ Ġ Ģ
    {0x0047, 0x0302, 0x011C},
    {0x0047, 0x0306, 0x011E},
    {0x0047, 0x0307, 0x0120},
    {0x0047, 0x0327, 0x0122},
    // H: Ĥ
    {0x0048, 0x0302, 0x0124},
    // I: Ì Í Î Ĩ Ī Ĭ İ Ï Ỉ Ị Į
    {0x0049, 0x0300, 0x00CC},
    {0x0049, 0x0301, 0x00CD},
    {0x0049, 0x0302, 0x00CE},
    {0x0049, 0x0303, 0x0128},
    {0x0049, 0x0304, 0x012A},
    {0x0049, 0x0306, 0x012C},
    {0x0049, 0x0307, 0x0130},
    {0x0049, 0x0308, 0x00CF},
    {0x0049, 0x0309, 0x1EC8},
    {0x0049, 0x0323, 0x1ECA},
    {0x0049, 0x0328, 0x012E},
    // J: Ĵ
    {0x004A, 0x0302, 0x0134},
    // K: Ķ
    {0x004B, 0x0327, 0x0136},
    // L: Ĺ Ľ Ļ
    {0x004C, 0x0301, 0x0139},
    {0x004C, 0x030C, 0x013D},
    {0x004C, 0x0327, 0x013B},
    // N: Ń Ñ Ň Ņ
    {0x004E, 0x0301, 0x0143},
    {0x004E, 0x0303, 0x00D1},
    {0x004E, 0x030C, 0x0147},
    {0x004E, 0x0327, 0x0145},
    // O: Ò Ó Ô Õ Ō Ŏ Ö Ỏ Ő Ơ Ọ
    {0x004F, 0x0300, 0x00D2},
    {0x004F, 0x0301, 0x00D3},
    {0x004F, 0x0302, 0x00D4},
    {0x004F, 0x0303, 0x00D5},
    {0x004F, 0x0304, 0x014C},
    {0x004F, 0x0306, 0x014E},
    {0x004F, 0x0308, 0x00D6},
    {0x004F, 0x0309, 0x1ECE},
    {0x004F, 0x030B, 0x0150},
    {0x004F, 0x031B, 0x01A0},
    {0x004F, 0x0323, 0x1ECC},
    // R: Ŕ Ř Ŗ
    {0x0052, 0x0301, 0x0154},
    {0x0052, 0x030C, 0x0158},
    {0x0052, 0x0327, 0x0156},
    // S: Ś Ŝ Š Ș Ş
    {0x0053, 0x0301, 0x015A},
    {0x0053, 0x0302, 0x015C},
    {0x0053, 0x030C, 0x0160},
    {0x0053, 0x0326, 0x0218},
    {0x0053, 0x0327, 0x015E},
    // T: Ť Ț Ţ
    {0x0054, 0x030C, 0x0164},
    {0x0054, 0x0326, 0x021A},
    {0x0054, 0x0327, 0x0162},
    // U: Ù Ú Û Ũ Ū Ŭ Ü Ủ Ů Ű Ư Ụ Ų
    {0x0055, 0x0300, 0x00D9},
    {0x0055, 0x0301, 0x00DA},
    {0x0055, 0x0302, 0x00DB},
    {0x0055, 0x0303, 0x0168},
    {0x0055, 0x0304, 0x016A},
    {0x0055, 0x0306, 0x016C},
    {0x0055, 0x0308, 0x00DC},
    {0x0055, 0x0309, 0x1EE6},
    {0x0055, 0x030A, 0x016E},
    {0x0055, 0x030B, 0x0170},
    {0x0055, 0x031B, 0x01AF},
    {0x0055, 0x0323, 0x1EE4},
    {0x0055, 0x0328, 0x0172},
    // W: Ŵ
    {0x0057, 0x0302, 0x0174},
    // Y: Ỳ Ý Ŷ Ỹ Ÿ Ỷ Ỵ
    {0x0059, 0x0300, 0x1EF2},
    {0x0059, 0x0301, 0x00DD},
    {0x0059, 0x0302, 0x0176},
    {0x0059, 0x0303, 0x1EF8},
    {0x0059, 0x0308, 0x0178},
    {0x0059, 0x0309, 0x1EF6},
    {0x0059, 0x0323, 0x1EF4},
    // Z: Ź Ż Ž
    {0x005A, 0x0301, 0x0179},
    {0x005A, 0x0307, 0x017B},
    {0x005A, 0x030C, 0x017D},
    // a: à á â ã ā ă ä ả å ạ ą
    {0x0061, 0x0300, 0x00E0},
    {0x0061, 0x0301, 0x00E1},
    {0x0061, 0x0302, 0x00E2},
    {0x0061, 0x0303, 0x00E3},
    {0x0061, 0x0304, 0x0101},
    {0x0061, 0x0306, 0x0103},
    {0x0061, 0x0308, 0x00E4},
    {0x0061, 0x0309, 0x1EA3},
    {0x0061, 0x030A, 0x00E5},
    {0x0061, 0x0323, 0x1EA1},
    {0x0061, 0x0328, 0x0105},
    // c: ć ĉ ċ č ç
    {0x0063, 0x0301, 0x0107},
    {0x0063, 0x0302, 0x0109},
    {0x0063, 0x0307, 0x010B},
    {0x0063, 0x030C, 0x010D},
    {0x0063, 0x0327, 0x00E7},
    // d: ď
    {0x0064, 0x030C, 0x010F},
    // e: è é ê ẽ ē ĕ ė ë ẻ ě ẹ ę
    {0x0065, 0x0300, 0x00E8},
    {0x0065, 0x0301, 0x00E9},
    {0x0065, 0x0302, 0x00EA},
    {0x0065, 0x0303, 0x1EBD},
    {0x0065, 0x0304, 0x0113},
    {0x0065, 0x0306, 0x0115},
    {0x0065, 0x0307, 0x0117},
    {0x0065, 0x0308, 0x00EB},
    {0x0065, 0x0309, 0x1EBB},
    {0x0065, 0x030C, 0x011B},
    {0x0065, 0x0323, 0x1EB9},
    {0x0065, 0x0328, 0x0119},
    // g: ĝ ğ ġ ģ
    {0x0067, 0x0302, 0x011D},
    {0x0067, 0x0306, 0x011F},
    {0x0067, 0x0307, 0x0121},
    {0x0067, 0x0327, 0x0123},
    // h: ĥ
    {0x0068, 0x0302, 0x0125},
    // i: ì í î ĩ ī ĭ ï ỉ ị į
    {0x0069, 0x0300, 0x00EC},
    {0x0069, 0x0301, 0x00ED},
    {0x0069, 0x0302, 0x00EE},
    {0x0069, 0x0303, 0x0129},
    {0x0069, 0x0304, 0x012B},
    {0x0069, 0x0306, 0x012D},
    {0x0069, 0x0308, 0x00EF},
    {0x0069, 0x0309, 0x1EC9},
    {0x0069, 0x0323, 0x1ECB},
    {0x0069, 0x0328, 0x012F},
    // j: ĵ
    {0x006A, 0x0302, 0x0135},
    // k: ķ
    {0x006B, 0x0327, 0x0137},
    // l: ĺ ľ ļ
    {0x006C, 0x0301, 0x013A},
    {0x006C, 0x030C, 0x013E},
    {0x006C, 0x0327, 0x013C},
    // n: ń ñ ň ņ
    {0x006E, 0x0301, 0x0144},
    {0x006E, 0x0303, 0x00F1},
    {0x006E, 0x030C, 0x0148},
    {0x006E, 0x0327, 0x0146},
    // o: ò ó ô õ ō ŏ ö ỏ ő ơ ọ
    {0x006F, 0x0300, 0x00F2},
    {0x006F, 0x0301, 0x00F3},
    {0x006F, 0x0302, 0x00F4},
    {0x006F, 0x0303, 0x00F5},
    {0x006F, 0x0304, 0x014D},
    {0x006F, 0x0306, 0x014F},
    {0x006F, 0x0308, 0x00F6},
    {0x006F, 0x0309, 0x1ECF},
    {0x006F, 0x030B, 0x0151},
    {0x006F, 0x031B, 0x01A1},
    {0x006F, 0x0323, 0x1ECD},
    // r: ŕ ř ŗ
    {0x0072, 0x0301, 0x0155},
    {0x0072, 0x030C, 0x0159},
    {0x0072, 0x0327, 0x0157},
    // s: ś ŝ š ș ş
    {0x0073, 0x0301, 0x015B},
    {0x0073, 0x0302, 0x015D},
    {0x0073, 0x030C, 0x0161},
    {0x0073, 0x0326, 0x0219},
    {0x0073, 0x0327, 0x015F},
    // t: ť ț ţ
    {0x0074, 0x030C, 0x0165},
    {0x0074, 0x0326, 0x021B},
    {0x0074, 0x0327, 0x0163},
    // u: ù ú û ũ ū ŭ ü ủ ů ű ư ụ ų
    {0x0075, 0x0300, 0x00F9},
    {0x0075, 0x0301, 0x00FA},
    {0x0075, 0x0302, 0x00FB},
    {0x0075, 0x0303, 0x0169},
    {0x0075, 0x0304, 0x016B},
    {0x0075, 0x0306, 0x016D},
    {0x0075, 0x0308, 0x00FC},
    {0x0075, 0x0309, 0x1EE7},
    {0x0075, 0x030A, 0x016F},
    {0x0075, 0x030B, 0x0171},
    {0x0075, 0x031B, 0x01B0},
    {0x0075, 0x0323, 0x1EE5},
    {0x0075, 0x0328, 0x0173},
    // w: ŵ
    {0x0077, 0x0302, 0x0175},
    // y: ỳ ý ŷ ỹ ÿ ỷ ỵ
    {0x0079, 0x0300, 0x1EF3},
    {0x0079, 0x0301, 0x00FD},
    {0x0079, 0x0302, 0x0177},
    {0x0079, 0x0303, 0x1EF9},
    {0x0079, 0x0308, 0x00FF},
    {0x0079, 0x0309, 0x1EF7},
    {0x0079, 0x0323, 0x1EF5},
    // z: ź ż ž
    {0x007A, 0x0301, 0x017A},
    {0x007A, 0x0307, 0x017C},
    {0x007A, 0x030C, 0x017E},
    // Â: Ầ Ấ Ẫ Ẩ Ậ
    {0x00C2, 0x0300, 0x1EA6},
    {0x00C2, 0x0301, 0x1EA4},
    {0x00C2, 0x0303, 0x1EAA},
    {0x00C2, 0x0309, 0x1EA8},
    {0x00C2, 0x0323, 0x1EAC},
    // Ê: Ề Ế Ễ Ể Ệ
    {0x00CA, 0x0300, 0x1EC0},
    {0x00CA, 0x0301, 0x1EBE},
    {0x00CA, 0x0303, 0x1EC4},
    {0x00CA, 0x0309, 0x1EC2},
    {0x00CA, 0x0323, 0x1EC6},
    // Ô: Ồ Ố Ỗ Ổ Ộ
    {0x00D4, 0x0300, 0x1ED2},
    {0x00D4, 0x0301, 0x1ED0},
    {0x00D4, 0x0303, 0x1ED6},
    {0x00D4, 0x0309, 0x1ED4},
    {0x00D4, 0x0323, 0x1ED8},
    // â: ầ ấ ẫ ẩ ậ
    {0x00E2, 0x0300, 0x1EA7},
    {0x00E2, 0x0301, 0x1EA5},
    {0x00E2, 0x0303, 0x1EAB},
    {0x00E2, 0x0309, 0x1EA9},
    {0x00E2, 0x0323, 0x1EAD},
    // ê: ề ế ễ ể ệ
    {0x00EA, 0x0300, 0x1EC1},
    {0x00EA, 0x0301, 0x1EBF},
    {0x00EA, 0x0303, 0x1EC5},
    {0x00EA, 0x0309, 0x1EC3},
    {0x00EA, 0x0323, 0x1EC7},
    // ô: ồ ố ỗ ổ ộ
    {0x00F4, 0x0300, 0x1ED3},
    {0x00F4, 0x0301, 0x1ED1},
    {0x00F4, 0x0303, 0x1ED7},
    {0x00F4, 0x0309, 0x1ED5},
    {0x00F4, 0x0323, 0x1ED9},
    // Ă: Ằ Ắ Ẵ Ẳ Ặ
    {0x0102, 0x0300, 0x1EB0},
    {0x0102, 0x0301, 0x1EAE},
    {0x0102, 0x0303, 0x1EB4},
    {0x0102, 0x0309, 0x1EB2},
    {0x0102, 0x0323, 0x1EB6},
    // ă: ằ ắ ẵ ẳ ặ
    {0x0103, 0x0300, 0x1EB1},
    {0x0103, 0x0301, 0x1EAF},
    {0x0103, 0x0303, 0x1EB5},
    {0x0103, 0x0309, 0x1EB3},
    {0x0103, 0x0323, 0x1EB7},
    // Ơ: Ờ Ớ Ỡ Ở Ợ
    {0x01A0, 0x0300, 0x1EDC},
    {0x01A0, 0x0301, 0x1EDA},
    {0x01A0, 0x0303, 0x1EE0},
    {0x01A0, 0x0309, 0x1EDE},
    {0x01A0, 0x0323, 0x1EE2},
    // ơ: ờ ớ ỡ ở ợ
    {0x01A1, 0x0300, 0x1EDD},
    {0x01A1, 0x0301, 0x1EDB},
    {0x01A1, 0x0303, 0x1EE1},
    {0x01A1, 0x0309, 0x1EDF},
    {0x01A1, 0x0323, 0x1EE3},
    // Ư: Ừ Ứ Ữ Ử Ự
    {0x01AF, 0x0300, 0x1EEA},
    {0x01AF, 0x0301, 0x1EE8},
    {0x01AF, 0x0303, 0x1EEE},
    {0x01AF, 0x0309, 0x1EEC},
    {0x01AF, 0x0323, 0x1EF0},
    // ư: ừ ứ ữ ử ự
    {0x01B0, 0x0300, 0x1EEB},
    {0x01B0, 0x0301, 0x1EE9},
    {0x01B0, 0x0303, 0x1EEF},
    {0x01B0, 0x0309, 0x1EED},
    {0x01B0, 0x0323, 0x1EF1},
    // Α: Ά
    {0x0391, 0x0301, 0x0386},
    // Ε: Έ
    {0x0395, 0x0301, 0x0388},
    // Η: Ή
    {0x0397, 0x0301, 0x0389},
    // Ι: Ί Ϊ
    {0x0399, 0x0301, 0x038A},
    {0x0399, 0x0308, 0x03AA},
    // Ο: Ό
    {0x039F, 0x0301, 0x038C},
    // Υ: Ύ Ϋ
    {0x03A5, 0x0301, 0x038E},
    {0x03A5, 0x0308, 0x03AB},
    // Ω: Ώ
    {0x03A9, 0x0301, 0x038F},
    // α: ά
    {0x03B1, 0x0301, 0x03AC},
    // ε: έ
    {0x03B5, 0x0301, 0x03AD},
    // η: ή
    {0x03B7, 0x0301, 0x03AE},
    // ι: ί ϊ
    {0x03B9, 0x0301, 0x03AF},
    {0x03B9, 0x0308, 0x03CA},
    // ο: ό
    {0x03BF, 0x0301, 0x03CC},
    // υ: ύ ϋ
    {0x03C5, 0x0301, 0x03CD},
    {0x03C5, 0x0308, 0x03CB},
    // ω: ώ
    {0x03C9, 0x0301, 0x03CE},
    // ϊ: ΐ
    {0x03CA, 0x0301, 0x0390},
    // ϋ: ΰ
    {0x03CB, 0x0301, 0x03B0},
    // І: Ї
    {0x0406, 0x0308, 0x0407},
    // Г: Ѓ
    {0x0413, 0x0301, 0x0403},
    // Е: Ѐ Ё
    {0x0415, 0x0300, 0x0400},
    {0x0415, 0x0308, 0x0401},
    // И: Ѝ Й
    {0x0418, 0x0300, 0x040D},
    {0x0418, 0x0306, 0x0419},
    // К: Ќ
    {0x041A, 0x0301, 0x040C},
    // У: Ў
    {0x0423, 0x0306, 0x040E},
    // г: ѓ
    {0x0433, 0x0301, 0x0453},
    // е: ѐ ё
    {0x0435, 0x0300, 0x0450},
    {0x0435, 0x0308, 0x0451},
    // и: ѝ й
    {0x0438, 0x0300, 0x045D},
    {0x0438, 0x0306, 0x0439},
    // к: ќ
    {0x043A, 0x0301, 0x045C},
    // у: ў
    {0x0443, 0x0306, 0x045E},
    // і: ї
    {0x0456, 0x0308, 0x0457},
    // Ạ: Ậ Ặ
    {0x1EA0, 0x0302, 0x1EAC},
    {0x1EA0, 0x0306, 0x1EB6},
    // ạ: ậ ặ
    {0x1EA1, 0x0302, 0x1EAD},
    {0x1EA1, 0x0306, 0x1EB7},
    // Ẹ: Ệ
    {0x1EB8, 0x0302, 0x1EC6},
    // ẹ: ệ
    {0x1EB9, 0x0302, 0x1EC7},
    // Ọ: Ộ
    {0x1ECC, 0x0302, 0x1ED8},
    // ọ: ộ
    {0x1ECD, 0x0302, 0x1ED9},
};

static constexpr size_t kComposeTableSize = sizeof(kComposeTable) / sizeof(kComposeTable[0]);

static constexpr bool composeTableIsSorted() {
  for (size_t i = 1; i < kComposeTableSize; ++i) {
    if (kComposeTable[i - 1].key() >= kComposeTable[i].key()) return false;
  }
  return true;
}
static_assert(composeTableIsSorted(), "kComposeTable is searched by halves: keep it sorted by letter, then mark");

// Hangul LV / LVT composition (Unicode 3.12). Pure arithmetic over the jamo blocks -- no
// table, unlike the Latin/Vietnamese pairs composeOne has to look up. Returns 0 when the two
// codepoints are not a composable L+V or LV+T pair.
// Ported from crosspoint-reader PR #3036 (Sung-jin Brian Hong <serialx@serialx.net>).
static uint32_t composeHangul(const uint32_t base, const uint32_t next) {
  constexpr uint32_t SBase = 0xAC00, LBase = 0x1100, VBase = 0x1161, TBase = 0x11A7;
  constexpr uint32_t VCount = 21, TCount = 28, NCount = VCount * TCount;  // 588
  constexpr uint32_t SLast = SBase + 19 * NCount - 1;                     // 0xD7A3

  // L + V -> LV
  if (base >= LBase && base <= 0x1112 && next >= VBase && next <= 0x1175) {
    return SBase + (base - LBase) * NCount + (next - VBase) * TCount;
  }
  // LV + T -> LVT. The modulo test rejects an existing LVT, which takes no second trailer.
  if (base >= SBase && base <= SLast && (base - SBase) % TCount == 0 && next > TBase && next <= 0x11C2) {
    return base + (next - TBase);
  }
  return 0;
}

uint32_t utf8ComposePair(const uint32_t base, const uint32_t mark) {
  if (base > 0xFFFFu || mark > 0xFFFFu) return 0u;
  const uint32_t key = (base << 16u) | mark;
  size_t lo = 0;
  size_t hi = kComposeTableSize;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    if (kComposeTable[mid].key() == key) return kComposeTable[mid].result;
    if (kComposeTable[mid].key() < key)
      lo = mid + 1;
    else
      hi = mid;
  }
  return 0u;
}

std::string utf8NfcNorm(std::string s) {
  if (s.empty()) return s;

  // Fast-path: skip strings with no combining marks (most already-NFC text).
  bool hasCombining = false;
  {
    const auto* p = reinterpret_cast<const unsigned char*>(s.c_str());
    uint32_t cp;
    while ((cp = utf8NextCodepoint(&p))) {
      if (utf8IsVietnameseCombining(cp) || utf8IsConjoiningJamo(cp)) {
        hasCombining = true;
        break;
      }
    }
  }
  if (!hasCombining) return s;

  std::string out;
  out.reserve(s.size());

  const auto* ptr = reinterpret_cast<const unsigned char*>(s.c_str());
  while (*ptr != '\0') {
    uint32_t base = utf8NextCodepoint(&ptr);
    if (base == 0) break;

    // Greedily absorb following Vietnamese combining marks into base.
    while (*ptr != '\0') {
      const auto* markStart = ptr;
      const uint32_t mark = utf8NextCodepoint(&ptr);
      if (mark == 0) break;

      // Jamo compose with the base letter rather than decorating it, so they are checked
      // before the combining-mark test that would otherwise push them back.
      const uint32_t syllable = composeHangul(base, mark);
      if (syllable != 0u) {
        base = syllable;
        continue;
      }

      if (!utf8IsVietnameseCombining(mark)) {
        // Non-combining: put it back and stop absorbing.
        ptr = markStart;
        break;
      }

      const uint32_t composed = utf8ComposePair(base, mark);
      if (composed != 0u) {
        base = composed;  // absorbed — try next mark
      } else {
        // Cannot compose: emit current base as-is, the unmatched mark becomes
        // the new base token (it will be emitted or further composed next loop).
        utf8AppendCodepoint(out, base);
        base = mark;
      }
    }

    utf8AppendCodepoint(out, base);
  }

  return out;
}

// ---------------------------------------------------------------------------
// Lowercase
// ---------------------------------------------------------------------------

uint32_t utf8LowerCodepoint(const uint32_t cp) {
  if (cp >= 'A' && cp <= 'Z') {
    return cp - 'A' + 'a';
  }
  if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) {
    return cp + 0x20;
  }

  // Latin Extended-A (U+0100..U+017E): uppercase letters are paired with
  // lowercase at cp+1. Two sub-ranges have different alignment:
  //   U+0100..U+0137: uppercase on EVEN codepoints
  //   U+0139..U+0148: uppercase on ODD codepoints
  //   U+014A..U+0177: uppercase on EVEN codepoints
  //   U+0179..U+017E: uppercase on ODD codepoints
  // Covers Polish (Ą/ą, Ć/ć, Ę/ę, Ł/ł, Ń/ń, Ś/ś, Ź/ź, Ż/ż), Czech, Hungarian, Turkish, etc.
  // U+0130 İ is the exception: its lowercase is a plain i, not the dotless ı after it.
  if (cp == 0x0130) {
    return 'i';
  }
  if ((cp >= 0x0100 && cp <= 0x0137 && (cp % 2 == 0)) || (cp >= 0x0139 && cp <= 0x0148 && (cp % 2 == 1)) ||
      (cp >= 0x014A && cp <= 0x0177 && (cp % 2 == 0)) || (cp >= 0x0179 && cp <= 0x017E && (cp % 2 == 1))) {
    return cp + 1;
  }

  // Greek, monotonic: the capitals with tonos sit apart from the plain ones.
  if ((cp >= 0x0391 && cp <= 0x03A1) || (cp >= 0x03A3 && cp <= 0x03AB)) {
    return cp + 0x20;  // Α..Ρ, Σ..Ϋ (U+03A2 is unassigned)
  }
  if (cp >= 0x0388 && cp <= 0x038A) {
    return cp + 0x25;  // Έ Ή Ί
  }
  if (cp == 0x038E || cp == 0x038F) {
    return cp + 0x3F;  // Ύ Ώ
  }

  // Cyrillic: Ѐ..Џ (Ukrainian Є І Ї, Serbian Ђ Ј Љ Њ Ћ Џ, Belarusian Ў) sit 0x50 below their
  // lowercase, А..Я 0x20; the extended blocks pair capital and small letter in adjacent slots.
  if (cp >= 0x0400 && cp <= 0x040F) {
    return cp + 0x50;
  }
  if (cp >= 0x0410 && cp <= 0x042F) {
    return cp + 0x20;
  }
  if (((cp >= 0x0460 && cp <= 0x0481) || (cp >= 0x048A && cp <= 0x04BF) || (cp >= 0x04D0 && cp <= 0x052F)) &&
      cp % 2 == 0) {
    return cp + 1;  // Ukrainian Ґ, and the Kazakh, Tatar, Bashkir, ... letters
  }
  if (cp >= 0x04C1 && cp <= 0x04CE && cp % 2 == 1) {
    return cp + 1;
  }

  // Latin Extended Additional: Vietnamese tone-marked vowels, Welsh, and so on, all paired.
  if (((cp >= 0x1E00 && cp <= 0x1E95) || (cp >= 0x1EA0 && cp <= 0x1EFF)) && cp % 2 == 0) {
    return cp + 1;
  }

  switch (cp) {
    case 0x0178:      // Ÿ
      return 0x00FF;  // ÿ
    case 0x01A0:      // Ơ (Vietnamese)
    case 0x01AF:      // Ư (Vietnamese)
    case 0x0218:      // Ș (Romanian)
    case 0x021A:      // Ț (Romanian)
      return cp + 1;
    case 0x0386:      // Ά
      return 0x03AC;  // ά
    case 0x038C:      // Ό
      return 0x03CC;  // ό
    case 0x04C0:      // Ӏ palochka
      return 0x04CF;  // ӏ
    case 0x1E9E:      // ẞ
      return 0x00DF;  // ß
    default:
      return cp;
  }
}

// Based on utf8SmallCapsUpper() from crosspoint-reader PR #3891 (Justin Mitchell, @itsthisjustin),
// reworked to invert utf8LowerCodepoint() instead of repeating its ranges.
uint32_t utf8UpperCodepoint(const uint32_t cp) {
  if (cp < 0x80) {
    return (cp >= 'a' && cp <= 'z') ? cp - 'a' + 'A' : cp;
  }
  // Lowercase-only letters: utf8LowerCodepoint() never produces them, so the search below cannot.
  switch (cp) {
    case 0x0131:  // ı
      return 'I';
    case 0x017F:  // ſ
      return 'S';
    case 0x03C2:      // ς
      return 0x03A3;  // Σ
    default:
      break;
  }
  // Nothing utf8LowerCodepoint() produces lies above Latin Extended Additional.
  if (cp > 0x1EFF) {
    return cp;
  }
  // Every capital utf8LowerCodepoint() maps sits one of these distances below its small letter
  // (Ÿ above ÿ), so the capital of `cp` is the candidate that lowercases back to it. No small
  // letter has two such candidates (i's other one, İ, is not within reach), so the first hit is
  // the only one. Most hit on the first or second offset; InvertsUtf8LowerCodepoint keeps the list
  // complete.
  static constexpr int32_t kCaseOffsets[] = {0x20, 1, 0x50, 0x25, 0x26, 0x3F, 0x40, 0x0F, -0x79};
  for (const int32_t offset : kCaseOffsets) {
    const uint32_t candidate = cp - static_cast<uint32_t>(offset);  // wraps to cp + 0x79 for Ÿ
    if (utf8LowerCodepoint(candidate) == cp) {
      return candidate;
    }
  }
  return cp;
}

namespace {

// A lowercase Greek vowel without its tonos or dialytika, and σ for final ς.
uint32_t greekSearchBase(const uint32_t cp) {
  switch (cp) {
    case 0x03AC:      // ά
      return 0x03B1;  // α
    case 0x03AD:      // έ
      return 0x03B5;  // ε
    case 0x03AE:      // ή
      return 0x03B7;  // η
    case 0x03AF:      // ί
    case 0x03CA:      // ϊ
    case 0x0390:      // ΐ
      return 0x03B9;  // ι
    case 0x03CC:      // ό
      return 0x03BF;  // ο
    case 0x03CD:      // ύ
    case 0x03CB:      // ϋ
    case 0x03B0:      // ΰ
      return 0x03C5;  // υ
    case 0x03CE:      // ώ
      return 0x03C9;  // ω
    case 0x03C2:      // ς
      return 0x03C3;  // σ
    default:
      return cp;
  }
}

}  // namespace

size_t utf8BookSearchFold(const uint32_t cp, uint32_t (&out)[2]) {
  switch (cp) {
    case 0x00AD:  // soft hyphen
    case 0x200B:  // zero width space
    case 0x200C:  // zero width non-joiner
    case 0x200D:  // zero width joiner
    case 0x200E:  // left-to-right mark
    case 0x200F:  // right-to-left mark
    case 0x2060:  // word joiner
    case 0xFEFF:  // zero width no-break space
      return 0;
    case 0x00A0:  // no-break space
    case 0x2007:  // figure space
    case 0x2009:  // thin space
    case 0x200A:  // hair space
    case 0x202F:  // narrow no-break space
      out[0] = ' ';
      return 1;
    case 0x2018:  // ‘
    case 0x2019:  // ’
    case 0x201A:  // ‚
    case 0x201B:  // ‛
    case 0x02BC:  // ʼ
    case 0x2032:  // ′
      out[0] = '\'';
      return 1;
    case 0x201C:  // “
    case 0x201D:  // ”
    case 0x201E:  // „
    case 0x201F:  // ‟
    case 0x2033:  // ″
      out[0] = '"';
      return 1;
    case 0x2010:  // hyphen
    case 0x2011:  // non-breaking hyphen
    case 0x2012:  // figure dash
    case 0x2013:  // en dash
    case 0x2014:  // em dash
    case 0x2015:  // horizontal bar
    case 0x2212:  // minus
      out[0] = '-';
      return 1;
    default:
      break;
  }
  if (cp >= 0x0300 && cp <= 0x036F) return 0;  // a combining diacritic of a decomposed letter
  const uint32_t lower = greekSearchBase(utf8LowerCodepoint(cp));
  const auto pair = [&out](const char a, const char b) {
    out[0] = static_cast<uint8_t>(a);
    out[1] = static_cast<uint8_t>(b);
    return size_t{2};
  };
  switch (lower) {
    case 0x00DF:  // ß
      return pair('s', 's');
    case 0x00E6:  // æ
      return pair('a', 'e');
    case 0x0153:  // œ
      return pair('o', 'e');
    case 0x00F8:  // ø
      out[0] = 'o';
      return 1;
    case 0x0111:  // đ
    case 0x00F0:  // ð
      out[0] = 'd';
      return 1;
    case 0x0142:  // ł
      out[0] = 'l';
      return 1;
    case 0x0127:  // ħ
      out[0] = 'h';
      return 1;
    case 0x0131:  // dotless ı
      out[0] = 'i';
      return 1;
    default:
      break;
  }
  using namespace SearchFoldTable;
  if (lower >= kFirst00C0 && lower < kFirst00C0 + sizeof(kBase00C0) && kBase00C0[lower - kFirst00C0] != 0) {
    out[0] = static_cast<uint8_t>(kBase00C0[lower - kFirst00C0]);
    return 1;
  }
  if (lower >= kFirst1E00 && lower < kFirst1E00 + sizeof(kBase1E00) && kBase1E00[lower - kFirst1E00] != 0) {
    out[0] = static_cast<uint8_t>(kBase1E00[lower - kFirst1E00]);
    return 1;
  }
  out[0] = lower;
  return 1;
}

void utf8SearchFold(std::string& s) {
  size_t out = 0;
  size_t in = 0;
  while (in < s.size()) {
    const auto* p = reinterpret_cast<const unsigned char*>(s.c_str()) + in;
    const auto* const start = p;
    const uint32_t cp = utf8NextCodepoint(&p);
    // An embedded NUL ends no string here: step over it as one byte.
    const size_t length = cp == 0 ? 1 : static_cast<size_t>(p - start);
    const uint32_t folded = cp == 0 ? 0 : greekSearchBase(utf8LowerCodepoint(cp));
    if (folded == cp) {
      // Copied as bytes, so a sequence that did not decode passes through as it was.
      for (size_t i = 0; i < length; ++i) s[out + i] = s[in + i];
      out += length;
    } else {
      // Never longer than what it replaces, so it never overtakes what is still to be read.
      std::string encoded;
      utf8AppendCodepoint(encoded, folded);
      for (const char c : encoded) s[out++] = c;
    }
    in += length;
  }
  s.resize(out);
}

std::string utf8ToLower(const std::string& s) {
  std::string out;
  out.reserve(s.size());  // no mapping lengthens its codepoint's encoding
  const auto* p = reinterpret_cast<const unsigned char*>(s.c_str());
  while (*p != '\0') {
    const unsigned char* start = p;
    const uint32_t cp = utf8NextCodepoint(&p);
    uint32_t lower = utf8LowerCodepoint(cp);
    // Greek spells a word-final sigma ς; σ only ever stands inside a word.
    if (cp == 0x03A3 && *p == '\0' && !out.empty()) lower = 0x03C2;
    if (lower == cp) {
      // Copied as bytes, so a sequence that did not decode passes through as it was.
      out.append(reinterpret_cast<const char*>(start), static_cast<size_t>(p - start));
    } else {
      utf8AppendCodepoint(out, lower);
    }
  }
  return out;
}
