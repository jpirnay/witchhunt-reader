// Words joined without a break that are wider together than the line.
//
//   <p>It&nbsp;was&nbsp;the&nbsp;best&nbsp;of&nbsp;times,&nbsp;it&nbsp;was&nbsp;the&nbsp;worst</p>
//
// Text pasted from a word processor can hold a no-break space between all its words. No line has a break in it then,
// and both line breakers fell back to one token a line: every word stood on a line of its own, and every space made an
// empty one. The same went for one long word set in several styles (<b>super</b><i>cali</i>...).
//
// What has to hold:
//   1. A group wider than the line fills its lines, broken after a space where it has one.
//   2. No line is empty, and nothing of the text is lost.
//   3. A group that fits stays whole, on the next line if need be.
#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

struct NoBreakGroup : testing::TestWithParam<bool> {  // the parameter: hyphenation
  fs::path work;
  int books = 0;

  void SetUp() override {
    // The test's name ends in "/On" or "/Off": a folder of its own for each.
    work = hostTempDir() / "epub_nobreak" / testing::UnitTest::GetInstance()->current_test_info()->name();
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // The lines of the chapter's text, each token as it is stored; a line's tokens joined without anything between.
  std::vector<std::string> lines(const std::string& body, const uint16_t width = 300) {
    auto epub = syntheticBook(work, books++, body);
    Section::BuildParams params;
    params.viewportWidth = width;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.hyphenationEnabled = GetParam();
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    std::vector<std::string> out;
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const auto& el : page->elements) {
        if (el->getTag() != TAG_PageLine) continue;
        const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
        std::string line;
        for (uint16_t w = 0; w < block.wordCount(); ++w) line += block.wordText(w);
        out.push_back(line);
      }
    }
    return out;
  }
};

std::string joined(const std::vector<std::string>& lines) {
  std::string all;
  for (const auto& line : lines) all += line;
  return all;
}

int wordsIn(const std::string& line) {
  int words = 0;
  bool in = false;
  for (const char c : line) {
    if (c != ' ' && !in) ++words;
    in = c != ' ';
  }
  return words;
}

}  // namespace

TEST_P(NoBreakGroup, AGroupWiderThanTheLineFillsItsLines) {
  std::string body = "<p>";
  std::string text;
  for (int i = 0; i < 24; ++i) {
    body += std::string(i ? "&#160;" : "") + "wor" + static_cast<char>('a' + i);
    text += std::string(i ? " " : "") + "wor" + static_cast<char>('a' + i);
  }
  const auto out = lines(body + "</p>");
  EXPECT_EQ(joined(out), text);
  ASSERT_GE(out.size(), 3u);
  EXPECT_LE(out.size(), 6u);
  for (size_t i = 0; i < out.size(); ++i) {
    EXPECT_NE(out[i].front(), ' ') << "line " << i << " starts with the space";
    if (i + 1 < out.size()) EXPECT_GE(wordsIn(out[i]), 4) << "line " << i << ": " << out[i];
  }
}

TEST_P(NoBreakGroup, AWordInManyStylesFillsItsLines) {
  std::string body = "<p>";
  std::string text;
  for (int i = 0; i < 24; ++i) {
    const std::string part = std::string("xq") + static_cast<char>('a' + i) + "z";
    body += (i % 2 ? "<b>" : "<i>") + part + (i % 2 ? "</b>" : "</i>");
    text += part;
  }
  const auto out = lines(body + "</p>");
  EXPECT_EQ(joined(out), text);
  ASSERT_GE(out.size(), 3u);
  EXPECT_LE(out.size(), 6u);
}

TEST_P(NoBreakGroup, AGroupThatFitsStaysWhole) {
  const auto out = lines("<p>aaaa bbbb cccc dddd eeee ffff gggg hhhh iiii Mr.&#160;J.&#160;Smith jjjj kkkk</p>", 200);
  int whole = 0;
  for (const auto& line : out) whole += line.find("Mr. J. Smith") != std::string::npos;
  EXPECT_EQ(whole, 1);
}

INSTANTIATE_TEST_SUITE_P(Hyphenation, NoBreakGroup, testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) { return info.param ? "On" : "Off"; });
