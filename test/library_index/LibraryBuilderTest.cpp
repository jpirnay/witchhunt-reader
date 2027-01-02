// The builder walks a card, joins, publishes and resolves a step at a time
// (docs/design/library-index.md, "Building"). These tests run it over a real directory tree through
// the stdio storage shim.

#include <BuildArena.h>
#include <HalStorage.h>
#include <LibraryBuilder.h>
#include <LibraryFormat.h>
#include <LibraryIndexReader.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

bool isBook(const char* name) {
  const std::string n(name);
  const auto ends = [&n](const char* ext) {
    const size_t len = std::strlen(ext);
    return n.size() > len && n.compare(n.size() - len, len, ext) == 0;
  };
  return ends(".epub") || ends(".txt") || ends(".md") || ends(".xtc");
}

// The authors the card's books carry, by filename; and which ones cannot be read right now.
struct FakeCatalog {
  std::map<std::string, LibraryBuilder::Details> authors;
  std::set<std::string> unreadable;
  int calls = 0;
};

bool fakeResolve(void* user, const std::string& path, uint32_t, LibraryBuilder::Details& out, BuildArena* scratch) {
  auto& catalog = *static_cast<FakeCatalog*>(user);
  ++catalog.calls;
  EXPECT_NE(scratch, nullptr);
  const std::string file = path.substr(path.rfind('/') + 1);
  if (catalog.unreadable.count(file) != 0) return false;
  const auto found = catalog.authors.find(file);
  out = found != catalog.authors.end() ? found->second : LibraryBuilder::Details{};
  return true;
}

class LibraryBuilderTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    card_ = (hostTempDir() / ("library_builder_" + std::string(info->name()))).generic_string();
    fs::remove_all(card_);
    fs::create_directories(card_);
  }
  void TearDown() override {
    HalFile::cutListings.clear();
    fs::remove_all(card_);
  }

  void file(const std::string& rel, const size_t bytes = 100) const {
    const fs::path path = fs::path(card_) / rel;
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << std::string(bytes, 'x');
  }

  std::string workDir() const { return card_ + "/.crosspoint/library"; }
  std::string indexPath() const { return workDir() + "/library.bin"; }

  LibraryBuilder::Config config() {
    LibraryBuilder::Config c;
    c.root = card_;
    c.workDir = workDir();
    c.indexPath = indexPath();
    c.isBook = &isBook;
    c.resolve = &fakeResolve;
    c.resolveUser = &catalog_;
    return c;
  }

  // Runs a build to its end; returns the phase it ended in and counts the steps and publishes.
  LibraryBuilder::Phase build(LibraryBuilder::Config c, int* walkSteps = nullptr, int* publishes = nullptr) {
    LibraryBuilder builder(std::move(c));
    BuildArena framebuffer(48000);
    for (int i = 0; i < 100000 && !builder.finished(); ++i) {
      if (walkSteps != nullptr && builder.phase() == LibraryBuilder::Phase::Walk) ++*walkSteps;
      builder.step(&framebuffer);
      if (builder.takePublished() && publishes != nullptr) ++*publishes;
    }
    return builder.phase();
  }

  std::vector<std::string> authorNames() const {
    LibraryIndexReader index;
    EXPECT_TRUE(index.open(indexPath()));
    std::vector<std::string> names;
    for (uint16_t i = 0; i < index.header().authorCount; ++i) {
      library::AuthorRecord author{};
      std::string name;
      EXPECT_TRUE(index.author(i, author));
      EXPECT_TRUE(index.authorName(author, name));
      if (author.hash == library::AUTHOR_UNKNOWN) name = "<unknown>";
      if (author.hash == library::AUTHOR_PENDING) name = "<pending>";
      names.push_back(name + " x" + std::to_string(author.count));
    }
    return names;
  }

  std::string card_;
  FakeCatalog catalog_;
};

