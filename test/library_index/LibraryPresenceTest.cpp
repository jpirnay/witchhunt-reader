// Whether the index knows the books a listing shows (LibraryPresence): what the Books tab asks to
// notice a book copied onto the card with its old date.
#include <HalStorage.h>
#include <LibraryPresence.h>

#include "LibraryIndexFixture.h"

namespace {

uint32_t identityOf(const std::string& name, const uint32_t size = 100) {
  return LibraryKeys::bookIdentity(name.c_str(), size);
}

class LibraryPresenceTest : public LibraryIndexFixture {
 protected:
  // An index of `count` books, "0.epub" and up.
  void index(const int count, LibraryIndexReader& reader) const {
    std::vector<library::BookRecord> records;
    for (int i = 0; i < count; ++i) records.push_back(book("/B/" + std::to_string(i) + ".epub", ""));
    ASSERT_TRUE(publish(records));
    ASSERT_TRUE(reader.open(at("library.bin")));
  }
  static bool missing(LibraryIndexReader& reader, std::vector<uint32_t> identities) {
    return LibraryPresence::anyMissing(reader, identities.data(), identities.size());
  }
};

TEST_F(LibraryPresenceTest, BooksTheIndexHoldsAreNotMissing) {
  LibraryIndexReader reader;
  index(100, reader);
  std::vector<uint32_t> all;
  for (int i = 0; i < 100; ++i) all.push_back(identityOf(std::to_string(i) + ".epub"));
  EXPECT_FALSE(missing(reader, all));
  EXPECT_FALSE(missing(reader, {all[7]}));
  EXPECT_FALSE(missing(reader, {all[7], all[3], all[7]}));  // two copies of one book share an identity
  EXPECT_FALSE(missing(reader, {}));
}

TEST_F(LibraryPresenceTest, ABookOfAnotherNameOrSizeIsMissing) {
  LibraryIndexReader reader;
  index(100, reader);
  EXPECT_TRUE(missing(reader, {identityOf("0.epub"), identityOf("New.epub")}));
  EXPECT_TRUE(missing(reader, {identityOf("0.epub", 101)}));
}

// Before the first record, between two, and past the last.
TEST_F(LibraryPresenceTest, AMissingBookIsFoundWhereverItsIdentityFalls) {
  LibraryIndexReader reader;
  index(100, reader);
  EXPECT_TRUE(missing(reader, {0u}));
  EXPECT_TRUE(missing(reader, {0x80000000u}));
  EXPECT_TRUE(missing(reader, {0xFFFFFFFFu}));
}

TEST_F(LibraryPresenceTest, AnIndexWithoutBooksHoldsNone) {
  LibraryIndexReader reader;
  index(0, reader);
  EXPECT_TRUE(missing(reader, {identityOf("New.epub")}));
}

// A card that fails to read says nothing about its books.
TEST_F(LibraryPresenceTest, AnIndexThatCannotBeReadMissesNothing) {
  LibraryIndexReader reader;
  index(100, reader);
  HalFile::failReadsFrom = static_cast<long>(reader.header().recordsOff);
  EXPECT_FALSE(missing(reader, {identityOf("New.epub")}));
  HalFile::failReadsFrom = -1;
}

// One pass through the read window, whatever the listing holds: 2,000 books are 48 KB.
TEST_F(LibraryPresenceTest, AListingIsComparedInOnePassOverTheIndex) {
  LibraryIndexReader reader;
  index(2000, reader);
  uint8_t window[1024];
  reader.setReadWindow(window, sizeof(window));
  std::vector<uint32_t> listed;
  for (int i = 0; i < 256; ++i) listed.push_back(identityOf(std::to_string(i * 7) + ".epub"));
  HalFile::bytesRead = 0;
  EXPECT_FALSE(missing(reader, listed));
  EXPECT_LE(HalFile::bytesRead, 50u * 1024u);
}

}  // namespace
