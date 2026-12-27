// An in-book link is relative to the document that holds it. Two chapters share a filename in two folders under
// OEBPS/ (a/ch.xhtml, b/ch.xhtml), as do two note files (a/notes.xhtml, b/notes.xhtml). The reader resolved a link's
// href without its document's folder: "../b/ch.xhtml" in OEBPS/a/ch.xhtml normalised to "b/ch.xhtml", which no spine
// item is, so the first item named ch.xhtml won and the link opened chapter a again (Murphy, 2026-11-15). With the OPF
// at the zip root the same link happened to name the right path. The links are taken from the built pages, as the
// reader takes them from the page it shows, and followed through Epub::resolveLinkToSpineIndex, as the reader follows
// a tapped or listed link. The note previews resolve the same hrefs; the NCX's are relative to the NCX.
#include <Arduino.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/FootnotePreviews.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "FsHelpers.h"
#include "GfxRenderer.h"
#include "StoredZipWriter.h"
#include "src/activities/reader/EpubNavigationTarget.h"

namespace fs = std::filesystem;

namespace {

// Spine order: the first item named ch.xhtml and the first named notes.xhtml are the wrong ones for every link below.
constexpr int kChapterA = 0;
constexpr int kNotesB = 1;
constexpr int kChapterB = 2;
constexpr int kNotesA = 3;

std::string xhtml(const std::string& body) {
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\" "
         "xmlns:epub=\"http://www.idpf.org/2007/ops\"><head><title>C</title></head><body>\n" +
         body + "\n</body></html>\n";
}

std::string notes(const char* text) {
  return xhtml(std::string("<aside epub:type=\"footnote\" id=\"n1\"><p>") + text + "</p></aside>");
}

// As a converter writes a file's name into a link: everything but letters, digits and "-._" in escapes.
std::string escaped(const std::string& name) {
  std::string out;
  for (const char c : name) {
    if (static_cast<unsigned char>(c) < 0x80 && (isalnum(static_cast<unsigned char>(c)) || strchr("-._", c))) {
      out += c;
    } else {
      char hex[4];
      snprintf(hex, sizeof(hex), "%%%02X", static_cast<unsigned>(static_cast<unsigned char>(c)));
      out += hex;
    }
  }
  return out;
}

std::string repeated(const char* text, const int times) {
  std::string out;
  for (int i = 0; i < times; ++i) out += text;
  return out;
}

struct LinkTarget : testing::Test {
  fs::path work;

