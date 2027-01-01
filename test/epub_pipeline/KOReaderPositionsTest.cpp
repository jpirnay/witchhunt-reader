// Positions as KOReader writes them, through the reader's own code: the page they open has to be the page that shows
// the text KOReader shows there. And the other way: what a push names for that text has to be the text node and the
// character that KOReader names.
//
// The book is made here: 26 chapters with one trait of markup each, every word of a chapter different. KOReader's
// positions in it are in KOReaderPositions.h, so a change to a chapter needs them taken again.
#include <KOReaderSync/ChapterXPathIndexer.h>
#include <KOReaderSync/ProgressMapper.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "KOReaderPositions.h"
#include "StoredZipWriter.h"
#include "SyntheticBook.h"
#include "src/activities/reader/EpubNavigationTarget.h"

namespace {
namespace fs = std::filesystem;

struct Chapter {
  std::string name;
  std::string body;
  std::string css;
  std::string bodyAttributes;
};

// "a00001 a00002 ...", on and on through a chapter.
struct Words {
  char tag;
  int last = 0;
  std::string operator()(const int count, const char* const between = " ") {
    std::string out;
    for (int i = 0; i < count; ++i) {
      char word[16];
      snprintf(word, sizeof(word), "%c%05d", tag, ++last);
      out += (i > 0 ? between : "") + std::string(word);
    }
    return out;
  }
};

// `count` pieces, each written by `piece(out, i)`. Streamed, for << alone calls the word makers from left to right.
std::string joined(const int count, const char* const between, const std::function<void(std::ostream&, int)>& piece) {
  std::ostringstream out;
  for (int i = 0; i < count; ++i) {
    if (i > 0) out << between;
    piece(out, i);
  }
  return out.str();
}

std::string utf8(const uint32_t codepoint) {
  return {static_cast<char>(0xE0 | (codepoint >> 12)), static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)),
          static_cast<char>(0x80 | (codepoint & 0x3F))};
}

