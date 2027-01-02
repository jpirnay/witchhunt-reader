// KOReader <-> CrossPoint position mapping on a controlled three-chapter book.
//
// A KOSync record carries two positions: an XPath and a book percentage. They measure different
// things. The XPath names an element in the chapter; the percentage is KOReader's rendered page
// over its page count, so images, page breaks and CSS all move it. Our own book percentage is
// inflated-XHTML bytes. A gap of a percent or two between the two percentages is normal.
//
// The book:
//   spine 0  ch12  40 paragraphs as direct children of <body>  (the shape the paragraph LUT keys on);
//                  the first ends in an entity, &mdash;
//   spine 1  ch13  a linked chapter number in <section><header><hgroup><h1><span><a><span>, then
//                  60 paragraphs inside the <section>  (the reporter's book in issue #268)
//   spine 2  ch14  60 body-child paragraphs, then a tag that is not XML, so the XPath resolver fails
//                  on this chapter the way it fails on the device when the inflate ring cannot be
//                  allocated, and the mapper has to fall back to the percentage
//
// Three groups of cases:
//   1. The resolver succeeds (#268). An exact match is used as is, whatever the percentage says.
//      An inexact match (an ancestor stands in for an element this parse does not have) still
//      defers to the percentage, because the reverse mapper anchors a text-less wrapper at its
//      END tag and would otherwise land on the chapter's last page.
//   2. The resolver fails. The spine still comes from the XPath; the page comes from the
//      percentage, clamped to that spine, except for a chapter-start XPath, which pins page 0.
//   3. The XPath carries no usable spine. Everything comes from the percentage.
// Plus the forward direction's edges: first page, last page, one-page and zero-page chapters.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <string>

#include "Epub.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "KOReaderSync/ChapterXPathIndexer.h"
#include "KOReaderSync/ChapterXPathIndexerInternal.h"
#include "KOReaderSync/ProgressMapper.h"
#include "StoredZipWriter.h"
#include "SyntheticBook.h"
#include "src/activities/reader/EpubNavigationTarget.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

constexpr int kFlatSpine = 0;      // DocFragment[1]
constexpr int kSectionSpine = 1;   // DocFragment[2]
constexpr int kBrokenSpine = 2;    // DocFragment[3]
constexpr int kPagesInSpine = 40;  // the reader's page count for whichever chapter is current

// `tail` is appended to the first paragraph's text.
std::string paragraphs(const char* label, const int count, const char* tail = "") {
  std::string out;
  for (int i = 1; i <= count; ++i) {
    out += "<p>" + std::string(label) + " paragraph " + std::to_string(i) +
           " carries enough ordinary words to give it some weight on the page, and then a second"
           " clause long enough that a page can end inside it, which takes the better part of five lines of the"
           " page, so that the next page opens inside one." +
           (i == 1 ? tail : "") + "</p>\n";
  }
  return out;
}

std::string xhtml(const std::string& body) {
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\">"
         "<head><title>C</title></head><body>\n" +
         body + "\n</body></html>\n";
}

struct ProgressMapperFixture : testing::Test {
  fs::path work;
  std::shared_ptr<Epub> epub;

