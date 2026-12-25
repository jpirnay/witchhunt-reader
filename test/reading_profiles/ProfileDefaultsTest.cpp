// ProfileDefaults: what a reading profile is the default for, as its page and the list of profiles name it, and the
// choice of a language.

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "LanguageNames.h"
#include "ProfileDefaults.h"

namespace {
using DefaultFor = ProfileDefaults::DefaultFor;
using FileType = DefaultFor::FileType;

std::vector<std::string> textsOf(const std::vector<DefaultFor>& options) {
  std::vector<std::string> texts;
  for (const DefaultFor& option : options) texts.push_back(ProfileDefaults::languageText(option));
  return texts;
}

size_t indexOf(const std::vector<std::string>& texts, const std::string& text) {
  EXPECT_EQ(std::count(texts.begin(), texts.end(), text), 1) << text;
  return static_cast<size_t>(std::find(texts.begin(), texts.end(), text) - texts.begin());
}
}  // namespace

TEST(ProfileDefaults, NamesTheWholeCondition) {
  EXPECT_EQ(ProfileDefaults::conditionText({}), "");
  EXPECT_EQ(ProfileDefaults::conditionText({FileType::Epub, "", false}), "Default for EPUB");
  EXPECT_EQ(ProfileDefaults::conditionText({FileType::Txt, "", false}), "Default for TXT");
  EXPECT_EQ(ProfileDefaults::conditionText({FileType::Any, "zh", false}), "Default for 中文");
  EXPECT_EQ(ProfileDefaults::conditionText({FileType::Any, "zh", true}), "Default for 中文, right to left");
  EXPECT_EQ(ProfileDefaults::conditionText({FileType::Markdown, "zh", false}), "Default for Markdown, 中文");
  EXPECT_EQ(ProfileDefaults::conditionText({FileType::Epub, "ja", true}), "Default for EPUB, 日本語, right to left");
  EXPECT_EQ(ProfileDefaults::conditionText({FileType::Any, "yi", false}), "Default for yi");
}

TEST(ProfileDefaults, NamesTheLanguageAlone) {
  EXPECT_EQ(ProfileDefaults::languageText({FileType::Markdown, "", false}), "None");
  EXPECT_EQ(ProfileDefaults::languageText({FileType::Markdown, "de", false}), "Deutsch");
}

TEST(ProfileDefaults, OffersNoneThenEveryLanguage) {
  const std::vector<std::string> texts = textsOf(ProfileDefaults::languageOptions({}));
  EXPECT_EQ(texts.front(), "None");
  size_t previous = 0;
  for (const LanguageNames::Entry& language : LanguageNames::all()) {
    const size_t at = indexOf(texts, language.name);
    EXPECT_GT(at, previous) << language.name << " is out of the table's order";
    previous = at;
  }
}

TEST(ProfileDefaults, OnlyALanguageThatCanStandInColumnsHasALineForItsRightToLeftBooks) {
  const auto options = ProfileDefaults::languageOptions({});
  std::string found;
  for (size_t i = 0; i < options.size(); ++i) {
    if (!options[i].rightToLeft) continue;
    found += options[i].language + " ";
    EXPECT_EQ(options[i - 1].language, options[i].language) << "right after the language itself";
  }
  EXPECT_EQ(found, "zh ja ko ");
}

// The list opens on the choice there is, and picking a line changes the language only.
TEST(ProfileDefaults, WhatAProfileHasIsAmongTheOptionsAndTheFileTypeStays) {
  for (const DefaultFor& present : {DefaultFor{}, DefaultFor{FileType::Markdown, "", false},
                                    DefaultFor{FileType::Any, "zh", false}, DefaultFor{FileType::Txt, "zh", true},
                                    DefaultFor{FileType::Any, "yi", false}, DefaultFor{FileType::Epub, "de", true}}) {
    const auto options = ProfileDefaults::languageOptions(present);
    EXPECT_EQ(std::count(options.begin(), options.end(), present), 1) << present.language;
    for (const DefaultFor& option : options) EXPECT_EQ(option.fileType, present.fileType);
    EXPECT_EQ(options.front(), (DefaultFor{present.fileType, "", false})) << "None takes the direction away too";
  }
}

TEST(ProfileDefaults, ALanguageThatIsNotOfferedIsShownByItsCodeFirst) {
  const auto known = ProfileDefaults::languageOptions({});
  const auto texts = textsOf(ProfileDefaults::languageOptions({FileType::Any, "yi", true}));
  EXPECT_EQ(texts[1], "yi, right to left");
  EXPECT_EQ(texts.size(), known.size() + 1);
  EXPECT_EQ(texts.size(), ProfileDefaults::mostLanguageOptions()) << "what the page asks the heap for";
}

TEST(ProfileDefaults, APageHasSomethingToWriteOnlyWhereItsProfileSaysOtherwise) {
  ReadingProfile stored;
  stored.defaultFor = {FileType::Markdown, "zh", false};
  EXPECT_FALSE(ProfileDefaults::unsaved(&stored, {FileType::Markdown, "zh", false}));
  EXPECT_TRUE(ProfileDefaults::unsaved(&stored, {FileType::Any, "zh", false}));
  EXPECT_TRUE(ProfileDefaults::unsaved(&stored, {FileType::Markdown, "", false}));
  EXPECT_TRUE(ProfileDefaults::unsaved(&stored, {FileType::Markdown, "zh", true}));
  EXPECT_TRUE(ProfileDefaults::unsaved(&stored, {})) << "taking the default away is a change too";
  EXPECT_FALSE(ProfileDefaults::unsaved(nullptr, {FileType::Markdown, "zh", false})) << "deleted";
}
