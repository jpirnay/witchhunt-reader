#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "HyphenationCommon.h"

class LanguageHyphenator;

class Hyphenator {
 public:
  struct BreakInfo {
    size_t byteOffset;            // Byte position inside the UTF-8 word where a break may occur.
    bool requiresInsertedHyphen;  // true = a visible '-' must be rendered at the break (pattern/fallback breaks).
                                  // false = break occurs at an existing visible separator boundary
                                  //         (explicit '-', or an apostrophe in a language that shows none there).
  };

  // Returns byte offsets where the word may be hyphenated.
  //
  // Break sources (in priority order):
  //   1. Soft hyphens (U+00AD). A word that holds one between two letters breaks there and after its other hyphens,
  //      and nowhere else, as CSS has it (CSS Text 3, 6.1): who wrote it said where the word divides. Nor are the
  //      parts between them words the patterns know: "spre|chen" came out as "sp-re-chen".
  //   2. Hyphens the word is written with (e.g. '-').
  //      When found, language patterns are additionally run on each alphabetic segment
  //      between separators so compound words can break within their parts.
  //      Example: "US-Satellitensystems" yields breaks after "US-" (no inserted hyphen)
  //               plus pattern breaks inside "Satellitensystems" (Sa|tel|li|ten|sys|tems).
  //   3. Apostrophe contractions between letters (e.g. all'improvviso).
  //      Liang patterns are run per alphabetic segment around apostrophes.
  //      A direct break at the apostrophe boundary is allowed only when the left
  //      segment has at least 3 letters and the right segment has at least 3 letters,
  //      avoiding short clitics (e.g. l', d') and contraction tails (e.g. 've, 're, 'll).
  //      The language says whether there is one and whether it shows a hyphen (ApostropheBreak).
  //   4. Language-specific Liang patterns (e.g. German de_patterns).
  //      Example: "Quadratkilometer" -> Qua|drat|ki|lo|me|ter.
  //   5. Fallback every-N-chars splitting (only when includeFallback is true AND no
  //      pattern breaks were found). Used as a last resort to prevent a single oversized
  //      word from overflowing the page width.
  static std::vector<BreakInfo> breakOffsets(const std::string& word, bool includeFallback);

  // Whether a word's soft hyphens say where it breaks, or are passed over: for a line so narrow that the word fits it
  // at none of them, where its language's breaks are better than a cut anywhere.
  enum class SoftHyphens : uint8_t { Bind, PassedOver };

  // breakOffsets' working memory: the word's code points, the language's break indexes and the breaks found. A layout
  // keeps one (ParsedText::LayoutScratch) and hands it to every word it hyphenates, so a word costs no allocations
  // once these have grown to the longest word so far.
  struct Scratch {
    std::vector<CodepointInfo> cps;
    std::vector<size_t> indexes;
    std::vector<BreakInfo> breaks;
    // Gives every buffer back (swap: shrink_to_fit frees nothing under -fno-exceptions).
    void release();
    // Keeps the buffers while they hold a word of up to kKeptCodepoints, and gives them back once a longer one grew
    // them: a long token's buffers would otherwise stay for the rest of the pass, beside the lines it lays out.
    static constexpr size_t kKeptCodepoints = 16;
    void trim() {
      if (cps.capacity() > kKeptCodepoints || indexes.capacity() > kKeptCodepoints ||
          breaks.capacity() > kKeptCodepoints) {
        release();
      }
    }
  };
  // The same, in `scratch`: the breaks are left in scratch.breaks (cleared first).
  static void breakOffsets(const std::string& word, bool includeFallback, Scratch& scratch,
                           SoftHyphens softHyphens = SoftHyphens::Bind);

  // Where a line may end inside the Myanmar text of `word`, in ascending order, none drawing a hyphen: between two
  // syllables of a run, where the fallback's rule allows a cut (myanmar::breakAllowed), whatever the hyphenation
  // setting. Burmese writes no spaces between words, so a phrase is split at a line end as a Hangul word is
  // (the Myanmar design's PR 3). Empty for a word without Myanmar text, and between Myanmar and another script.
  static std::vector<BreakInfo> myanmarLineEndBreaks(const std::string& word);

  // Where `word` may be cut when nothing else lets it fit a line: between any two of its code points but inside an
  // Indic syllable, an Arabic cluster or a Myanmar syllable (the fallback's rule), none drawing a hyphen. A token of
  // text that keeps its spaces (CSS white-space: pre) is cut here, as CSS's overflow-wrap cuts, not at its syllables.
  static std::vector<BreakInfo> anywhereBreaks(const std::string& word);

  // Provide a publication-level language hint (e.g. "en", "en-US", "ru") used to select hyphenation rules.
  static void setPreferredLanguage(const std::string& lang);

  // The patterns for a language tag ("en", "en-US", "eng"), null when the language has none. The book's
  // TypographyProfile holds this, and the section build installs it with setLanguageHyphenator().
  static const LanguageHyphenator* forLanguage(const std::string& lang);
  // The code of the language a tag hyphenates by ("de" for "de-AT" or "ger"), whether or not its patterns are
  // available; null when the firmware does not hyphenate the language. Names its pack (hyph-<code>.cphyph).
  static const char* languageCode(const std::string& lang);
  // The patterns' part of a section's cache key for a book in this language (hyphenationLayoutKey in
  // LanguageRegistry.h): 0 for the patterns the image carried before packs. 0 with hyphenation off, without asking
  // the pack provider (which maps the trie on the X3 and X4): such a layout keeps its key whatever pack is installed.
  static uint32_t layoutKey(const std::string& lang, bool hyphenationEnabled);
  static void setLanguageHyphenator(const LanguageHyphenator* hyphenator) { cachedHyphenator_ = hyphenator; }
  // The patterns breakOffsets() uses now: the last installed, null when none is.
  static const LanguageHyphenator* languageHyphenator() { return cachedHyphenator_; }

 private:
  static const LanguageHyphenator* cachedHyphenator_;
};

// Installs a language's patterns for a layout that is not a section build, and puts back the ones it found. Without
// it such a layout hyphenates by whatever book the last section build was for, or by nothing when no build has run
// since boot.
class ScopedLanguageHyphenator {
 public:
  explicit ScopedLanguageHyphenator(const LanguageHyphenator* hyphenator)
      : previous_(Hyphenator::languageHyphenator()) {
    Hyphenator::setLanguageHyphenator(hyphenator);
  }
  ~ScopedLanguageHyphenator() { Hyphenator::setLanguageHyphenator(previous_); }
  ScopedLanguageHyphenator(const ScopedLanguageHyphenator&) = delete;
  ScopedLanguageHyphenator& operator=(const ScopedLanguageHyphenator&) = delete;

 private:
  const LanguageHyphenator* previous_;
};