  void SetUp() override {
    work = hostTempDir() /
           (std::string("progress_mapper_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);

    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile "
            "full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");
    zip.add("content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\">\n<metadata "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">progressmapper</dc:identifier>"
            "<dc:title>Progress mapper</dc:title><dc:language>en</dc:language></metadata>\n<manifest>\n"
            "<item id=\"c1\" href=\"ch12.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
            "<item id=\"c2\" href=\"ch13.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
            "<item id=\"c3\" href=\"ch14.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
            "</manifest>\n<spine><itemref idref=\"c1\"/><itemref idref=\"c2\"/><itemref idref=\"c3\"/></spine>\n"
            "</package>\n");
    zip.add("ch12.xhtml", xhtml(paragraphs("Earlier", 40, " &mdash;")));
    zip.add("ch13.xhtml", xhtml("<section><header><hgroup><h1><span><a href=\"toc.xhtml\"><span>Chapter 13</span></a>"
                                "</span><span>The Title</span></h1></hgroup></header>\n" +
                                paragraphs("Target", 60) + "</section>"));
    // A comment that never ends: the SAX parser fails at the end of the file, the reverse mapper
    // reports no match, and ProgressMapper takes its no-resolver path.
    zip.add("ch14.xhtml", xhtml(paragraphs("Broken", 60) + "<!-- "));
    const std::string path = (work / "book.epub").string();
    zip.write(path);

    epub = std::make_shared<Epub>(path, (work / "cache").string());
    ASSERT_TRUE(epub->load(true));
    epub->setupCacheDir();
  }
  void TearDown() override {
    epub.reset();
    fs::remove_all(work);
  }

  // The book percentage of a point `fraction` of the way through `spine`, by bytes, floored to the
  // billionth as Epub::calculateProgress floors it. fraction may run below 0 or above 1 to reach into
  // the neighbouring chapters.
  ProgressPpb percentageInto(const int spine, const double fraction) const {
    const double start = spine > 0 ? static_cast<double>(epub->getCumulativeSpineItemSize(spine - 1)) : 0.0;
    const double size = static_cast<double>(epub->getCumulativeSpineItemSize(spine)) - start;
    const double share = (start + fraction * size) / static_cast<double>(epub->getBookSize());
    return ProgressPpb(static_cast<uint32_t>(std::clamp(share, 0.0, 1.0) * ProgressPpb::kWhole));
  }

  // Maps as the sync activity does: the reader is open on `currentSpine` with kPagesInSpine pages.
  // nullopt is a record whose percentage is no usable number.
  CrossPointPosition map(const std::string& xpath, const std::optional<ProgressPpb> percentage,
                         const int currentSpine = kSectionSpine) const {
    return ProgressMapper::toCrossPoint(epub, {xpath, percentage}, currentSpine, kPagesInSpine);
  }
};

// --- 1. The resolver succeeds -------------------------------------------------------------------

TEST_F(ProgressMapperFixture, ChapterHeadingStaysOnFirstPageWhenPercentageRunsAhead) {
  const ProgressPpb percentage = percentageInto(kSectionSpine, 0.3);
  // The scenario only means something if the old reconcile would have fired: more than 1% of the
  // book past the chapter's start, inside the same spine.
  ASSERT_GT(distance(percentage, percentageInto(kSectionSpine, 0.0)), ProgressPpb::kWhole / 100);

  const auto pos = map("/body/DocFragment[2]/body/section/header/hgroup/h1/span[1]/a/span/text().0", percentage);

  EXPECT_EQ(pos.spineIndex, kSectionSpine);
  EXPECT_EQ(pos.pageNumber, 0);
}

TEST_F(ProgressMapperFixture, MidChapterXPathWinsOverDisagreeingPercentage) {
  const ProgressPpb percentage = percentageInto(kSectionSpine, 0.05);

  // p[30] of 60 equal paragraphs: just under half way, so about page 19 of 40.
  const auto pos = map("/body/DocFragment[2]/body/section/p[30]/text().0", percentage);

  ASSERT_GT(distance(percentageInto(kSectionSpine, 0.48), percentage), ProgressPpb::kWhole / 100);
  EXPECT_EQ(pos.spineIndex, kSectionSpine);
  EXPECT_NEAR(pos.pageNumber, 19, 2);
}

TEST_F(ProgressMapperFixture, ExactXPathWinsOverPercentageInAnotherSpine) {
  // KOReader's percentage says the previous chapter; the XPath says this one. The XPath names
  // an element, the percentage is an estimate: the element wins.
  const ProgressPpb percentage = percentageInto(kFlatSpine, 0.5);

  const auto pos = map("/body/DocFragment[2]/body/section/p[30]/text().0", percentage);

  EXPECT_EQ(pos.spineIndex, kSectionSpine);
  EXPECT_NEAR(pos.pageNumber, 19, 2);
}

TEST_F(ProgressMapperFixture, ExactXPathIgnoresAnUnusablePercentage) {
  const auto pos = map("/body/DocFragment[2]/body/section/header/hgroup/h1/span[1]/a/span/text().0", std::nullopt);

  EXPECT_EQ(pos.spineIndex, kSectionSpine);
  EXPECT_EQ(pos.pageNumber, 0);
}

TEST_F(ProgressMapperFixture, AncestorOnlyMatchStillDefersToPercentage) {
  const ProgressPpb percentage = percentageInto(kSectionSpine, 0.4);

  // There is no div in this chapter, so only the enclosing section matches, and at its END tag.
  const auto pos = map("/body/DocFragment[2]/body/section/div[4]/p[2]/text().0", percentage);

  EXPECT_EQ(pos.spineIndex, kSectionSpine);
  EXPECT_NEAR(pos.pageNumber, 16, 1);  // 0.4 of 40 pages, not the last page
}

TEST_F(ProgressMapperFixture, AncestorOnlyMatchKeepsTheXPathSpineWhenPercentageIsElsewhere) {
  // The percentage can only stand in for the page when it falls in the XPath's own spine. Here it
  // does not, so the spine is still the XPath's; the page is whatever the ancestor resolved to.
  const ProgressPpb percentage = percentageInto(kFlatSpine, 0.5);

  const auto pos = map("/body/DocFragment[2]/body/section/div[4]/p[2]/text().0", percentage);

  EXPECT_EQ(pos.spineIndex, kSectionSpine);
}

TEST_F(ProgressMapperFixture, BodyChildParagraphXPathCarriesTheParagraphIndex) {
  // The reader snaps to the page where p[25] starts through the section cache's paragraph LUT,
  // which only knows direct children of <body>. The mapper has to hand the index over.
  const auto pos = map("/body/DocFragment[1]/body/p[25]/text().0", percentageInto(kFlatSpine, 0.6), kFlatSpine);

  EXPECT_EQ(pos.spineIndex, kFlatSpine);
  EXPECT_TRUE(pos.hasParagraphIndex);
  EXPECT_EQ(pos.paragraphIndex, 25);
}

TEST_F(ProgressMapperFixture, NestedParagraphXPathCarriesNoParagraphIndex) {
  // p[30] inside <section> is not the 30th <p> child of <body>, so the LUT could not use it.
  const auto pos = map("/body/DocFragment[2]/body/section/p[30]/text().0", percentageInto(kSectionSpine, 0.5));

  EXPECT_FALSE(pos.hasParagraphIndex);
}

// --- 2. The resolver fails ----------------------------------------------------------------------

TEST_F(ProgressMapperFixture, UnresolvedChapterStartPinsFirstPage) {
  const ProgressPpb percentage = percentageInto(kBrokenSpine, 0.3);

  const auto pos = map("/body/DocFragment[3]/body/h1/text().0", percentage);

  EXPECT_EQ(pos.spineIndex, kBrokenSpine);
  EXPECT_EQ(pos.pageNumber, 0);
}

TEST_F(ProgressMapperFixture, UnresolvedChapterStartKeepsTheXPathSpineWhenPercentageIsElsewhere) {
  const ProgressPpb percentage = percentageInto(kFlatSpine, 0.5);

  const auto pos = map("/body/DocFragment[3]/body/h1/text().0", percentage);

  EXPECT_EQ(pos.spineIndex, kBrokenSpine);
  EXPECT_EQ(pos.pageNumber, 0);
}

// Only the first of each kind is the chapter's start. What stands further on goes by the percentage.
TEST_F(ProgressMapperFixture, OnlyTheFirstOfEachKindIsAnUnresolvedChapterStart) {
  const ProgressPpb percentage = percentageInto(kBrokenSpine, 0.4);
  for (const char* const start :
       {"/body/DocFragment[3].0", "/body/DocFragment[3]/body.0", "/body/DocFragment[3]/body/h1/text().0",
        "/body[1]/DocFragment[3]/body[1]/h1[1]/text()[1].0", "/body/DocFragment[3]/body/div.0",
        "/body/DocFragment[3]/body/section/header/h1/span.0", "/body/DocFragment[3]/body/div[1]/div[1]/h2[1].0"}) {
    EXPECT_EQ(map(start, percentage, kBrokenSpine).pageNumber, 0) << start;
  }
  for (const char* const inside :
       {"/body/DocFragment[3]/body/div[21]/text().0", "/body/DocFragment[3]/body/h2[20]/span.0",
        "/body[1]/DocFragment[3]/body[1]/h2[20]/span[1]/text()[1].0", "/body/DocFragment[3]/body/div/h2[11].0",
        "/body/DocFragment[3]/body/div/text()[12].0"}) {
    EXPECT_NEAR(map(inside, percentage, kBrokenSpine).pageNumber, 16, 1) << inside;  // 0.4 of 40 pages
  }
}

TEST_F(ProgressMapperFixture, UnresolvedParagraphTakesThePageFromThePercentage) {
  const ProgressPpb percentage = percentageInto(kBrokenSpine, 0.4);

  const auto pos = map("/body/DocFragment[3]/body/p[30]/text().0", percentage, kBrokenSpine);

  EXPECT_EQ(pos.spineIndex, kBrokenSpine);
  EXPECT_NEAR(pos.pageNumber, 16, 1);  // 0.4 of 40 pages
  // The index is string-derived, so it survives the failed resolve and the reader can still snap.
  EXPECT_TRUE(pos.hasParagraphIndex);
  EXPECT_EQ(pos.paragraphIndex, 30);
}

TEST_F(ProgressMapperFixture, UnresolvedParagraphWithPercentageBeforeTheSpineClampsToFirstPage) {
  const ProgressPpb percentage = percentageInto(kBrokenSpine, -0.5);

  const auto pos = map("/body/DocFragment[3]/body/p[30]/text().0", percentage, kBrokenSpine);

  EXPECT_EQ(pos.spineIndex, kBrokenSpine);
  EXPECT_EQ(pos.pageNumber, 0);
}

TEST_F(ProgressMapperFixture, UnresolvedParagraphWithPercentageBeyondTheSpineClampsToLastPage) {
  // A record past the end of the book (KOReader's percentages never are) reads as its end.
  const auto pos = map("/body/DocFragment[3]/body/p[30]/text().0", ProgressPpb(1500000000), kBrokenSpine);

  EXPECT_EQ(pos.spineIndex, kBrokenSpine);
  EXPECT_EQ(pos.pageNumber, kPagesInSpine - 1);
}

TEST_F(ProgressMapperFixture, UnresolvedParagraphWithUnusablePercentageLandsOnFirstPage) {
  const auto pos = map("/body/DocFragment[3]/body/p[30]/text().0", std::nullopt, kBrokenSpine);

  EXPECT_EQ(pos.spineIndex, kBrokenSpine);
  EXPECT_EQ(pos.pageNumber, 0);
  EXPECT_TRUE(pos.hasParagraphIndex);
}

// --- 3. No usable spine in the XPath ------------------------------------------------------------
//
// An empty XPath, DocFragment[0] and one past the last spine take the same branch as a path with no
// DocFragment at all: XPathSpine (XPathExtractionTest) pins which strings yield no spine, and
// ASpineFromTheXPathIsTrustedAndOneFromThePercentageIsNot the range check.

TEST_F(ProgressMapperFixture, NoDocFragmentFallsBackToThePercentageSpine) {
  const auto pos = map("/body/p[3]", percentageInto(kSectionSpine, 0.5));

  EXPECT_EQ(pos.spineIndex, kSectionSpine);
  EXPECT_NEAR(pos.pageNumber, 20, 1);
  EXPECT_FALSE(pos.hasParagraphIndex);
}

// A record from a web reader or a Kobo has no XPath of ours. Its page is a guess from the open chapter's count, and
// there is none before a book is open; the share of the chapter needs no count.
TEST_F(ProgressMapperFixture, APercentageAloneGivesItsShareOfTheChapter) {
  for (const int pagesInOpenSpine : {0, 1, kPagesInSpine}) {
    const auto pos =
        ProgressMapper::toCrossPoint(epub, {"", percentageInto(kFlatSpine, 0.7)}, kSectionSpine, pagesInOpenSpine);

    EXPECT_EQ(pos.spineIndex, kFlatSpine);
    ASSERT_TRUE(pos.spineShare.has_value()) << pagesInOpenSpine;
    // To a byte of the book, which is what the share is worked out in.
    EXPECT_LT(distance(*pos.spineShare, ProgressPpb(700000000)), 20000u) << pagesInOpenSpine;
  }
  EXPECT_FALSE(map("", std::nullopt).spineShare.has_value());
}

// Sent as a percentage and taken back in the same layout, no page drifts. From the second on: a chapter's first page is
// the end of the one before (PercentageAtASpineBoundaryIsTheEndOfTheEarlierSpine).
TEST_F(ProgressMapperFixture, APagesPercentageComesBackToThatPage) {
  for (int page = 1; page < kPagesInSpine; ++page) {
    const auto pos = map("", ProgressMapper::percentageFor(epub, kSectionSpine, page, kPagesInSpine));
    EXPECT_EQ(pos.spineIndex, kSectionSpine) << page;
    ASSERT_TRUE(pos.spineShare.has_value()) << page;
    EXPECT_EQ(std::min(static_cast<int>(pos.spineShare->partOf(kPagesInSpine)), kPagesInSpine - 1), page);
  }
}

TEST_F(ProgressMapperFixture, PercentageZeroIsTheStartOfTheBook) {
  const auto pos = map("", ProgressPpb());

  EXPECT_EQ(pos.spineIndex, 0);
  EXPECT_EQ(pos.pageNumber, 0);
}

TEST_F(ProgressMapperFixture, PercentageOneIsTheLastPageOfTheLastSpine) {
  const auto pos = map("", ProgressPpb(ProgressPpb::kWhole), kBrokenSpine);

  EXPECT_EQ(pos.spineIndex, kBrokenSpine);
  EXPECT_EQ(pos.pageNumber, kPagesInSpine - 1);
}

TEST_F(ProgressMapperFixture, PercentageAtASpineBoundaryIsTheEndOfTheEarlierSpine) {
  // The byte exactly at the boundary belongs to both "the end of 12" and "the start of 13".
  // Either would be right; this pins which one, so a change is noticed.
  const auto pos = map("", percentageInto(kFlatSpine, 1.0), kFlatSpine);

  EXPECT_EQ(pos.spineIndex, kFlatSpine);
  EXPECT_EQ(pos.pageNumber, kPagesInSpine - 1);
  // Worked out in whole bytes of the book, so it can be one short of the end: the last page all the same.
  ASSERT_TRUE(pos.spineShare.has_value());
  for (const uint32_t pages : {1u, 40u, 2000u}) {
    EXPECT_EQ(std::min(pos.spineShare->partOf(pages), pages - 1), pages - 1) << pages;
  }
}

TEST_F(ProgressMapperFixture, UnusablePercentageAndNoXPathGiveNoPlace) {
  for (const char* const xpath : {"", "/body/p[3]", "/body/DocFragment[99]/body/p[1]"}) {
    const auto pos = map(xpath, std::nullopt);
    // Not the start of the book, which these say.
    EXPECT_EQ(pos.spineIndex, 0) << xpath;
    EXPECT_EQ(pos.pageNumber, 0) << xpath;
    EXPECT_FALSE(pos.isPlaced()) << xpath;
  }
  EXPECT_TRUE(map("", ProgressPpb()).isPlaced()) << "0 % is a place";
  EXPECT_TRUE(map("/body/DocFragment[1]/body/p[3]", std::nullopt).isPlaced());
  EXPECT_TRUE(map("/body/DocFragment[3]/body/p[30]", std::nullopt, kBrokenSpine).isPlaced());
}

// --- The forward direction's edges --------------------------------------------------------------

TEST_F(ProgressMapperFixture, FirstPageUploadsAsTheChapterStart) {
  const auto ko = ProgressMapper::toKOReader(epub, {kSectionSpine, 0, kPagesInSpine});

  EXPECT_EQ(ko.percentage, percentageInto(kSectionSpine, 0.0));
  EXPECT_EQ(ko.xpath.rfind("/body/DocFragment[2]/body/", 0), 0u) << ko.xpath;

  const auto back = ProgressMapper::toCrossPoint(epub, ko, kSectionSpine, kPagesInSpine);
  EXPECT_EQ(back.spineIndex, kSectionSpine);
  EXPECT_EQ(back.pageNumber, 0);
}

TEST_F(ProgressMapperFixture, LastPageUploadsAsTheLastParagraphAndComesBackThere) {
  // The two passes of the forward mapper count the chapter's text separately. If they ever
  // disagreed, the last page's target would be unreachable, the XPath would fall back to the
  // chapter's root, and the position would come back as page 0. What it does come back as is
  // the first page of the last paragraph: an upload names the paragraph, not the character,
  // and 60 paragraphs over 40 pages put p[60]'s start on page 38.
  const auto ko = ProgressMapper::toKOReader(epub, {kSectionSpine, kPagesInSpine - 1, kPagesInSpine});

  EXPECT_EQ(ko.percentage, percentageInto(kSectionSpine, 1.0));
  EXPECT_EQ(ko.xpath, "/body/DocFragment[2]/body/section[1]/p[60]");

  const auto back = ProgressMapper::toCrossPoint(epub, ko, kSectionSpine, kPagesInSpine);
  EXPECT_EQ(back.spineIndex, kSectionSpine);
  EXPECT_EQ(back.pageNumber, kPagesInSpine - 2);
}

TEST_F(ProgressMapperFixture, AChapterIsCountedOnItsOwnWhateverWasSyncedBefore) {
  // The mapper keeps the length of the chapter it counted last. Taken for another chapter's it would put the place far
  // from the page.
  const auto place = [&](const int spine) {
    return ProgressMapper::toKOReader(epub, {spine, 20, kPagesInSpine}).xpath;
  };
  const std::string first = place(0);
  const std::string second = place(kSectionSpine);
  EXPECT_EQ(place(kSectionSpine), second);
  EXPECT_EQ(place(0), first);
  EXPECT_EQ(place(kSectionSpine), second);
  // Half way through 40 and through 60 paragraphs.
  EXPECT_NE(first.find("/p[2"), std::string::npos) << first;
  EXPECT_NE(second.find("/p[3"), std::string::npos) << second;
}

TEST_F(ProgressMapperFixture, OnePageChapterUploadsAsItsStart) {
  const auto ko = ProgressMapper::toKOReader(epub, {kSectionSpine, 0, 1});

  EXPECT_EQ(ko.percentage, percentageInto(kSectionSpine, 0.0));
}

TEST_F(ProgressMapperFixture, ChapterWithNoPageCountUploadsAsItsStart) {
  // 0/0 is the finished-book sentinel in progress.bin; the reader rewrites it before syncing, but
  // the mapper must not divide by it either way.
  const auto ko = ProgressMapper::toKOReader(epub, {kSectionSpine, 0, 0});

  EXPECT_EQ(ko.percentage, percentageInto(kSectionSpine, 0.0));
}

// --- What the comparison sees -------------------------------------------------------------------

TEST_F(ProgressMapperFixture, ASpineFromTheXPathIsTrustedAndOneFromThePercentageIsNot) {
  EXPECT_TRUE(map("/body/DocFragment[2]/body/section/p[30]/text().0", percentageInto(kSectionSpine, 0.5))
                  .hasResolvedSpineIndex);
  // Still trusted when the resolver fails: the spine is string-derived.
  EXPECT_TRUE(map("/body/DocFragment[3]/body/p[30]/text().0", percentageInto(kBrokenSpine, 0.4), kBrokenSpine)
                  .hasResolvedSpineIndex);
  EXPECT_FALSE(map("", percentageInto(kFlatSpine, 0.5)).hasResolvedSpineIndex);
  EXPECT_FALSE(map("/body/DocFragment[99]/body/p[1]", percentageInto(kFlatSpine, 0.5)).hasResolvedSpineIndex);
}

TEST_F(ProgressMapperFixture, UnparseableChapterUploadsAsItsRoot) {
  // The forward mapper cannot count the chapter's text, so all it can say is "this chapter".
  const auto ko = ProgressMapper::toKOReader(epub, {kBrokenSpine, 20, kPagesInSpine});

  EXPECT_EQ(ko.xpath, "/body/DocFragment[3]/body");
  // The chapter share is floored to the billionth before the book's: a billionth or two apart at most.
  ASSERT_TRUE(ko.percentage.has_value());
  EXPECT_NEAR(ko.percentage->ppb(), percentageInto(kBrokenSpine, 20.0 / (kPagesInSpine - 1)).ppb(), 2);
}

// --- Push by content offset ---------------------------------------------------------------------
//
// With the chapter laid out, a page's start is a visible-text offset in the section cache. The
// push names the text at that offset to the character, in the shape KOReader itself emits.

// Lays `spine` out with the stub renderer and loads the section cache, LUTs included.
std::unique_ptr<Section> buildSection(const std::shared_ptr<Epub>& epub, const int spine, GfxRenderer& renderer) {
  Section::BuildParams p;
  p.viewportWidth = 480;
  p.viewportHeight = 800;
  p.fontSizeNormalization = false;
  auto section = std::make_unique<Section>(epub, spine, renderer);
  EXPECT_TRUE(section->createSectionFile(p, {}, true));
  EXPECT_TRUE(section->loadSectionFile(p));
  return section;
}

struct OffsetPushFixture : ProgressMapperFixture {
  GfxRenderer renderer;

