// Our own last push of a book (lib/KOReaderSync/LastPushCache.h). A server record that is exactly
// that push (same document id, same XPath) is a position we already know to the byte, so the sync
// screen fills the remote position from the cache instead of inflating and parsing the chapter.
#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "KOReaderSync/LastPushCache.h"

namespace {

const char* const kHash = "0123456789abcdef0123456789abcdef";
const char* const kXPath = "/body/DocFragment[30]/body/div[1]/p[5]/text()[1].467";
const char* const kChapterOnly = "/body/DocFragment[30]/body";
constexpr ProgressPpb kShare(420000000);

LastPush pushed() {
  const auto push = LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true);
  EXPECT_TRUE(push.has_value());
  return push.value_or(LastPush{});
}

TEST(LastPushCache, TheSamePushMatches) {
  const LastPush last = pushed();
  EXPECT_TRUE(remoteIsOurLastPush(last, kHash, kXPath, kShare));
  const CrossPointPosition pos = last.position();
  EXPECT_EQ(pos.spineIndex, 29);
  EXPECT_EQ(pos.pageNumber, 3);
  EXPECT_EQ(pos.visibleTextOffset, 848u);
  EXPECT_TRUE(pos.hasVisibleTextOffset);
  EXPECT_TRUE(pos.hasResolvedSpineIndex);
}

TEST(LastPushCache, AnotherDocumentIdDoesNotMatch) {
  EXPECT_FALSE(remoteIsOurLastPush(pushed(), "fedcba9876543210fedcba9876543210", kXPath, kShare));
  EXPECT_FALSE(remoteIsOurLastPush(pushed(), "", kXPath, kShare));
  EXPECT_FALSE(remoteIsOurLastPush(pushed(), nullptr, kXPath, kShare));
}

TEST(LastPushCache, AnotherXPathDoesNotMatch) {
  // A different character, a prefix, and a longer path all name other positions.
  EXPECT_FALSE(remoteIsOurLastPush(pushed(), kHash, "/body/DocFragment[30]/body/div[1]/p[5]/text()[1].468", kShare));
  EXPECT_FALSE(remoteIsOurLastPush(pushed(), kHash, "/body/DocFragment[30]/body/div[1]/p[5]/text()[1].46", kShare));
  EXPECT_FALSE(remoteIsOurLastPush(pushed(), kHash, "/body/DocFragment[30]/body/div[1]/p[5]/text()[1].4670", kShare));
  EXPECT_FALSE(remoteIsOurLastPush(pushed(), kHash, "", kShare));
  EXPECT_FALSE(remoteIsOurLastPush(pushed(), kHash, nullptr, kShare));
}

TEST(LastPushCache, NothingCachedMatchesNothing) {
  const LastPush none{};
  EXPECT_FALSE(remoteIsOurLastPush(none, kHash, kXPath, kShare));
  EXPECT_FALSE(remoteIsOurLastPush(none, "", "", kShare));
}

TEST(LastPushCache, AnOverLongXPathIsNeverCached) {
  // KOReader XPaths run under 160 bytes; one that does not fit the 192-byte slot with its NUL is
  // not cached (and so is mapped like any other record) rather than cut.
  const std::string fits(LastPush::kMaxXPath - 1, 'x');
  const std::string tooLong(LastPush::kMaxXPath, 'x');
  EXPECT_TRUE(LastPush::make(kHash, fits.c_str(), kShare, 1, 1, 1, true).has_value());
  EXPECT_FALSE(LastPush::make(kHash, tooLong.c_str(), kShare, 1, 1, 1, true).has_value());
  EXPECT_FALSE(LastPush::make(kHash, "", kShare, 1, 1, 1, true).has_value());
  // A document id that is not 32 characters is not one this cache can match.
  EXPECT_FALSE(LastPush::make("abc", kXPath, kShare, 1, 1, 1, true).has_value());
}