  void SetUp() override {
    work = fs::temp_directory_path() / ("link_target_" + std::to_string(static_cast<long>(getpid())) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // The OPF under OEBPS/. With `ncxOnly`, no nav: an NCX in OEBPS/toc/, its links relative to that folder.
  std::shared_ptr<Epub> book(const bool ncxOnly = false) const {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile "
            "full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n"
            "</container>\n");
    zip.add("OEBPS/a/ch.xhtml", xhtml("<p id=\"top\">Chapter A. <a href=\"../b/ch.xhtml#bstart\">ToB</a> and a "
                                      "note<a epub:type=\"noteref\" href=\"notes.xhtml#n1\">1</a> and "
                                      "<a href=\"#top\">ToTop</a>.</p>"));
    zip.add("OEBPS/b/ch.xhtml", xhtml("<p id=\"bstart\">Chapter B. <a href=\"ch.xhtml#bstart\">ToSelf</a> and "
                                      "<a href=\"../a/ch.xhtml\">ToA</a>.</p>"));
    zip.add("OEBPS/a/notes.xhtml", notes("Note of folder a"));
    zip.add("OEBPS/b/notes.xhtml", notes("Note of folder b"));
    std::string manifest =
        "<item id=\"cha\" href=\"a/ch.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
        "<item id=\"nb\" href=\"b/notes.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
        "<item id=\"chb\" href=\"b/ch.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
        "<item id=\"na\" href=\"a/notes.xhtml\" media-type=\"application/xhtml+xml\"/>\n";
    if (ncxOnly) {
      manifest += "<item id=\"ncx\" href=\"toc/toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>\n";
      zip.add("OEBPS/toc/toc.ncx",
              "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" "
              "version=\"2005-1\">\n<navMap>\n"
              "<navPoint id=\"p1\"><navLabel><text>A</text></navLabel><content src=\"../a/ch.xhtml\"/></navPoint>\n"
              "<navPoint id=\"p2\"><navLabel><text>B</text></navLabel><content src=\"../b/ch.xhtml\"/></navPoint>\n"
              "</navMap>\n</ncx>\n");
    } else {
      manifest += "<item id=\"nav\" href=\"nav/nav.xhtml\" properties=\"nav\" media-type=\"application/xhtml+xml\"/>\n";
      zip.add("OEBPS/nav/nav.xhtml", xhtml("<nav epub:type=\"toc\"><ol><li><a href=\"../a/ch.xhtml\">A</a></li>"
                                           "<li><a href=\"../b/ch.xhtml\">B</a></li></ol></nav>"));
    }
    zip.add("OEBPS/content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\">\n<metadata "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">link-target</dc:identifier>"
            "<dc:title>Link Target</dc:title><dc:language>en</dc:language></metadata>\n<manifest>\n" +
                manifest + "</manifest>\n<spine" + (ncxOnly ? " toc=\"ncx\"" : "") +
                ">\n<itemref idref=\"cha\"/><itemref idref=\"nb\"/><itemref idref=\"chb\"/><itemref idref=\"na\"/>"
                "\n</spine>\n</package>\n");
    const std::string path = (work / (ncxOnly ? "ncx.epub" : "nav.epub")).string();
    zip.write(path);
    auto epub = std::make_shared<Epub>(path, (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    epub->setupCacheDir();
    return epub;
  }

  struct Doc {
    std::string name;  // in the book's folder, as the archive has it
    std::string body;
  };
  // A book of these documents in spine order, all in OEBPS/, the manifest naming them escaped. With `nav`, these lists
  // of contents and printed pages.
  std::shared_ptr<Epub> bookOf(const std::vector<Doc>& docs, const std::string& nav = {}) const {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile "
            "full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n"
            "</container>\n");
    std::string manifest, spine;
    for (size_t i = 0; i < docs.size(); ++i) {
      const std::string id = "d" + std::to_string(i);
      zip.add("OEBPS/" + docs[i].name, xhtml(docs[i].body));
      manifest +=
          "<item id=\"" + id + "\" href=\"" + escaped(docs[i].name) + "\" media-type=\"application/xhtml+xml\"/>\n";
      spine += "<itemref idref=\"" + id + "\"/>";
    }
    if (!nav.empty()) {
      manifest += "<item id=\"nav\" href=\"nav.xhtml\" properties=\"nav\" media-type=\"application/xhtml+xml\"/>\n";
      zip.add("OEBPS/nav.xhtml", xhtml(nav));
    }
    zip.add("OEBPS/content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\">\n<metadata "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">link-names</dc:identifier>"
            "<dc:title>Link Names</dc:title><dc:language>en</dc:language></metadata>\n<manifest>\n" +
                manifest + "</manifest>\n<spine>" + spine + "</spine>\n</package>\n");
    const std::string path = (work / "names.epub").string();
    zip.write(path);
    auto epub = std::make_shared<Epub>(path, (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    epub->setupCacheDir();
    return epub;
  }

  static Section::BuildParams params() {
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    return params;
  }
  // Pages of text between three places: one with a Chinese id, one with such an id written in escapes, and one with a
  // percent sign of its own.
  static std::string longChapter() {
    std::string text;
    for (int i = 0; i < 60; ++i) text += "<p>" + repeated("words of a long chapter ", 12) + "</p>";
    return "<p>First page.</p>" + text + "<p id=\"\xE6\xB3\xA8" + "1\">Plain</p>" + text +
           "<p id=\"%E6%B3%A82\">Escaped</p>" + text + "<p id=\"100%\">Percent</p>";
  }
  // The page a word stands on, -1 for none.
  static int pageOf(Section& section, const char* word) {
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const auto& el : page->elements) {
        if (el->getTag() != TAG_PageLine) continue;
        const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
        for (uint16_t w = 0; w < block.wordCount(); ++w) {
          if (strcmp(block.wordText(w), word) == 0) return static_cast<int>(p);
        }
      }
    }
    return -1;
  }
  // Every link the built pages of `spine` carry, as the reader lists them.
  static std::vector<std::string> pageLinks(const std::shared_ptr<Epub>& epub, const int spine) {
    GfxRenderer renderer;
    Section section(epub, spine, renderer);
    EXPECT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));
    std::vector<std::string> links;
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const FootnoteEntry& link : page->footnotes) links.emplace_back(link.href);
    }
    return links;
  }
};

}  // namespace

