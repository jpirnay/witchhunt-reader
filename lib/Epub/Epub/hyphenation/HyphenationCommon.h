#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct CodepointInfo {
  uint32_t value;
  size_t byteOffset;
};

uint32_t toLowerLatin(uint32_t cp);
uint32_t toLowerCyrillic(uint32_t cp);
// The lowercase letter in modern (monotonic) spelling, which the Greek patterns are in: a polytonic letter loses its
// breathing and iota subscript, and any accent of it is the tonos.
uint32_t toLowerGreek(uint32_t cp);
// The Indic scripts have no case: the code point itself.
uint32_t toLowerIndic(uint32_t cp);

bool isLatinLetter(uint32_t cp);
// A Latin letter, or the middle dot of the geminate l: the Catalan patterns hold "l·l".
bool isCatalanLetter(uint32_t cp);
bool isCyrillicLetter(uint32_t cp);
// A Greek letter, polytonic ones too. Not the ano teleia or an accent standing alone.
bool isGreekLetter(uint32_t cp);
// A letter, vowel sign, virama, nukta or other mark of an Indic script (IndicScripts.h), or a joiner (ZWJ, ZWNJ): what
// the Indic tries' patterns are made of. Not a digit, danda or Vedic sign.
bool isIndicLetter(uint32_t cp);

bool isAlphabetic(uint32_t cp);
bool isPunctuation(uint32_t cp);
bool isAsciiDigit(uint32_t cp);
bool isApostrophe(uint32_t cp);
bool isExplicitHyphen(uint32_t cp);
bool isSoftHyphen(uint32_t cp);
void trimSurroundingPunctuationAndFootnote(std::vector<CodepointInfo>& cps);
std::vector<CodepointInfo> collectCodepoints(const std::string& word);
// The same into `cps` (cleared first), whose capacity a caller keeps from word to word.
void collectCodepoints(const std::string& word, std::vector<CodepointInfo>& cps);
