// Join merges a new walk with the previous index: books it knows keep their author and when they
// were first seen; books it does not are new (docs/design/library-index.md, "Building": Join).

#include <LibraryJoin.h>

#include <cstddef>
#include <filesystem>
#include <fstream>

#include "LibraryIndexFixture.h"

namespace {

class LibraryJoinTest : public LibraryIndexFixture {
 protected:
  library::StagedBook staged(const std::string& path, const uint32_t size = 100, const uint32_t date = 0,
                             const uint32_t sidecar = library::SIDECAR_NONE) const {
    const std::string file = path.substr(path.rfind('/') + 1);
    return {LibraryKeys::bookIdentity(file.c_str(), size), date, sidecar, appendString(at("paths.bin"), path)};
  }

  LibraryJoin::Result join(const std::vector<library::StagedBook>& books, const bool resolveAll = false) {
    writeAll(at("stage.bin"), books);
    LibraryJoin::Input in;
    in.stagePath = at("stage.bin");
    in.stageCount = static_cast<uint16_t>(books.size());
    in.previousPath = at("library.bin");
    in.resolveAll = resolveAll;
    in.recordsPath = at("records.bin");
    in.namesPath = at("names.bin");
    in.textsPath = at("texts.bin");
    in.textIndexPath = at("textindex.bin");
    BuildArena framebuffer(48000);
    LibraryJoin::Result result;
    EXPECT_TRUE(LibraryJoin::join(in, framebuffer, result));
    return result;
  }

  std::vector<library::BookRecord> joined() const {
    std::ifstream in(at("records.bin"), std::ios::binary);
    std::vector<library::BookRecord> records;
    library::BookRecord record{};
    while (in.read(reinterpret_cast<char*>(&record), sizeof(record))) records.push_back(record);
    return records;
  }

  // A names entry and a book under a key of the test's choosing: an index whose keys were made another
  // way than authorHash makes them now.
  void keyedName(const uint32_t key, const std::string& name, const std::string& filing) const {
    const uint8_t flags = 0;
    {
      std::ofstream out(at("names.bin"), std::ios::binary | std::ios::app);
      out.write(reinterpret_cast<const char*>(&key), sizeof(key));
      out.write(reinterpret_cast<const char*>(&flags), sizeof(flags));
    }
    appendString(at("names.bin"), name);
    appendString(at("names.bin"), filing);
  }
  library::BookRecord keyedBook(const std::string& path, const uint32_t key, const uint32_t firstSeen = 1) const {
    library::BookRecord record = book(path, "", 0, firstSeen);
    record.authorHash = key;
    return record;
  }
  // Marks the published index as one whose keys were made by the revision before ours.
  void olderKeys() const {
    std::fstream f(at("library.bin"), std::ios::in | std::ios::out | std::ios::binary);
    f.seekp(offsetof(library::Header, authorKeys));
    f.put(static_cast<char>(library::AUTHOR_KEYS_REVISION - 1));
  }
  uint32_t keyOf(const std::string& path) const {
    const std::string file = path.substr(path.rfind('/') + 1);
    const uint32_t identity = LibraryKeys::bookIdentity(file.c_str(), 100);
    for (const auto& record : joined()) {
      if (record.identity == identity) return record.authorHash;
    }
    ADD_FAILURE() << path << " not joined";
    return 0;
  }