TEST_F(LinkTarget, ALinkFollowsItsDocumentsFolder) {
  const auto epub = book();
  const auto fromA = pageLinks(epub, kChapterA);
  ASSERT_EQ(fromA, (std::vector<std::string>{"../b/ch.xhtml#bstart", "notes.xhtml#n1", "#top"}));
  EXPECT_EQ(epub->resolveLinkToSpineIndex(fromA[0], kChapterA), kChapterB);
  EXPECT_EQ(epub->resolveLinkToSpineIndex(fromA[1], kChapterA), kNotesA);
  EXPECT_EQ(epub->resolveLinkToSpineIndex(fromA[2], kChapterA), kChapterA);

  const auto fromB = pageLinks(epub, kChapterB);
  ASSERT_EQ(fromB, (std::vector<std::string>{"ch.xhtml#bstart", "../a/ch.xhtml"}));
  EXPECT_EQ(epub->resolveLinkToSpineIndex(fromB[0], kChapterB), kChapterB);
  EXPECT_EQ(epub->resolveLinkToSpineIndex(fromB[1], kChapterB), kChapterA);
}

TEST_F(LinkTarget, ANotePreviewIsTheNoteInTheLinksFolder) {
  const auto epub = book();
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, kChapterA));
  FootnotePreviews::Lookup lookup;
  ASSERT_TRUE(lookup.open(epub->getCachePath(), epub.get(), kChapterA));
  std::string preview;
  ASSERT_TRUE(lookup.find("notes.xhtml#n1", preview));
  EXPECT_NE(preview.find("folder a"), std::string::npos) << preview;
}

TEST_F(LinkTarget, TocLinksFollowTheirDocumentsFolder) {
  for (const bool ncxOnly : {false, true}) {
    SCOPED_TRACE(ncxOnly ? "ncx in OEBPS/toc/" : "nav in OEBPS/nav/");
    const auto epub = book(ncxOnly);
    ASSERT_EQ(epub->getTocItemsCount(), 2);
    EXPECT_EQ(epub->getTocItem(0).spineIndex, kChapterA);
    EXPECT_EQ(epub->getTocItem(1).spineIndex, kChapterB);
  }
}

// A chapter's file named in Chinese or Russian: nine bytes and six a letter in a link that escapes them. From 96 bytes
// on (FOOTNOTE_HREF_LEN) the link was plain text, which a Chinese name reached with its tenth letter.
TEST_F(LinkTarget, ALinkToALongNameInAnyScriptIsKept) {
  const std::string chinese = repeated("\xE7\xAB\xA0", 20) + ".xhtml";  // 180 bytes escaped
  const std::string russian = repeated("\xD0\xB6", 30) + ".xhtml";      // 180
  const std::string english = repeated("The long way ", 5) + ".xhtml";  // 101
  const auto epub =
      bookOf({{"start.xhtml", "<p>See <a href=\"" + escaped(chinese) + "#a\">One</a>, <a href=\"" + escaped(russian) +
                                  "#b\">Two</a> and <a href=\"" + escaped(english) + "#c\">Three</a>.</p>"},
              {chinese, "<p id=\"a\">A</p>"},
              {russian, "<p id=\"b\">B</p>"},
              {english, "<p id=\"c\">C</p>"}});
  const auto links = pageLinks(epub, 0);
  ASSERT_EQ(links, (std::vector<std::string>{chinese + "#a", russian + "#b", english + "#c"}));
  for (int i = 0; i < 3; ++i) EXPECT_EQ(epub->resolveLinkToSpineIndex(links[i], 0), i + 1) << links[i];
}