std::vector<Chapter> chapters() {
  std::vector<Chapter> all;
  const auto add = [&](const char* name, std::string body, const char* css = "", const char* attributes = "") {
    all.push_back({name, std::move(body), css, attributes});
  };
  const auto paragraphs = [](Words& w, const int count, const int words) {
    return joined(count, "\n", [&](std::ostream& o, int) { o << "<p>" << w(words) << "</p>"; });
  };
  {
    Words w{'a'};
    std::string title = "<h1>" + w(3) + "</h1>\n";
    add("flat", title + paragraphs(w, 40, 45));
  }
  {
    Words w{'b'};
    std::ostringstream o;
    o << w(80) << "\n<p>" << w(60) << "</p>\n" << w(50) << " <b>" << w(5) << "</b> " << w(40) << "\n";
    o << joined(20, "\n", [&](std::ostream& p, int) { p << "<p>" << w(50) << "</p>\n" << w(30); });
    add("leadtext", o.str());
  }
  {
    Words w{'c'};
    add("nested", joined(8, "\n", [&](std::ostream& o, int) {
          o << "<div class=\"part\">\n  <div class=\"inner\">\n    <h2>" << w(3) << "</h2>\n"
            << joined(5, "\n", [&](std::ostream& p, int) { p << "    <p>" << w(50) << "</p>"; })
            << "\n  </div>\n  <blockquote>\n    <p>" << w(40) << "</p>\n  </blockquote>\n</div>";
        }));
  }
  {
    Words w{'d'};
    std::ostringstream o;
    o << "<p>" << w(20) << "</p>\n";
    o << joined(5, "\n", [&](std::ostream& t, int) {
      t << "<table border=\"1\">\n<thead><tr><th>" << w(1) << "</th><th>" << w(1) << "</th></tr></thead>\n<tbody>\n"
        << joined(
               12, "\n",
               [&](std::ostream& r, int) { r << "<tr><td>" << w(12) << "</td><td><p>" << w(14) << "</p></td></tr>"; })
        << "\n</tbody>\n</table>\n<p>" << w(40) << "</p>";
    });
    add("tables", o.str());
  }
  {
    Words w{'e'};
    std::ostringstream o;
    o << "<h3>" << w(2) << "</h3>\n<ul>\n";
    o << joined(14, "\n", [&](std::ostream& i, int) {
      i << "<li>" << w(30) << "\n<ul>\n<li>" << w(20) << "</li>\n<li><p>" << w(25) << "</p></li>\n</ul></li>";
    });
    o << "\n</ul>\n<ol>\n" << joined(12, "\n", [&](std::ostream& i, int) { i << "<li>" << w(40) << "</li>"; });
    o << "\n</ol>\n<dl>\n";
    o << joined(10, "\n", [&](std::ostream& i, int) { i << "<dt>" << w(2) << "</dt><dd>" << w(25) << "</dd>"; });
    o << "\n</dl>";
    add("lists", o.str());
  }
  {
    Words w{'f'};
    add("headings", joined(14, "\n", [&](std::ostream& o, const int i) {
          o << "<h2><span><a href=\"#x" << i << "\" id=\"x" << i << "\"><span>" << w(2) << "</span></a></span> <em>"
            << w(2) << "</em></h2>\n<p>" << w(60) << "</p>\n<h3 id=\"y" << i << "\">" << w(3) << "</h3>\n<p>" << w(60)
            << "</p>";
        }));
  }
  {
    Words w{'g'};
    std::ostringstream o;
    o << joined(20, "\n", [&](std::ostream& p, const int i) {
      p << "<p>" << w(20) << "<a epub:type=\"noteref\" href=\"#n" << i << "\" id=\"r" << i << "\"><sup>" << w(1)
        << "</sup></a> " << w(40) << "</p>";
    });
    o << "\n<section epub:type=\"footnotes\">\n";
    o << joined(20, "\n", [&](std::ostream& n, const int i) {
      n << "<aside epub:type=\"footnote\" id=\"n" << i << "\"><p><a href=\"#r" << i << "\">" << w(1) << "</a> " << w(30)
        << "</p></aside>";
    });
    o << "\n</section>";
    add("footnotes", o.str());
  }
  {
    Words w{'h'};
    const char* const references[] = {"&nbsp;", "&mdash;", "&#8217;", "&#x2014;", "&amp;", "&hellip;", "&eacute;"};
    add("entities", joined(30, "\n", [&](std::ostream& o, int) {
          o << "<p>" << joined(25, " ", [&](std::ostream& p, const int j) {
            const std::string first = w(1);
            const char* const reference = references[(w.last * 5 + j) % 7];
            p << first << reference << w(1);
          }) << "</p>";
        }));
  }
  {
    Words w{'i'};
    add("softhyphen", joined(30, "\n", [&](std::ostream& o, int) {
          o << "<p>" << joined(45, " ", [&](std::ostream& p, const int j) {
            const std::string word = w(1);
            p << word.substr(0, 3) << (j % 2 ? "&shy;" : "\xC2\xAD") << word.substr(3);
          }) << "</p>";
        }));
  }
  {
    Words w{'j'};
    add("whitespace", joined(28, "\r\n", [&](std::ostream& o, int) {
          o << "<p>\r\n      " << joined(6, "\r\n      \t", [&](std::ostream& p, int) { p << w(9); }) << "\r\n    <i>"
            << w(3) << "</i>   <b> " << w(3) << " </b>\r\n      " << w(9) << "\r\n   </p>";
        }));
  }
  {
    Words w{'k'};
    add("comments", joined(28, "\n", [&](std::ostream& o, int) {
          o << "<p>" << w(20) << " <!-- a remark --> " << w(20) << "<!--x-->" << w(15) << "</p>\n<!-- between -->";
        }));
  }
  {
    Words w{'l'};
    add("cdata_pi", joined(28, "\n", [&](std::ostream& o, int) {
          o << "<p>" << w(20) << " <![CDATA[" << w(10) << " & < ]]> " << w(20) << "<?pagebreak n?> " << w(10) << "</p>";
        }));
  }
  {
    uint32_t next = 0x4E00;
    const auto cjk = [&](const int count) {
      std::string out;
      for (int i = 0; i < count; ++i) out += utf8(next++);
      return out;
    };
    add("cjk", joined(24, "\n", [&](std::ostream& o, int) {
          o << "<p>" << cjk(60) << utf8(0xFF0C) << cjk(70) << utf8(0x3002) << "<ruby>" << cjk(2) << "<rt>" << cjk(2)
            << "</rt></ruby>" << cjk(60) << "</p>";
        }));
  }
  {
    // Five letters a word, the final forms left out.
    constexpr uint8_t kLetters[] = {0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9B,
                                    0x9C, 0x9E, 0xA0, 0xA1, 0xA2, 0xA4, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA};
    int last = 0;
    add("rtl",
        joined(30, "\n",
               [&](std::ostream& o, int) {
                 o << "<p>" << joined(45, " ", [&](std::ostream& p, int) {
                   int n = ++last * 7919;
                   for (int letter = 0; letter < 5; ++letter, n /= 22)
                     p << '\xD7' << static_cast<char>(kLetters[n % 22]);
                 }) << "</p>";
               }),
        "", " dir=\"rtl\"");
  }
  {
    Words w{'m'};
    std::ostringstream o;
    o << "<p>" << w(200) << "</p>\n<p>" << w(4200) << "</p>\n<p>" << w(200) << "</p>";
    add("longpara", o.str());
  }
  {
    Words w{'n'};
    std::ostringstream o;
    o << "<div>" << joined(40, "<br/>\n", [&](std::ostream& l, int) { l << w(25); }) << "<br/><br/>\n"
      << joined(20, "<br/>", [&](std::ostream& l, int) { l << w(25); }) << "</div>";
    add("brtext", o.str());
  }
  {
    Words w{'o'};
    std::ostringstream o;
    o << "<p>" << w(30) << "</p>\n";
    o << joined(5, "\n", [&](std::ostream& p, int) {
      p << "<pre>\n"
        << joined(30, "\n", [&](std::ostream& l, const int j) { l << std::string(j % 3, '\t') << w(5, "  "); })
        << "\n</pre>";
    });
    add("pre", o.str());
  }
  {
    Words w{'p'};
    add("floats",
        joined(24, "\n",
               [&](std::ostream& o, int) {
                 o << "<div class=\"fl\">" << w(8) << "</div><p><span class=\"ib\">" << w(3) << "</span> " << w(50)
                   << " <span class=\"ib\">" << w(2) << "</span> " << w(10) << "</p>";
               }),
        ".fl{float:left;width:30%} .ib{display:inline-block}");
  }
  {
    Words w{'q'};
    add("images", joined(12, "\n", [&](std::ostream& o, int) {
          o << "<p>" << w(50) << "</p>\n<div class=\"pic\"><img src=\"pic.png\" alt=\"x\"/></div>\n"
            << "<p><img src=\"pic.png\" alt=\"y\"/></p>";
        }));
  }
  {
    Words w{'r'};
    add("hidden",
        joined(28, "\n",
               [&](std::ostream& o, int) { o << "<p>" << w(45) << "</p>\n<p class=\"no\">" << w(30) << "</p>"; }),
        ".no{display:none}");
  }
  {
    Words w{'s'};
    add("dropcap",
        joined(16, "\n",
               [&](std::ostream& o, int) {
                 o << "<p class=\"d\"><span class=\"cap\">" << w(1) << "</span> " << w(50) << "</p>\n<p class=\"g\">"
                   << w(40) << "</p>";
               }),
        ".cap{float:left;font-size:300%} .g::first-letter{font-size:200%} .g::before{content:\"Zz \"}");
  }
  {
    Words w{'t'};
    add("divspan", "<p id=\"filepos1\"></p>\n" + joined(30, "\n", [&](std::ostream& o, int) {
                     o << "<div class=\"c8\"><span class=\"c9\">" << w(20) << " <span class=\"bold\">" << w(4)
                       << "</span> " << w(25) << "</span></div><div class=\"c10\"> </div>";
                   }));
  }
  {
    Words w{'u'};
    add("spanblock",
        joined(20, "\n",
               [&](std::ostream& o, int) {
                 o << "<p><span class=\"b\">" << w(20) << "</span>\n  <span class=\"b\">" << w(20) << "</span>\n "
                   << w(12) << "</p>\n<div class=\"in\">" << w(6) << "</div>\n"
                   << w(6) << "\n<p>" << w(20) << "</p>";
               }),
        ".b{display:block} .in{display:inline}");
  }
  {
    Words w{'v'};
    add("prewrap",
        joined(30, "\n",
               [&](std::ostream& o, int) {
                 o << "<p class=\"pw\">" << w(10) << "\n     " << w(10) << "\n     " << w(10) << "</p>";
               }),
        ".pw{white-space:pre-wrap}");
  }
  {
    Words w{'x'};
    add("wrapone", "<div id=\"wrap\"><section id=\"sec\">\n" + paragraphs(w, 30, 45) + "\n</section></div>");
  }
  {
    Words w{'y'};
    std::string first = "<p>" + w(20) + "</p>\n<div class=\"chapter\">\n";
    add("mixedp", first + paragraphs(w, 40, 45) + "\n</div>");
  }
  return all;
}

