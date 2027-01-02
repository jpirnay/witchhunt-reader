// Finding books by what they say of themselves, from the book index's search texts
// (docs/design/library-index.md, "Search").
#include <LibrarySearch.h>

#include "LibraryIndexFixture.h"

namespace {

using LibrarySearch::End;
using LibrarySearch::Query;

TEST(LibrarySearchText, IsTheTitleTheAuthorsAndTheSeriesALineEach) {
  const std::string text = library::searchText("Mort", "Terry Pratchett", "Discworld");
  EXPECT_EQ(text, "Mort\nTerry Pratchett\nDiscworld");
  EXPECT_EQ(library::searchTextLine(text, 0), "Mort");
  EXPECT_EQ(library::searchTextLine(text, 1), "Terry Pratchett");
  EXPECT_EQ(library::searchTextLine(text, 2), "Discworld");
  EXPECT_EQ(library::searchTextLine(text, 3), "");
}

TEST(LibrarySearchText, KeepsTheLinesApartWhateverIsMissing) {
  EXPECT_EQ(library::searchText("Mort", "", ""), "Mort");
  EXPECT_EQ(library::searchText("", "", ""), "");
  const std::string noTitle = library::searchText("", "Terry Pratchett", "");
  EXPECT_EQ(library::searchTextLine(noTitle, 0), "");
  EXPECT_EQ(library::searchTextLine(noTitle, 1), "Terry Pratchett");
  EXPECT_EQ(library::searchTextLine(library::searchText("Two\nlines", "Somebody", ""), 1), "Somebody");
}

TEST(LibrarySearchText, IsCutBetweenTwoCharacters) {
  std::string title = "x";
  while (title.size() < 2 * library::MAX_SEARCH_TEXT) title += "é";
  const std::string text = library::searchText(title, "Somebody", "");
  EXPECT_EQ(text.size(), library::MAX_SEARCH_TEXT - 1u);
  EXPECT_EQ(text, title.substr(0, text.size()));
}

TEST(LibrarySearchQuery, TakesCaseAndAccentsAsOne) {
  EXPECT_TRUE(Query("bronte").matches("Jane Eyre\nCharlotte Brontë"));
  EXPECT_TRUE(Query("BRONTË").matches("Jane Eyre\nCharlotte Bronte"));
  EXPECT_TRUE(Query("толстой").matches("Война и мир\nЛев ТОЛСТОЙ"));
  EXPECT_TRUE(Query("οδυσσεια").matches("Οδύσσεια\nΌμηρος"));
  EXPECT_TRUE(Query("倫敦").matches("霧都倫敦"));
}

TEST(LibrarySearchQuery, WantsEveryWordInWhateverOrder) {
  const std::string text = "Guards! Guards!\nTerry Pratchett\nDiscworld";
  EXPECT_TRUE(Query("pratchett guards").matches(text));
  EXPECT_TRUE(Query("Pratchett, Terry").matches(text)) << "as the Authors tab writes him";
  EXPECT_TRUE(Query("discw").matches(text)) << "a part of a word is enough";
  EXPECT_FALSE(Query("pratchett mort").matches(text));
}

TEST(LibrarySearchQuery, WithoutAWordFindsNothing) {
  EXPECT_TRUE(Query("  , ").empty());
  EXPECT_FALSE(Query("").matches("Mort"));
  EXPECT_FALSE(Query("mort").matches(""));
}

class LibrarySearchTest : public LibraryIndexFixture {
 protected:
  struct Found {
    std::vector<std::string> paths;
    std::vector<std::string> texts;
    size_t stopAt = SIZE_MAX;
  };

  static End find(LibraryIndexReader& index, const std::string& query, Found& found) {
    return LibrarySearch::each(
        index, Query(query),
        [](void* user, const std::string& path, const std::string& text) {
          auto& to = *static_cast<Found*>(user);
          to.paths.push_back(path);
          to.texts.push_back(text);
          return to.paths.size() < to.stopAt;
        },
        &found);
  }
};

TEST_F(LibrarySearchTest, FindsBooksByTitleAuthorAndSeries) {
  const std::vector<library::BookRecord> books = {book("/a/pg1342.epub", ""), book("/b/pg768.epub", ""),
                                                  book("/b/pg1260.epub", ""), book("/c/notes.txt", "")};
  says("/a/pg1342.epub", "Pride and Prejudice\nJane Austen");
  says("/b/pg768.epub", "Wuthering Heights\nEmily Brontë");
  says("/b/pg1260.epub", "Jane Eyre\nCharlotte Brontë\nClassics");
  ASSERT_TRUE(publish(books));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));

  Found bronte;
  EXPECT_EQ(find(index, "bronte", bronte), End::All);
  EXPECT_EQ(bronte.paths, (std::vector<std::string>{"/b/pg768.epub", "/b/pg1260.epub"}));
  EXPECT_EQ(bronte.texts[0], "Wuthering Heights\nEmily Brontë");
  Found jane;
  EXPECT_EQ(find(index, "jane", jane), End::All);
  EXPECT_EQ(jane.paths, (std::vector<std::string>{"/a/pg1342.epub", "/b/pg1260.epub"}));
  Found classics;
  EXPECT_EQ(find(index, "classics", classics), End::All);
  EXPECT_EQ(classics.paths, (std::vector<std::string>{"/b/pg1260.epub"}));
  Found notes;
  EXPECT_EQ(find(index, "notes", notes), End::All);
  EXPECT_TRUE(notes.paths.empty()) << "a filename is not the index's to find";
}

