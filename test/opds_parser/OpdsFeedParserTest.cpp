#include <OpdsFeedParser.h>
#include <OpdsStream.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

namespace {
struct Parsed {
  std::vector<OpdsEntry> entries;
  bool error = false;
  bool opds2 = false;
  std::string next;
  std::string searchTemplate;
};

Parsed parse(const std::vector<std::string>& chunks, const bool offerLoans = false) {
  Parsed out;
  OpdsFeedParser parser;
  parser.offerLoans = offerLoans;
  parser.onEntryParsed = [&](OpdsEntry e) { out.entries.push_back(std::move(e)); };
  for (const auto& chunk : chunks) parser.write(reinterpret_cast<const uint8_t*>(chunk.data()), chunk.size());
  parser.flush();
  out.error = parser.error();
  out.opds2 = parser.isOpds2();
  out.next = parser.getNextPageUrl();
  out.searchTemplate = parser.getSearchTemplate();
  return out;
}

const std::string kBom = "\xEF\xBB\xBF";

const std::string kAtom = R"(<?xml version="1.0" encoding="utf-8"?>
<feed xmlns="http://www.w3.org/2005/Atom">
  <link rel="next" href="/atom?page=2" type="application/atom+xml"/>
  <entry>
    <title>Atom Book</title>
    <link rel="http://opds-spec.org/acquisition" type="application/epub+zip" href="/a.epub"/>
  </entry>
</feed>)";

const std::string kJson = R"({"links":[{"rel":"next","href":"/json?page=2"},
  {"rel":"search","href":"/s{?query}","templated":true}],
  "publications":[{"metadata":{"title":"JSON Book"},
  "links":[{"rel":"http://opds-spec.org/acquisition","href":"/j.epub","type":"application/epub+zip"}]}]})";
}  // namespace

TEST(OpdsFeedParser, AnAtomFeedGoesToTheAtomParser) {
  const Parsed p = parse({kAtom});
  ASSERT_FALSE(p.error);
  EXPECT_FALSE(p.opds2);
  ASSERT_EQ(p.entries.size(), 1u);
  EXPECT_EQ(p.entries[0].title, "Atom Book");
  EXPECT_EQ(p.next, "/atom?page=2");
}

TEST(OpdsFeedParser, AJsonFeedGoesToTheOpds2Parser) {
  const Parsed p = parse({kJson});
  ASSERT_FALSE(p.error);
  EXPECT_TRUE(p.opds2);
  ASSERT_EQ(p.entries.size(), 1u);
  EXPECT_EQ(p.entries[0].title, "JSON Book");
  EXPECT_EQ(p.next, "/json?page=2");
  EXPECT_EQ(p.searchTemplate, "/s{?query}");
}

TEST(OpdsFeedParser, ABomAndWhiteSpaceBeforeTheFeedAreSkipped) {
  const Parsed json = parse({kBom + "\r\n  " + kJson});
  ASSERT_FALSE(json.error);
  EXPECT_TRUE(json.opds2);
  EXPECT_EQ(json.entries.size(), 1u);

  const Parsed atom = parse({kBom + kAtom});
  ASSERT_FALSE(atom.error);
  EXPECT_FALSE(atom.opds2);
  EXPECT_EQ(atom.entries.size(), 1u);
}

TEST(OpdsFeedParser, TheFirstByteMayComeInALaterWrite) {
  const Parsed p = parse({"\xEF", "\xBB\xBF", "\n", "  ", kJson.substr(0, 1), kJson.substr(1)});
  ASSERT_FALSE(p.error);
  EXPECT_TRUE(p.opds2);
  EXPECT_EQ(p.entries.size(), 1u);
}

TEST(OpdsFeedParser, AnEmptyBodyIsAnError) {
  EXPECT_TRUE(parse({}).error);
  EXPECT_TRUE(parse({" \n\t"}).error);
  EXPECT_TRUE(parse({kBom}).error);
}

// A short write ends the download (HttpDownloader::fetchUrl()).
TEST(OpdsParserStream, TakesNothingMoreOnceItIsToldToStop) {
  OpdsFeedParser parser;
  int entries = 0;
  bool more = true;
  parser.onEntryParsed = [&](const OpdsEntry&) { entries++; };
  OpdsParserStream stream(parser, [&] { return more; });
  const auto* feed = reinterpret_cast<const uint8_t*>(kAtom.data());
  const size_t firstPart = kAtom.find("<entry>");
  EXPECT_EQ(stream.write(feed, firstPart), firstPart);
  more = false;
  EXPECT_EQ(stream.write(feed + firstPart, kAtom.size() - firstPart), 0u);
  EXPECT_EQ(stream.write(feed[firstPart]), 0u);
  EXPECT_EQ(entries, 0);
}

TEST(OpdsFeedParser, NeitherKindIsAnError) {
  EXPECT_TRUE(parse({"<html><body>Login</body>"}).error);
  EXPECT_TRUE(parse({"{\"navigation\": ["}).error);
}

// The switch reaches whichever parser the body picks.
TEST(OpdsFeedParser, LoansAreOfferedToEitherParserOnlyWhenAsked) {
  const std::string atom = R"(<?xml version="1.0" encoding="utf-8"?>
<feed xmlns="http://www.w3.org/2005/Atom">
  <entry>
    <title>Atom Loan</title>
    <link rel="http://opds-spec.org/acquisition/borrow" type="application/vnd.readium.lcp.license.v1.0+json"
          href="/a.lcpl"/>
  </entry>
</feed>)";
  const std::string json = R"({"metadata":{"title":"Loans"},"publications":[{"metadata":{"title":"JSON Loan"},
  "links":[{"rel":"http://opds-spec.org/acquisition/borrow","href":"/j.lcpl",
            "type":"application/vnd.readium.lcp.license.v1.0+json"}]}]})";
  for (const std::string& feed : {atom, json}) {
    const Parsed offered = parse({feed}, true);
    ASSERT_FALSE(offered.error);
    ASSERT_EQ(offered.entries.size(), 1u);
    ASSERT_EQ(offered.entries[0].acquisitionLinks.size(), 1u);
    EXPECT_EQ(offered.entries[0].acquisitionLinks[0].formatKey, "lcp");

    const Parsed hidden = parse({feed});
    ASSERT_FALSE(hidden.error);
    for (const auto& entry : hidden.entries) EXPECT_TRUE(entry.acquisitionLinks.empty());
  }
}