const std::vector<Chapter>& book() {
  static const std::vector<Chapter> all = chapters();
  return all;
}

// One Epub and its laid-out chapters for all tests of this file, in a folder of this process.
class KOReaderPositions : public testing::TestWithParam<int> {
 protected:
  static void SetUpTestSuite() {
    work = fs::temp_directory_path() / ("koreader_positions_" + std::to_string(getpid()));
    fs::remove_all(work);
    fs::create_directories(work);
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile "
            "full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>");
    std::string items;
    std::string spine;
    for (const Chapter& c : book()) {
      items += "<item id=\"" + c.name + "\" href=\"" + c.name + ".xhtml\" media-type=\"application/xhtml+xml\"/>\n";
      spine += "<itemref idref=\"" + c.name + "\"/>";
      const std::string style = c.css.empty() ? "" : "<style type=\"text/css\">" + c.css + "</style>";
      zip.add(c.name + ".xhtml",
              "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\" "
              "xmlns:epub=\"http://www.idpf.org/2007/ops\"><head><title>C</title>" +
                  style + "</head><body" + c.bodyAttributes + ">\n" + c.body + "\n</body></html>\n");
    }
    zip.add("content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
            "<dc:identifier id=\"id\">positions</dc:identifier><dc:title>Positions</dc:title>"
            "<dc:language>en</dc:language></metadata><manifest>\n"
            "<item id=\"pic\" href=\"pic.png\" media-type=\"image/png\"/>\n" +
                items + "</manifest><spine>" + spine + "</spine></package>");
    zip.add("pic.png", syntheticPngHeader(300, 400));
    zip.write((work / "book.epub").string());
    epub = std::make_shared<Epub>((work / "book.epub").string(), (work / "cache").string());
    ASSERT_TRUE(epub->load(true));
    epub->setupCacheDir();
  }
  static void TearDownTestSuite() {
    sections.clear();
    epub.reset();
    fs::remove_all(work);
  }

  static Section& section(const int spine) {
    auto& s = sections[spine];
    if (!s) {
      Section::BuildParams p;
      p.fontId = 0;
      p.lineCompression = TextScale();
      p.extraParagraphSpacing = false;
      p.paragraphAlignment = 0;
      p.viewportWidth = 480;
      p.viewportHeight = 800;
      p.hyphenationEnabled = false;
      p.fontSizeNormalization = false;
      p.embeddedStyle = true;
      p.bionicReadingEnabled = false;
      p.inlineFootnotePreviews = false;
      p.imageRendering = 0;
      s = std::make_unique<Section>(epub, spine, renderer);
      EXPECT_TRUE(s->createSectionFile(p, {}, true) && s->loadSectionFile(p));
    }
    return *s;
  }

  // The position opens the page with the text at `offset`, or one at most `near` beside it.
  static void expectOpens(const std::string& position, const int koreaderPage, const int spine, const uint32_t offset,
                          const int near = 0) {
    const auto share = ProgressPpb::of(koreaderPage, kBookPages);  // KOReader's percentage
    const CrossPointPosition pos = ProgressMapper::toCrossPoint(epub, {position, share}, 0, 10);
    ASSERT_TRUE(pos.isPlaced()) << position;
    ASSERT_EQ(pos.spineIndex, spine) << position;
    Section& s = section(spine);
    EpubNavigationTarget::makeSynced(pos).resolveInto(s, spine);
    const auto page = s.getPageForVisibleTextOffset(offset);
    ASSERT_TRUE(page.has_value()) << position;
    EXPECT_NEAR(s.currentPage, *page, near) << position << " of " << s.pageCount << " pages";
  }

  // KOReader's book page of the first page of `chapter`, and behind the last chapter one more than it has.
  static int firstPageOf(const int chapter) {
    int page = 1;
    for (int c = 0; c < chapter; ++c) page += static_cast<int>(kKOReaderPages[c].size());
    return page;
  }

  static inline const int kBookPages = firstPageOf(static_cast<int>(kKOReaderPages.size())) - 1;
  static inline fs::path work;
  static inline std::shared_ptr<Epub> epub;
  static inline GfxRenderer renderer;
  static inline std::map<int, std::unique_ptr<Section>> sections;
};