// What goes out for a page of pictures, or a chapter that could not be read, is the same for every place in the
// chapter, another reader's too: the percentage tells them apart.
TEST(LastPushCache, ARecordOfNoMoreThanAChapterIsKnownByItsPercentage) {
  const auto last = LastPush::make(kHash, kChapterOnly, kShare, 29, 3, 0, true);
  ASSERT_TRUE(last.has_value());
  EXPECT_TRUE(remoteIsOurLastPush(*last, kHash, kChapterOnly, kShare));
  EXPECT_TRUE(remoteIsOurLastPush(*last, kHash, kChapterOnly, ProgressPpb(420000400))) << "as sent, to a millionth";
  EXPECT_FALSE(remoteIsOurLastPush(*last, kHash, kChapterOnly, ProgressPpb(420100000))) << "the next picture";
  EXPECT_FALSE(remoteIsOurLastPush(*last, kHash, kChapterOnly, std::nullopt));
  // Every picture starts at the same offset, so that is no position.
  EXPECT_FALSE(last->hasVisibleOffset);

  const auto unknown = LastPush::make(kHash, kChapterOnly, std::nullopt, 29, 3, 0, false);
  ASSERT_TRUE(unknown.has_value());
  EXPECT_FALSE(remoteIsOurLastPush(*unknown, kHash, kChapterOnly, kShare));
  EXPECT_FALSE(remoteIsOurLastPush(*unknown, kHash, kChapterOnly, std::nullopt));

  // An XPath with a place in the chapter needs none.
  EXPECT_TRUE(remoteIsOurLastPush(pushed(), kHash, kXPath, std::nullopt));
  EXPECT_TRUE(remoteIsOurLastPush(pushed(), kHash, kXPath, ProgressPpb(1)));
}

// A file of 2.58 or 2.60.0-rc.1, which has no percentage.
TEST(LastPushCache, TheVersionBeforeIsReadToo) {
  for (const char* const path : {kXPath, kChapterOnly}) {
    uint8_t data[LastPush::kMaxEncoded] = {};
    const size_t size = LastPush::make(kHash, path, kShare, 29, 3, 848, true)->encode(data);
    data[0] = LastPush::kVersionWithoutPercentage;
    EXPECT_FALSE(LastPush::decode(data, size).has_value()) << "with a percentage";
    const auto back = LastPush::decode(data, size - 4);
    ASSERT_TRUE(back.has_value());
    EXPECT_STREQ(back->xpath, path);
    EXPECT_EQ(back->page, 3);
    EXPECT_EQ(remoteIsOurLastPush(*back, kHash, path, kShare), path == kXPath);
  }
}

TEST(LastPushCache, ARecordRoundTripsThroughThePersistedFormat) {
  const LastPush last = pushed();
  uint8_t data[LastPush::kMaxEncoded] = {};
  const size_t size = last.encode(data);
  ASSERT_GT(size, 0u);
  ASSERT_LE(size, LastPush::kMaxEncoded);
  const auto back = LastPush::decode(data, size);
  ASSERT_TRUE(back.has_value());
  EXPECT_STREQ(back->documentHash, kHash);
  EXPECT_STREQ(back->xpath, kXPath);
  EXPECT_EQ(back->spineIndex, 29);
  EXPECT_EQ(back->page, 3);
  EXPECT_EQ(back->visibleOffset, 848u);
  EXPECT_TRUE(back->hasVisibleOffset);
  EXPECT_EQ(back->percentagePpb, kShare.ppb());
  EXPECT_TRUE(remoteIsOurLastPush(*back, kHash, kXPath, kShare));

  // The longest cacheable XPath survives too.
  const std::string longest(LastPush::kMaxXPath - 1, 'q');
  const auto big = LastPush::make(kHash, longest.c_str(), kShare, 7, 8, 9, false);
  ASSERT_TRUE(big.has_value());
  const size_t bigSize = big->encode(data);
  const auto bigBack = LastPush::decode(data, bigSize);
  ASSERT_TRUE(bigBack.has_value());
  EXPECT_EQ(std::string(bigBack->xpath), longest);
  EXPECT_FALSE(bigBack->hasVisibleOffset);
}

TEST(LastPushCache, AnOtherVersionOrADamagedFileReadsAsNone) {
  const LastPush last = pushed();
  uint8_t data[LastPush::kMaxEncoded] = {};
  const size_t size = last.encode(data);

  uint8_t older[LastPush::kMaxEncoded];
  std::memcpy(older, data, size);
  older[0] = 0;
  EXPECT_FALSE(LastPush::decode(older, size).has_value()) << "no version";
  older[0] = static_cast<uint8_t>(LastPush::kVersion + 1);
  EXPECT_FALSE(LastPush::decode(older, size).has_value()) << "a newer version";

  EXPECT_FALSE(LastPush::decode(data, 0).has_value()) << "an empty file";
  EXPECT_FALSE(LastPush::decode(nullptr, size).has_value());
  for (size_t cut = 1; cut < size; ++cut) {
    EXPECT_FALSE(LastPush::decode(data, cut).has_value()) << "truncated to " << cut;
  }
  EXPECT_FALSE(LastPush::decode(data, size + 1).has_value()) << "trailing bytes";
}

}  // namespace
