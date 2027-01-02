// Publish assembles the book index from a build's working files; the reader serves it to the
// screens (docs/file-formats.md, `library.bin`).

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "LibraryIndexFixture.h"

namespace {

using LibraryPublishTest = LibraryIndexFixture;

TEST_F(LibraryPublishTest, APublishedIndexReadsBackWhatWasWritten) {
  addName("Terry Pratchett");
  const auto mort = book("/Books/Mort.epub", "Terry Pratchett", 7, 1);
  ASSERT_TRUE(publish({mort}, 3));

  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(index.header().bookCount, 1);
  EXPECT_EQ(index.header().buildGen, 3u);
  EXPECT_EQ(index.header().acceptRules, 1);
  EXPECT_EQ(index.header().authorKeys, library::AUTHOR_KEYS_REVISION);
  EXPECT_FALSE(index.partial());
  library::BookRecord record{};
  ASSERT_TRUE(index.book(0, record));
  EXPECT_EQ(record.identity, mort.identity);
  EXPECT_EQ(record.authorHash, mort.authorHash);
  EXPECT_EQ(record.date, 7u);
  EXPECT_EQ(pathOf(index, 0), "/Books/Mort.epub");
}

TEST_F(LibraryPublishTest, AuthorsFileSurnameFirstWithUnknownAndPendingLast) {
  addName("Terry Pratchett");
  addName("Iain Banks");
  addName("Ursula K. Le Guin", "Le Guin, Ursula K.");
  auto pending = book("/c.epub", "Someone");
  pending.authorHash = library::AUTHOR_PENDING;
  ASSERT_TRUE(publish({book("/a.epub", "Terry Pratchett"), book("/b.epub", "Iain Banks"), pending,
                       book("/d.epub", "Ursula K. Le Guin"), book("/e.txt", "")}));

  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(authorNames(index),
            (std::vector<std::string>{"Iain Banks", "Ursula K. Le Guin", "Terry Pratchett", "<unknown>", "<pending>"}));
}

TEST_F(LibraryPublishTest, EachAuthorListsTheirOwnBooks) {
  addName("Terry Pratchett");
  addName("Iain Banks");
  ASSERT_TRUE(publish({book("/Disc/Mort.epub", "Terry Pratchett"), book("/Culture/Excession.epub", "Iain Banks"),
                       book("/Disc/Small Gods.epub", "Terry Pratchett")}));

  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  ASSERT_EQ(authorNames(index), (std::vector<std::string>{"Iain Banks", "Terry Pratchett"}));
  EXPECT_EQ(booksOf(index, 0), (std::vector<std::string>{"/Culture/Excession.epub"}));
  EXPECT_EQ(booksOf(index, 1), (std::vector<std::string>{"/Disc/Mort.epub", "/Disc/Small Gods.epub"}));
}

// New lists the books first seen most recently; within one build, the newest file date first.
TEST_F(LibraryPublishTest, NewIsByFirstSeenThenDate) {
  ASSERT_TRUE(
      publish({book("/old.epub", "", 900, 1), book("/later.epub", "", 100, 2), book("/latest.epub", "", 200, 2)}));

  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  ASSERT_EQ(index.header().newCount, 3);
  std::vector<std::string> order;
  for (uint16_t rank = 0; rank < 3; ++rank) {
    uint16_t record = 0;
    ASSERT_TRUE(index.newBook(rank, record));
    order.push_back(pathOf(index, record));
  }
  EXPECT_EQ(order, (std::vector<std::string>{"/latest.epub", "/later.epub", "/old.epub"}));
}

// The newest file date among the indexed books: a book or folder listed with a later date is not in
// the index, which tells the Books tab the card changed where the firmware did not see it.
TEST_F(LibraryPublishTest, TheHeaderKeepsTheNewestBookDate) {
  ASSERT_TRUE(publish({book("/a.epub", "", 900), book("/b.epub", "", 4200), book("/c.epub", "", 100)}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(index.header().newestDate, 4200u);
}

TEST_F(LibraryPublishTest, AnEmptyIndexHasNoNewestDate) {
  ASSERT_TRUE(publish({}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(index.header().newestDate, 0u);
}

TEST_F(LibraryPublishTest, NewStopsAtTen) {
  std::vector<library::BookRecord> books;
  for (int i = 0; i < 15; ++i) books.push_back(book("/b" + std::to_string(i) + ".epub", "", static_cast<uint32_t>(i)));
  ASSERT_TRUE(publish(books));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(index.header().newCount, library::NEW_COUNT);
  uint16_t record = 0;
  ASSERT_TRUE(index.newBook(0, record));
  EXPECT_EQ(pathOf(index, record), "/b14.epub");
}

// The sort compares an 8-byte prefix first; authors sharing it are put in full-key order.
TEST_F(LibraryPublishTest, AuthorsSharingTheKeyPrefixAreInFullKeyOrder) {
  addName("Terry Pratchett");
  addName("Anne Pratchett");
  ASSERT_TRUE(publish({book("/t.epub", "Terry Pratchett"), book("/a.epub", "Anne Pratchett")}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(authorNames(index), (std::vector<std::string>{"Anne Pratchett", "Terry Pratchett"}));
}

// A tie run longer than MAX_TIE_RUN keeps hash order, but nothing is lost.
TEST_F(LibraryPublishTest, AVeryLongTieRunStillPublishesEveryAuthor) {
  std::vector<library::BookRecord> books;
  for (int i = 0; i < 40; ++i) {
    const std::string name = "Zed Aaaaaaaaxx" + std::to_string(i);
    addName(name);
    books.push_back(book("/z" + std::to_string(i) + ".epub", name));
  }
  ASSERT_TRUE(publish(books));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(index.header().authorCount, 40);
}

TEST_F(LibraryPublishTest, TheFirstNameEntryForAnAuthorWins) {
  addName("Terry Pratchett");
  addName("TERRY PRATCHETT");  // same hash, later entry
  ASSERT_TRUE(publish({book("/a.epub", "Terry Pratchett")}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(authorNames(index), (std::vector<std::string>{"Terry Pratchett"}));
}

// What the Authors list shows: the name the author is filed under, readable.
TEST_F(LibraryPublishTest, TheIndexKeepsEachAuthorsFilingName) {
  addName("Terry Pratchett");
  ASSERT_TRUE(publish({book("/a.epub", "Terry Pratchett")}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  library::AuthorRecord author{};
  std::string name;
  std::string filing;
  ASSERT_TRUE(index.author(0, author));
  ASSERT_TRUE(index.authorName(author, name, &filing));
  EXPECT_EQ(name, "Terry Pratchett");
  EXPECT_EQ(filing, "Pratchett, Terry");
}

// If any of the author's books supplies a file-as, that is the author's filing name.
TEST_F(LibraryPublishTest, AFileAsEntryBeatsAnEarlierPlainOne) {
  addName("Ursula K. Le Guin");                        // a book without file-as: "guin ursula k le"
  addName("Ursula K. Le Guin", "Le Guin, Ursula K.");  // a later book with one
  ASSERT_TRUE(publish({book("/a.epub", "Ursula K. Le Guin"), book("/b.epub", "Ursula K. Le Guin")}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  library::AuthorRecord author{};
  std::string name;
  std::string filing;
  ASSERT_TRUE(index.author(0, author));
  ASSERT_TRUE(index.authorName(author, name, &filing));
  EXPECT_EQ(filing, "Le Guin, Ursula K.");
}

// Power lost while the builder appended a name.
TEST_F(LibraryPublishTest, ANamesFileCutShortStillPublishes) {
  addName("Terry Pratchett");
  {
    std::ofstream out(at("names.bin"), std::ios::binary | std::ios::app);
    const uint32_t hash = LibraryKeys::authorHash("Iain Banks");
    const uint8_t flags = 0;
    const uint16_t len = 10;
    out.write(reinterpret_cast<const char*>(&hash), sizeof(hash));
    out.write(reinterpret_cast<const char*>(&flags), sizeof(flags));
    out.write(reinterpret_cast<const char*>(&len), sizeof(len));
    out.write("Iain", 4);
  }
  ASSERT_TRUE(publish({book("/a.epub", "Terry Pratchett"), book("/b.epub", "Iain Banks")}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  const auto names = authorNames(index);
  EXPECT_NE(std::find(names.begin(), names.end(), "Terry Pratchett"), names.end());
}

// A resolved author whose name never reached the names file.
TEST_F(LibraryPublishTest, AnAuthorWithNoNameEntryPublishesNameless) {
  ASSERT_TRUE(publish({book("/a.epub", "Ghost Writer")}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  ASSERT_EQ(index.header().authorCount, 1);
  library::AuthorRecord author{};
  std::string name;
  ASSERT_TRUE(index.author(0, author));
  ASSERT_TRUE(index.authorName(author, name));
  EXPECT_EQ(name, "");
  EXPECT_EQ(booksOf(index, 0), (std::vector<std::string>{"/a.epub"}));
}

TEST_F(LibraryPublishTest, AnEmptyCardPublishesAnEmptyIndex) {
  ASSERT_TRUE(publish({}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(index.header().bookCount, 0);
  EXPECT_EQ(index.header().authorCount, 0);
  EXPECT_EQ(index.header().newCount, 0);
}

TEST_F(LibraryPublishTest, ALongNonAsciiPathRoundTrips) {
  std::string path =
      "/B\xC3\xBC"
      "cher/";
  while (path.size() < 300) path += "\xC3\xA4";
  path += ".epub";
  ASSERT_TRUE(publish({book(path, "")}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(pathOf(index, 0), path);
}

TEST_F(LibraryPublishTest, ThePartialFlagIsRecorded) {
  ASSERT_TRUE(publish({book("/a.epub", "")}, 1, nullptr, true));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_TRUE(index.partial());
}

// A failed publish -- here the arena cannot hold the sort -- leaves the previous index as it was.
TEST_F(LibraryPublishTest, AFailedPublishLeavesThePreviousIndex) {
  addName("Terry Pratchett");
  ASSERT_TRUE(publish({book("/a.epub", "Terry Pratchett")}));
  const auto before = std::filesystem::file_size(at("library.bin"));
  BuildArena tiny(16);
  EXPECT_FALSE(publish({book("/a.epub", "Terry Pratchett"), book("/b.epub", "Terry Pratchett")}, 2, &tiny));
  EXPECT_EQ(std::filesystem::file_size(at("library.bin")), before);
  EXPECT_FALSE(std::filesystem::exists(at("library.bin.tmp")));
}

TEST_F(LibraryPublishTest, TheReaderRejectsATruncatedOrForeignFile) {
  ASSERT_TRUE(publish({book("/a.epub", "")}));
  const auto size = std::filesystem::file_size(at("library.bin"));
  std::filesystem::resize_file(at("library.bin"), size - 1);
  LibraryIndexReader index;
  EXPECT_FALSE(index.open(at("library.bin")));
  ASSERT_TRUE(publish({book("/a.epub", "")}));
  {
    std::fstream f(at("library.bin"), std::ios::in | std::ios::out | std::ios::binary);
    f.put('X');
  }
  EXPECT_FALSE(index.open(at("library.bin")));
  EXPECT_FALSE(index.open(at("missing.bin")));
}

// An index from before the search texts, without a book at that: its header is the whole file.
TEST_F(LibraryPublishTest, AnEmptyIndexFromBeforeTheSearchTextsIsRead) {
  ASSERT_TRUE(publish({}));
  withoutSearchTexts();
  EXPECT_EQ(std::filesystem::file_size(at("library.bin")), library::HEADER_WITHOUT_TEXTS);
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(index.header().bookCount, 0);
  EXPECT_FALSE(index.hasSearchTexts());
  EXPECT_TRUE(index.finished());
}

// The read window a build's join reads the previous index through gives what direct reads give: records
// and names straddling its edge, names longer than it, and the batch read of author records beside it.
TEST_F(LibraryPublishTest, ReadsThroughAWindowMatchDirectReads) {
  std::vector<library::BookRecord> books;
  for (int i = 0; i < 300; ++i) {
    const std::string name = i % 7 == 0 ? "Author " + std::string(150, 'y') + std::to_string(i)
                                        : "Author " + std::string(i % 40, 'x') + std::to_string(i);
    addName(name);
    books.push_back(book("/b" + std::to_string(i) + ".epub", name));
  }
  ASSERT_TRUE(publish(books));
  LibraryIndexReader direct;
  LibraryIndexReader windowed;
  ASSERT_TRUE(direct.open(at("library.bin")));
  ASSERT_TRUE(windowed.open(at("library.bin")));
  uint8_t window[100];  // a multiple of no record's size, and shorter than the long names
  windowed.setReadWindow(window, sizeof(window));
  for (uint16_t i = 0; i < direct.header().bookCount; ++i) {
    library::BookRecord a{};
    library::BookRecord b{};
    ASSERT_TRUE(direct.book(i, a));
    ASSERT_TRUE(windowed.book(i, b));
    EXPECT_EQ(std::memcmp(&a, &b, sizeof(a)), 0) << i;
  }
  const uint16_t authors = direct.header().authorCount;
  std::vector<library::AuthorRecord> batch(authors);
  ASSERT_TRUE(windowed.authors(0, authors, batch.data()));
  for (uint16_t i = 0; i < authors; ++i) {
    library::AuthorRecord a{};
    ASSERT_TRUE(direct.author(i, a));
    EXPECT_EQ(std::memcmp(&a, &batch[i], sizeof(a)), 0) << i;
    std::string name1;
    std::string filing1;
    std::string name2;
    std::string filing2;
    ASSERT_TRUE(direct.authorName(a, name1, &filing1));
    ASSERT_TRUE(windowed.authorName(batch[i], name2, &filing2));
    EXPECT_EQ(name1, name2) << i;
    EXPECT_EQ(filing1, filing2) << i;
  }
  EXPECT_FALSE(windowed.authors(authors, 1, batch.data()));
}

// The cap (user decision 2026-10-09) rests on publish fitting the X4's 48,000-byte framebuffer even
// when every book has its own author. Its tables measured 44,164 bytes: it still publishes in 45,000,
// its stream buffers then coming from the heap -- a guard against the tables growing into the margin
// unnoticed. In the whole framebuffer the buffers take the room the tables leave.
TEST_F(LibraryPublishTest, TwoThousandBooksByTwoThousandAuthorsFitTheFramebuffer) {
  std::vector<library::BookRecord> books;
  for (int i = 0; i < library::MAX_BOOKS; ++i) {
    const std::string name = "Author " + std::to_string(i);
    addName(name);
    books.push_back(book("/b" + std::to_string(i) + ".epub", name));
  }
  BuildArena tablesOnly(45000);
  ASSERT_TRUE(publish(books, 1, &tablesOnly));
  BuildArena framebuffer(48000);
  ASSERT_TRUE(publish(books, 1, &framebuffer));
  EXPECT_GT(framebuffer.highWater(), tablesOnly.highWater());  // a buffer found room
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(index.header().authorCount, library::MAX_BOOKS);
}

// The names are read in rank order through a window: the whole names file where the arena has room,
// else 2 KB from the heap. Names entered out of rank order, some longer than that window, give the same
// index either way.
TEST_F(LibraryPublishTest, TheIndexIsTheSameWhateverWindowItsNamesAreReadThrough) {
  constexpr int AUTHORS = 300;
  std::vector<library::BookRecord> books;
  for (int k = 0; k < AUTHORS; ++k) {
    const int i = (k * 7) % AUTHORS;  // entered in another order than they file in
    const std::string tail = i % 50 == 0 ? std::string(2500, 'z') : std::string(i % 40, 'x');
    const std::string name = "Given" + std::to_string(i) + " Surname" + tail + std::to_string(i);
    addName(name);
    books.push_back(book("/b" + std::to_string(i) + ".epub", name));
  }
  BuildArena roomy(1 << 20);
  ASSERT_TRUE(publish(books, 1, &roomy));
  std::ifstream wholeIn(at("library.bin"), std::ios::binary);
  const std::string whole((std::istreambuf_iterator<char>(wholeIn)), std::istreambuf_iterator<char>());
  wholeIn.close();  // Windows does not replace a file that is open
  // The smallest arena the tables fit leaves no room for the window.
  bool published = false;
  for (size_t capacity = 4096; !published && capacity < 48000; capacity += 256) {
    BuildArena tight(capacity);
    published = publish(books, 1, &tight);
  }
  ASSERT_TRUE(published);
  std::ifstream tightIn(at("library.bin"), std::ios::binary);
  const std::string tight((std::istreambuf_iterator<char>(tightIn)), std::istreambuf_iterator<char>());
  EXPECT_EQ(whole.size(), tight.size());
  EXPECT_TRUE(whole == tight);
}

TEST_F(LibraryPublishTest, MoreBooksThanTheCapAreRefused) {
  std::vector<library::BookRecord> books;
  for (int i = 0; i <= library::MAX_BOOKS; ++i) books.push_back(book("/b" + std::to_string(i) + ".epub", ""));
  EXPECT_FALSE(publish(books));
}

}  // namespace