TEST_F(LibraryBuilderTest, AFirstBuildIndexesTheBooksAndTheirAuthors) {
  file("Books/Mort.epub");
  file("Books/Eric.epub");
  file("Books/Notes.txt");
  file("Pictures/cover.jpg");
  catalog_.authors["Mort.epub"] = {"Terry Pratchett", ""};
  catalog_.authors["Eric.epub"] = {"Terry Pratchett", "Pratchett, Terry"};
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_EQ(index.header().bookCount, 3);
  EXPECT_EQ(authorNames(), (std::vector<std::string>{"Terry Pratchett x2", "<unknown> x1"}));
  EXPECT_EQ(catalog_.calls, 3);
}

TEST_F(LibraryBuilderTest, ASecondBuildResolvesNothingAgain) {
  file("Books/Mort.epub");
  catalog_.authors["Mort.epub"] = {"Terry Pratchett", ""};
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  catalog_.calls = 0;
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  EXPECT_EQ(catalog_.calls, 0);
  EXPECT_EQ(authorNames(), (std::vector<std::string>{"Terry Pratchett x1"}));
}

// The resolve step looks for the next pending book a batch of records at a time: new books spread
// among 400 known ones, across batches, are each found and each looked up once.
TEST_F(LibraryBuilderTest, PendingBooksAmongManyKnownOnesAreEachResolved) {
  for (int i = 0; i < 400; ++i) {
    const std::string name = "b" + std::to_string(i) + ".epub";
    file("Books/" + name);
    catalog_.authors[name] = {"Author " + std::to_string(i % 50), ""};
  }
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  catalog_.calls = 0;
  for (int i = 0; i < 6; ++i) {
    const std::string name = "new" + std::to_string(i) + ".epub";
    file("Books/" + name);
    catalog_.authors[name] = {"Newcomer " + std::to_string(i), ""};
  }
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  EXPECT_EQ(catalog_.calls, 6);
  const std::vector<std::string> names = authorNames();
  for (int i = 0; i < 6; ++i) {
    EXPECT_NE(std::find(names.begin(), names.end(), "Newcomer " + std::to_string(i) + " x1"), names.end()) << i;
  }
  EXPECT_EQ(std::find(names.begin(), names.end(), "<pending> x1"), names.end());
}

// Each book's search text reaches the index behind its own path, whether an earlier build looked it up or this one
// did, and through the publishes in between.
TEST_F(LibraryBuilderTest, EveryBookKeepsItsOwnSearchText) {
  const auto add = [this](const std::string& name, const std::string& text) {
    file("Books/" + name);
    catalog_.authors[name] = {"Terry Pratchett", "", text};
  };
  for (int i = 0; i < 150; ++i) {
    add("b" + std::to_string(i) + ".epub", "Title " + std::to_string(i) + "\nTerry Pratchett");
  }
  const auto check = [this](const int books) {
    LibraryIndexReader index;
    ASSERT_TRUE(index.open(indexPath()));
    ASSERT_EQ(index.header().bookCount, books);
    uint32_t at = index.searchTextsOff();
    for (int i = 0; i < books; ++i) {
      library::SearchTextEntry entry{};
      std::string text;
      std::string path;
      ASSERT_TRUE(index.searchText(at, entry, text));
      ASSERT_TRUE(index.blobString(entry.pathOff, path));
      EXPECT_EQ(text, catalog_.authors[path.substr(path.rfind('/') + 1)].searchText) << path;
    }
    EXPECT_EQ(at, fs::file_size(indexPath()));
  };
  auto often = config();
  often.republishEvery = 20;
  ASSERT_EQ(build(often), LibraryBuilder::Phase::Done);
  check(150);
  catalog_.calls = 0;
  for (int i = 0; i < 45; ++i) {
    add("new" + std::to_string(i) + ".epub", "Newcomer " + std::to_string(i) + "\nTerry Pratchett\nDiscworld");
  }
  ASSERT_EQ(build(often), LibraryBuilder::Phase::Done);
  EXPECT_EQ(catalog_.calls, 45);
  check(195);
}

