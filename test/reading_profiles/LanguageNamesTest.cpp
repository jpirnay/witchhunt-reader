// LanguageNames: a profile's page writes the code of the language chosen there into the profile, where a book's own
// is compared with it by its main part.

#include <gtest/gtest.h>

#include <cstring>
#include <set>
#include <string>

#include "Epub/LanguageTag.h"
#include "LanguageNames.h"
#include "ReadingProfiles.h"

TEST(LanguageNames, EveryCodeCanBeAProfilesLanguage) {
  std::set<std::string> codes;
  for (const LanguageNames::Entry& entry : LanguageNames::all()) {
    EXPECT_TRUE(codes.insert(entry.code).second) << entry.code << " is there twice";
    EXPECT_EQ(language_tag::primaryOf(entry.code), entry.code);
    EXPECT_LE(std::strlen(entry.code), ReadingProfiles::kMaxLanguageBytes);
  }
  EXPECT_FALSE(codes.empty());
}

TEST(LanguageNames, NamesEveryLanguageApart) {
  std::set<std::string> names;
  for (const LanguageNames::Entry& entry : LanguageNames::all()) {
    EXPECT_STREQ(LanguageNames::languageName(entry.code), entry.name);
    EXPECT_STRNE(entry.name, "");
    EXPECT_TRUE(names.insert(entry.name).second) << entry.name << " is there twice";
  }
  EXPECT_STREQ(LanguageNames::languageName("zh"), "中文");
  EXPECT_STREQ(LanguageNames::languageName("de"), "Deutsch");
}

TEST(LanguageNames, AnUnknownLanguageIsItsCode) {
  EXPECT_STREQ(LanguageNames::languageName("yi"), "yi");
  EXPECT_STREQ(LanguageNames::languageName(""), "");
  EXPECT_STREQ(LanguageNames::languageName(nullptr), "");
}