std::string inChapter(const int chapter, const KOReaderPage& page) {
  return "/body[1]/DocFragment[" + std::to_string(chapter + 1) + "]/body[1]/" + page.position;
}

// As KOReader writes the same position for a book first opened under an older document tree (20240114 and before): an
// element without others of its name has no [1]. Here none has, which means the same.
std::string withoutFirstIndex(const std::string& position) {
  const size_t chapter = position.find("DocFragment[");
  const size_t rest = position.find(']', chapter) + 1;
  return "/body/" + position.substr(chapter, rest - chapter) +
         std::regex_replace(position.substr(rest), std::regex(R"(\[1\])"), "");
}

std::vector<int> allChapters() {
  std::vector<int> all;
  for (int c = 0; c < static_cast<int>(book().size()); ++c) all.push_back(c);
  return all;
}
std::vector<int> chaptersWithOtherPlaces() {
  std::vector<int> some;
  for (const KOReaderPlace& place : kOtherPlaces) {
    if (some.empty() || some.back() != place.chapter) some.push_back(place.chapter);
  }
  return some;
}
// Without those whose text nodes crengine counts by a style sheet, and <pre> with its tabs: the known differences in
// docs/contributing/koreader-sync-xpath-mapping.md.
std::vector<int> chaptersCountedAlike() {
  auto some = allChapters();
  std::erase_if(some, [](const int c) {
    const std::string& name = book()[c].name;
    return name == "pre" || name == "prewrap" || name == "spanblock";
  });
  return some;
}
std::string chapterName(const testing::TestParamInfo<int>& info) { return book()[info.param].name; }

