// The reader's Paragraph Indent through the real pipeline: which blocks take the setting and which keep the book's
// first line. Built by the parser and laid out by ParsedText, read back from the section files. The host stub's font
// has an 18 px ascender, which is the em a paragraph indent is measured in (0.5 em = 9 px, 2 em = 36 px), and 16 px CJK
// characters, the em of the CJK grid.
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "Epub/ParagraphIndent.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "StoredZipWriter.h"

namespace fs = std::filesystem;

namespace {

constexpr uint8_t kBooksStyle = static_cast<uint8_t>(ParagraphIndent::FromBook);
constexpr uint8_t kNone = static_cast<uint8_t>(ParagraphIndent::None);
constexpr uint8_t kHalfEm = static_cast<uint8_t>(ParagraphIndent::HalfEm);
constexpr uint8_t kOneEm = static_cast<uint8_t>(ParagraphIndent::OneEm);
constexpr uint8_t kOneAndHalfEm = static_cast<uint8_t>(ParagraphIndent::OneAndHalfEm);
constexpr uint8_t kTwoEm = static_cast<uint8_t>(ParagraphIndent::TwoEm);
constexpr uint8_t kAllSettings[] = {kNone, kHalfEm, kOneEm, kOneAndHalfEm, kTwoEm, kBooksStyle};

struct Word {
  int x = 0;
  std::string text;
};
struct Line {
  int x = 0;
  std::vector<Word> words;
};

// Every text line of the dump in order, page lines ("LINE") and table cell lines ("LN") alike.
std::vector<Line> parseLines(const std::string& dump) {
  std::vector<Line> lines;
  std::istringstream in(dump);
  std::string row;
  while (std::getline(in, row)) {
    if (row.rfind("  LINE ", 0) == 0) {
      Line line;
      int y = 0;
      std::sscanf(row.c_str(), "  LINE y=%d x=%d", &y, &line.x);
      lines.push_back(line);
    } else if (row.rfind("     LN ", 0) == 0) {
      lines.emplace_back();
    } else if ((row.rfind("   W ", 0) == 0 || row.rfind("      W ", 0) == 0) && !lines.empty()) {
      Word word;
      std::sscanf(row.c_str() + row.find("W x="), "W x=%d", &word.x);
      const size_t t = row.find(" t=");
      if (t == std::string::npos) continue;
      word.text = row.substr(t + 3);
      lines.back().words.push_back(word);
    }
  }
  return lines;
}

// The x of `text` as the first word of a line; INT_MIN when no line starts with it.
int firstWordX(const std::vector<Line>& lines, const std::string& text) {
  for (const Line& line : lines) {
    if (!line.words.empty() && line.words.front().text == text) return line.words.front().x;
  }
  ADD_FAILURE() << "no line starts with \"" << text << "\"";
  return INT32_MIN;
}

// The x of `text` wherever it is on a line.
int wordX(const std::vector<Line>& lines, const std::string& text) {
  for (const Line& line : lines) {
    for (const Word& word : line.words) {
      if (word.text == text) return word.x;
    }
  }
  ADD_FAILURE() << "no word \"" << text << "\"";
  return INT32_MIN;
}

constexpr const char* kBaseCss = "body { margin: 0; padding: 0 } p { margin: 0 }\n";

struct ParagraphIndentLayout : testing::Test {
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_paragraph_indent_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  std::string writeBook(const std::string& css, const std::string& body, const std::string& language = "en") {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile "
            "full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");
    zip.add("content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\">\n<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
            "<dc:identifier id=\"id\">pi</dc:identifier><dc:title>PI</dc:title><dc:language>" +
                language +
                "</dc:language></metadata>\n<manifest>\n<item id=\"c\" href=\"chapter.xhtml\" "
                "media-type=\"application/xhtml+xml\"/>\n<item id=\"s\" href=\"style.css\" media-type=\"text/css\"/>\n"
                "</manifest>\n<spine><itemref idref=\"c\"/></spine>\n</package>\n");
    zip.add("chapter.xhtml",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head>"
            "<title>C</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n" +
                body + "\n</body></html>\n");
    zip.add("style.css", std::string(kBaseCss) + css);
    const fs::path path = work / ("book" + std::to_string(books++) + ".epub");
    zip.write(path.string());
    return path.string();
  }

