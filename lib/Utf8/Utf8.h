#pragma once

#include <cstdint>
#include <string>
#define REPLACEMENT_GLYPH 0xFFFD

// Byte length of the UTF-8 sequence lead byte `c` starts; 1 for ASCII and for a byte that starts
// none (a continuation byte, 0xF8-0xFF), which utf8NextCodepoint() also steps over by one.
int utf8CodepointLen(unsigned char c);
uint32_t utf8NextCodepoint(const unsigned char** string);
// Append `cp` encoded as UTF-8 (one to four bytes).
void utf8AppendCodepoint(std::string& out, uint32_t cp);
// Upstream's argument order, so ported upstream code compiles unchanged.
inline void utf8AppendCodepoint(uint32_t cp, std::string& out) { utf8AppendCodepoint(out, cp); }
// Remove the last UTF-8 codepoint from a std::string and return the new size.
size_t utf8RemoveLastChar(std::string& str);
// Where the character before byte offset `pos` starts; 0 at the start of the string.
inline size_t utf8PrevCharStart(const std::string& s, size_t pos) {
  if (pos == 0) return 0;
  pos--;
  while (pos > 0 && (static_cast<uint8_t>(s[pos]) & 0xC0) == 0x80) pos--;
  return pos;
}
// Truncate string by removing N UTF-8 codepoints from the end.
void utf8TruncateChars(std::string& str, size_t numChars);

// Simple (single-codepoint) lowercase for the scripts the reader's fonts and languages cover:
// ASCII, Latin-1 Supplement, Latin Extended-A, the Vietnamese and Romanian letters of Latin
// Extended-B, Latin Extended Additional, monotonic Greek and Cyrillic. Anything else, and any
// letter whose lowercase is not one codepoint, comes back unchanged. One mapping for every
// caller that folds case: the hyphenators and the dictionary lookup.
uint32_t utf8LowerCodepoint(uint32_t cp);

// The inverse of utf8LowerCodepoint(): the capital of every small letter it produces, plus the
// lowercase-only ı, ſ and final ς (I, S, Σ). Same coverage, so a letter with no single-codepoint
// capital (ß, ŉ, ΐ) and anything outside the covered blocks come back unchanged. Derived from
// utf8LowerCodepoint() rather than kept as a second table, so the two cannot disagree. Never
// lengthens the UTF-8 encoding. Used by small caps to pick the glyph a lowercase letter draws with.
uint32_t utf8UpperCodepoint(uint32_t cp);

// utf8LowerCodepoint() over a single word. A capital sigma ending the word becomes the final
// form ς, the spelling Greek text and dictionaries use. Never longer than the input.
std::string utf8ToLower(const std::string& s);

// `s` made a search key, in place: utf8LowerCodepoint() over it, and a Greek vowel's tonos and
// dialytika taken off (ά -> α, ΐ -> ι) and final ς made σ, so a query of either case, typed with
// or without its accents, finds a name written with them. Never longer than the input, so no
// allocation; bytes that do not decode are kept as they are. The Library's search.
void utf8SearchFold(std::string& s);

// One codepoint of a book's text, or of a query, as book search compares them, into `out`: utf8SearchFold()'s fold,
// and a Latin letter's diacritics taken off (é -> e, ő -> o, ạ -> a; ß -> ss, æ -> ae, œ -> oe, ø -> o, ł -> l,
// đ -> d), curly quotes, apostrophes and dashes made their ASCII forms, a no-break or thin space a space. Returns how
// many codepoints it gave: 1, 2 for a letter that folds to two, 0 for what search passes over (a soft hyphen, a
// zero-width character, a combining mark).
size_t utf8BookSearchFold(uint32_t cp, uint32_t (&out)[2]);

// Truncate a raw char buffer to the last complete UTF-8 codepoint boundary.
// Returns the new length (<= len). If the buffer ends mid-sequence, the
// incomplete trailing bytes are excluded.
int utf8SafeTruncateBuffer(const char* buf, int len);

// Returns true for Unicode combining diacritical marks that should not advance the cursor.
inline bool utf8IsCombiningMark(const uint32_t cp) {
  return (cp >= 0x0300 && cp <= 0x036F)      // Combining Diacritical Marks
         || (cp >= 0x1DC0 && cp <= 0x1DFF)   // Combining Diacritical Marks Supplement
         || (cp >= 0x20D0 && cp <= 0x20FF)   // Combining Diacritical Marks for Symbols
         || (cp >= 0xFE20 && cp <= 0xFE2F);  // Combining Half Marks
}

