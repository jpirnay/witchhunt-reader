#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "components/DateFormat.h"

namespace {

constexpr DateFormat::Parts kDay{"Thu", 24, 12, "Dec", 2026};

std::string filled(const char* format, const DateFormat::Parts& parts = kDay, const size_t size = 48) {
  std::vector<char> out(size, 'x');
  DateFormat::fill(out.data(), size, format, parts);
  return out.data();
}

using Strings = std::map<std::string, std::string>;

Strings stringsOf(const std::filesystem::path& file) {
  Strings strings;
  std::ifstream in(file, std::ios::binary);
  for (std::string line; std::getline(in, line);) {
    const size_t colon = line.find(": \"");
    const size_t end = line.rfind('"');
    if (colon == std::string::npos || end < colon + 3) continue;
    strings[line.substr(0, colon)] = line.substr(colon + 3, end - colon - 3);
  }
  return strings;
}

size_t countOf(const std::string& text, const std::string& what) {
  size_t n = 0;
  for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++n;
  return n;
}

size_t longest(const Strings& strings, const std::string& prefix) {
  size_t most = 0;
  for (const auto& [key, value] : strings) {
    if (key.compare(0, prefix.size(), prefix) == 0) most = std::max(most, value.size());
  }
  return most;
}

}  // namespace

TEST(DateFormat, PutsThePartsWhereTheFormatNamesThem) {
  EXPECT_EQ(filled("{weekday} {d} {month}"), "Thu 24 Dec");
  EXPECT_EQ(filled("{weekday}, {d}.{m}.{year}"), "Thu, 24.12.2026");
  EXPECT_EQ(filled("{year}-{mm}-{dd}, {weekday}"), "2026-12-24, Thu");
}

TEST(DateFormat, TwoDigitsOnlyWhereTheFormatAsksForThem) {
  constexpr DateFormat::Parts newYear{"Fri", 1, 1, "Jan", 2027};
  EXPECT_EQ(filled("{weekday}, {d}.{m}.{year}", newYear), "Fri, 1.1.2027");
  EXPECT_EQ(filled("{weekday}, {dd}.{mm}.{year}", newYear), "Fri, 01.01.2027");
}

TEST(DateFormat, ANameItDoesNotKnowStaysAsText) {
  EXPECT_EQ(filled("{wekday} {d} %s {"), "{wekday} 24 %s {");
  EXPECT_EQ(filled("{{d}}"), "{24}");
  EXPECT_EQ(filled(""), "");
}

TEST(DateFormat, WhatDoesNotFitIsLeftOffAfterAWholeCharacter) {
  EXPECT_EQ(filled("{weekday} {d} {month}", kDay, 8), "Thu 24 ");
  EXPECT_EQ(filled("{weekday}", {"\xE5\x91\xA8\xE5\x9B\x9B", 1, 1, "", 0}, 6), "\xE5\x91\xA8");
  EXPECT_EQ(filled("{d}", kDay, 1), "");
}

// What a reader of the language sees for 24 December 2026, without and with the year.
TEST(DateFormat, TheLanguagesWriteTheirOwnShortDate) {
  const struct {
    const char* file;
    const char* thisYear;
    const char* withYear;
  } cases[] = {
      {"english", "Thu 24 Dec", "Thu 24 Dec 2026"},      {"german", "Do, 24.12.", "Do, 24.12.2026"},
      {"french", "Jeu 24/12", "Jeu 24/12/2026"},         {"dutch", "Do 24-12", "Do 24-12-2026"},
      {"swedish", "Tor 24/12", "Tor, 2026-12-24"},       {"lithuanian", "12-24, Kt", "2026-12-24, Kt"},
      {"hungarian", "12. 24., Cs", "2026. 12. 24., Cs"}, {"polish", "Czw, 24.12", "Czw, 24.12.2026"},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.file);
    const Strings strings = stringsOf(std::filesystem::path(TRANSLATIONS_DIR) / (std::string(c.file) + ".yaml"));
    const DateFormat::Parts day{strings.at("STR_WEATHER_DAY_THU").c_str(), 24, 12,
                                strings.at("STR_WEATHER_MONTH_DEC").c_str(), 2026};
    EXPECT_EQ(filled(strings.at("STR_DATE_FORMAT").c_str(), day), c.thisYear);
    EXPECT_EQ(filled(strings.at("STR_DATE_FORMAT_YEAR").c_str(), day), c.withYear);
  }
}

// Every language names each part once, and its longest date fits the callers' 48 bytes.
TEST(DateFormat, EveryTranslationNamesItsPartsAndFits) {
  int languages = 0;
  for (const auto& entry : std::filesystem::directory_iterator(TRANSLATIONS_DIR)) {
    if (entry.path().extension() != ".yaml") continue;
    ++languages;
    SCOPED_TRACE(entry.path().filename().string());
    const Strings strings = stringsOf(entry.path());
    const std::string weekday(longest(strings, "STR_WEATHER_DAY_"), 'w');
    const std::string month(longest(strings, "STR_WEATHER_MONTH_"), 'm');
    ASSERT_FALSE(weekday.empty());
    ASSERT_FALSE(month.empty());
    for (const char* key : {"STR_DATE_FORMAT", "STR_DATE_FORMAT_YEAR"}) {
      SCOPED_TRACE(key);
      ASSERT_EQ(strings.count(key), 1u);
      const std::string& format = strings.at(key);
      const bool withYear = std::string(key) == "STR_DATE_FORMAT_YEAR";
      EXPECT_EQ(countOf(format, "{weekday}"), 1u);
      EXPECT_EQ(countOf(format, "{d}") + countOf(format, "{dd}"), 1u);
      EXPECT_EQ(countOf(format, "{m}") + countOf(format, "{mm}") + countOf(format, "{month}"), 1u);
      EXPECT_EQ(countOf(format, "{year}"), withYear ? 1u : 0u);
      EXPECT_EQ(countOf(format, "{"), withYear ? 4u : 3u);
      const DateFormat::Parts widest{weekday.c_str(), 28, 12, month.c_str(), 2026};
      EXPECT_EQ(filled(format.c_str(), widest), filled(format.c_str(), widest, 200));
    }
  }
  EXPECT_GE(languages, 32);
}