TEST_F(LibraryBuilderTest, AnAuthorWrittenSurnameFirstInOneBookIsOneAuthor) {
  file("Books/Je t'aime.epub");
  file("Books/Duelle.epub");
  file("Books/Je sais pas.epub");
  catalog_.authors["Je t'aime.epub"] = {"Barbara Abel", ""};
  catalog_.authors["Duelle.epub"] = {"Abel,Barbara", ""};
  catalog_.authors["Je sais pas.epub"] = {"Abel,Barbara", ""};
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  const std::vector<std::string> names = authorNames();
  ASSERT_EQ(names.size(), 1u);
  EXPECT_EQ(names[0].substr(names[0].size() - 3), " x3");
}

TEST_F(LibraryBuilderTest, AnEditedSidecarResolvesItsBookAgain) {
  file("Books/Mort.epub");
  file("Books/Mort.opf", 50);
  file("Books/Eric.epub");
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  catalog_.calls = 0;
  file("Books/Mort.opf", 60);  // edited: another size
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  EXPECT_EQ(catalog_.calls, 1);
}

TEST_F(LibraryBuilderTest, HiddenFoldersAreListedOnlyWhenShownAndTheCacheNever) {
  file("Books/Mort.epub");
  file(".hidden/Secret.epub");
  file(".crosspoint/Cached.epub");
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_EQ(index.header().bookCount, 1);
  EXPECT_EQ(index.header().acceptRules, library::acceptRules(false));
  index.close();
  auto shown = config();
  shown.showHidden = true;
  ASSERT_EQ(build(shown), LibraryBuilder::Phase::Done);
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_EQ(index.header().bookCount, 2);
  EXPECT_EQ(index.header().acceptRules, library::acceptRules(true));
}

TEST_F(LibraryBuilderTest, FoldersThatHoldNoBooksAreLeftOutAtAnyDepthEvenWhenHiddenFilesAreShown) {
  file("Books/Mort.epub");
  file(".crosspoint/notes.txt");
  file("Books/.CrossPoint/Copy.epub");
  file("XTCache/Cached.xtc");
  file("Books/xtcache/Old.epub");
  file("System Volume Information/Indexer.txt");
  auto shown = config();
  shown.showHidden = true;
  ASSERT_EQ(build(shown), LibraryBuilder::Phase::Done);
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_EQ(index.header().bookCount, 1);
}

// What the firmware keeps at the card root for itself is not a book (FirmwareFiles): a font's licence,
// a dictionary's README, a plugin's notes, the crash report. Folders of those names further down, and
// books named like them, still are. Hidden files shown, so the dot spellings are walked too.
TEST_F(LibraryBuilderTest, TheFirmwaresOwnFilesAtTheRootAreLeftOut) {
  file("crash_report.txt");
  file("fonts/Inter/OFL.txt");
  file(".fonts/Inter/OFL.txt");
  file("DICTIONARIES/en/README.txt");
  file("plugins/clock/README.md");
  file("sleep/notes.txt");
  file("screenshots/notes.txt");
  file("Books/Mort.epub");
  file("Books/fonts/Eric.epub");
  file("Books/crash_report.txt");
  file("fonts.txt");
  file("sleeping/Sourcery.epub");
  auto shown = config();
  shown.showHidden = true;
  ASSERT_EQ(build(shown), LibraryBuilder::Phase::Done);

  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  std::set<std::string> paths;
  for (uint16_t i = 0; i < index.header().bookCount; ++i) {
    library::BookRecord record{};
    std::string path;
    ASSERT_TRUE(index.book(i, record));
    ASSERT_TRUE(index.blobString(record.pathOff, path));
    paths.insert(path.substr(card_.size()));
  }
  EXPECT_EQ(paths, (std::set<std::string>{"/Books/Mort.epub", "/Books/fonts/Eric.epub", "/Books/crash_report.txt",
                                          "/fonts.txt", "/sleeping/Sourcery.epub"}));
}