// Returns true for Unicode Default_Ignorable_Code_Point: formatting controls that carry
// no text and must never occupy a cell, produce ink, or join a word.
//
// This matters far beyond tidiness. Books watermarked with zero-width steganography encode a
// per-copy fingerprint as long runs of U+200B/U+200C/U+200D between words; one measured EPUB
// carried 3,263,520 of them, 39% of its total chapter bytes, in runs of ~1400 with no
// intervening space. Kept in the text they are laid out as ordinary characters: they inflate
// the parse, they defeat line breaking (the longest resulting single unbreakable "word" in that
// book was 3,217 characters), and they draw whatever the font maps them to.
//
// U+00AD SOFT HYPHEN is deliberately excluded: it is Default_Ignorable, but this firmware breaks
// lines on it and must draw a hyphen when it does.
inline bool utf8IsDefaultIgnorable(const uint32_t cp) {
  // Ordered by how often each range is actually hit, cheapest common case first.
  if (cp < 0x034F) return false;
  return (cp >= 0x200B && cp <= 0x200F)        // ZWSP, ZWNJ, ZWJ, LRM, RLM
         || (cp >= 0x202A && cp <= 0x202E)     // bidi embedding / override
         || (cp >= 0x2060 && cp <= 0x2065)     // word joiner, invisible operators
         || (cp >= 0x206A && cp <= 0x206F)     // deprecated format characters
         || cp == 0xFEFF                       // zero-width no-break space / BOM
         || (cp >= 0xFE00 && cp <= 0xFE0F)     // variation selectors 1-16
         || cp == 0x034F                       // combining grapheme joiner
         || cp == 0x061C                       // Arabic letter mark
         || (cp >= 0x115F && cp <= 0x1160)     // Hangul choseong/jungseong fillers
         || (cp >= 0x17B4 && cp <= 0x17B5)     // Khmer inherent vowels
         || (cp >= 0x180B && cp <= 0x180F)     // Mongolian variation selectors + FVS
         || cp == 0x3164                       // Hangul filler
         || cp == 0xFFA0                       // halfwidth Hangul filler
         || (cp >= 0xFFF0 && cp <= 0xFFF8)     // unassigned, reserved ignorable
         || (cp >= 0xE0000 && cp <= 0xE0FFF);  // tags, variation selectors 17-256 (after a kanji)
}

// Returns true for any combining mark relevant to Vietnamese NFC composition,
// including U+031B (COMBINING HORN) which falls outside the standard mark range.
inline bool utf8IsVietnameseCombining(const uint32_t cp) { return utf8IsCombiningMark(cp) || cp == 0x031B; }

// Conjoining Hangul jamo: modern leading consonants (L), medial vowels (V) and trailing
// consonants (T). These are not combining marks -- they are ordinary letters that COMPOSE
// with the preceding one -- so utf8IsVietnameseCombining does not and should not match them.
// Text stored in NFD (every filename macOS writes) carries Korean as these rather than as
// precomposed syllables, and the fonts only have the syllables.
inline bool utf8IsConjoiningJamo(const uint32_t cp) {
  return (cp >= 0x1100 && cp <= 0x1112)      // L: choseong
         || (cp >= 0x1161 && cp <= 0x1175)   // V: jungseong
         || (cp >= 0x11A8 && cp <= 0x11C2);  // T: jongseong
}

