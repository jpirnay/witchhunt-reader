// Where a word with a mark of its own in it breaks (Hyphenator::breakOffsets), on the real patterns: a soft hyphen.

#include <gtest/gtest.h>

#include <fstream>
#include <string>
#include <vector>

#include "lib/Epub/Epub/hyphenation/Hyphenator.h"
#include "lib/Epub/Epub/hyphenation/LanguageRegistry.h"

namespace {

const std::string kSoftHyphen = "\xC2\xAD";

// `word` with its breaks marked: '=' where a hyphen is drawn, '|' where none is. Soft hyphens are left out.
std::string broken(const std::string& word, const bool includeFallback = false,
                   const Hyphenator::SoftHyphens softHyphens = Hyphenator::SoftHyphens::Bind) {
  Hyphenator::Scratch scratch;
  Hyphenator::breakOffsets(word, includeFallback, scratch, softHyphens);
  std::string out;
  size_t from = 0;
  for (const Hyphenator::BreakInfo& info : scratch.breaks) {
    out += word.substr(from, info.byteOffset - from) + (info.requiresInsertedHyphen ? '=' : '|');
    from = info.byteOffset;
  }
  out += word.substr(from);
  for (size_t at = out.find(kSoftHyphen); at != std::string::npos; at = out.find(kSoftHyphen)) out.erase(at, 2);
  return out;
}

// "spre-chen" with a soft hyphen for each '-'.
std::string soft(std::string word) {
  for (size_t at = word.find('-'); at != std::string::npos; at = word.find('-')) word.replace(at, 1, kSoftHyphen);
  return word;
}

}  // namespace

// The parts between soft hyphens are not words: their patterns gave "sp-re-chen" and "elec-t-ro-nic".
TEST(SoftHyphens, AWordBreaksAtItsOwnOnly) {
  const struct {
    const char* language;
    const char* marked;
    const char* expected;
  } kCases[] = {
      {"de", "spre-chen", "spre=chen"},
      {"de", "Verbre-cher", "Verbre=cher"},
      {"de", "verste-hen", "verste=hen"},
      {"de", "Donau-dampfschiff", "Donau=dampfschiff"},
      {"de", "Sa-tel-li-ten-sys-tems", "Sa=tel=li=ten=sys=tems"},
      {"fr", "subal-terne", "subal=terne"},
      {"en", "con-science", "con=science"},
      {"en", "electro-nic", "electro=nic"},
      {"", "electro-nic", "electro=nic"},
  };
  for (const auto& c : kCases) {
    const ScopedLanguageHyphenator scoped(Hyphenator::forLanguage(c.language));
    for (const bool fallback : {false, true}) EXPECT_EQ(c.expected, broken(soft(c.marked), fallback)) << c.language;
  }
}

// Every word of the lists with one soft hyphen at each place its patterns know: that place and no other.
TEST(SoftHyphens, OneIsTheOnlyBreakOfEveryWordOfTheLists) {
  for (const auto& [language, file] : {std::pair{"de", "german"}, {"fr", "french"}, {"en", "english"}}) {
    const ScopedLanguageHyphenator scoped(Hyphenator::forLanguage(language));
    std::ifstream in(std::string(HYPHENATION_RESOURCES_DIR) + "/" + file + "_hyphenation_tests.txt");
    size_t cases = 0;
    for (std::string line; std::getline(in, line);) {
      const std::string word = line.substr(0, line.find('|'));
      if (word.empty() || word[0] == '#') continue;
      for (const Hyphenator::BreakInfo& info : Hyphenator::breakOffsets(word, false)) {
        std::string marked = word;
        marked.insert(info.byteOffset, kSoftHyphen);
        const auto breaks = Hyphenator::breakOffsets(marked, false);
        ASSERT_EQ(1u, breaks.size()) << marked;
        EXPECT_EQ(info.byteOffset + kSoftHyphen.size(), breaks[0].byteOffset) << marked;
        EXPECT_TRUE(breaks[0].requiresInsertedHyphen) << marked;
        ++cases;
      }
    }
    EXPECT_GT(cases, 4000u) << language;
  }
}

// The parts beside a hyphen the word is written with are words, and keep their patterns; a soft hyphen still binds.
TEST(SoftHyphens, AWrittenHyphenLeavesTheWordsBesideItTheirPatterns) {
  const ScopedLanguageHyphenator scoped(Hyphenator::forLanguage("de"));
  EXPECT_EQ("US-|Sa=tel=li=ten=sys=tems", broken("US-Satellitensystems"));
  EXPECT_EQ("US-|Satelliten=systems", broken("US-Satelliten" + kSoftHyphen + "systems"));
}

// For a line none of them fits, the word is asked for again as if it had none: the breaks are the whole word's.
TEST(SoftHyphens, PassedOverTheyLeaveTheWordItsPatterns) {
  const ScopedLanguageHyphenator scoped(Hyphenator::forLanguage("de"));
  for (const char* marked :
       {"Satelliten-systems", "Sa-tel-li-ten-sys-tems", "Satellitensystems", "Satel-litensystems"}) {
    EXPECT_EQ("Sa=tel=li=ten=sys=tems", broken(soft(marked), true, Hyphenator::SoftHyphens::PassedOver)) << marked;
  }
  EXPECT_EQ("spre=chen", broken(soft("sp-re-chen"), true, Hyphenator::SoftHyphens::PassedOver));
}

// The hyphenators of the patterns compiled in are made beside the table of languages: each has its row's rules.
TEST(ApostropheBreaks, ACompiledInHyphenatorHasItsLanguagesRule) {
  size_t compiledIn = 0;
  for (const LanguageEntry& entry : getLanguageEntries()) {
    if (!entry.builtIn) continue;
    EXPECT_EQ(entry.apostropheBreak, entry.builtIn->apostropheBreak()) << entry.cliName;
    ++compiledIn;
  }
  EXPECT_EQ(10u, compiledIn);
}