// A name with a '%', a '#' and a '?' of its own: decoded, they would cut the path or be decoded once more.
TEST_F(LinkTarget, ALongNameKeepsTheSignsThatMeanSomethingInALink) {
  const std::string name = "50%41 #1 what%3F" + repeated("\xE7\xAB\xA0", 12) + ".xhtml";
  const auto epub = bookOf({{"start.xhtml", "<p>See <a href=\"" + escaped(name) + "#a\">One</a>.</p>"},
                            {"50A.xhtml", "<p>Not this</p>"},
                            {name, "<p id=\"a\">A</p>"}});
  const auto links = pageLinks(epub, 0);
  ASSERT_EQ(links.size(), 1u);
  EXPECT_LT(links[0].size(), sizeof(FootnoteEntry::href));
  EXPECT_EQ(epub->resolveLinkToSpineIndex(links[0], 0), 2) << links[0];
}

TEST_F(LinkTarget, AShortLinkStaysAsWritten) {
  const std::string name = "Chapter 1 \xE7\xAB\xA0.xhtml";
  const auto epub =
      bookOf({{"start.xhtml", "<p>See <a href=\"" + escaped(name) + "\">One</a>.</p>"}, {name, "<p>A</p>"}});
  EXPECT_EQ(pageLinks(epub, 0), (std::vector<std::string>{escaped(name)}));
}

// Too long either way: no link, as before, and none that was cut.
TEST_F(LinkTarget, ALinkTooLongEvenDecodedStaysText) {
  const std::string name = repeated("\xE7\xAB\xA0", 40) + ".xhtml";
  const auto epub = bookOf({{"start.xhtml", "<p>See <a href=\"" + escaped(name) + "\">One</a> and <a href=\"" +
                                                escaped(name) + "#a\">Two</a>.</p>"},
                            {name, "<p id=\"a\">A</p>"}});
  EXPECT_EQ(pageLinks(epub, 0), std::vector<std::string>{});
}

// What fitHref leaves of a link is the same link: decoded, both are one text, whatever stands in it.
TEST(FitHref, DecodesToWhatTheLinkDecodesTo) {
  std::mt19937 random(240);
  const char* const pieces[] = {"%",   "%4", "%25", "%23", "%3F", "%41", "%35", "%00", "%E7", "%AB", "%a0", "%20",
                                "%2F", "a",  "4",   "F",   "#",   "/",   ".",   "%%",  "%2",  "%zz", "?",   "\xE7"};
  char kept[40];
  int fitted = 0;
  for (int run = 0; run < 200000; ++run) {
    std::string link;
    const int count = 1 + static_cast<int>(random() % 30);
    for (int i = 0; i < count; ++i) link += pieces[random() % std::size(pieces)];
    if (!FsHelpers::fitHref(link, kept, sizeof(kept))) {
      ASSERT_EQ('\0', kept[0]);
      continue;
    }
    if (link.size() >= sizeof(kept)) ++fitted;
    ASSERT_EQ(FsHelpers::decodeUriEscapes(link), FsHelpers::decodeUriEscapes(std::string(kept))) << link;
    if (link.size() < sizeof(kept)) {
      ASSERT_EQ(link, kept);
    }
  }
  EXPECT_GT(fitted, 1000);
}

