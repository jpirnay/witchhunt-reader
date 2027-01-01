// The marker an ordered list's items carry.
//
//   <ol style="list-style-type: lower-alpha"><li>One</li><li>Two</li></ol>    a. One   b. Two
//
// Every ordered list was numbered 1. 2. 3., whatever the book asked for. Its text then refers to an item "(b)" the page
// calls "2.", and the levels of an outline cannot be told apart.
//
// What has to hold:
//   1. list-style-type decimal, lower/upper-alpha (and -latin), lower/upper-roman, and <ol type="a|A|i|I|1">. The CSS
//      wins over the attribute, an item's own CSS over its list's.
//   2. none takes the marker off, on the list or on the item; a more specific rule brings it back.
//   3. Letters go on after z (aa, ab); a number Roman numerals or letters cannot write stays a number.
//   4. start and value take any whole number, 0 and below included.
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

using Words = std::vector<std::string>;

struct ListMarkerFixture : testing::Test {
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = hostTempDir() /
           (std::string("epub_listmarker_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // The first word of every line of a chapter whose items are one letter long: the marker, or the item without one.
  Words firstWords(const std::string& body, const std::string& css = "") {
    const std::string doc =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C"
        "</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n" +
        body + "\n</body></html>\n";
    auto epub = syntheticBookFromDocument(work, books++, doc, {{"style.css", "text/css", css + "\np { margin: 0 }\n"}});
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    Words out;
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const auto& el : page->elements) {
        if (el->getTag() != TAG_PageLine) continue;
        const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
        if (block.wordCount() > 0) out.push_back(block.wordText(0));
      }
    }
    return out;
  }
};

const std::string kThree = "<li>X</li><li>X</li><li>X</li>";
const std::string kBullet = "\xe2\x80\xa2";

}  // namespace

TEST_F(ListMarkerFixture, TheListsStyleNumbersItsItems) {
  const auto styled = [this](const char* type) {
    return firstWords("<ol class=\"l\">" + kThree + "</ol>", std::string(".l { list-style-type: ") + type + "; }");
  };
  EXPECT_EQ(styled("decimal"), (Words{"1.", "2.", "3."}));
  EXPECT_EQ(styled("lower-alpha"), (Words{"a.", "b.", "c."}));
  EXPECT_EQ(styled("lower-latin"), (Words{"a.", "b.", "c."}));
  EXPECT_EQ(styled("upper-alpha"), (Words{"A.", "B.", "C."}));
  EXPECT_EQ(styled("upper-latin"), (Words{"A.", "B.", "C."}));
  EXPECT_EQ(styled("lower-roman"), (Words{"i.", "ii.", "iii."}));
  EXPECT_EQ(styled("upper-roman"), (Words{"I.", "II.", "III."}));
  EXPECT_EQ(styled("disc"), (Words{kBullet, kBullet, kBullet}));
  EXPECT_EQ(styled("none"), (Words{"X", "X", "X"}));
  EXPECT_EQ(styled("somethingelse"), (Words{"1.", "2.", "3."}));
}

TEST_F(ListMarkerFixture, TheShorthandAndTheTypeAttribute) {
  EXPECT_EQ(firstWords("<ol style=\"list-style: lower-roman inside\">" + kThree + "</ol>"),
            (Words{"i.", "ii.", "iii."}));
  EXPECT_EQ(firstWords("<ul style=\"list-style: outside none\">" + kThree + "</ul>"), (Words{"X", "X", "X"}));
  EXPECT_EQ(firstWords("<ol type=\"a\">" + kThree + "</ol>"), (Words{"a.", "b.", "c."}));
  EXPECT_EQ(firstWords("<ol type=\"A\">" + kThree + "</ol>"), (Words{"A.", "B.", "C."}));
  EXPECT_EQ(firstWords("<ol type=\"i\">" + kThree + "</ol>"), (Words{"i.", "ii.", "iii."}));
  EXPECT_EQ(firstWords("<ol type=\"I\">" + kThree + "</ol>"), (Words{"I.", "II.", "III."}));
  EXPECT_EQ(firstWords("<ol type=\"1\">" + kThree + "</ol>"), (Words{"1.", "2.", "3."}));
  EXPECT_EQ(firstWords("<ol type=\"a\" style=\"list-style-type: upper-roman\">" + kThree + "</ol>"),
            (Words{"I.", "II.", "III."}));
}

TEST_F(ListMarkerFixture, AnItemsOwnStyleAndANestedList) {
  EXPECT_EQ(firstWords("<ul>" + kThree + "</ul>", "li { list-style-type: none; }"), (Words{"X", "X", "X"}));
  EXPECT_EQ(firstWords("<ol class=\"a\">" + kThree + "</ol>",
                       "ol { list-style: none; }\nol.a { list-style-type: lower-alpha; }"),
            (Words{"a.", "b.", "c."}));
  EXPECT_EQ(firstWords("<ol class=\"a\"><li>X<ol>" + kThree + "</ol></li><li>X</li></ol>",
                       ".a { list-style-type: upper-alpha; }"),
            (Words{"A.", "1.", "2.", "3.", "B."}));
  // A numbered style on a <ul>.
  EXPECT_EQ(firstWords("<ul class=\"n\">" + kThree + "</ul>", ".n { list-style-type: decimal; }"),
            (Words{"1.", "2.", "3."}));
}

TEST_F(ListMarkerFixture, FarAndUnwritableNumbers) {
  const auto from = [this](const char* start, const char* type) {
    return firstWords(std::string("<ol start=\"") + start + "\" type=\"" + type + "\"><li>X</li><li>X</li></ol>");
  };
  EXPECT_EQ(from("26", "a"), (Words{"z.", "aa."}));
  EXPECT_EQ(from("702", "A"), (Words{"ZZ.", "AAA."}));
  EXPECT_EQ(from("1994", "I"), (Words{"MCMXCIV.", "MCMXCV."}));
  EXPECT_EQ(from("3888", "i"), (Words{"mmmdccclxxxviii.", "mmmdccclxxxix."}));
  EXPECT_EQ(from("3999", "i"), (Words{"mmmcmxcix.", "4000."}));
  EXPECT_EQ(from("0", "a"), (Words{"0.", "a."}));
  EXPECT_EQ(from("0", "1"), (Words{"0.", "1."}));
  EXPECT_EQ(from("-1", "1"), (Words{"-1.", "0."}));
  EXPECT_EQ(from("x", "1"), (Words{"1.", "2."}));
  EXPECT_EQ(firstWords("<ol><li>X</li><li value=\"7\">X</li><li>X</li><li value=\"0\">X</li></ol>"),
            (Words{"1.", "7.", "8.", "0."}));
}