  // Publishes what the join left, as the builder does before resolving anything.
  bool publishJoined(const LibraryJoin::Result& result) const {
    LibraryPublish::Input in;
    in.recordsPath = at("records.bin");
    in.pathsPath = at("paths.bin");
    in.namesPath = at("names.bin");
    in.textsPath = at("texts.bin");
    in.textIndexPath = at("textindex.bin");
    in.bookCount = static_cast<uint16_t>(joined().size());
    in.carriedTextBytes = result.textsBytes;
    in.buildGen = result.buildGen;
    BuildArena framebuffer(48000);
    return LibraryPublish::publish(in, framebuffer, at("library.bin"));
  }
};

TEST_F(LibraryJoinTest, AFirstBuildLeavesEveryBookPendingAndNew) {
  const auto result = join({staged("/c.epub"), staged("/a.epub"), staged("/b.epub")});
  EXPECT_EQ(result.pending, 3);
  EXPECT_EQ(result.buildGen, 1u);
  const auto records = joined();
  ASSERT_EQ(records.size(), 3u);
  for (size_t i = 0; i < records.size(); ++i) {
    EXPECT_EQ(records[i].authorHash, library::AUTHOR_PENDING);
    EXPECT_EQ(records[i].firstSeen, 1u);
    if (i > 0) {
      EXPECT_LT(records[i - 1].identity, records[i].identity) << "records must come out in identity order";
    }
  }
}

TEST_F(LibraryJoinTest, AuthorsAndFirstSeenAreCarriedByIdentityEvenWhenTheBookMoved) {
  addName("Terry Pratchett");
  // The book moved to another folder: identity is the file name and size, not the path.
  ASSERT_TRUE(publish({book("/Disc/Mort.epub", "Terry Pratchett", 0, 4)}, 4));
  const auto result = join({staged("/Discworld/Mort.epub")});
  EXPECT_EQ(result.pending, 0);
  EXPECT_EQ(result.buildGen, 4u) << "nothing new: the generation stays";
  const auto records = joined();
  ASSERT_EQ(records.size(), 1u);
  EXPECT_EQ(records[0].authorHash, LibraryKeys::authorHash("Terry Pratchett"));
  EXPECT_EQ(records[0].firstSeen, 4u);
}

TEST_F(LibraryJoinTest, ANewBookTakesTheNextGenerationAndIsNewest) {
  addName("Terry Pratchett");
  ASSERT_TRUE(publish({book("/Mort.epub", "Terry Pratchett", 5000, 1)}, 1));
  const auto result = join({staged("/Mort.epub", 100, 5000), staged("/Eric.epub", 100, 10)});
  EXPECT_EQ(result.buildGen, 2u);
  EXPECT_EQ(result.pending, 1);
  ASSERT_TRUE(publishJoined(result));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  uint16_t newest = 0;
  ASSERT_TRUE(index.newBook(0, newest));
  EXPECT_EQ(pathOf(index, newest), "/Eric.epub") << "newly seen beats a newer file date";
}

TEST_F(LibraryJoinTest, AChangedSidecarResolvesAgainButKeepsFirstSeen) {
  addName("Terry Pratchett");
  auto mort = book("/Mort.epub", "Terry Pratchett", 0, 3);
  mort.sidecarSig = 5;
  ASSERT_TRUE(publish({mort}, 3));
  const auto result = join({staged("/Mort.epub", 100, 0, 6)});
  EXPECT_EQ(result.pending, 1);
  EXPECT_EQ(joined()[0].firstSeen, 3u);
}

// What a search finds a book by goes with the book, as its author does.
TEST_F(LibraryJoinTest, SearchTextsAreCarriedByIdentity) {
  addName("Terry Pratchett");
  std::vector<library::BookRecord> books;
  for (int i = 0; i < 300; ++i) {
    const std::string path = "/Old/b" + std::to_string(i) + ".epub";
    books.push_back(book(path, "Terry Pratchett"));
    says(path, "Title " + std::to_string(i) + std::string(i % 90, 'x') + "\nTerry Pratchett");
  }
  ASSERT_TRUE(publish(books));
  std::vector<library::StagedBook> walked;
  for (int i = 0; i < 300; i += 3) walked.push_back(staged("/New/b" + std::to_string(i) + ".epub"));
  walked.push_back(staged("/New/fresh.epub"));
  const auto result = join(walked);
  EXPECT_EQ(result.pending, 1);
  ASSERT_TRUE(publishJoined(result));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  const auto texts = textsOf(index);
  ASSERT_EQ(texts.size(), 101u);
  for (uint16_t i = 0; i < 101; ++i) {
    const std::string path = pathOf(index, i);
    const auto said = texts_.find(identityAt(path));
    EXPECT_EQ(texts[i], said != texts_.end() ? said->second : "<pending>") << path;
  }
}

TEST_F(LibraryJoinTest, TwoCopiesOfABookBothKeepItsSearchText) {
  addName("Terry Pratchett");
  says("/Mort.epub", "Mort\nTerry Pratchett");
  says("/Eric.epub", "Eric\nTerry Pratchett");
  ASSERT_TRUE(publish({book("/Mort.epub", "Terry Pratchett"), book("/Eric.epub", "Terry Pratchett")}));
  const auto result = join({staged("/Mort.epub"), staged("/Copy/Mort.epub"), staged("/Eric.epub")});
  EXPECT_EQ(result.pending, 0);
  ASSERT_TRUE(publishJoined(result));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  auto texts = textsOf(index);
  std::sort(texts.begin(), texts.end());
  EXPECT_EQ(texts,
            (std::vector<std::string>{"Eric\nTerry Pratchett", "Mort\nTerry Pratchett", "Mort\nTerry Pratchett"}));
}

TEST_F(LibraryJoinTest, AChangedSidecarAndARefreshLookTheSearchTextUpAgain) {
  addName("Terry Pratchett");
  says("/Mort.epub", "Mort");
  auto mort = book("/Mort.epub", "Terry Pratchett");
  mort.sidecarSig = 5;
  ASSERT_TRUE(publish({mort}));
  EXPECT_EQ(join({staged("/Mort.epub", 100, 0, 5)}).pending, 0);
  EXPECT_EQ(join({staged("/Mort.epub", 100, 0, 6)}).pending, 1);
  EXPECT_EQ(join({staged("/Mort.epub", 100, 0, 5)}, /*resolveAll=*/true).pending, 1);
}

TEST_F(LibraryJoinTest, ABookWhoseSearchTextWasNotLookedUpYetStaysPending) {
  addName("Terry Pratchett");
  saysNothingYet("/Mort.epub");
  ASSERT_TRUE(publish({book("/Mort.epub", "Terry Pratchett"), book("/Eric.epub", "Terry Pratchett")}));
  EXPECT_EQ(join({staged("/Mort.epub"), staged("/Eric.epub")}).pending, 1) << "Eric says nothing of itself: known";
}

// The index a firmware without the search by title left: its books are looked up for their search texts, and keep
// their author and when they were first seen, so New does not reshuffle.
TEST_F(LibraryJoinTest, AnIndexFromBeforeTheSearchTextsKeepsAllElse) {
  addName("Terry Pratchett");
  ASSERT_TRUE(publish({book("/Mort.epub", "Terry Pratchett", 0, 3), book("/Eric.epub", "Terry Pratchett", 0, 7)}, 7));
  withoutSearchTexts();
  const auto result = join({staged("/Mort.epub"), staged("/Eric.epub")});
  EXPECT_EQ(result.pending, 2);
  EXPECT_EQ(result.buildGen, 7u);
  for (const auto& record : joined()) {
    EXPECT_EQ(record.authorHash, LibraryKeys::authorHash("Terry Pratchett"));
    EXPECT_EQ(record.firstSeen, record.identity == identityAt("/Mort.epub") ? 3u : 7u);
  }
  ASSERT_TRUE(publishJoined(result));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(textsOf(index), (std::vector<std::string>{"<pending>", "<pending>"}));
}

TEST_F(LibraryJoinTest, AnUnpairedSidecarAlwaysResolvesAgain) {
  addName("Terry Pratchett");
  auto mort = book("/Mort.epub", "Terry Pratchett");
  mort.sidecarSig = library::SIDECAR_UNKNOWN;
  ASSERT_TRUE(publish({mort}));
  EXPECT_EQ(join({staged("/Mort.epub", 100, 0, library::SIDECAR_UNKNOWN)}).pending, 1);
}

// Refresh library: every author is resolved again, but New must not reshuffle.
TEST_F(LibraryJoinTest, ResolveAllCarriesNoAuthorButKeepsFirstSeen) {
  addName("Terry Pratchett");
  ASSERT_TRUE(publish({book("/Mort.epub", "Terry Pratchett", 0, 2)}, 2));
  const auto result = join({staged("/Mort.epub")}, true);
  EXPECT_EQ(result.pending, 1);
  EXPECT_EQ(joined()[0].firstSeen, 2u);
}

// An index whose author hashes were made another way (an older firmware's) carries no author or name:
// its hashes would not meet the ones the lookups now make. Each book keeps when it was first seen.
// An update that changes how author keys are made looks no book up again: each author's key is made
// again from the name the index stores, and two authors that are one under the new keys become one.
TEST_F(LibraryJoinTest, AnIndexWithKeysMadeAnotherWayHasThemMadeAgainFromItsNames) {
  keyedName(0x1111, "Barbara Abel", "Abel, Barbara");
  keyedName(0x2222, "Abel,Barbara", "Abel,Barbara");  // a filing name as the older rules left it
  keyedName(0x3333, "Terry Pratchett", "Pratchett, Terry");
  ASSERT_TRUE(publish(
      {keyedBook("/A.epub", 0x1111, 2), keyedBook("/B.epub", 0x2222, 3), keyedBook("/Mort.epub", 0x3333, 4)}, 4));
  olderKeys();
  std::filesystem::remove(at("names.bin"));  // the join must write it afresh from the index
  const auto result = join({staged("/A.epub"), staged("/B.epub"), staged("/Mort.epub")});
  EXPECT_EQ(result.pending, 0);
  EXPECT_EQ(keyOf("/A.epub"), LibraryKeys::authorHash("Barbara Abel"));
  EXPECT_EQ(keyOf("/B.epub"), LibraryKeys::authorHash("Barbara Abel"));
  EXPECT_EQ(keyOf("/Mort.epub"), LibraryKeys::authorHash("Terry Pratchett"));
  for (const auto& record : joined()) EXPECT_GE(record.firstSeen, 2u);  // kept, not this build's
  ASSERT_TRUE(publishJoined(result));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(index.header().authorKeys, library::AUTHOR_KEYS_REVISION);
  ASSERT_EQ(authorNames(index), (std::vector<std::string>{"Barbara Abel", "Terry Pratchett"}));
  EXPECT_EQ(booksOf(index, 0), (std::vector<std::string>{"/A.epub", "/B.epub"}));
  library::AuthorRecord author{};
  std::string name;
  std::string filing;
  ASSERT_TRUE(index.author(0, author));
  ASSERT_TRUE(index.authorName(author, name, &filing));
  EXPECT_EQ(filing, "Abel, Barbara");
}

// A book is looked up again when its author's name is not in the index, and one with no author keeps
// having none.
TEST_F(LibraryJoinTest, AcrossAKeyChangeANamelessAuthorIsLookedUpAgainAndNoAuthorStaysNone) {
  ASSERT_TRUE(publish({keyedBook("/Ghost.epub", 0x4444), keyedBook("/Anon.epub", library::AUTHOR_UNKNOWN)}));
  olderKeys();
  const auto result = join({staged("/Ghost.epub"), staged("/Anon.epub")});
  EXPECT_EQ(result.pending, 1);
  EXPECT_EQ(keyOf("/Ghost.epub"), library::AUTHOR_PENDING);
  EXPECT_EQ(keyOf("/Anon.epub"), library::AUTHOR_UNKNOWN);
  EXPECT_EQ(std::filesystem::file_size(at("names.bin")), 0u);
}

TEST_F(LibraryJoinTest, ResolveAllRemakesNoKeyAcrossAKeyChange) {
  addName("Terry Pratchett");
  ASSERT_TRUE(publish({book("/Mort.epub", "Terry Pratchett", 0, 2)}, 2));
  olderKeys();
  const auto result = join({staged("/Mort.epub")}, true);
  EXPECT_EQ(result.pending, 1);
  EXPECT_EQ(joined()[0].firstSeen, 2u);
  EXPECT_EQ(std::filesystem::file_size(at("names.bin")), 0u);
}

TEST_F(LibraryJoinTest, ThePreviousAuthorsNamesAreCarried) {
  addName("Terry Pratchett");
  ASSERT_TRUE(publish({book("/Mort.epub", "Terry Pratchett")}));
  std::filesystem::remove(at("names.bin"));  // the join must write it afresh from the index
  const auto result = join({staged("/Mort.epub")});
  ASSERT_TRUE(publishJoined(result));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(authorNames(index), (std::vector<std::string>{"Terry Pratchett"}));
}

TEST_F(LibraryJoinTest, TwoCopiesOfABookBothKeepItsAuthor) {
  addName("Terry Pratchett");
  ASSERT_TRUE(publish({book("/Mort.epub", "Terry Pratchett")}));
  const auto result = join({staged("/A/Mort.epub"), staged("/B/Mort.epub")});
  EXPECT_EQ(result.pending, 0);
  EXPECT_EQ(joined().size(), 2u);
}

TEST_F(LibraryJoinTest, AnEmptyCardJoinsToNothing) {
  const auto result = join({});
  EXPECT_EQ(result.pending, 0);
  EXPECT_TRUE(joined().empty());
  EXPECT_TRUE(publishJoined(result));
}

// A nameless author must not be carried. Its blank entry would be taken for a
// file-as one and beat the real name for good, through every build and every Refresh.
TEST_F(LibraryJoinTest, ANamelessAuthorIsNotCarriedSoItsNameCanArriveLater) {
  ASSERT_TRUE(publish({book("/Ghost.epub", "Ghost Writer")}));  // resolved, its name never recorded
  const auto result = join({staged("/Ghost.epub")});
  addName("Ghost Writer");  // recorded by this build
  ASSERT_TRUE(publishJoined(result));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  EXPECT_EQ(authorNames(index), (std::vector<std::string>{"Ghost Writer"}));
}

// Refresh library carries no author, names included, so a corrected file-as
// takes effect.
TEST_F(LibraryJoinTest, ResolveAllCarriesNoNamesSoACorrectedFileAsTakesEffect) {
  addName("Ursula K. Le Guin", "Le Guin, Ursula K.");
  ASSERT_TRUE(publish({book("/Tehanu.epub", "Ursula K. Le Guin")}));
  const auto result = join({staged("/Tehanu.epub")}, true);
  // What the builder's resolve does next: record the author anew and patch the book's record.
  addName("Ursula K. Le Guin", "LeGuin, Ursula");
  auto records = joined();
  ASSERT_EQ(records.size(), 1u);
  records[0].authorHash = LibraryKeys::authorHash("Ursula K. Le Guin");
  writeAll(at("records.bin"), records);
  ASSERT_TRUE(publishJoined(result));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  library::AuthorRecord author{};
  std::string name;
  std::string filing;
  ASSERT_TRUE(index.author(0, author));
  ASSERT_TRUE(index.authorName(author, name, &filing));
  EXPECT_EQ(filing, "LeGuin, Ursula");
}

// A read error in the previous index fails the join. Taking it for the end of the
// index would make every later book new: New flooded, and their firstSeen lost at the next publish.
TEST_F(LibraryJoinTest, AReadErrorInThePreviousIndexFailsTheJoin) {
  ASSERT_TRUE(publish({book("/a.epub", ""), book("/b.epub", "")}));
  writeAll(at("stage.bin"), std::vector<library::StagedBook>{staged("/a.epub"), staged("/b.epub")});
  LibraryJoin::Input in;
  in.stagePath = at("stage.bin");
  in.stageCount = 2;
  in.previousPath = at("library.bin");
  in.recordsPath = at("records.bin");
  in.namesPath = at("names.bin");
  in.textsPath = at("texts.bin");
  in.textIndexPath = at("textindex.bin");
  BuildArena framebuffer(48000);
  LibraryJoin::Result result;
  HalFile::failOneReadFrom = static_cast<long>(sizeof(library::Header) + sizeof(library::BookRecord));
  const bool joinedOk = LibraryJoin::join(in, framebuffer, result);
  HalFile::failOneReadFrom = -1;
  EXPECT_FALSE(joinedOk);
}

// The cap (user decision 2026-10-09): a full card's join fits the X4's 48,000-byte framebuffer.
TEST_F(LibraryJoinTest, AJoinAtTheCapFitsTheFramebuffer) {
  std::vector<library::StagedBook> books;
  for (int i = 0; i < library::MAX_BOOKS; ++i) books.push_back(staged("/b" + std::to_string(i) + ".epub"));
  writeAll(at("stage.bin"), books);
  LibraryJoin::Input in;
  in.stagePath = at("stage.bin");
  in.stageCount = library::MAX_BOOKS;
  in.previousPath = at("library.bin");
  in.recordsPath = at("records.bin");
  in.namesPath = at("names.bin");
  in.textsPath = at("texts.bin");
  in.textIndexPath = at("textindex.bin");
  // The staged books alone take 32,000 bytes; the stream buffers come from the heap when nothing is
  // left, and from the framebuffer's free room when it has some.
  BuildArena stagedOnly(library::MAX_BOOKS * sizeof(library::StagedBook));
  LibraryJoin::Result result;
  ASSERT_TRUE(LibraryJoin::join(in, stagedOnly, result));
  EXPECT_EQ(result.pending, library::MAX_BOOKS);
  BuildArena framebuffer(48000);
  ASSERT_TRUE(LibraryJoin::join(in, framebuffer, result));
  EXPECT_EQ(result.pending, library::MAX_BOOKS);
}

// A full card whose every book has its own author, its keys made another way: the key changes take the
// rest of the X4's framebuffer, and the join remakes them all.
TEST_F(LibraryJoinTest, RemakingTheKeysOfAFullCardFitsTheFramebuffer) {
  std::vector<library::BookRecord> records;
  std::vector<library::StagedBook> books;
  for (uint32_t i = 0; i < library::MAX_BOOKS; ++i) {
    const std::string path = "/b" + std::to_string(i) + ".epub";
    keyedName(0x10000 + i, "Author " + std::to_string(i), "");
    records.push_back(keyedBook(path, 0x10000 + i));
    books.push_back(staged(path));
  }
  BuildArena roomy(1 << 20);  // only sets the old index up
  ASSERT_TRUE(publish(records, 1, &roomy));
  olderKeys();
  EXPECT_EQ(join(books).pending, 0);
  // One byte short of that, the books are looked up again rather than the join failing.
  writeAll(at("stage.bin"), books);
  LibraryJoin::Input in;
  in.stagePath = at("stage.bin");
  in.stageCount = library::MAX_BOOKS;
  in.previousPath = at("library.bin");
  in.recordsPath = at("records.bin");
  in.namesPath = at("names.bin");
  in.textsPath = at("texts.bin");
  in.textIndexPath = at("textindex.bin");
  BuildArena short1(48000 - 1);
  LibraryJoin::Result result;
  ASSERT_TRUE(LibraryJoin::join(in, short1, result));
  EXPECT_EQ(result.pending, library::MAX_BOOKS);
}

}  // namespace