  std::vector<Line> layOut(const std::string& path, const pipeline_harness::Profile& profile) {
    std::ostringstream out;
    const std::string cache = path + ".cache" + std::to_string(books++);
    EXPECT_TRUE(pipeline_harness::runAndDump(path, cache, profile, out)) << out.str();
    return parseLines(out.str());
  }

  static pipeline_harness::Profile profile(const uint8_t indent, const bool extraParagraphSpacing = false) {
    pipeline_harness::Profile p;
    p.paragraphIndent = indent;
    p.extraParagraphSpacing = extraParagraphSpacing;
    return p;
  }

  // The first-line x of the paragraph starting with `first`, under each setting in kAllSettings order.
  std::vector<int> underEverySetting(const std::string& path, const std::string& first,
                                     pipeline_harness::Profile base = {}) {
    std::vector<int> xs;
    for (const uint8_t indent : kAllSettings) {
      base.paragraphIndent = indent;
      xs.push_back(firstWordX(layOut(path, base), first));
    }
    return xs;
  }

  // Where each list item's marker starts, in reading order.
  std::vector<int> markersAt(const std::string& path, const pipeline_harness::Profile& profile) {
    std::vector<int> xs;
    for (const Line& line : layOut(path, profile)) {
      if (!line.words.empty() && line.words.front().text == "\xE2\x80\xA2") xs.push_back(line.words.front().x);
    }
    return xs;
  }

  // The section files a build under `profile` leaves, by name (<spine>_<property hash>.bin).
  std::set<std::string> sectionFiles(const pipeline_harness::Profile& profile) {
    const std::string path = writeBook("", "<p>Alpha</p>");
    std::ostringstream out;
    const std::string cache = path + ".cache";
    EXPECT_TRUE(pipeline_harness::runAndDump(path, cache, profile, out)) << out.str();
    const std::regex name("[0-9]+_[0-9a-f]{8}\\.bin");
    std::set<std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(cache)) {
      const std::string file = entry.path().filename().string();
      if (std::regex_match(file, name)) files.insert(file);
    }
    return files;
  }
};

// --- body paragraphs: the setting's ---------------------------------------------------------------------------------

TEST_F(ParagraphIndentLayout, AParagraphWithoutAnIndentOfItsOwnTakesTheSetting) {
  const std::string path = writeBook("", "<p>Alpha bravo.</p>");
  // None, 0.5 em, 1 em, 1.5 em, 2 em, then Book's Style: one em, as before the setting.
  EXPECT_EQ(underEverySetting(path, "Alpha"), (std::vector<int>{0, 9, 18, 27, 36, 18}));
}

TEST_F(ParagraphIndentLayout, ExtraParagraphSpacingDoesNotStopTheSetting) {
  const std::string path = writeBook("", "<p>Alpha bravo.</p>");
  pipeline_harness::Profile spaced;
  spaced.extraParagraphSpacing = true;
  // Book's Style indents nothing with the spacing on; a fixed step still does.
  EXPECT_EQ(underEverySetting(path, "Alpha", spaced), (std::vector<int>{0, 9, 18, 27, 36, 0}));
}

TEST_F(ParagraphIndentLayout, TheSettingReplacesTheBooksPositiveIndent) {
  const std::string path = writeBook("p { text-indent: 2.5em }", "<p>Alpha bravo.</p>");
  EXPECT_EQ(underEverySetting(path, "Alpha"), (std::vector<int>{0, 9, 18, 27, 36, 45}));
}

TEST_F(ParagraphIndentLayout, TheSettingReplacesTheBooksZeroIndent) {
  const std::string path = writeBook("p { text-indent: 0 }", "<p>Alpha bravo.</p>");
  EXPECT_EQ(underEverySetting(path, "Alpha"), (std::vector<int>{0, 9, 18, 27, 36, 0}));
}