using KOReaderPositionsPulled = KOReaderPositions;
TEST_P(KOReaderPositionsPulled, OpenThePageWithTheText) {
  ASSERT_EQ(kKOReaderPages.size(), book().size());
  // In <pre> a tab counts otherwise in KOReader, so a page beside is near enough.
  const int near = book()[GetParam()].name == "pre" ? 1 : 0;
  int page = firstPageOf(GetParam());
  for (const KOReaderPage& top : kKOReaderPages[GetParam()]) {
    expectOpens(inChapter(GetParam(), top), page++, GetParam(), top.offset, near);
  }
}
TEST_P(KOReaderPositionsPulled, OpenThePageWithTheTextInTheOldSpelling) {
  const int near = book()[GetParam()].name == "pre" ? 1 : 0;
  int page = firstPageOf(GetParam());
  for (const KOReaderPage& top : kKOReaderPages[GetParam()]) {
    expectOpens(withoutFirstIndex(inChapter(GetParam(), top)), page++, GetParam(), top.offset, near);
  }
}
INSTANTIATE_TEST_SUITE_P(KOReader, KOReaderPositionsPulled, testing::ValuesIn(allChapters()), chapterName);

using KOReaderPlacesPulled = KOReaderPositions;
TEST_P(KOReaderPlacesPulled, OpenThePageWithTheText) {
  for (const KOReaderPlace& place : kOtherPlaces) {
    if (place.chapter == GetParam()) expectOpens(place.position, place.page, place.chapter, place.offset);
  }
}
INSTANTIATE_TEST_SUITE_P(KOReader, KOReaderPlacesPulled, testing::ValuesIn(chaptersWithOtherPlaces()), chapterName);

using KOReaderPositionsPushed = KOReaderPositions;
TEST_P(KOReaderPositionsPushed, NameTheTextAsKOReaderDoes) {
  static const std::regex kTextPoint(R"(^(.*)/text\(\)\[(\d+)\]\.(\d+)$)");
  for (const KOReaderPage& top : kKOReaderPages[GetParam()]) {
    const std::string position = inChapter(GetParam(), top);
    const std::string pushed = ChapterXPathIndexer::findXPathForVisibleOffset(epub, GetParam(), top.offset);
    std::smatch theirs;
    std::smatch ours;
    // Where the page begins with text of the style sheet (::before), KOReader names the paragraph.
    if (!std::regex_match(position, theirs, kTextPoint)) continue;
    ASSERT_TRUE(std::regex_match(pushed, ours, kTextPoint)) << position << " pushed as " << pushed;
    EXPECT_EQ(withoutFirstIndex(ours[1]), withoutFirstIndex(theirs[1]));
    EXPECT_EQ(ours[2], theirs[2]) << position << " pushed as " << pushed;
    // Theirs can name the space or the quotation mark before the word.
    EXPECT_NEAR(atoi(ours[3].str().c_str()), atoi(theirs[3].str().c_str()), 8) << position << " pushed as " << pushed;
  }
}
INSTANTIATE_TEST_SUITE_P(KOReader, KOReaderPositionsPushed, testing::ValuesIn(chaptersCountedAlike()), chapterName);

}  // namespace