// More matches than a batch holds: each is handed over once, in the order of the card's folders within its batch.
TEST_F(LibrarySearchTest, FindsEveryMatchOfALargeLibrary) {
  constexpr int BOOKS = 2 * LibrarySearch::BATCH + 90;
  std::vector<library::BookRecord> books;
  std::vector<std::string> expected;
  for (int i = 0; i < 2 * BOOKS; ++i) {
    char path[64];
    snprintf(path, sizeof(path), "/Library/folder %02d/b%04d.epub", i / 40, i);
    books.push_back(book(path, ""));
    says(path, (i % 2 == 0 ? "Match " : "Other ") + std::to_string(i) + "\nSomebody");
    if (i % 2 == 0) expected.push_back(path);
  }
  ASSERT_TRUE(publish(books));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  Found found;
  EXPECT_EQ(find(index, "match", found), End::All);
  ASSERT_EQ(found.paths.size(), static_cast<size_t>(BOOKS));
  for (size_t i = 1; i < found.paths.size(); ++i) {
    if (i % LibrarySearch::BATCH == 0) continue;
    EXPECT_LT(found.paths[i - 1], found.paths[i]) << i;
  }
  std::sort(found.paths.begin(), found.paths.end());
  EXPECT_EQ(found.paths, expected);
}

TEST_F(LibrarySearchTest, StopsWhenTold) {
  std::vector<library::BookRecord> books;
  for (int i = 0; i < 20; ++i) {
    const std::string path = "/b" + std::to_string(i) + ".epub";
    books.push_back(book(path, ""));
    says(path, "Match");
  }
  ASSERT_TRUE(publish(books));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  Found found;
  found.stopAt = 5;
  EXPECT_EQ(find(index, "match", found), End::Stopped);
  EXPECT_EQ(found.paths.size(), 5u);
}

TEST_F(LibrarySearchTest, ABookNotLookedUpYetIsNotFound) {
  says("/Mort.epub", "Mort\nTerry Pratchett");
  saysNothingYet("/Eric.epub");
  ASSERT_TRUE(publish({book("/Mort.epub", ""), book("/Eric.epub", "")}));
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin")));
  Found found;
  EXPECT_EQ(find(index, "pratchett", found), End::All);
  EXPECT_EQ(found.paths, (std::vector<std::string>{"/Mort.epub"}));
}

TEST_F(LibrarySearchTest, AnIndexFromBeforeTheSearchTextsFindsNothing) {
  says("/Mort.epub", "Mort\nTerry Pratchett");
  ASSERT_TRUE(publish({book("/Mort.epub", "")}));
  withoutSearchTexts();
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(at("library.bin"))) << "still an index";
  EXPECT_FALSE(index.hasSearchTexts());
  Found found;
  EXPECT_EQ(find(index, "mort", found), End::All);
  EXPECT_TRUE(found.paths.empty());
}

// The search has to say that there may be more, and what it has found until then counts.
TEST_F(LibrarySearchTest, AnIndexTheCardDoesNotGiveToItsEndSaysSo) {
  std::vector<library::BookRecord> books;
  for (int i = 0; i < 40; ++i) {
    const std::string path = "/b" + std::to_string(i) + ".epub";
    books.push_back(book(path, ""));
    says(path, "Match " + std::string(200, 'x'));
  }
  ASSERT_TRUE(publish(books));
  // A card error some way into the texts; the windows before it have whole ones.
  HalFile::failReadsOf = "library.bin";
  HalFile::failReadsOfFrom = static_cast<long>(std::filesystem::file_size(at("library.bin")) - 300);
  LibraryIndexReader index;
  const bool opened = index.open(at("library.bin"));
  Found found;
  const End end = opened ? find(index, "match", found) : End::All;
  HalFile::failReadsOf.clear();
  HalFile::failReadsOfFrom = 0;
  ASSERT_TRUE(opened);
  EXPECT_EQ(end, End::Unread);
  EXPECT_GT(found.paths.size(), 20u);
  EXPECT_LT(found.paths.size(), 40u);
}

}  // namespace