TEST_F(ParagraphIndentLayout, OnlyTheFirstLineIsIndented) {
  const std::string path = writeBook("", "<p>Alpha<br/>Bravo charlie.</p>");
  for (const uint8_t indent : kAllSettings) {
    const auto lines = layOut(path, profile(indent));
    EXPECT_EQ(firstWordX(lines, "Bravo"), 0) << "a <br> continuation, setting " << int{indent};
  }
}

// A right-to-left paragraph is indented at its start, the right: a one-line paragraph sits at the right edge less the
// indent, so each step moves its words left by its size.
TEST_F(ParagraphIndentLayout, ARightToLeftParagraphIsIndentedOnTheRight) {
  const std::string path = writeBook("", "<p dir=\"rtl\">\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D.</p>", "he");
  const std::string word = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D.";
  const int none = wordX(layOut(path, profile(kNone)), word);
  EXPECT_EQ(wordX(layOut(path, profile(kHalfEm)), word), none - 9);
  EXPECT_EQ(wordX(layOut(path, profile(kTwoEm)), word), none - 36);
  EXPECT_EQ(wordX(layOut(path, profile(kBooksStyle)), word), none - 18);
}

// --- what keeps the book's first line
// ---------------------------------------------------------------------------------

TEST_F(ParagraphIndentLayout, AHangingIndentIsKept) {
  const std::string path = writeBook("p.h { margin-left: 2em; text-indent: -1em }", "<p class=\"h\">Alpha bravo.</p>");
  const auto xs = underEverySetting(path, "Alpha");
  for (size_t i = 0; i < xs.size(); ++i) EXPECT_EQ(xs[i], xs.back()) << "setting " << int{kAllSettings[i]};
  EXPECT_LT(xs.back(), 0) << "the first line hangs out of the margin";
}

TEST_F(ParagraphIndentLayout, ACentredParagraphIsNotIndented) {
  const std::string path = writeBook("p.c { text-align: center }", "<p class=\"c\">Alpha bravo.</p>");
  const auto xs = underEverySetting(path, "Alpha");
  for (size_t i = 0; i < xs.size(); ++i) EXPECT_EQ(xs[i], xs.back()) << "setting " << int{kAllSettings[i]};
}

// Under the book's own alignment, so a left-aligned heading stays left (a heading is centred otherwise).
TEST_F(ParagraphIndentLayout, AHeadingKeepsTheBooksFirstLine) {
  const std::string path = writeBook("h2 { text-align: left }", "<h2>Alpha bravo</h2><p>Charlie delta.</p>");
  pipeline_harness::Profile booksAlignment;
  booksAlignment.paragraphAlignment = 4;  // Book's Style
  const auto xs = underEverySetting(path, "Alpha", booksAlignment);
  for (size_t i = 0; i < xs.size(); ++i) EXPECT_EQ(xs[i], xs.back()) << "setting " << int{kAllSettings[i]};
  // The paragraph after it does take the setting.
  EXPECT_EQ(underEverySetting(path, "Charlie", booksAlignment), (std::vector<int>{0, 9, 18, 27, 36, 18}));
}

// The first item's marker on its own line, the second's inside its <p>. Book's Style indents each item's marker by one
// em where the book sets no indent; every fixed step, None to 2 em, drops that em, so the markers start one em further
// left. The paragraph after the list takes the step as usual.
TEST_F(ParagraphIndentLayout, AFixedStepDropsTheEmBeforeAListItemsMarker) {
  const std::string path = writeBook("", "<ul><li>Alpha bravo.</li><li><p>Charlie delta.</p></li></ul><p>Echo.</p>");
  const std::vector<int> booksStyle = markersAt(path, profile(kBooksStyle));
  ASSERT_EQ(booksStyle.size(), 2u);
  for (const uint8_t indent : {kNone, kHalfEm, kOneEm, kOneAndHalfEm, kTwoEm}) {
    EXPECT_EQ(markersAt(path, profile(indent)), (std::vector<int>{booksStyle[0] - 18, booksStyle[1] - 18}))
        << "setting " << int{indent};
  }
  EXPECT_EQ(underEverySetting(path, "Echo."), (std::vector<int>{0, 9, 18, 27, 36, 18}));
}

