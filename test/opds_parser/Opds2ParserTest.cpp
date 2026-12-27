#include <Opds2Parser.h>
#include <OpdsAcquisition.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

namespace {
struct Parsed {
  std::vector<OpdsEntry> entries;
  bool error = false;
  std::string searchTemplate;
  std::string osdUrl;
  std::string next;
  std::string prev;
  uint32_t dropped = 0;
};

// Feeds json in pieces of `chunk` bytes (all of it at once for 0), as a download hands it over.
Parsed parse(const std::string& json, const size_t chunk = 0, const bool offerLoans = false) {
  Parsed out;
  Opds2Parser parser;
  parser.offerLoans = offerLoans;
  parser.onEntryParsed = [&](OpdsEntry e) { out.entries.push_back(std::move(e)); };
  const auto* data = reinterpret_cast<const uint8_t*>(json.data());
  const size_t step = chunk == 0 ? json.size() : chunk;
  for (size_t at = 0; at < json.size(); at += step) parser.write(data + at, std::min(step, json.size() - at));
  parser.flush();
  out.error = parser.error();
  out.searchTemplate = parser.getSearchTemplate();
  out.osdUrl = parser.getOsdUrl();
  out.next = parser.getNextPageUrl();
  out.prev = parser.getPrevPageUrl();
  out.dropped = parser.droppedValues();
  return out;
}

std::vector<std::string> titlesOf(const Parsed& p) {
  std::vector<std::string> titles;
  for (const auto& e : p.entries) titles.push_back(e.title);
  return titles;
}

// One publication in a feed of its own; extra goes into its metadata, links into its links array.
std::string publicationFeed(const std::string& links, const std::string& extraMetadata = "") {
  return R"({"metadata":{"title":"Books"},"publications":[{"metadata":{"title":"Book")" + extraMetadata +
         R"(},"links":[)" + links + R"(]}]})";
}

constexpr char kOpenAccessEpub[] =
    R"({"rel":"http://opds-spec.org/acquisition/open-access","href":"/b/1.epub","type":"application/epub+zip"})";
}  // namespace

TEST(Opds2Parser, ReadsANavigationFeed) {
  const Parsed p = parse(R"({
    "metadata": {"title": "Home", "numberOfItems": 2},
    "links": [
      {"rel": "self", "href": "/opds/home.json", "type": "application/opds+json"},
      {"rel": "search", "href": "/opds/search{?query}", "type": "application/opds+json", "templated": true},
      {"rel": "next", "href": "/opds/home.json?page=2", "type": "application/opds+json"},
      {"rel": ["previous"], "href": "/opds/home.json?page=0", "type": "application/opds+json"}
    ],
    "navigation": [
      {"href": "/opds/new.json", "title": "New", "type": "application/opds+json"},
      {"href": "/opds/popular.json", "title": "Popular", "type": "application/opds+json", "rel": "current"}
    ]
  })");
  ASSERT_FALSE(p.error);
  ASSERT_EQ(p.entries.size(), 2u);
  EXPECT_EQ(p.entries[0].type, OpdsEntryType::NAVIGATION);
  EXPECT_EQ(p.entries[0].title, "New");
  EXPECT_EQ(p.entries[0].href, "/opds/new.json");
  EXPECT_EQ(p.entries[1].title, "Popular");
  EXPECT_EQ(p.searchTemplate, "/opds/search{?query}");
  EXPECT_EQ(p.next, "/opds/home.json?page=2");
  EXPECT_EQ(p.prev, "/opds/home.json?page=0");
  EXPECT_TRUE(p.osdUrl.empty());
}

