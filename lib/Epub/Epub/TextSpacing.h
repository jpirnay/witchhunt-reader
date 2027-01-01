#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>

// The reader's Word Spacing and Character Spacing. Both are stored as a step, and the steps cannot be renumbered once
// released. The two settings, their ranges and their keys are CrossInk's (https://github.com/uxjulia/CrossInk).

namespace text_spacing_detail {
// The width of a space between two words, in percent of the font's own.
constexpr uint8_t kWordPercents[] = {60, 70, 80, 90, 100, 125, 150, 175, 200};
constexpr const char* const kWordLabels[] = {"60%", "70%", "80%", "90%", "100%", "125%", "150%", "175%", "200%"};
// What goes between two letters, in hundredths of an em.
constexpr int8_t kLetterHundredths[] = {-10, -8, -6, -4, -2, 0, 2, 4, 6, 8, 10};
constexpr const char* const kLetterLabels[] = {"-0.10 em", "-0.08 em", "-0.06 em", "-0.04 em", "-0.02 em", "0",
                                               "+0.02 em", "+0.04 em", "+0.06 em", "+0.08 em", "+0.10 em"};
static_assert(std::size(kWordPercents) == std::size(kWordLabels) &&
              std::size(kLetterHundredths) == std::size(kLetterLabels));
}  // namespace text_spacing_detail

constexpr uint8_t kWordSpacingSteps = std::size(text_spacing_detail::kWordPercents);
constexpr uint8_t kLetterSpacingSteps = std::size(text_spacing_detail::kLetterHundredths);
// The font's own spaces, and no space between letters: the text as it is without the two settings.
constexpr uint8_t kDefaultWordSpacingStep = 4;
constexpr uint8_t kDefaultLetterSpacingStep = 5;
static_assert(text_spacing_detail::kWordPercents[kDefaultWordSpacingStep] == 100 &&
              text_spacing_detail::kLetterHundredths[kDefaultLetterSpacingStep] == 0);

// A step's label: a number, which reads the same in every language. Null past the last.
inline const char* wordSpacingLabel(const uint8_t step) {
  return step < kWordSpacingSteps ? text_spacing_detail::kWordLabels[step] : nullptr;
}
inline const char* letterSpacingLabel(const uint8_t step) {
  return step < kLetterSpacingSteps ? text_spacing_detail::kLetterLabels[step] : nullptr;
}

// What the two settings mean for a text.
struct TextSpacing {
  uint8_t wordPercent = 100;
  int8_t letterHundredths = 0;  // of an em (GfxRenderer::letterSpacingFP)

  // Of two stored steps; one out of range is the default.
  static constexpr TextSpacing ofSteps(const uint8_t word, const uint8_t letter) {
    using namespace text_spacing_detail;
    return {kWordPercents[word < kWordSpacingSteps ? word : kDefaultWordSpacingStep],
            kLetterHundredths[letter < kLetterSpacingSteps ? letter : kDefaultLetterSpacingStep]};
  }

  constexpr bool isDefault() const { return wordPercent == 100 && letterHundredths == 0; }

  // The gap between two words in the fixed point of both arguments: the font's space `spaceFP` at its percentage, with
  // the letter spacing of its two sides, `lettersFP` together. The closest settings of both would leave no gap: half of
  // the font's space always stays, or two words read as one (on the Picco's panel a third was too little).
  constexpr int32_t gapFP(const int32_t spaceFP, const int32_t lettersFP) const {
    return std::max(spaceFP * wordPercent / 100 + lettersFP, spaceFP / 2);
  }
  bool operator==(const TextSpacing&) const = default;
};