// An indent the book gives its list items stands under every setting.
TEST_F(ParagraphIndentLayout, AListItemKeepsTheBooksOwnIndent) {
  const std::string path = writeBook("li { text-indent: 1.5em }", "<ul><li>Alpha bravo.</li></ul><p>Echo.</p>");
  const std::vector<int> booksStyle = markersAt(path, profile(kBooksStyle));
  ASSERT_EQ(booksStyle.size(), 1u);
  for (const uint8_t indent : kAllSettings) {
    EXPECT_EQ(markersAt(path, profile(indent)), booksStyle) << "setting " << int{indent};
  }
}

// A code block or a verse set in <pre>: no line of it is indented under any setting, Book's Style included, with
// Extra Paragraph Spacing on or off.
TEST_F(ParagraphIndentLayout, PreformattedTextTakesNoIndent) {
  const std::string path = writeBook("", "<pre>Alpha bravo\nCharlie delta</pre><p>Echo.</p>");
  for (const bool extraSpacing : {false, true}) {
    pipeline_harness::Profile base;
    base.extraParagraphSpacing = extraSpacing;
    EXPECT_EQ(underEverySetting(path, "Alpha", base), (std::vector<int>{0, 0, 0, 0, 0, 0})) << extraSpacing;
    EXPECT_EQ(underEverySetting(path, "Charlie", base), (std::vector<int>{0, 0, 0, 0, 0, 0})) << extraSpacing;
  }
  // The paragraph after it is running text again.
  EXPECT_EQ(underEverySetting(path, "Echo."), (std::vector<int>{0, 9, 18, 27, 36, 18}));
}

TEST_F(ParagraphIndentLayout, APreKeepsTheIndentItsBookSets) {
  const std::string path = writeBook("pre { text-indent: 2em }", "<pre>Alpha bravo</pre>");
  EXPECT_EQ(underEverySetting(path, "Alpha"), (std::vector<int>{36, 36, 36, 36, 36, 36}));
}

TEST_F(ParagraphIndentLayout, AGridCellIsNeverIndented) {
  const std::string path =
      writeBook("", "<table><tr><td>Alpha bravo</td><td>Charlie</td></tr></table><p>Delta echo.</p>");
  EXPECT_EQ(underEverySetting(path, "Alpha"), (std::vector<int>{0, 0, 0, 0, 0, 0}));
}

// A row that is no grid row is set as paragraphs, a cell each: those keep one em under every setting. A cell too tall
// for the grid is laid out as a grid cell first, which must not take its em along.
TEST_F(ParagraphIndentLayout, ACellSetAsAParagraphKeepsItsEm) {
  const std::string spanned = writeBook("", "<table><tr><td rowspan=\"2\">Alpha bravo</td></tr></table>");
  EXPECT_EQ(underEverySetting(spanned, "Alpha"), (std::vector<int>{18, 18, 18, 18, 18, 18}));
  std::string tall = "Alpha";
  for (int i = 0; i < 600; ++i) tall += " bravo";
  const std::string overflowing =
      writeBook("", "<table><tr><td>" + tall + "</td><td>B</td><td>C</td><td>D</td></tr></table>");
  EXPECT_EQ(underEverySetting(overflowing, "Alpha"), (std::vector<int>{18, 18, 18, 18, 18, 18}));
}

TEST_F(ParagraphIndentLayout, ADropCapLineKeepsTheBooksFirstLine) {
  const std::string path = writeBook(".dc { float: left; font-size: 3em }",
                                     "<p><span class=\"dc\">A</span>lpha bravo charlie delta echo foxtrot golf hotel "
                                     "india juliet kilo lima mike november oscar papa quebec romeo sierra.</p>");
  const auto xs = underEverySetting(path, "lpha");
  for (size_t i = 0; i < xs.size(); ++i) EXPECT_EQ(xs[i], xs.back()) << "setting " << int{kAllSettings[i]};
}