// Every way to write one name gives one name.
TEST(PlaceName, IsOneForEveryWayToWriteIt) {
  std::mt19937 random(241);
  const char* const pieces[] = {"%", "%4", "%25", "%41", "%E6%B3%A8", "\xE6\xB3\xA8", "a", "4", "F", "-", " ", "100%"};
  for (int run = 0; run < 20000; ++run) {
    std::string name;
    const int count = 1 + static_cast<int>(random() % 8);
    for (int i = 0; i < count; ++i) name += pieces[random() % std::size(pieces)];
    const std::string kept = FsHelpers::placeName(name);
    std::string written = name;
    for (int times = 1; times <= 3; ++times) {
      written = escaped(written);
      ASSERT_EQ(kept, FsHelpers::placeName(written)) << name;
    }
    ASSERT_EQ(kept, FsHelpers::placeName(kept)) << name;
  }
  EXPECT_EQ("n1", FsHelpers::placeName("n1"));
  EXPECT_EQ("100%", FsHelpers::placeName("100%"));
}

// A link escapes the letters of the id it names, or the book escaped them in both, or the link escapes the escapes of
// the id, as the rules ask. The contents list decodes its fragments, a link did not: it opened the chapter at its first
// page.
TEST_F(LinkTarget, ALinkToAnEscapedIdLandsOnIt) {
  const std::string note = "\xE6\xB3\xA8";
  const auto epub =
      bookOf({{"start.xhtml", "<p><a href=\"long.xhtml#" + escaped(note) + "1\">One</a> <a href=\"long.xhtml#" + note +
                                  "1\">Two</a> <a href=\"long.xhtml#" + escaped(note) +
                                  "2\">Three</a> <a href=\"long.xhtml#100%25\">Four</a> <a "
                                  "href=\"long.xhtml#100%\">Five</a> <a href=\"long.xhtml\">Six</a> <a "
                                  "href=\"long.xhtml#" +
                                  escaped(escaped(note)) + "2\">Seven</a></p>"},
              {"long.xhtml", longChapter()}});
  const auto links = pageLinks(epub, 0);
  ASSERT_EQ(links.size(), 7u);

  pageLinks(epub, 1);  // lays the chapter out
  GfxRenderer renderer;
  Section section(epub, 1, renderer);
  ASSERT_TRUE(section.loadSectionFile(params()));
  const int plain = pageOf(section, "Plain"), escapedId = pageOf(section, "Escaped"),
            percent = pageOf(section, "Percent");
  ASSERT_GT(plain, 0);
  ASSERT_GT(escapedId, plain);
  ASSERT_GT(percent, escapedId);
  const int expected[] = {plain, plain, escapedId, percent, percent, 0, escapedId};
  for (size_t i = 0; i < links.size(); ++i) {
    section.currentPage = 0;
    const EpubNavigationTarget target = EpubNavigationTarget::makeOfLink(links[i]);
    target.resolveInto(section, 1);
    EXPECT_EQ(expected[i], section.currentPage) << links[i];
  }
}