TEST(Opds2Parser, ReadsAPublication) {
  const Parsed p = parse(R"({"publications":[{
    "metadata": {
      "@type": "http://schema.org/Book",
      "title": "Voyage au centre de la Terre",
      "subtitle": "Un sous-titre",
      "author": "Jules Verne",
      "identifier": "urn:isbn:9782000000000",
      "subject": [{"name": "Science Fiction", "code": "FBFIC028000"}],
      "belongsTo": {"series": {"name": "Verne", "position": 5}},
      "description": "Un volcan éteint."
    },
    "links": [
      {"rel": "self", "href": "/pub/1.json", "type": "application/opds-publication+json"},
      {"rel": "http://opds-spec.org/acquisition/open-access", "href": "/b/1.epub", "type": "application/epub+zip"}
    ],
    "images": [
      {"href": "/c/1.png", "type": "image/png", "height": 1400, "width": 800},
      {"href": "/c/1.jpg", "type": "image/jpeg", "height": 700, "width": 400},
      {"href": "/c/1-small.jpg", "type": "image/jpeg"}
    ]
  }]})");
  ASSERT_FALSE(p.error);
  ASSERT_EQ(p.entries.size(), 1u);
  const OpdsEntry& book = p.entries[0];
  EXPECT_EQ(book.type, OpdsEntryType::BOOK);
  EXPECT_EQ(book.title, "Voyage au centre de la Terre");
  EXPECT_EQ(book.author, "Jules Verne");
  EXPECT_EQ(book.id, "urn:isbn:9782000000000");
  EXPECT_EQ(book.summary, "Un volcan \xC3\xA9teint.");
  EXPECT_EQ(book.href, "/b/1.epub");
  ASSERT_EQ(book.acquisitionLinks.size(), 1u);
  EXPECT_EQ(book.acquisitionLinks[0].formatKey, "epub");
  EXPECT_EQ(book.acquisitionLinks[0].fileExtension, ".epub");
  EXPECT_EQ(book.acquisitionLinks[0].mimeType, "application/epub+zip");
  // The cover pipeline decodes JPEG: the first JPEG wins over an earlier PNG.
  EXPECT_EQ(book.imageHref, "/c/1.jpg");
}

