// What writeTxtHtml makes of plain text, through the real section build: any bytes lay out, a wrapped file's line
// breaks become a space or nothing by the script, the heading is a heading, and Chinese text gets its line-break rules.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#include "PipelineRunner.h"
#include "SyntheticBook.h"
#include "TxtToHtml.h"

namespace fs = std::filesystem;

namespace {

class StringPrint final : public Print {
 public:
  size_t write(const uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, const size_t size) override {
    text.append(reinterpret_cast<const char*>(data), size);
    return size;
  }
  std::string text;
};

struct Source {
  std::string text;
  size_t at = 0;
};

int readSource(void* ctx, uint8_t* buffer, const size_t size) {
  auto& source = *static_cast<Source*>(ctx);
  const size_t got = std::min(size, source.text.size() - source.at);
  source.text.copy(reinterpret_cast<char*>(buffer), got, source.at);
  source.at += got;
  return static_cast<int>(got);
}

struct Word {
  int x = 0;
  std::string text;
};
using Line = std::vector<Word>;

std::vector<Line> parseLines(const std::string& dump) {
  std::vector<Line> lines;
  std::istringstream in(dump);
  std::string row;
  while (std::getline(in, row)) {
    if (row.rfind("  LINE ", 0) == 0) {
      lines.emplace_back();
    } else if (row.rfind("   W ", 0) == 0 && !lines.empty()) {
      Word word;
      std::sscanf(row.c_str(), "   W x=%d", &word.x);
      const size_t t = row.find(" t=");
      if (t == std::string::npos) continue;
      word.text = row.substr(t + 3);
      lines.back().push_back(word);
    }
  }
  return lines;
}

std::string textOf(const Line& line) {
  std::string out;
  for (const Word& word : line) out += word.text;
  return out;
}

struct TxtHtmlLayout : testing::Test {
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_txt_html_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // `built` is whether the section build succeeded.
  std::vector<Line> layOut(const std::string& text, const TxtHtmlOptions& options, const std::string& language,
                           bool* built = nullptr) {
    Source source{text};
    StringPrint html;
    EXPECT_TRUE(writeTxtHtml(readSource, &source, options, html));
    const int book = books++;
    syntheticBookFromDocument(work, book, html.text, {}, language);
    std::ostringstream out;
    pipeline_harness::Profile profile;
    const bool ok = pipeline_harness::runAndDump((work / ("book" + std::to_string(book) + ".epub")).string(),
                                                 (work / ("dump" + std::to_string(book))).string(), profile, out);
    const bool clean = ok && out.str().find("ERROR") == std::string::npos;
    if (built != nullptr) {
      *built = clean;
    } else {
      EXPECT_TRUE(clean) << out.str();
    }
    return parseLines(out.str());
  }
};

constexpr TxtHtmlOptions kLines{TxtShape::Lines, false};
constexpr TxtHtmlOptions kTitled{TxtShape::Lines, true};
constexpr TxtHtmlOptions kWrapped{TxtShape::Wrapped, false};

TEST_F(TxtHtmlLayout, AnyBytesLayOut) {
  struct Case {
    const char* name;
    std::string text;
  };
  std::string everyByte;
  for (int i = 0; i < 256; ++i) everyByte.push_back(static_cast<char>(i));
  const Case cases[] = {
      {"a NUL", std::string("Alpha\0 bravo", 12)},
      {"C0 controls", "Alpha\x01\x02\x1F bravo"},
      {"bytes that are not UTF-8", "Alpha\xFF\xE9\x9B bravo"},
      {"GBK", "Alpha \xB5\xDA\xD2\xBB\xD5\xC2 bravo"},
      {"U+FFFE and U+FFFF", "Alpha \xEF\xBF\xBE\xEF\xBF\xBF bravo"},
      {"markup", "Alpha </p></body> <b & bravo"},
      {"every byte", "Alpha " + everyByte + " bravo"},
  };
  for (const Case& c : cases) {
    for (const TxtHtmlOptions& options : {kLines, kTitled, kWrapped}) {
      bool built = false;
      const auto lines = layOut(c.text, options, "en", &built);
      EXPECT_TRUE(built) << c.name;
      ASSERT_FALSE(lines.empty()) << c.name;
      EXPECT_EQ(textOf(lines.front()).rfind("Alpha", 0), 0U) << c.name;
      EXPECT_NE(textOf(lines.back()).find("bravo"), std::string::npos) << c.name;
    }
  }
}

TEST_F(TxtHtmlLayout, AWrappedLineBreakIsASpaceInLatinAndNothingInChinese) {
  const auto latin = layOut("Alpha\nbravo\n", kWrapped, "en");
  ASSERT_EQ(latin.size(), 1U);
  ASSERT_EQ(latin[0].size(), 2U);
  const auto spaced = layOut("Alpha bravo\n", kLines, "en");
  EXPECT_EQ(latin[0][1].x, spaced[0][1].x);

  const auto broken = layOut("山中\n下雨\n", kWrapped, "zh-Hant");
  const auto whole = layOut("山中下雨\n", kLines, "zh-Hant");
  ASSERT_EQ(broken.size(), 1U);
  ASSERT_EQ(whole.size(), 1U);
  EXPECT_EQ(textOf(broken[0]), "山中下雨");
  EXPECT_EQ(broken[0].back().x, whole[0].back().x);
}

TEST_F(TxtHtmlLayout, TheTitleIsAHeading) {
  const auto titled = layOut("第一章\n山中下雨\n", kTitled, "zh-Hant");
  const auto plain = layOut("第一章\n山中下雨\n", kLines, "zh-Hant");
  ASSERT_EQ(titled.size(), 2U);
  ASSERT_EQ(plain.size(), 2U);
  EXPECT_EQ(textOf(titled[0]), "第一章");
  EXPECT_GT(titled[0].front().x, plain[0].front().x) << "centred";
  EXPECT_EQ(titled[1].front().x, plain[1].front().x);
}

TEST_F(TxtHtmlLayout, ChineseLinesBreakByTheRules) {
  std::string text;
  for (int i = 0; i < 40; ++i) text += std::string("他說：「山中下雨").append(i % 5, 'a') + "。」她笑了，";
  const auto lines = layOut(text + "\n", kLines, "zh-Hant");
  ASSERT_GT(lines.size(), 5U);
  for (const Line& line : lines) {
    const std::string all = textOf(line);
    for (const char* mark : {"。", "，", "」", "："}) EXPECT_NE(all.rfind(mark, 0), 0U) << all;
    EXPECT_FALSE(all.ends_with("「")) << all;
  }
}

}  // namespace