// --- a first word that does not fit beside the indent
// -----------------------------------------------------------------

// "(with" is 45 px wide here, on a page of 200 px. An indent of 9 em, 162 px, leaves 38 px beside it.
struct NarrowIndentLayout : ParagraphIndentLayout {
  static constexpr int kPage = 200;
  static constexpr const char* kText = "with them she went along the road and back again)";

  std::vector<Line> narrow(const std::string& css, const std::string& body, const bool hyphenation) {
    pipeline_harness::Profile p;
    p.viewportWidth = kPage;
    p.hyphenationEnabled = hyphenation;
    return layOut(writeBook(css, body), p);
  }
};

// The last line of a poem's address: it broke as "(wit" and "h them".
TEST_F(NarrowIndentLayout, ASpansIndentGivesWayToTheFirstWord) {
  for (const bool hyphenation : {false, true}) {
    const auto lines =
        narrow("", "<p><span style=\"margin-left: 9em\">(" + std::string(kText) + "</span></p>", hyphenation);
    EXPECT_EQ(firstWordX(lines, "(with"), kPage - 45) << "hyphenation " << hyphenation;
    EXPECT_EQ(firstWordX(lines, "them"), 0) << "the rest goes on at the edge";
  }
}

TEST_F(NarrowIndentLayout, AParagraphsOwnIndentGivesWayToTheFirstWord) {
  for (const bool hyphenation : {false, true}) {
    const auto lines = narrow("p { text-indent: 9em }", "<p>(" + std::string(kText) + "</p>", hyphenation);
    EXPECT_EQ(firstWordX(lines, "(with"), kPage - 45) << "hyphenation " << hyphenation;
  }
}

// What is glued to the word, here an opening bracket in another style, stays with it.
TEST_F(NarrowIndentLayout, TheIndentGivesWayToAllThatIsGluedToTheFirstWord) {
  for (const bool hyphenation : {false, true}) {
    const auto lines = narrow("p { text-indent: 9em }", "<p><i>(</i>" + std::string(kText) + "</p>", hyphenation);
    EXPECT_EQ(firstWordX(lines, "("), kPage - 45) << "hyphenation " << hyphenation;
    ASSERT_GE(lines.front().words.size(), 2u);
    EXPECT_EQ(lines.front().words[1].text, "with");
  }
}

TEST_F(NarrowIndentLayout, AnIndentTheFirstWordFitsBesideStays) {
  for (const bool hyphenation : {false, true}) {
    const auto lines = narrow("p { text-indent: 8em }", "<p>(" + std::string(kText) + "</p>", hyphenation);
    EXPECT_EQ(firstWordX(lines, "(with"), 144) << "hyphenation " << hyphenation;
  }
}

// It has to be cut with or without the indent.
TEST_F(NarrowIndentLayout, AWordWiderThanTheLineLeavesTheIndent) {
  const auto lines = narrow("p { text-indent: 2em }", "<p>" + std::string(60, 'w') + " again.</p>", false);
  ASSERT_FALSE(lines.empty());
  ASSERT_FALSE(lines.front().words.empty());
  EXPECT_EQ(lines.front().words.front().x, 36);
}

// --- CJK: the grid's whole characters --------------------------------------------------------------------------------

// A Japanese book's lines sit on a grid of whole characters (16 px here), centred in the column: an indent rounds down
// to whole ems, at least one, horizontal or vertical alike. Measured from where None puts the first character.
TEST_F(ParagraphIndentLayout, AJapaneseIndentIsWholeCharacters) {
  const std::string text = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE\xE6\x96\x87\xE7\xAB\xA0";  // 日本語の文章
  const std::string path = writeBook("", "<p>" + text + "</p>", "ja");
  for (const VerticalText vertical : {VerticalText::Off, VerticalText::On}) {
    pipeline_harness::Profile base;
    base.verticalText = vertical;
    std::vector<int> xs;
    for (const uint8_t indent : kAllSettings) {
      base.paragraphIndent = indent;
      const auto lines = layOut(path, base);
      ASSERT_FALSE(lines.empty());
      ASSERT_FALSE(lines.front().words.empty());
      xs.push_back(lines.front().words.front().x);
    }
    const int none = xs.front();
    for (int& x : xs) x -= none;
    EXPECT_EQ(xs, (std::vector<int>{0, 16, 16, 16, 32, 16})) << (vertical == VerticalText::On ? "vertical" : "");
  }
}