// A subfolder opened by path is searched for in its parent from the first entry: 27 ms apiece, 40 s
// in a folder of 1,800. The entry the listing hands out already is that folder.
TEST_F(LibraryBuilderTest, OnlyTheRootIsOpenedByPath) {
  file("A/one.epub");
  file("A/B/two.epub");
  file("C/three.epub");
  HalFile::folderOpens = 0;

  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);

  EXPECT_EQ(HalFile::folderOpens, 1u);
}

TEST_F(LibraryBuilderTest, ABookThatCannotBeReadNowStaysPendingAndIsAskedAgain) {
  file("Books/Mort.epub");
  catalog_.unreadable.insert("Mort.epub");
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  EXPECT_EQ(authorNames(), (std::vector<std::string>{"<pending> x1"}));
  catalog_.unreadable.clear();
  catalog_.authors["Mort.epub"] = {"Terry Pratchett", ""};
  catalog_.calls = 0;
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  EXPECT_EQ(catalog_.calls, 1);
  EXPECT_EQ(authorNames(), (std::vector<std::string>{"Terry Pratchett x1"}));
}

TEST_F(LibraryBuilderTest, TheCapStopsTheWalkAndMarksTheIndexPartial) {
  file("Books/a.epub");
  file("Books/b.epub");
  file("Books/c.epub");
  auto capped = config();
  capped.maxBooks = 2;
  ASSERT_EQ(build(capped), LibraryBuilder::Phase::Done);
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_EQ(index.header().bookCount, 2);
  EXPECT_TRUE(index.partial());
}