  std::unique_ptr<Section> build(const int spine) { return buildSection(epub, spine, renderer); }

  CrossPointPosition pageWithOffset(const Section& section, const int spine, const int page) const {
    CrossPointPosition pos{};
    pos.spineIndex = spine;
    pos.pageNumber = page;
    pos.totalPages = section.pageCount;
    if (const auto off = section.getVisibleTextOffsetForPage(static_cast<uint16_t>(page))) {
      pos.visibleTextOffset = *off;
      pos.hasVisibleTextOffset = true;
    }
    return pos;
  }
};

TEST_F(OffsetPushFixture, AMidParagraphPageStartPushesAsATextPoint) {
  const auto section = build(kSectionSpine);
  ASSERT_GT(section->pageCount, 3);
  // 60 equal paragraphs of four lines and more with the stub renderer: page 2 starts inside a
  // paragraph, not at its first word (page 1 happens to start at one). Shorter paragraphs would
  // not do: widow and orphan control never splits one of three lines or fewer.
  const auto pos = pageWithOffset(*section, kSectionSpine, 2);
  ASSERT_TRUE(pos.hasVisibleTextOffset);

  const auto ko = ProgressMapper::toKOReader(epub, pos);
  // "Target paragraph 13 carries ... a second clause long enough that a page can end inside it, " is 154
  // codepoints: the page opens on "which takes".
  EXPECT_EQ(ko.xpath, "/body/DocFragment[2]/body/section[1]/p[13]/text()[1].154");
}

// A sync right after a jump to a bookmark or a search hit: the text is known, the chapter's pages are not yet.
TEST_F(OffsetPushFixture, ATextInAChapterWithNoPageCountPushesItsOwnShare) {
  const auto section = build(kSectionSpine);
  const int last = section->pageCount - 1;
  ASSERT_GT(last, 3);
  std::optional<ProgressPpb> before;
  for (const int page : {0, last / 2, last}) {
    const auto counted = pageWithOffset(*section, kSectionSpine, page);
    ASSERT_TRUE(counted.hasVisibleTextOffset);
    auto uncounted = counted;
    uncounted.pageNumber = page > 0 ? 1 : 0;
    uncounted.totalPages = 0;

    const auto ko = ProgressMapper::toKOReader(epub, uncounted);
    EXPECT_EQ(ko.xpath, ProgressMapper::toKOReader(epub, counted).xpath);
    ASSERT_TRUE(ko.percentage.has_value());
    // By the text, not by the pages: a page's share of 60 equal paragraphs, to about a page.
    const double share = static_cast<double>(page) / section->pageCount;
    EXPECT_NEAR(
        ko.percentage->ppb(), percentageInto(kSectionSpine, share).ppb(),
        percentageInto(kSectionSpine, 1.0 / section->pageCount).ppb() - percentageInto(kSectionSpine, 0.0).ppb())
        << "page " << page;
    if (before) EXPECT_GT(ko.percentage->ppb(), before->ppb()) << "page " << page;
    before = ko.percentage;
  }
}

// A chapter cut short has pages for the start of its text only. By them its last page was the chapter's end, and of the
// last chapter the book's: the server was told 100 %.
TEST_F(OffsetPushFixture, APageOfAChapterCutShortPushesTheTextsShare) {
  const auto section = build(kSectionSpine);
  const int pages = section->pageCount;
  ASSERT_GT(pages, 8);
  const int kept = pages / 2;  // as if the build had ended there
  const auto whole = pageWithOffset(*section, kSectionSpine, kept - 1);
  ASSERT_TRUE(whole.hasVisibleTextOffset);
  auto cut = whole;
  cut.totalPages = kept;
  const auto byPages = ProgressMapper::toKOReader(epub, cut);
  ASSERT_EQ(byPages.percentage, percentageInto(kSectionSpine, 1.0)) << "what the mark is for";

  cut.pagesEndEarly = true;
  const auto ko = ProgressMapper::toKOReader(epub, cut);
  EXPECT_EQ(ko.xpath, ProgressMapper::toKOReader(epub, whole).xpath);
  ASSERT_TRUE(ko.percentage.has_value());
  const uint32_t aPage = percentageInto(kSectionSpine, 1.0 / pages).ppb() - percentageInto(kSectionSpine, 0.0).ppb();
  EXPECT_NEAR(ko.percentage->ppb(), percentageInto(kSectionSpine, static_cast<double>(kept - 1) / pages).ppb(), aPage);

  // No text known for the page: by the pages, but never the chapter's end, nor its start.
  cut.hasVisibleTextOffset = false;
  const auto noText = ProgressMapper::toKOReader(epub, cut);
  ASSERT_TRUE(noText.percentage.has_value());
  EXPECT_LT(noText.percentage->ppb(), percentageInto(kSectionSpine, 1.0).ppb());
  EXPECT_GT(noText.percentage->ppb(), percentageInto(kSectionSpine, 0.5).ppb());
}

TEST_F(OffsetPushFixture, APageStartingAtAParagraphPushesAsItsFirstCodepoint) {
  const auto section = build(kSectionSpine);
  ASSERT_GT(section->pageCount, 3);
  const auto pos = pageWithOffset(*section, kSectionSpine, 1);
  ASSERT_TRUE(pos.hasVisibleTextOffset);

  const auto ko = ProgressMapper::toKOReader(epub, pos);
  EXPECT_EQ(ko.xpath, "/body/DocFragment[2]/body/section[1]/p[7]/text()[1].0");
}

TEST_F(OffsetPushFixture, TheChapterStartPushesAsOffsetZeroOfItsFirstText) {
  const auto section = build(kSectionSpine);
  const auto pos = pageWithOffset(*section, kSectionSpine, 0);
  ASSERT_TRUE(pos.hasVisibleTextOffset);
  const auto ko = ProgressMapper::toKOReader(epub, pos);
  // The heading's text sits inside inline elements (span/a/span): a text point inside them.
  EXPECT_EQ(ko.xpath,
            "/body/DocFragment[2]/body/section[1]/header[1]/hgroup[1]/h1[1]/span[1]/a[1]/span[1]/text()[1].0");
}

TEST_F(OffsetPushFixture, WithoutAnOffsetThePushUsesTheFraction) {
  CrossPointPosition pos{};
  pos.spineIndex = kSectionSpine;
  pos.pageNumber = 20;
  pos.totalPages = 40;
  const auto ko = ProgressMapper::toKOReader(epub, pos);
  EXPECT_EQ(ko.xpath.rfind("/body/DocFragment[2]/body/section[1]/p[", 0), 0u) << ko.xpath;
  EXPECT_EQ(ko.xpath.find("/text()"), std::string::npos) << ko.xpath;
}

TEST_F(OffsetPushFixture, AParagraphAfterAnEntityPushesToTheExactCodepoint) {
  // p[1] ends in &mdash;: the section counts it as its expansion, and so must the push, or every
  // later page's text point would be off by the entity's length.
  const auto section = build(kFlatSpine);
  ASSERT_GT(section->pageCount, 1);
  const auto pos = pageWithOffset(*section, kFlatSpine, 1);
  ASSERT_TRUE(pos.hasVisibleTextOffset);
  const auto ko = ProgressMapper::toKOReader(epub, pos);
  // "Earlier paragraph 7 carries ... a second clause long enough that a page can end inside it, " is 154
  // codepoints: the page opens on "which takes".
  EXPECT_EQ(ko.xpath, "/body/DocFragment[1]/body/p[7]/text()[1].154");
}

// --- Pull by content offset ---------------------------------------------------------------------
//
// A text point matched exactly names a point in the chapter's visible text; the reader turns that
// offset into the page it falls on through the section's LUT. Nothing else carries an offset: an
// inexact match is only a stand-in for the element KOReader named, and an element matched exactly
// is anchored at its first direct text or, lacking any, at its END tag, which is no page start.

TEST_F(ProgressMapperFixture, AnExactMatchCarriesItsOffset) {
  const auto pos = map("/body/DocFragment[2]/body/section/p[30]/text().0", percentageInto(kSectionSpine, 0.5));
  EXPECT_TRUE(pos.hasVisibleTextOffset);
  EXPECT_GT(pos.visibleTextOffset, 0u);
  // p[30] of 60 equal paragraphs: a little under half the chapter's text.
  const auto total = ChapterXPathIndexerInternal::countTotalTextBytes(epub, kSectionSpine);
  ASSERT_TRUE(total.has_value());
  EXPECT_NEAR(static_cast<double>(pos.visibleTextOffset) / static_cast<double>(*total), 0.48, 0.02);
}

TEST_F(ProgressMapperFixture, TheChapterHeadingCarriesOffsetZero) {
  const auto pos = map("/body/DocFragment[2]/body/section/header/hgroup/h1/span[1]/a/span/text().0",
                       percentageInto(kSectionSpine, 0.3));
  EXPECT_TRUE(pos.hasVisibleTextOffset);
  EXPECT_EQ(pos.visibleTextOffset, 0u);
}

TEST_F(ProgressMapperFixture, AnInexactMatchCarriesNoOffset) {
  const std::string xpath = "/body/DocFragment[2]/body/section/div[4]/p[2]/text().0";
  // The chapter has no div: the resolver does match, but only through a stand-in.
  ProgressPpb intra;
  bool exact = true;
  ASSERT_TRUE(ChapterXPathIndexer::findProgressForXPath(epub, kSectionSpine, xpath, intra, exact));
  ASSERT_FALSE(exact);

  EXPECT_FALSE(map(xpath, percentageInto(kSectionSpine, 0.4)).hasVisibleTextOffset);
}

TEST_F(ProgressMapperFixture, AFailedResolveCarriesNoOffset) {
  EXPECT_FALSE(map("/body/DocFragment[3]/body/p[30]/text().0", percentageInto(kBrokenSpine, 0.4), kBrokenSpine)
                   .hasVisibleTextOffset);
}

TEST_F(OffsetPushFixture, AMidParagraphPageStartPullsBackToItsOffset) {
  const auto section = build(kSectionSpine);
  ASSERT_GT(section->pageCount, 3);
  const auto pos = pageWithOffset(*section, kSectionSpine, 2);  // see AMidParagraphPageStart...
  ASSERT_TRUE(pos.hasVisibleTextOffset);

  const auto ko = ProgressMapper::toKOReader(epub, pos);
  const auto back = ProgressMapper::toCrossPoint(epub, ko, kSectionSpine, section->pageCount);
  ASSERT_TRUE(back.hasVisibleTextOffset) << ko.xpath;
  EXPECT_EQ(back.visibleTextOffset, pos.visibleTextOffset) << ko.xpath;
  EXPECT_EQ(section->getPageForVisibleTextOffset(back.visibleTextOffset), std::optional<uint16_t>(2));
}

TEST_F(OffsetPushFixture, AParagraphAfterAnEntityPullsBackToItsOffset) {
  const auto section = build(kFlatSpine);
  ASSERT_GT(section->pageCount, 1);
  const auto pos = pageWithOffset(*section, kFlatSpine, 1);
  ASSERT_TRUE(pos.hasVisibleTextOffset);

  const auto ko = ProgressMapper::toKOReader(epub, pos);
  const auto back = ProgressMapper::toCrossPoint(epub, ko, kFlatSpine, section->pageCount);
  ASSERT_TRUE(back.hasVisibleTextOffset) << ko.xpath;
  EXPECT_EQ(back.visibleTextOffset, pos.visibleTextOffset) << ko.xpath;
  EXPECT_EQ(section->getPageForVisibleTextOffset(back.visibleTextOffset), std::optional<uint16_t>(1));
}

// Positions that name an element and no text in it. KOReader sends them after a jump from its contents list, until the
// page is turned, and Kavita always.
struct ElementPullFixture : testing::Test {
  fs::path work;
  int bookCount = 0;
  GfxRenderer renderer;