// The same places from the contents and the list of printed pages, whose fragments are decoded once as they are read.
TEST_F(LinkTarget, AContentsEntryAndAPrintedPageFindAnEscapedId) {
  const std::string note = "\xE6\xB3\xA8";
  const std::string fragments[] = {escaped(note) + "1", escaped(escaped(note)) + "2", escaped(note) + "2", "100%25"};
  for (const std::string& second : {fragments[1], fragments[2]}) {
    SCOPED_TRACE(second);
    fs::remove_all(work / "cache");
    std::string contents, printed;
    int number = 7;
    for (const std::string& fragment : {fragments[0], second, fragments[3]}) {
      contents += "<li><a href=\"long.xhtml#" + fragment + "\">Chapter " + std::to_string(number) + "</a></li>";
      printed += "<li><a href=\"long.xhtml#" + fragment + "\">" + std::to_string(number++) + "</a></li>";
    }
    const auto epub = bookOf({{"start.xhtml", "<p>Start</p>"}, {"long.xhtml", longChapter()}},
                             "<nav epub:type=\"toc\"><ol><li><a href=\"start.xhtml\">Start</a></li>" + contents +
                                 "</ol></nav><nav epub:type=\"page-list\"><ol>" + printed + "</ol></nav>");
    ASSERT_EQ(epub->getTocItemsCount(), 4);

    GfxRenderer renderer;
    Section section(epub, 1, renderer);
    int seen[3] = {-1, -1, -1};  // while the chapter is laid out
    Section::BuildStep step = Section::BuildStep::More;
    {
      const host_clock::Ticking tick(1);
      for (int i = 0; i < 200000 && step == Section::BuildStep::More; ++i) {
        step = section.stepSectionBuild(params(), /*budgetMs=*/1, {}, /*skipEviction=*/true);
        for (int entry = 0; entry < 3; ++entry) {
          if (const auto page = section.activeBuildPageForTocIndex(entry + 1)) seen[entry] = *page;
        }
      }
    }
    ASSERT_EQ(Section::BuildStep::Done, step);
    ASSERT_TRUE(section.loadSectionFile(params()));
    const char* const words[] = {"Plain", "Escaped", "Percent"};
    int before = 0;
    for (int entry = 0; entry < 3; ++entry) {
      SCOPED_TRACE(words[entry]);
      const int page = pageOf(section, words[entry]);
      ASSERT_GT(page, before);
      before = page;
      EXPECT_EQ(std::optional<int>(page), section.findPageForTocIndex(entry + 1));
      EXPECT_EQ(entry + 1, section.getTocIndexForPage(page));
      // Up to this page and not on it: a label is recorded before its place begins the page (completedPageCount).
      EXPECT_EQ(std::optional<std::string>(std::to_string(7 + entry)),
                section.getNearestPrintedPageLabelAtOrBefore(static_cast<uint16_t>(page)));
      const auto asked = epub->findPrintedPageByLabel(7 + entry);  // Go to printed page
      ASSERT_TRUE(asked);
      EXPECT_EQ(std::optional<uint16_t>(static_cast<uint16_t>(page)), section.getPageForAnchor(asked->anchor));
      // The last place may come with the build's last step, which ends it.
      if (entry < 2) {
        EXPECT_EQ(page, seen[entry]);
      }
    }
  }
}

TEST_F(LinkTarget, ANotePreviewFollowsAnEscapedId) {
  const std::string note = "\xE6\xB3\xA8";
  // The second name makes a link of 214 bytes, longer than the scan for notes once took.
  for (const std::string& file : {std::string("notes.xhtml"), repeated("\xE7\xAB\xA0", 22) + ".xhtml"}) {
    for (const std::string& id : {note, escaped(note)}) {
      SCOPED_TRACE(file + "#" + id);
      fs::remove_all(work / "cache");
      const auto epub =
          bookOf({{"start.xhtml",
                   "<p>Text<a epub:type=\"noteref\" href=\"" + escaped(file) + "#" + escaped(id) + "\">1</a>.</p>"},
                  {file, "<aside epub:type=\"footnote\" id=\"" + id + "\"><p>The note itself</p></aside>"}});
      const auto links = pageLinks(epub, 0);
      ASSERT_EQ(links.size(), 1u);
      ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));
      FootnotePreviews::Lookup lookup;
      std::string preview;
      EXPECT_TRUE(lookup.open(epub->getCachePath(), epub.get(), 0) && lookup.find(links[0].c_str(), preview));
      EXPECT_NE(preview.find("note itself"), std::string::npos) << preview;
      std::string markup;
      EXPECT_TRUE(FootnotePreviews::captureNote(*epub, 0, links[0].c_str(), markup));
      EXPECT_NE(markup.find("note itself"), std::string::npos) << markup;
    }
  }
}