// A card error ends a folder as its last entry does. The short index was published for a whole one, and stood until
// something on the card changed; the books it had lost then came back as new ones.
TEST_F(LibraryBuilderTest, AWalkTheCardBreaksOffLeavesTheIndex) {
  file("Books/a.epub");
  file("Books/Series/b.epub");
  file("Other/c.epub");
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  const auto index = [this] {
    std::ifstream in(indexPath(), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  const std::string before = index();
  for (const char* folder : {"", "/Books", "/Books/Series", "/Other"}) {
    HalFile::cutListings = {{card_ + folder, 0}};
    LibraryBuilder builder(config());
    BuildArena framebuffer(48000);
    while (!builder.finished()) builder.step(&framebuffer);
    EXPECT_EQ(builder.phase(), LibraryBuilder::Phase::Failed) << folder;
    EXPECT_TRUE(builder.walkWasCut()) << folder;
    EXPECT_FALSE(builder.takePublished()) << folder;
    EXPECT_TRUE(index() == before) << folder;
  }
}

// Without an index to keep, or when the folder stays unreadable: what there is to read is listed, and says that it is
// not all.
TEST_F(LibraryBuilderTest, AWalkTheCardBreaksOffCanBePublishedAsPartial) {
  file("Books/a.epub");
  file("Books/a.opf");
  file("Books/Series/b.epub");
  file("Other/c.epub");
  HalFile::cutListings = {{card_ + "/Books/Series", 0}};
  auto cut = config();
  cut.publishCut = true;
  LibraryBuilder builder(cut);
  BuildArena framebuffer(48000);
  while (!builder.finished()) builder.step(&framebuffer);
  EXPECT_EQ(builder.phase(), LibraryBuilder::Phase::Done);
  EXPECT_TRUE(builder.walkWasCut());
  {
    LibraryIndexReader index;
    ASSERT_TRUE(index.open(indexPath()));
    EXPECT_EQ(index.header().bookCount, 2);
    EXPECT_TRUE(index.partial());
  }

  HalFile::cutListings.clear();
  LibraryBuilder whole(cut);
  while (!whole.finished()) whole.step(&framebuffer);
  EXPECT_FALSE(whole.walkWasCut());
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_EQ(index.header().bookCount, 3);
  EXPECT_FALSE(index.partial());
}

TEST_F(LibraryBuilderTest, AsManyBooksAsTheIndexHoldsAreAllOfThem) {
  file("Books/a.epub");
  file("Books/b.epub");
  file("Books/no book.txt.bak");
  auto capped = config();
  capped.maxBooks = 2;
  ASSERT_EQ(build(capped), LibraryBuilder::Phase::Done);
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_EQ(index.header().bookCount, 2);
  EXPECT_FALSE(index.partial());
}

TEST_F(LibraryBuilderTest, AuthorsArePublishedAsTheyAreResolved) {
  file("Books/a.epub");
  file("Books/b.epub");
  file("Books/c.epub");
  auto often = config();
  often.republishEvery = 1;
  int publishes = 0;
  ASSERT_EQ(build(often, nullptr, &publishes), LibraryBuilder::Phase::Done);
  EXPECT_GE(publishes, 4) << "the first publish, then one per resolved book";
}

// The screen was left, a book opened: what is on the card then says that the build had more to do, and the next one
// looks up only that.
TEST_F(LibraryBuilderTest, ABuildLeftBeforeItsEndIsGoneOnWith) {
  for (int i = 0; i < 30; ++i) file("Books/b" + std::to_string(i) + ".epub");
  auto often = config();
  often.republishEvery = 10;
  {
    LibraryBuilder builder(often);
    BuildArena framebuffer(48000);
    while (!builder.finished() && builder.resolved() < 25) builder.step(&framebuffer);
  }
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_FALSE(index.finished());
  index.close();
  catalog_.calls = 0;
  ASSERT_EQ(build(often), LibraryBuilder::Phase::Done);
  EXPECT_EQ(catalog_.calls, 10) << "20 of the 25 were published";
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_TRUE(index.finished());
}

// A book that cannot be read is no reason to build at every visit.
TEST_F(LibraryBuilderTest, ABuildThatTriedEveryBookIsFinished) {
  file("Books/damaged.epub");
  catalog_.unreadable.insert("damaged.epub");
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_TRUE(index.finished());
  EXPECT_EQ(authorNames(), (std::vector<std::string>{"<pending> x1"}));
}

// The header's "Indexing n/m" during a build: m stays the number of books the build set out to
// resolve, and n climbs to it.
TEST_F(LibraryBuilderTest, TheResolveCountClimbsToAFixedTotal) {
  file("Books/a.epub");
  file("Books/b.epub");
  file("Books/c.epub");
  auto often = config();
  often.republishEvery = 1;
  LibraryBuilder builder(std::move(often));
  BuildArena framebuffer(48000);
  std::vector<std::pair<int, int>> seen;
  for (int i = 0; i < 1000 && !builder.finished(); ++i) {
    builder.step(&framebuffer);
    if (builder.phase() == LibraryBuilder::Phase::Resolve) seen.emplace_back(builder.resolved(), builder.toResolve());
  }
  ASSERT_FALSE(seen.empty());
  for (const auto& [done, total] : seen) {
    EXPECT_EQ(total, 3);
    EXPECT_LE(done, total);
  }
  EXPECT_EQ(builder.resolved(), 3);
}

// The index's newest date counts folders as well as books: a folder made after the last book (on the
// device, say) is known to the index, so the Books tab does not take it for a change it never saw.
TEST_F(LibraryBuilderTest, TheNewestDateCountsFoldersToo) {
  file("Books/Mort.epub");
  // The book a day older than the folder made now (a folder's time cannot be set on every host).
  const fs::path book = fs::path(card_) / "Books/Mort.epub";
  fs::last_write_time(book, fs::last_write_time(book) - std::chrono::hours(24));
  fs::create_directories(fs::path(card_) / "Later");
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  library::BookRecord mort{};
  ASSERT_TRUE(index.book(0, mort));
  EXPECT_GT(index.header().newestDate, mort.date);
}

TEST_F(LibraryBuilderTest, TheWalkYieldsBetweenSteps) {
  for (int i = 0; i < 100; ++i) file("Books/b" + std::to_string(i) + ".txt");
  int walkSteps = 0;
  ASSERT_EQ(build(config(), &walkSteps), LibraryBuilder::Phase::Done);
  EXPECT_GT(walkSteps, 3);
}

TEST_F(LibraryBuilderTest, TheWorkingFilesAreRemovedWhenDone) {
  file("Books/Mort.epub");
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  EXPECT_TRUE(fs::exists(indexPath()));
  for (const char* name : {"stage.bin", "paths.bin", "records.bin", "names.bin", "texts.bin", "textindex.bin"}) {
    EXPECT_FALSE(fs::exists(workDir() + "/" + name)) << name;
  }
}

TEST_F(LibraryBuilderTest, NewListsTheBooksAddedSinceTheLastBuild) {
  file("Books/Old.epub");
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  file("Books/Fresh.epub");
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  uint16_t newest = 0;
  library::BookRecord record{};
  std::string path;
  ASSERT_TRUE(index.newBook(0, newest));
  ASSERT_TRUE(index.book(newest, record));
  ASSERT_TRUE(index.blobString(record.pathOff, path));
  EXPECT_EQ(path.substr(path.rfind('/') + 1), "Fresh.epub");
}

TEST_F(LibraryBuilderTest, ABookGoneBeforeItsResolveStaysPending) {
  file("Books/Mort.epub");
  LibraryBuilder builder(config());
  BuildArena framebuffer(48000);
  while (!builder.finished() && builder.phase() != LibraryBuilder::Phase::Resolve) builder.step(&framebuffer);
  ASSERT_EQ(builder.phase(), LibraryBuilder::Phase::Resolve);
  fs::remove(fs::path(card_) / "Books/Mort.epub");
  catalog_.unreadable.insert("Mort.epub");  // as the real resolver finds a missing book
  while (!builder.finished()) builder.step(&framebuffer);
  EXPECT_EQ(builder.phase(), LibraryBuilder::Phase::Done);
}

TEST_F(LibraryBuilderTest, AFolderWithTooManySidecarsMarksTheUnpairedBooksUnknown) {
  for (int i = 0; i < 130; ++i) file("Books/s" + std::to_string(i) + ".opf", 10);
  file("Books/zz.epub");  // its sidecar would sort after the 128 the table keeps
  file("Books/zz.opf", 10);
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  catalog_.calls = 0;
  ASSERT_EQ(build(config()), LibraryBuilder::Phase::Done);
  EXPECT_EQ(catalog_.calls, 1) << "an unpaired book goes through the exact details.bin check every build";
}

TEST_F(LibraryBuilderTest, PhasesThatNeedTheFramebufferWaitForIt) {
  file("Books/Mort.epub");
  LibraryBuilder builder(config());
  for (int i = 0; i < 1000 && builder.phase() == LibraryBuilder::Phase::Walk; ++i) builder.step(nullptr);
  ASSERT_EQ(builder.phase(), LibraryBuilder::Phase::Join);
  EXPECT_TRUE(builder.needsArena());
  EXPECT_EQ(builder.step(nullptr), LibraryBuilder::Phase::Join) << "no framebuffer, no progress";
}

TEST_F(LibraryBuilderTest, MacOsMetadataIsNeverIndexedEvenWithShowHiddenOn) {
  file("Books/Mort.epub");
  file("Books/._Mort.epub");
  file(".Trashes/Deleted.epub");
  file(".hidden/Secret.epub");

  LibraryBuilder::Config c = config();
  c.showHidden = true;
  ASSERT_EQ(build(std::move(c)), LibraryBuilder::Phase::Done);

  LibraryIndexReader index;
  ASSERT_TRUE(index.open(indexPath()));
  EXPECT_EQ(index.header().bookCount, 2u) << "Mort.epub and .hidden/Secret.epub only; no ._* or .Trashes";
}

}  // namespace
