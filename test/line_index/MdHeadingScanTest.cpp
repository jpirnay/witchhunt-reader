#include <MdHeadingScan.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {
const std::string kDoc = "# One\ntext\n## Two ##\n```\n# not a heading\n```\n### Three\r\n#### Four\n#nospace\n# Last";

std::vector<MdHeading> scan(const std::string& doc, size_t piece, bool finish = true) {
  std::vector<MdHeading> out;
  MdHeadingScan s(out);
  for (size_t at = 0; at < doc.size(); at += piece) {
    const size_t n = std::min(piece, doc.size() - at);
    s.feed(reinterpret_cast<const uint8_t*>(doc.data()) + at, n, at);
  }
  if (finish) s.finish();
  return out;
}
}  // namespace

TEST(MdHeadingScanTest, FindsLevelOneToThreeHeadingsAtTheirLineStarts) {
  const auto h = scan(kDoc, kDoc.size());
  ASSERT_EQ(h.size(), 5u);
  EXPECT_EQ(h[0], (MdHeading{0, 1, "One"}));
  EXPECT_EQ(h[1], (MdHeading{kDoc.find("## Two"), 2, "Two"}));
  EXPECT_EQ(h[2], (MdHeading{kDoc.find("### Three"), 3, "Three"}));
  EXPECT_EQ(h[3], (MdHeading{kDoc.find("#### Four"), 3, "Four"}));
  EXPECT_EQ(h[4], (MdHeading{kDoc.find("# Last"), 1, "Last"}));
}

TEST(MdHeadingScanTest, PiecewiseFeedFindsTheSame) {
  for (size_t piece : {1u, 2u, 3u, 7u, 64u}) EXPECT_EQ(scan(kDoc, piece), scan(kDoc, kDoc.size())) << piece;
}

TEST(MdHeadingScanTest, LastLineWaitsForFinish) { EXPECT_EQ(scan(kDoc, kDoc.size(), false).size(), 4u); }

TEST(MdHeadingScanTest, LongLineIsCutOnACharacterAndTheNextLineStillFound) {
  std::string doc = "# x";
  for (int i = 0; i < 50000; ++i) doc += "\xC3\xA9";  // a 100 KB heading line of "é"
  doc += "\n## After\n";
  const auto h = scan(doc, 1000);
  ASSERT_EQ(h.size(), 2u);
  std::string title = "x";
  for (int i = 0; i < 510; ++i) title += "\xC3\xA9";  // 1,024 bytes kept would end inside the 511th "é"
  EXPECT_EQ(h[0].title, title);
  EXPECT_EQ(h[1], (MdHeading{doc.find("## After"), 2, "After"}));
}

TEST(MdHeadingScanTest, ResetForgetsTheOpenFence) {
  std::vector<MdHeading> out;
  MdHeadingScan s(out);
  const std::string a = "```\n# x";
  s.feed(reinterpret_cast<const uint8_t*>(a.data()), a.size(), 0);
  s.reset();
  const std::string b = "# y\n";
  s.feed(reinterpret_cast<const uint8_t*>(b.data()), b.size(), 0);
  s.finish();
  ASSERT_EQ(out.size(), 1u);
  EXPECT_EQ(out[0], (MdHeading{0, 1, "y"}));
}

TEST(MdHeadingScanTest, AGapBetweenFeedsContinuesTheOpenLine) {
  std::vector<MdHeading> out;
  MdHeadingScan s(out);
  const uint8_t a[] = {'#', ' ', 'A'};
  const uint8_t b[] = {'B', '\n'};
  s.feed(a, sizeof(a), 0);
  s.feed(b, sizeof(b), 100);
  s.finish();
  ASSERT_EQ(out.size(), 1u);
  EXPECT_EQ(out[0], (MdHeading{0, 1, "AB"}));
}