// Ported from crosspoint-reader (lib/Utf8/Utf8.h at 83f9cc05): utf8IsCjkBreakable from PR #2288
// ("feat: Support for Korean line breaks and glyph spacing", Justin Mitchell), utf8IsHangul from
// PR #3700 ("fix: justify Korean text by word spaces only", Sung-jin Brian Hong). utf8IsUnspacedCjk
// is ours.
//
// Returns true for CJK characters that break without hyphenation. Covers CJK Unified Ideographs,
// Hiragana, Katakana, Hangul, CJK punctuation, and fullwidth forms. Han and Kana have implicit
// word boundaries per character; Hangul is space-delimited, so layout keeps Hangul words whole
// (see utf8IsHangul) and splits one without a hyphen only through the hyphenation path.
inline bool utf8IsCjkBreakable(const uint32_t cp) {
  // Every range lies above U+1100: Latin, Greek, Cyrillic and the other scripts below it, most of what the reader asks
  // about (each word as addWord cuts it, both sides of each glyph pair EpdFont::getKerning is asked for), take one
  // test.
  if (cp < 0x1100) return false;
  return cp <= 0x11FF                          // Hangul Jamo, from U+1100
         || (cp >= 0x3000 && cp <= 0x303F)     // CJK Symbols and Punctuation
         || (cp >= 0x3040 && cp <= 0x309F)     // Hiragana
         || (cp >= 0x30A0 && cp <= 0x30FF)     // Katakana
         || (cp >= 0x3130 && cp <= 0x318F)     // Hangul Compatibility Jamo
         || (cp >= 0x3400 && cp <= 0x4DBF)     // CJK Extension A
         || (cp >= 0x4E00 && cp <= 0x9FFF)     // CJK Unified Ideographs
         || (cp >= 0xAC00 && cp <= 0xD7AF)     // Hangul Syllables
         || (cp >= 0xD7B0 && cp <= 0xD7FF)     // Hangul Jamo Extended-B
         || (cp >= 0xF900 && cp <= 0xFAFF)     // CJK Compatibility Ideographs
         || (cp >= 0xFE30 && cp <= 0xFE4F)     // CJK Compatibility Forms
         || (cp >= 0xFF01 && cp <= 0xFF60)     // Fullwidth Latin / Punctuation
         || (cp >= 0xFF65 && cp <= 0xFFEF)     // Halfwidth Katakana / Hangul
         || (cp >= 0x20000 && cp <= 0x2A6DF)   // CJK Extension B
         || (cp >= 0x2A700 && cp <= 0x2B73F);  // CJK Extension C
}

// Returns true for Hangul letters. Korean separates words with spaces, so a boundary touching
// Hangul is never an implicit line-break opportunity (CSS word-break: keep-all).
inline bool utf8IsHangul(const uint32_t cp) {
  return (cp >= 0x1100 && cp <= 0x11FF)      // Hangul Jamo
         || (cp >= 0x3130 && cp <= 0x318F)   // Hangul Compatibility Jamo
         || (cp >= 0xA960 && cp <= 0xA97F)   // Hangul Jamo Extended-A
         || (cp >= 0xAC00 && cp <= 0xD7FF)   // Hangul Syllables, Hangul Jamo Extended-B
         || (cp >= 0xFFA0 && cp <= 0xFFDC);  // Halfwidth Hangul
}

// Han, kana, CJK punctuation and fullwidth forms: the CJK text written without spaces between
// words. A source line break between two of these is not a word gap (CSS Text 3 segment-break rule).
inline bool utf8IsUnspacedCjk(const uint32_t cp) { return utf8IsCjkBreakable(cp) && !utf8IsHangul(cp); }

// Hiragana, katakana (with its phonetic extensions) and halfwidth katakana: with CJK punctuation, the characters a
// ruby longer than its base may overhang.
inline bool utf8IsKana(const uint32_t cp) {
  return (cp >= 0x3040 && cp <= 0x309F)      // Hiragana
         || (cp >= 0x30A0 && cp <= 0x30FF)   // Katakana
         || (cp >= 0x31F0 && cp <= 0x31FF)   // Katakana Phonetic Extensions
         || (cp >= 0xFF66 && cp <= 0xFF9F);  // Halfwidth Katakana
}

// The composed letter for a letter and the combining mark after it (a + U+0308 -> ä): the accented letters of the
// Latin, Greek and Cyrillic alphabets and Vietnamese (kComposeTable). 0 for a pair without one.
uint32_t utf8ComposePair(uint32_t base, uint32_t mark);

// Compose what utf8ComposePair() knows, and conjoining Hangul jamo (L+V -> LV, LV+T -> LVT): text and file names in
// NFD (every file name macOS writes) come out as the letters the fonts and dictionaries have. Text already in NFC is
// returned as it is. Vietnamese composes from the canonical NFD order and from the "natural" one that Word and older
// Vietnamese publishing tools write.
std::string utf8NfcNorm(std::string s);