TEST(Opds2Parser, TakesTheFirstTranslationAndTheFirstAuthor) {
  const Parsed p = parse(R"({"publications":[
    {"metadata":{"title":{"en":"Title in English","fr":"Titre en français"},"author":["Jules Verne","Second"]},
     "links":[)" + std::string(kOpenAccessEpub) +
                         R"(]},
    {"metadata":{"title":"Objects","author":[{"name":"First Name","sortAs":"Name, First"},{"name":"Other"}]},
     "links":[)" + std::string(kOpenAccessEpub) +
                         R"(]},
    {"metadata":{"title":"One object","author":{"name":"Only"}},"links":[)" +
                         std::string(kOpenAccessEpub) + R"(]}
  ]})");
  ASSERT_FALSE(p.error);
  ASSERT_EQ(p.entries.size(), 3u);
  EXPECT_EQ(p.entries[0].title, "Title in English");
  EXPECT_EQ(p.entries[0].author, "Jules Verne");
  EXPECT_EQ(p.entries[1].author, "First Name");
  EXPECT_EQ(p.entries[2].author, "Only");
}

TEST(Opds2Parser, KeepsEveryFormatTheReaderOpens) {
  const Parsed p = parse(publicationFeed(
      R"({"rel":"http://opds-spec.org/acquisition","href":"/b/1/epub","type":"application/epub+zip"},
         {"rel":"http://opds-spec.org/acquisition","href":"/b/1/kepub/","type":"application/epub+zip"},
         {"rel":"http://opds-spec.org/acquisition","href":"/b/1/pdf","type":"application/pdf"},
         {"rel":"http://opds-spec.org/acquisition","href":"/b/1/epub/","type":"application/epub+zip"},
         {"rel":"http://opds-spec.org/acquisition","href":"/b/1.txt","type":"text/plain"})"));
  ASSERT_FALSE(p.error);
  ASSERT_EQ(p.entries.size(), 1u);
  const auto& links = p.entries[0].acquisitionLinks;
  ASSERT_EQ(links.size(), 3u);  // the PDF left out, the second /epub/ the same download as /epub
  EXPECT_EQ(links[0].formatKey, "epub");
  EXPECT_EQ(links[1].formatKey, "kepub");
  EXPECT_EQ(links[2].formatKey, "txt");
  EXPECT_EQ(p.entries[0].href, "/b/1/epub");
}

TEST(Opds2Parser, ShopLoanAndSampleLinksAreNeverTheBook) {
  // Every one typed as an EPUB, as the OPDS 2.0 test catalog has them.
  const Parsed onlyThose = parse(publicationFeed(
      R"({"rel":"http://opds-spec.org/acquisition/buy","href":"/buy","type":"application/epub+zip"},
         {"rel":"http://opds-spec.org/acquisition/borrow","href":"/borrow","type":"application/epub+zip"},
         {"rel":"http://opds-spec.org/acquisition/subscribe","href":"/sub","type":"application/epub+zip"},
         {"rel":["http://opds-spec.org/acquisition/sample","preview"],"href":"/sample","type":"application/epub+zip"})"));
  ASSERT_FALSE(onlyThose.error);
  EXPECT_TRUE(onlyThose.entries.empty());

  const Parsed withTheBook = parse(publicationFeed(
      R"({"rel":"http://opds-spec.org/acquisition/sample","href":"/sample.epub","type":"application/epub+zip"},)" +
      std::string(kOpenAccessEpub)));
  ASSERT_EQ(withTheBook.entries.size(), 1u);
  ASSERT_EQ(withTheBook.entries[0].acquisitionLinks.size(), 1u);
  EXPECT_EQ(withTheBook.entries[0].acquisitionLinks[0].href, "/b/1.epub");
}

TEST(Opds2Parser, ALoansLicenseIsTheBookUnderABorrowRel) {
  // A library's borrow link typed as the license is the loan itself; the EPUB it unlocks is saved.
  const Parsed p = parse(publicationFeed(
                             R"({"rel":"http://opds-spec.org/acquisition/borrow","href":"/loan/1.lcpl",
          "type":"application/vnd.readium.lcp.license.v1.0+json"},
         {"rel":"http://opds-spec.org/acquisition/borrow","href":"/borrow","type":"application/epub+zip"})"),
                         0, true);
  ASSERT_FALSE(p.error);
  ASSERT_EQ(p.entries.size(), 1u);
  const auto& links = p.entries[0].acquisitionLinks;
  ASSERT_EQ(links.size(), 1u);
  EXPECT_EQ(links[0].href, "/loan/1.lcpl");
  EXPECT_EQ(links[0].formatKey, "lcp");
  EXPECT_EQ(links[0].fileExtension, ".epub");
}

// A build without the LCP release key offers no loan: the license reads as any type the reader does
// not open, under a borrow rel and under the acquisition rel alike.
TEST(Opds2Parser, WithoutLoansALicenseIsATypeTheReaderDoesNotOpen) {
  for (const char* rel : {"http://opds-spec.org/acquisition/borrow", "http://opds-spec.org/acquisition"}) {
    const auto feedOf = [rel](const char* type) {
      return publicationFeed(std::string(R"({"rel":")") + rel + R"(","href":"/loan/1.lcpl","type":")" + type + R"("})");
    };
    const std::string license = feedOf("application/vnd.readium.lcp.license.v1.0+json");
    const Parsed offered = parse(license, 0, true);
    ASSERT_EQ(offered.entries.size(), 1u) << rel;
    ASSERT_EQ(offered.entries[0].acquisitionLinks.size(), 1u) << rel;

    const Parsed hidden = parse(license);
    const Parsed unknown = parse(feedOf("application/x-unknown"));
    ASSERT_FALSE(hidden.error) << rel;
    ASSERT_EQ(hidden.entries.size(), unknown.entries.size()) << rel;
    for (size_t i = 0; i < hidden.entries.size(); ++i) {
      EXPECT_TRUE(hidden.entries[i].acquisitionLinks.empty()) << rel;
      EXPECT_EQ(hidden.entries[i].type, unknown.entries[i].type) << rel;
      EXPECT_EQ(hidden.entries[i].href, unknown.entries[i].href) << rel;
    }
  }
}

TEST(Opds2Parser, ShortAcquisitionRelsCount) {
  const Parsed p = parse(publicationFeed(R"({"rel":"open-access","href":"/b/1.epub","type":"application/epub+zip"})"));
  ASSERT_EQ(p.entries.size(), 1u);
  EXPECT_EQ(p.entries[0].acquisitionLinks.size(), 1u);
}

TEST(Opds2Parser, ABookInFormatsTheReaderCannotOpenIsListedAsSuch) {
  const Parsed p = parse(publicationFeed(
      R"({"rel":"http://opds-spec.org/acquisition","href":"/b/1.cbz","type":"application/vnd.comicbook+zip"},
         {"rel":"http://opds-spec.org/acquisition","href":"/b/1.pdf","type":"application/pdf"})"));
  ASSERT_FALSE(p.error);
  ASSERT_EQ(p.entries.size(), 1u);
  EXPECT_EQ(p.entries[0].type, OpdsEntryType::BOOK);
  EXPECT_TRUE(p.entries[0].acquisitionLinks.empty());
  EXPECT_EQ(p.entries[0].href, "/b/1.cbz");
}

TEST(Opds2Parser, AFormatTheReaderOpensReplacesAnEarlierOneItCannot) {
  const Parsed p = parse(
      publicationFeed(R"({"rel":"http://opds-spec.org/acquisition","href":"/b/1.pdf","type":"application/pdf"},)" +
                      std::string(kOpenAccessEpub)));
  ASSERT_EQ(p.entries.size(), 1u);
  EXPECT_EQ(p.entries[0].href, "/b/1.epub");
  EXPECT_EQ(p.entries[0].acquisitionLinks.size(), 1u);
}

// How many downloads one entry names is the server's to say; the entry is held in memory while it is read and drawn.
TEST(Opds2Parser, AnEntryKeepsItsFirstDownloadsOnly) {
  std::string links;
  for (int i = 0; i < 200; ++i) {
    links += R"({"rel":"http://opds-spec.org/acquisition","href":"/b/)" + std::to_string(i) +
             R"(.epub","type":"application/epub+zip"},)";
  }
  links.pop_back();
  const Parsed p = parse(publicationFeed(links));
  ASSERT_FALSE(p.error);
  ASSERT_EQ(p.entries.size(), 1u);
  ASSERT_EQ(p.entries[0].acquisitionLinks.size(), OpdsAcquisition::MAX_LINKS);
  EXPECT_EQ(p.entries[0].href, "/b/0.epub");
  EXPECT_EQ(p.entries[0].acquisitionLinks.back().href, "/b/15.epub");
}

TEST(Opds2Parser, ATypelessDownloadIsJudgedByItsName) {
  const Parsed p = parse(publicationFeed(R"({"rel":"http://opds-spec.org/acquisition","href":"/b/1.kepub.epub"})"));
  ASSERT_EQ(p.entries.size(), 1u);
  ASSERT_EQ(p.entries[0].acquisitionLinks.size(), 1u);
  EXPECT_EQ(p.entries[0].acquisitionLinks[0].formatKey, "kepub");
}

TEST(Opds2Parser, APublicationWithNothingToFetchIsLeftOut) {
  const Parsed p = parse(R"({"publications":[
    {"metadata":{"title":"Only a page"},"links":[{"rel":"self","href":"/p/1.json","type":"application/opds-publication+json"}]},
    {"metadata":{},"links":[)" +
                         std::string(kOpenAccessEpub) +
                         R"(]}
  ]})");
  ASSERT_FALSE(p.error);
  EXPECT_TRUE(p.entries.empty());
}

TEST(Opds2Parser, AGroupWithAFeedOfItsOwnIsOneRow) {
  const Parsed p = parse(R"({"groups":[
    {"metadata":{"title":"French Classics"},
     "links":[{"rel":"self","href":"/fr.json","type":"application/opds+json"}],
     "publications":[
       {"metadata":{"title":"One"},"links":[)" +
                         std::string(kOpenAccessEpub) +
                         R"(]},
       {"metadata":{"title":"Two"},"links":[)" +
                         std::string(kOpenAccessEpub) +
                         R"(]}
     ]}
  ]})");
  ASSERT_FALSE(p.error);
  ASSERT_EQ(p.entries.size(), 1u);
  EXPECT_EQ(p.entries[0].type, OpdsEntryType::NAVIGATION);
  EXPECT_EQ(p.entries[0].title, "French Classics");
  EXPECT_EQ(p.entries[0].href, "/fr.json");
}

TEST(Opds2Parser, AGroupWhoseLinkComesLastListsWhatCameFirst) {
  const Parsed p = parse(R"({"groups":[
    {"publications":[{"metadata":{"title":"One"},"links":[)" +
                         std::string(kOpenAccessEpub) + R"(]}],
     "metadata":{"title":"Late"},
     "links":[{"rel":"self","href":"/late.json"}]}
  ]})");
  ASSERT_FALSE(p.error);
  EXPECT_EQ(titlesOf(p), (std::vector<std::string>{"One", "Late"}));
  EXPECT_EQ(p.entries[1].type, OpdsEntryType::NAVIGATION);
}

TEST(Opds2Parser, AGroupWithoutAFeedListsItsPublications) {
  const Parsed p = parse(R"({"groups":[
    {"metadata":{"title":"English Classics"},
     "publications":[
       {"metadata":{"title":"One"},"links":[)" +
                         std::string(kOpenAccessEpub) +
                         R"(]},
       {"metadata":{"title":"Two"},"links":[)" +
                         std::string(kOpenAccessEpub) +
                         R"(]}
     ]},
    {"metadata":{"title":"More Navigation"},
     "links":[{"rel":"self","href":"/more.json"}],
     "navigation":[{"href":"/a.json","title":"A"},{"href":"/b.json","title":"B"}]}
  ]})");
  ASSERT_FALSE(p.error);
  // A group of navigation links lists them, and gets no row of its own.
  EXPECT_EQ(titlesOf(p), (std::vector<std::string>{"One", "Two", "A", "B"}));
}

TEST(Opds2Parser, AGroupRowTheNavigationAlreadyNamesIsLeftOut) {
  const Parsed p = parse(R"({
    "navigation":[
      {"href":"/fr.json","title":"French Books - Publications Feed"},
      {"href":"/other.json","title":"Popular"}
    ],
    "groups":[
      {"metadata":{"title":"French Classics"},"links":[{"rel":"self","href":"/fr.json"}],
       "publications":[{"metadata":{"title":"One"},"links":[)" +
                         std::string(kOpenAccessEpub) + R"(]}]},
      {"metadata":{"title":"Popular"},"links":[{"rel":"self","href":"/popular.json"}],
       "publications":[{"metadata":{"title":"Two"},"links":[)" +
                         std::string(kOpenAccessEpub) + R"(]}]},
      {"metadata":{"title":"Kept"},"links":[{"rel":"self","href":"/kept.json"}],
       "publications":[{"metadata":{"title":"Three"},"links":[)" +
                         std::string(kOpenAccessEpub) + R"(]}]}
    ]
  })");
  ASSERT_FALSE(p.error);
  EXPECT_EQ(titlesOf(p), (std::vector<std::string>{"French Books - Publications Feed", "Popular", "Kept"}));
}

TEST(Opds2Parser, ReadsAnOpenSearchDescriptionLink) {
  const Parsed p = parse(R"({"links":[
    {"rel":"search","href":"/osd.xml","type":"application/opensearchdescription+xml"}
  ],"navigation":[]})");
  ASSERT_FALSE(p.error);
  EXPECT_EQ(p.osdUrl, "/osd.xml");
  EXPECT_TRUE(p.searchTemplate.empty());
}

TEST(Opds2Parser, AFeedCutOffBeforeItsEndIsAnError) {
  const std::string whole = publicationFeed(kOpenAccessEpub);
  EXPECT_FALSE(parse(whole).error);
  EXPECT_TRUE(parse(whole.substr(0, whole.size() - 1)).error);
  EXPECT_TRUE(parse("").error);
}

TEST(Opds2Parser, WhatIsNotAnObjectFeedIsAnError) {
  EXPECT_TRUE(parse(R"([{"navigation":[]}])").error);
  EXPECT_TRUE(parse(R"({"navigation":[{"href":"/a","title":"\u00zz"}]})").error);
  EXPECT_TRUE(parse(R"({"navigation": tru})").error);
}

TEST(Opds2Parser, AnyChunkingReadsTheSame) {
  const std::string json = R"({"links":[{"rel":"next","href":"/p2"}],"navigation":[{"href":"/n","title":"Café"}],
    "publications":[{"metadata":{"title":"T","author":["A"],"description":"D"},"links":[)" +
                           std::string(kOpenAccessEpub) + R"(]}]})";
  const Parsed whole = parse(json);
  ASSERT_FALSE(whole.error);
  ASSERT_EQ(whole.entries.size(), 2u);
  for (const size_t chunk : {1u, 2u, 7u, 64u}) {
    const Parsed piecewise = parse(json, chunk);
    ASSERT_FALSE(piecewise.error) << chunk;
    EXPECT_EQ(titlesOf(piecewise), titlesOf(whole)) << chunk;
    EXPECT_EQ(piecewise.entries[0].title, "Caf\xC3\xA9");
    EXPECT_EQ(piecewise.entries[1].acquisitionLinks.size(), 1u) << chunk;
    EXPECT_EQ(piecewise.next, "/p2");
  }
}

TEST(Opds2Parser, ALongDescriptionIsKeptCutOnACharacter) {
  // 300 two-byte characters, 600 bytes: past the 511 the token buffer holds.
  std::string description;
  for (int i = 0; i < 300; ++i) description += "\xC3\xA9";
  const Parsed p = parse(publicationFeed(kOpenAccessEpub, R"(,"description":")" + description + R"(")"));
  ASSERT_FALSE(p.error);
  ASSERT_EQ(p.entries.size(), 1u);
  const std::string& summary = p.entries[0].summary;
  EXPECT_EQ(summary.size(), 510u);  // 511 bytes would end on half a character
  EXPECT_EQ(summary, description.substr(0, 510));
  EXPECT_EQ(p.dropped, 0u);
}

TEST(Opds2Parser, AnHrefTooLongToReadDropsTheLinkAndIsCounted) {
  const std::string longHref = "/b/" + std::string(600, 'x') + ".epub";
  const Parsed p = parse(publicationFeed(R"({"rel":"http://opds-spec.org/acquisition","href":")" + longHref +
                                         R"(","type":"application/epub+zip"})"));
  ASSERT_FALSE(p.error);
  EXPECT_TRUE(p.entries.empty());
  EXPECT_EQ(p.dropped, 1u);
}

TEST(Opds2Parser, FacetsAndFeedMetadataAreSkipped) {
  const Parsed p = parse(R"({
    "metadata":{"title":{"en":"Home"},"numberOfItems":10,"itemsPerPage":5},
    "facets":[{"metadata":{"title":"Language"},"links":[{"href":"/fr","title":"French","properties":{"numberOfItems":3}}]}],
    "navigation":[{"href":"/n","title":"N"}]
  })");
  ASSERT_FALSE(p.error);
  EXPECT_EQ(titlesOf(p), (std::vector<std::string>{"N"}));
}