  void SetUp() override {
    work =
        hostTempDir() / (std::string("element_pull_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  std::shared_ptr<Epub> book(const std::string& body, const std::vector<SyntheticFile>& extra = {}) {
    return syntheticBook(work, bookCount++, body, extra);
  }

  static CrossPointPosition pull(const std::shared_ptr<Epub>& epub, const std::string& xpath) {
    return ProgressMapper::toCrossPoint(epub, KOReaderPosition{xpath, ProgressPpb(ProgressPpb::kWhole / 2)});
  }

  // The page the reader lands on: applyPendingSyncSession's order of preference (offset, list
  // item, paragraph, estimate), each resolved as NavigationTarget::resolveInto resolves it.
  static int landingPage(const CrossPointPosition& pos, const Section& section) {
    if (pos.hasVisibleTextOffset) {
      if (const auto p = section.getPageForVisibleTextOffset(pos.visibleTextOffset)) return *p;
      return pos.pageNumber;
    }
    if (pos.hasListItemIndex) {
      if (const auto p = section.getPageForListItemIndex(pos.listItemIndex)) return *p;
      if (const auto p = section.getPageForParagraphIndex(pos.listItemIndex)) return *p;
      return pos.pageNumber;
    }
    if (pos.hasParagraphIndex) {
      if (const auto p = section.getPageForParagraphIndex(pos.paragraphIndex)) return *p;
    }
    return pos.pageNumber;
  }
};

// Calibre's shape: every paragraph's text sits in a <span>, so a <p> has no text of its own.
const char* const kSpanParagraphs = "<p><span>first paragraph text</span></p><p><span>second paragraph text</span></p>";

// It did not while an element without text of its own was only looked at once it was read, and then stood for its end.
TEST_F(ElementPullFixture, AnElementIsThePlaceWhereItStarts) {
  const auto epub = book(kSpanParagraphs);

  const auto paragraph = pull(epub, "/body/DocFragment[1]/body/p[2]");
  EXPECT_EQ(paragraph.spineIndex, 0);
  ASSERT_TRUE(paragraph.hasVisibleTextOffset);
  EXPECT_EQ(paragraph.visibleTextOffset, 18u);  // "firstparagraphtext"
  EXPECT_TRUE(paragraph.hasParagraphIndex);
  EXPECT_EQ(paragraph.paragraphIndex, 2);

  // The chapter's root names the chapter only: the percentage beside it says where.
  const auto root = pull(epub, "/body/DocFragment[1]/body");
  EXPECT_FALSE(root.hasVisibleTextOffset);
  EXPECT_EQ(root.spineShare, std::optional<ProgressPpb>(ProgressPpb()));
}

// The elements contents entries point to, in KOReader's spelling before and since 2026 (CrossPoint PR #4688): a
// heading, one inside it, an empty one before it, and what a whole chapter stands in.
TEST_F(ElementPullFixture, AContentsEntryIsThePlaceOfItsElement) {
  const auto epub = book(
      "<div id=\"c1\"><h2><a>one</a></h2><p>aaaa</p></div>"
      "<div id=\"c2\"><section><a id=\"x\"></a><h2><span><a>two</a></span></h2><p>bbbb</p></section></div>");
  for (const char* const position :
       {"/body/DocFragment[1]/body/div[2].0", "/body/DocFragment[1]/body/div[2]/section.0",
        "/body/DocFragment[1]/body/div[2]/section/a.0", "/body/DocFragment[1]/body/div[2]/section/h2.0",
        "/body[1]/DocFragment[1]/body[1]/div[2]/section[1]/h2[1]/span[1]/a[1].0"}) {
    const auto pos = pull(epub, position);
    ASSERT_TRUE(pos.hasVisibleTextOffset) << position;
    EXPECT_EQ(pos.visibleTextOffset, 7u) << position;  // "one" and "aaaa"
  }
}

// Pages of pictures start at the offset of the text after them, so the offset of a chapter's start is no longer its
// first page where that is a picture.
TEST_F(ElementPullFixture, AnElementBeforeTheFirstPictureIsTheChaptersStart) {
  const std::string picture = "<p><img src=\"pic.png\" alt=\"\"/></p>";
  const auto epub = book("<div><div>" + picture + "</div><h1>Title</h1><div>" + picture + "text</div></div>",
                         {{"pic.png", "image/png", syntheticPngHeader(480, 800)}});
  const auto section = buildSection(epub, 0, renderer);
  ASSERT_GE(section->pageCount, 3);

  for (const char* const first : {"div.0", "div/div[1].0", "div/div[1]/p.0", "div/div[1]/p/img.0"}) {
    const auto pos = pull(epub, std::string("/body/DocFragment[1]/body/") + first);
    EXPECT_EQ(pos.spineShare, std::optional<ProgressPpb>(ProgressPpb())) << first;
    EXPECT_EQ(landingPage(pos, *section), 0) << first;
  }
  // The heading after it, and an element with a picture further on.
  EXPECT_EQ(landingPage(pull(epub, "/body/DocFragment[1]/body/div/h1.0"), *section), 1);
  const auto later = pull(epub, "/body/DocFragment[1]/body/div/div[2].0");
  ASSERT_TRUE(later.hasVisibleTextOffset);
  EXPECT_EQ(later.visibleTextOffset, 5u);
}

// KOReader's position for a page that begins with a picture is the whitespace before it, if there is any.
TEST_F(ElementPullFixture, TheWhitespaceBeforeTheFirstPictureIsTheChaptersStart) {
  const auto epub = book("<h2><a id=\"x\"></a> <img src=\"pic.png\" alt=\"\"/> Title</h2><p>text</p>",
                         {{"pic.png", "image/png", syntheticPngHeader(480, 800)}});
  const auto section = buildSection(epub, 0, renderer);
  ASSERT_GE(section->pageCount, 2);
  EXPECT_EQ(landingPage(pull(epub, "/body/DocFragment[1]/body/h2/text()[1].0"), *section), 0);
  EXPECT_EQ(landingPage(pull(epub, "/body/DocFragment[1]/body/h2/text()[2].1"), *section), 1);
}

TEST_F(ElementPullFixture, ATextPointInsideTheSpanCarriesItsOffset) {
  const auto pos = pull(book(kSpanParagraphs), "/body/DocFragment[1]/body/p[2]/span[1]/text().3");
  ASSERT_TRUE(pos.hasVisibleTextOffset);
  // "firstparagraphtext" is 18 visible bytes, "sec" 3 more.
  EXPECT_EQ(pos.visibleTextOffset, 21u);
}

// KOReader may count the text nodes of a paragraph otherwise, or have more text in it. The paragraph it names still
// stands before the first of its kind: in a <div>, where no paragraph index helps, the pull went back to that one.
TEST_F(ElementPullFixture, ATextNodeThatIsNotThereGivesTheStartOfItsElement) {
  const auto offsetOf = [](const std::shared_ptr<Epub>& epub, const std::string& inBody, uint16_t* const li = nullptr) {
    ProgressPpb intra;
    bool exact = true;
    uint32_t offset = UINT32_MAX;
    bool textPoint = true;
    EXPECT_TRUE(ChapterXPathIndexer::findProgressForXPath(epub, 0, "/body/DocFragment[1]/body" + inBody, intra, exact,
                                                          li, &offset, &textPoint))
        << inBody;
    EXPECT_FALSE(exact) << inBody;
    EXPECT_FALSE(textPoint) << inBody;
    return offset;
  };
  const auto plain = book("<div><p>aaaa</p><p>bbbb</p><p>cccc</p></div>");
  EXPECT_EQ(offsetOf(plain, "/div/p[2]/text()[3].0"), 4u);
  EXPECT_EQ(offsetOf(plain, "/div/p[2]/text()[1].99"), 4u);
  EXPECT_EQ(offsetOf(plain, "/div/p[3]/text()[2].1"), 8u);
  // All its text in a child element, or the first of it.
  const auto spans = book("<div><p><span>aaaa</span></p><p><span>bbbb</span></p><p><b>cc</b>cc</p></div>");
  EXPECT_EQ(offsetOf(spans, "/div/p[2]/text()[1].2"), 4u);
  EXPECT_EQ(offsetOf(spans, "/div/p[3]/text()[4].0"), 8u);
  // A list item still names its number.
  uint16_t li = 0;
  EXPECT_EQ(offsetOf(book("<ul><li>aaaa</li><li>bbbb</li></ul>"), "/ul/li[2]/text()[2].0", &li), 4u);
  EXPECT_EQ(li, 2u);
}

// KOReader's position after a followed link opens the page of the link's target, as a link of ours does. That page is
// found in the chapter's own table of ids; the share stands in while there is none, or for an id it does not have.
TEST_F(ElementPullFixture, AFollowedLinkOpensItsTarget) {
  std::string body;
  for (int i = 0; i < 200; ++i) {
    body +=
        "<p id=\"n" + std::to_string(i) + "\">A paragraph with a good many ordinary words for the page to fill up.</p>";
  }
  const auto epub = book(body + "<p id=\"\u00e9t\u00e9\">The last one.</p>");
  const auto section = buildSection(epub, 0, renderer);
  const auto land = [&](const char* const position) {
    const auto pos = pull(epub, position);
    EXPECT_TRUE(pos.hasResolvedSpineIndex) << position;
    EXPECT_FALSE(pos.hasVisibleTextOffset) << position;
    EpubNavigationTarget::makeSynced(pos).resolveInto(*section, 0);
    return section->currentPage;
  };
  const int ofN180 = section->getPageForAnchor("n180").value_or(0);
  ASSERT_GT(ofN180, section->pageCount / 2 + 1);

  EXPECT_EQ(land("#_doc_fragment_0_ n180"), ofN180);
  EXPECT_EQ(land("#_doc_fragment_0_n180"), ofN180);
  EXPECT_EQ(land("#_doc_fragment_0_ %C3%A9t%C3%A9"), section->pageCount - 1);  // as the link in the book writes it
  EXPECT_EQ(land("#_doc_fragment_0"), 0);
  EXPECT_EQ(land("#_doc_fragment_0_ nowhere"), section->pageCount / 2);  // pull() names half of the book

  // Left before the chapter is laid out, the book opens near it again: the record of a place holds no id.
  const auto saved = EpubNavigationTarget::makeSynced(pull(epub, "#_doc_fragment_0_ n180")).placeToSave(0, nullptr);
  ASSERT_TRUE(saved.has_value());
  EXPECT_EQ(saved->pageCount, EpubProgressRecord::kShareParts);
  EXPECT_NEAR(saved->page, EpubProgressRecord::kShareParts / 2, 1);
}

TEST_F(ElementPullFixture, AnElementPullOfALongParagraphLandsWhereItStarts) {
  std::string text;
  for (int i = 0; i < 80; ++i) text += "The second paragraph runs on with ordinary words for a while. ";
  const auto epub = book("<p><span>first paragraph text</span></p><p><span>" + text + "</span></p>");
  const auto section = buildSection(epub, 0, renderer);
  ASSERT_GT(section->pageCount, 1);

  // Its end would be the paragraph's last page.
  EXPECT_EQ(landingPage(pull(epub, "/body/DocFragment[1]/body/p[2]"), *section), 0);
}

TEST_F(ProgressMapperFixture, ShiftedDocFragmentResolvesToPercentageSpineWhenExactMatchLivesThere) {
  // KOReader's DocFragment[1] points at kFlatSpine (flat <p> children, no <section>), while the
  // DOM path /body/section/p[30]/text().0 and the percentage both belong to kSectionSpine.
  const ProgressPpb percentage = percentageInto(kSectionSpine, 0.5);
  const auto pos = map("/body/DocFragment[1]/body/section/p[30]/text().0", percentage);

  EXPECT_EQ(pos.spineIndex, kSectionSpine);
  EXPECT_TRUE(pos.hasResolvedSpineIndex);
  EXPECT_TRUE(pos.hasVisibleTextOffset);
  EXPECT_GT(pos.visibleTextOffset, 0u);
  EXPECT_NEAR(pos.pageNumber, 19, 2);
}

TEST_F(ProgressMapperFixture, OutOfRangeDocFragmentProbesPercentageSpineForExactOffset) {
  // Synthetic cover/TOC in KOReader pushes DocFragment[N] past spineCount: percentage picks the
  // spine (hasResolvedSpineIndex stays false), and probing it with the DOM suffix recovers the
  // exact text-point offset.
  const ProgressPpb percentage = percentageInto(kSectionSpine, 0.5);
  const auto pos = map("/body/DocFragment[4]/body/section/p[30]/text().0", percentage);

  EXPECT_EQ(pos.spineIndex, kSectionSpine);
  EXPECT_FALSE(pos.hasResolvedSpineIndex);
  EXPECT_TRUE(pos.hasVisibleTextOffset);
  EXPECT_GT(pos.visibleTextOffset, 0u);
  EXPECT_NEAR(pos.pageNumber, 19, 2);
}

// A position that names the chapter and no place in it. KOReader's percentage counts its rendered pages and ours the
// chapter's bytes, so beside a chapter's first page it can point to the end of the chapter before.
TEST_F(ProgressMapperFixture, APositionThatNamesOnlyAChapterStaysInIt) {
  for (const char* const chapter : {"/body/DocFragment[2]", "/body/DocFragment[2].0", "/body/DocFragment[2]/body",
                                    "/body[1]/DocFragment[2]/body[1].0"}) {
    const auto pos = map(chapter, percentageInto(kFlatSpine, 0.98));
    EXPECT_EQ(pos.spineIndex, kSectionSpine) << chapter;
    EXPECT_TRUE(pos.hasResolvedSpineIndex) << chapter;
    EXPECT_EQ(pos.pageNumber, 0) << chapter;
  }
}

// Every chapter has a body: finding one in the chapter of the percentage says nothing about the place in it.
TEST_F(ProgressMapperFixture, AnOutOfRangeChapterWithoutAPlaceKeepsThePercentage) {
  for (const char* const chapter : {"/body/DocFragment[9]", "/body/DocFragment[9]/body", "/body/DocFragment[9]/body.0",
                                    "/body[1]/DocFragment[9]/body[1].0"}) {
    const auto pos = map(chapter, percentageInto(kSectionSpine, 0.5));
    EXPECT_EQ(pos.spineIndex, kSectionSpine) << chapter;
    EXPECT_FALSE(pos.hasResolvedSpineIndex) << chapter;
    EXPECT_NEAR(pos.pageNumber, 20, 1) << chapter;
  }
}

}  // namespace