// Under Book's Style a Chinese paragraph with no indent of its own opens two characters in, any region of the language;
// Japanese and Korean keep one em. With Extra Paragraph Spacing on none is indented.
TEST_F(ParagraphIndentLayout, AChineseParagraphOpensTwoCharactersIn) {
  const std::string text = "\xE4\xB8\xAD\xE6\x96\x87\xE5\xAD\x97";  // 中文字
  const auto indentOf = [&](const std::string& language, const bool spaced) {
    const std::string path = writeBook("", "<p>" + text + "</p>", language);
    const auto x = [&](const uint8_t setting) {
      const auto lines = layOut(path, profile(setting, spaced));
      return lines.empty() || lines.front().words.empty() ? INT32_MIN : lines.front().words.front().x;
    };
    return x(kBooksStyle) - x(kNone);
  };
  for (const char* language : {"zh", "zh-Hant", "zh-TW", "zh-Hans", "zh-CN"}) {
    EXPECT_EQ(indentOf(language, false), 32) << language;
    EXPECT_EQ(indentOf(language, true), 0) << language;
  }
  EXPECT_EQ(indentOf("ja", false), 16);
  EXPECT_EQ(indentOf("ko", false), 18);
  EXPECT_EQ(indentOf("en", false), 18);
}

// The indent is as many characters as it has ems, whatever the font's ascender: 14 px here, under the 16 of a
// character, as in many CJK fonts, where 2 em came to 28 px and rounded down to one character.
TEST_F(ParagraphIndentLayout, AnIndentIsWholeCharactersInAFontWithALowAscender) {
  struct Ascender {
    explicit Ascender(const int px) { GfxRenderer::fontAscender = px; }
    ~Ascender() { GfxRenderer::fontAscender = 18; }
  };
  const std::string text = "\xE4\xB8\xAD\xE6\x96\x87\xE5\xAD\x97";  // 中文字
  const std::string plain = writeBook("", "<p>" + text + "</p>", "zh-Hant");
  const std::string styled = writeBook("p { text-indent: 2em }", "<p>" + text + "</p>", "zh-Hant");
  for (const int ascender : {14, 18}) {
    const Ascender scope(ascender);
    const auto xs = [&](const std::string& path) {
      std::vector<int> out;
      for (const uint8_t indent : kAllSettings) {
        const auto lines = layOut(path, profile(indent));
        out.push_back(lines.empty() || lines.front().words.empty() ? INT32_MIN : lines.front().words.front().x);
      }
      const int none = out.front();
      for (int& x : out) x -= none;
      return out;
    };
    EXPECT_EQ(xs(plain), (std::vector<int>{0, 16, 16, 16, 32, 32})) << ascender;
    EXPECT_EQ(xs(styled), (std::vector<int>{0, 16, 16, 16, 32, 32})) << ascender;
  }
}

// A paragraph that types its indent as ideographic spaces is not indented again.
TEST_F(ParagraphIndentLayout, TypedIdeographicSpacesAreTheIndent) {
  const std::string text = "\xE4\xB8\xAD\xE6\x96\x87\xE5\xAD\x97";  // 中文字
  const std::string spaces = "\xE3\x80\x80\xE3\x80\x80";            // two U+3000
  for (const char* language : {"zh-Hant", "ja", "en"}) {
    const std::string path = writeBook("", "<p>" + spaces + text + "</p>", language);
    const auto lines = layOut(path, profile(kBooksStyle));
    const auto none = layOut(path, profile(kNone));
    ASSERT_FALSE(lines.empty());
    ASSERT_FALSE(none.empty());
    ASSERT_FALSE(lines.front().words.empty());
    EXPECT_EQ(lines.front().words.front().x, none.front().words.front().x) << language;
  }
}

// What is not running text keeps its one em in a Chinese book; a grid cell has none.
TEST_F(ParagraphIndentLayout, AChineseBooksHeadingsAndListsKeepOneEmAndItsCellsNone) {
  const std::string body =
      "<h2>Alpha</h2><ul><li>Bravo</li></ul><table><tr><td>Charlie</td><td>Delta</td></tr></table>";
  const std::string css = "h2 { text-align: left }";
  const std::string chinese = writeBook(css, body, "zh-Hant");
  const std::string japanese = writeBook(css, body, "ja");  // the same grid, one em throughout
  for (const bool spaced : {false, true}) {
    pipeline_harness::Profile p = profile(kBooksStyle, spaced);
    p.paragraphAlignment = 4;  // Book's Style, so the heading stays left
    pipeline_harness::Profile none = p;
    none.paragraphIndent = kNone;
    const auto zh = layOut(chinese, p);
    EXPECT_EQ(wordX(zh, "Charlie"), wordX(layOut(japanese, p), "Charlie")) << spaced;
    EXPECT_EQ(wordX(zh, "Charlie"), wordX(layOut(chinese, none), "Charlie")) << spaced;
    EXPECT_EQ(wordX(zh, "Alpha") - wordX(layOut(chinese, none), "Alpha"), 0) << spaced;
    // 16 px: one em on the Chinese grid.
    EXPECT_EQ(markersAt(chinese, p).at(0) - markersAt(chinese, none).at(0), spaced ? 0 : 16) << spaced;
  }
}

// A table or a rule leaves the paragraph before it as an empty block the next one merges into: that one takes its own
// default, not the list item's one em or the setting's step, and a heading takes no paragraph's two.
TEST_F(ParagraphIndentLayout, ADefaultIndentDoesNotReachTheParagraphAfterATableOrARule) {
  const std::string table = "<table><tr><td>Charlie</td></tr></table>";
  const std::string list = "<ul><li>Bravo</li></ul>";
  const std::string css = "h2 { text-align: left }";
  for (const std::string& between : {table, std::string("<hr/>")}) {
    const std::string afterList = writeBook(css, list + between + "<p>Echo</p>", "zh-Hant");
    const auto xs = underEverySetting(afterList, "Echo");
    EXPECT_EQ(xs.back() - xs.front(), 32) << between;

    pipeline_harness::Profile booksAlignment = profile(kBooksStyle);
    booksAlignment.paragraphAlignment = 4;  // Book's Style, so the heading stays left
    const std::string heading = "<h2>Foxtrot</h2>";
    const int alone = wordX(layOut(writeBook(css, heading, "zh-Hant"), booksAlignment), "Foxtrot");
    const std::string afterParagraph = writeBook(css, "<p>Alpha</p>" + between + heading, "zh-Hant");
    EXPECT_EQ(wordX(layOut(afterParagraph, booksAlignment), "Foxtrot"), alone) << between;
  }
}

// --- the cache key
// -----------------------------------------------------------------------------------------------------

TEST_F(ParagraphIndentLayout, BooksStyleKeepsTheCacheKeyAndEachStepHasItsOwn) {
  // The default profile's one section file, as LineSpacingLayoutTest measured it before the setting existed.
  EXPECT_EQ(sectionFiles(profile(kBooksStyle)), std::set<std::string>{"0_9fe217c6.bin"});
  std::set<std::string> seen{"0_9fe217c6.bin"};
  for (const uint8_t indent : {kNone, kHalfEm, kOneEm, kOneAndHalfEm, kTwoEm}) {
    const auto files = sectionFiles(profile(indent));
    ASSERT_EQ(files.size(), 1u);
    EXPECT_TRUE(seen.insert(*files.begin()).second) << "setting " << int{indent} << " shares " << *files.begin();
  }
}

}  // namespace
