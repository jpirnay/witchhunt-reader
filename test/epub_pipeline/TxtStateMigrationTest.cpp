// The reading state of the old TXT and Markdown readers, which laid a file out line by line, taken over by the EPUB
// reader.
#include <BookCache.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "Epub.h"
#include "Epub/Section.h"
#include "FailedSaves.h"
#include "GfxRenderer.h"
#include "src/BookmarkStore.h"
#include "src/StarAnchoring.h"
#include "src/TxtStateMigration.h"
#include "src/activities/reader/EpubProgressRecord.h"
#include "src/activities/reader/LineIndexHeader.h"
#include "test/bookmarks/StoreContents.h"

namespace fs = std::filesystem;

namespace {

using Bytes = std::vector<uint8_t>;

Bytes readFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
void writeFile(const fs::path& path, const Bytes& bytes) {
  std::ofstream(path, std::ios::binary)
      .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

struct TxtState : testing::Test {
  fs::path work;
  std::string text;
  std::shared_ptr<Epub> epub;
  fs::path cache;
  std::vector<uint32_t> pages;   // where the old pages start
  std::vector<Bookmark> listed;  // after a run that moved bookmarks

  // What a test of Markdown has instead.
  [[nodiscard]] virtual std::string fileName() const { return "Rain.txt"; }
  [[nodiscard]] virtual std::string headingMark() const { return ""; }
  virtual void writePageRecord(FsFile& file, const uint32_t offset) const { serialization::writePod(file, offset); }
  [[nodiscard]] virtual uint32_t indexMagic() const { return LineIndexHeader::TXT_MAGIC; }
  [[nodiscard]] virtual uint8_t indexVersion() const { return LineIndexHeader::TXT_VERSION; }

  void SetUp() override {
    work = fs::temp_directory_path() / ("txt_state_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work / "cache");
    for (int chapter = 1; chapter <= 3; ++chapter) {
      text += headingMark() + "Chapter " + std::to_string(chapter) + "\n";
      for (int line = 0; line < 300; ++line) {
        if (line % 20 == 0) pages.push_back(static_cast<uint32_t>(text.size()));
        text += "  It rained on day " + std::to_string(chapter * 1000 + line) + " & on the next.\n";
      }
    }
    const std::string path = (work / fileName()).string();
    std::ofstream(path, std::ios::binary) << text;
    epub = std::make_shared<Epub>(path, (work / "cache").string());
    ASSERT_TRUE(epub->load(true, false));
    ASSERT_EQ(epub->getSpineItemsCount(), 3);
    cache = epub->getCachePath();
  }
  void TearDown() override {
    epub.reset();        // it holds book.bin open, and Windows removes no open file
    std::error_code ec;  // nor one just closed, at times; a leftover temp dir is harmless
    fs::remove_all(work, ec);
  }

  void writeIndex(const uint32_t fileSize) const {
    FsFile file;
    ASSERT_TRUE(Storage.openFileForWrite("TST", (cache / "index.bin").string(), file));
    LineIndexHeader::Fields fields;
    fields.fileSize = fileSize;
    fields.pageCount = static_cast<uint32_t>(pages.size());
    LineIndexHeader::write(file, indexMagic(), indexVersion(), fields);
    for (const uint32_t offset : pages) writePageRecord(file, offset);
    file.close();
  }
  void writeIndex() const { writeIndex(static_cast<uint32_t>(text.size())); }

  void writeOldProgress(const uint16_t page, const uint32_t offset, const uint8_t percent) const {
    Bytes record(7);
    memcpy(record.data(), &page, 2);
    memcpy(record.data() + 2, &offset, 4);
    record[6] = percent;
    writeFile(cache / "progress.bin", record);
  }
  void writeOldBookmarks(const std::vector<uint16_t>& starred) const {
    BookmarkStore store;
    store.load(cache.string());
    for (const uint16_t page : starred) store.toggle(0, page);
    store.rename(0, "a name");
    store.save();
  }
  // Whether bookmarks moved. The list of all books' bookmarks is to hear of it while their file is as it was.
  bool migrate(TxtStateMigration::Jump* jump = nullptr) {
    listed.clear();
    const Bytes before = readFile(cache / "bookmarks.bin");
    int told = 0;
    TxtStateMigration::run(*epub, jump, [&] {
      ++told;
      EXPECT_EQ(readFile(cache / "bookmarks.bin"), before) << "told too late";
    });
    if (readFile(cache / "bookmarks.bin") == before) return false;
    EXPECT_EQ(told, 1);
    for (const auto& star : stars()) listed.push_back(star.bookmark);
    return true;
  }
  // The book's bookmarks as the next open has them.
  [[nodiscard]] std::vector<BookmarkStore::Star> stars() const {
    BookmarkStore store;
    store.load(cache.string());
    return starsOf(store);
  }
  [[nodiscard]] std::optional<EpubProgressRecord> progress() const {
    const Bytes data = readFile(cache / "progress.bin");
    return EpubProgressRecord::decode(data.data(), data.size(), epub->format());
  }
  // The text at a place, read from the laid-out chapter's own source: the visible bytes from `offset` on.
  [[nodiscard]] std::string textAt(const int spine, const uint32_t offset, const size_t length) const {
    const std::string start = "Chapter " + std::to_string(spine + 1) + "\n";
    std::string visible;
    for (size_t at = text.find(start); visible.size() < offset + length && at < text.size(); ++at) {
      if (text[at] != ' ' && text[at] != '\n') visible += text[at];
    }
    return visible.substr(offset, length);
  }
};

// Old page 17 is the third of the second chapter.
const char* const kPage17 = "Itrainedonday2040";

TEST_F(TxtState, ProgressGoesToTheSameText) {
  writeOldProgress(17, pages[17], 38);
  EXPECT_FALSE(migrate());
  const auto moved = progress();
  ASSERT_TRUE(moved);
  EXPECT_GE(fs::file_size(cache / "progress.bin"), EpubProgressRecord::kMinTxtSize);
  EXPECT_EQ(moved->spineIndex, 1);
  EXPECT_EQ(moved->percent, 38);
  ASSERT_TRUE(moved->visibleOffset);
  EXPECT_EQ(textAt(1, *moved->visibleOffset, strlen(kPage17)), kPage17);
}

TEST_F(TxtState, ProgressWithOnlyAPageGoesByTheIndex) {
  writeFile(cache / "progress.bin", {17, 0, 0, 0, 0, 0});
  writeIndex();
  migrate();
  ASSERT_TRUE(progress());
  EXPECT_EQ(progress()->spineIndex, 1);
  EXPECT_EQ(textAt(1, progress()->visibleOffset.value_or(0), strlen(kPage17)), kPage17);
  EXPECT_FALSE(fs::exists(cache / "index.bin"));
}

TEST_F(TxtState, ProgressWithOnlyAPageAndNoIndexIsTheStart) {
  writeFile(cache / "progress.bin", {17, 0, 0, 0, 0, 0});
  migrate();
  ASSERT_TRUE(progress());
  EXPECT_EQ(progress()->spineIndex, 0);
  EXPECT_EQ(progress()->visibleOffset, 0U);
}

// The file browser's "mark as read" writes this for every kind of text, also over a record of the reader's own.
TEST_F(TxtState, ABookMarkedAsReadStaysRead) {
  writeFile(cache / "progress.bin", {0, 0, 0, 0, 0, 0, 100});
  migrate();
  ASSERT_TRUE(progress());
  EXPECT_EQ(progress()->spineIndex, 0);
  EXPECT_EQ(progress()->visibleOffset, 0U);
  EXPECT_EQ(progress()->percent, 100);
}

TEST_F(TxtState, TheReadersOwnRecordIsLeftAlone) {
  EpubProgressRecord record;
  record.spineIndex = 2;
  record.page = 4;
  uint8_t data[EpubProgressRecord::kMaxSize] = {};
  const size_t size = record.encode(data, BookFormat::Txt);
  EXPECT_EQ(size, EpubProgressRecord::kMinTxtSize);
  EXPECT_EQ(record.encode(data, BookFormat::Epub), 7U) << "an EPUB's is as it was";
  record.encode(data, BookFormat::Txt);
  const Bytes own(data, data + size);
  writeFile(cache / "progress.bin", own);
  migrate();
  EXPECT_EQ(readFile(cache / "progress.bin"), own);
}

TEST_F(TxtState, BookmarksGoToTheSameText) {
  writeOldBookmarks({17, 2, 18, 44});
  writeIndex();
  TxtStateMigration::Jump jump{0, 18};
  EXPECT_TRUE(migrate(&jump));

  BookmarkStore store;
  store.load(cache.string());
  const auto moved = starsOf(store);
  ASSERT_EQ(moved.size(), 4U);
  EXPECT_EQ(moved[0].bookmark.name, "a name");
  EXPECT_EQ(moved[0].bookmark.spineIndex, 1);
  EXPECT_EQ(moved[1].bookmark.spineIndex, 0);
  EXPECT_EQ(moved[2].bookmark.spineIndex, 1);
  EXPECT_EQ(moved[3].bookmark.spineIndex, 2);
  EXPECT_NE(moved[0].bookmark.pageNumber, moved[2].bookmark.pageNumber) << "two stars of a chapter are told apart";
  EXPECT_EQ(textAt(1, moved[0].anchor.offset, strlen(kPage17)), kPage17);
  EXPECT_EQ(jump.spineIndex, 1) << "the jump follows its bookmark";
  EXPECT_EQ(jump.pageNumber, moved[2].bookmark.pageNumber);
  EXPECT_FALSE(fs::exists(cache / "index.bin"));

  // Laid out, the star is on the page that has its text.
  GfxRenderer renderer;
  Section section(epub, 1, renderer);
  Section::BuildParams params;
  params.viewportWidth = 460;
  params.viewportHeight = 760;
  ASSERT_TRUE(section.createSectionFile(params, {}, true));
  ASSERT_TRUE(section.loadSectionFile(params));
  EXPECT_TRUE(StarAnchoring::settleKnown(store, section, 1));
  const auto settled = starsOf(store).at(0);
  EXPECT_EQ(settled.bookmark.pageNumber, section.getPageForVisibleTextOffset(settled.anchor.offset));
  EXPECT_EQ(settled.anchor.layout, section.layoutFingerprint());
}

// The old reader kept up to 1,000 of a book. Each goes to its text, and no two go by the same number.
TEST_F(TxtState, AsManyBookmarksAsTheOldReaderKeptAreMoved) {
  constexpr size_t kMany = 1000;
  const std::string path = bookmark_file::starsPath(cache.string());
  ASSERT_TRUE(bookmark_file::replaceFile("TST", path, [&](bookmark_file::CardOut& to) {
    bookmark_file::StarWriter file(to, path, kMany);
    for (size_t i = 0; i < kMany; ++i) {
      file.add(Bookmark{0, static_cast<uint16_t>(i % pages.size()), "star " + std::to_string(i)}, StarAnchor{});
    }
    return file.finish();
  }));
  writeIndex();
  ASSERT_TRUE(migrate());
  const auto moved = stars();
  ASSERT_EQ(moved.size(), kMany);
  std::set<uint16_t> numbers;
  for (size_t i = 0; i < kMany; ++i) {
    const auto& [index, bookmark, anchor] = moved[i];
    EXPECT_EQ(bookmark.name, "star " + std::to_string(i));
    EXPECT_FALSE(bookmark.hasPage()) << i;
    EXPECT_TRUE(numbers.insert(bookmark.pageNumber).second) << i;
    EXPECT_EQ(anchor.layout, StarAnchor::kNotLaidOut) << i;
    const auto page = i % pages.size();
    EXPECT_EQ(bookmark.spineIndex, page / 15) << i;
    const std::string line = "Itrainedonday" + std::to_string((page / 15 + 1) * 1000 + page % 15 * 20);
    EXPECT_EQ(textAt(bookmark.spineIndex, anchor.offset, line.size()), line) << i;
  }
  EXPECT_FALSE(fs::exists(cache / "index.bin"));
}

// The old reader wrote its index only once it had laid out the whole book.
TEST_F(TxtState, BookmarksWithoutAnIndexGoByTheProgress) {
  writeOldBookmarks({17, 34});
  writeOldProgress(34, pages[34], 75);
  EXPECT_TRUE(migrate());
  const auto moved = stars();
  ASSERT_EQ(moved.size(), 2U);
  EXPECT_EQ(moved[0].bookmark.spineIndex, 1);
  EXPECT_EQ(moved[1].bookmark.spineIndex, 2);
  EXPECT_EQ(moved[1].anchor.offset, progress()->visibleOffset);
}

TEST_F(TxtState, AnIndexOfAnotherFileIsNotUsed) {
  writeOldBookmarks({17});
  writeIndex(static_cast<uint32_t>(text.size()) + 1);
  migrate();
  const auto moved = stars();
  ASSERT_EQ(moved.size(), 1U);
  EXPECT_EQ(moved[0].bookmark.spineIndex, 0);
  EXPECT_EQ(moved[0].anchor.offset, 0U);
}

TEST_F(TxtState, ASecondRunChangesNothing) {
  writeOldBookmarks({17, 18});
  writeOldProgress(18, pages[18], 40);
  writeIndex();
  EXPECT_TRUE(migrate());
  const Bytes progressBytes = readFile(cache / "progress.bin");
  const Bytes bookmarkBytes = readFile(cache / "bookmarks.bin");
  EXPECT_FALSE(migrate());
  EXPECT_EQ(readFile(cache / "progress.bin"), progressBytes);
  EXPECT_EQ(readFile(cache / "bookmarks.bin"), bookmarkBytes);
}

// Power lost after any of the three writes: the next open ends where an undisturbed one does.
TEST_F(TxtState, ACutRunIsFinishedByTheNext) {
  writeOldBookmarks({17, 18});
  writeOldProgress(18, pages[18], 40);
  writeIndex();
  const Bytes oldProgress = readFile(cache / "progress.bin");
  const Bytes oldBookmarks = readFile(cache / "bookmarks.bin");
  const Bytes index = readFile(cache / "index.bin");
  migrate();
  const Bytes newProgress = readFile(cache / "progress.bin");
  const Bytes newBookmarks = readFile(cache / "bookmarks.bin");

  for (int written = 0; written <= 2; ++written) {
    writeFile(cache / "bookmarks.bin", written >= 1 ? newBookmarks : oldBookmarks);
    writeFile(cache / "progress.bin", written >= 2 ? newProgress : oldProgress);
    writeFile(cache / "index.bin", index);
    migrate();
    EXPECT_EQ(readFile(cache / "progress.bin"), newProgress) << written;
    EXPECT_EQ(readFile(cache / "bookmarks.bin"), newBookmarks) << written;
    EXPECT_FALSE(fs::exists(cache / "index.bin")) << written;
  }
}

TEST_F(TxtState, WhatCannotBeWrittenIsKept) {
  writeOldBookmarks({17});
  writeIndex();
  fs::create_directories(cache / "bookmarks.bin.part" / "in the way");
  TxtStateMigration::Jump jump{0, 17};
  FailedSaves::take();
  EXPECT_FALSE(migrate(&jump));
  EXPECT_TRUE(FailedSaves::take()) << "to be told";
  EXPECT_TRUE(fs::exists(cache / "index.bin"));
  ASSERT_EQ(stars().size(), 1U);
  EXPECT_EQ(stars()[0].bookmark.pageNumber, 17);
  EXPECT_EQ(jump.pageNumber, 17) << "the jump stays with it";
}

// No room for a second file beside the old record.
TEST_F(TxtState, ProgressIsWrittenInPlaceWhenItCannotBeReplaced) {
  writeOldProgress(17, pages[17], 40);
  fs::create_directories(cache / "progress.bin.part" / "in the way");
  migrate();
  ASSERT_TRUE(progress());
  EXPECT_GE(fs::file_size(cache / "progress.bin"), EpubProgressRecord::kMinTxtSize);
  EXPECT_EQ(progress()->spineIndex, 1);
  EXPECT_EQ(textAt(1, *progress()->visibleOffset, strlen(kPage17)), kPage17);
}

// Its page is one of the whole book: the first chapter must not take it for its own.
TEST_F(TxtState, ABookmarkNotMovedIsNotTakenForAPageOfTheFirstChapter) {
  writeOldBookmarks({2});
  GfxRenderer renderer;
  Section section(epub, 0, renderer);
  Section::BuildParams params;
  params.viewportWidth = 460;
  params.viewportHeight = 760;
  ASSERT_TRUE(section.createSectionFile(params, {}, true));
  ASSERT_TRUE(section.loadSectionFile(params));
  ASSERT_GT(section.pageCount, 2);
  BookmarkStore store;
  store.load(cache.string());
  EXPECT_FALSE(StarAnchoring::settleKnown(store, section, 0));
  EXPECT_EQ(starsOf(store).at(0).anchor.layout, 0U);
}

// Moved again after the old file came back (a restored card, say): a jump by a place of the first time names the
// bookmark still.
TEST_F(TxtState, ASecondMoveGivesTheSamePlaces) {
  writeOldBookmarks({17, 18});
  writeIndex();
  const Bytes oldBookmarks = readFile(cache / "bookmarks.bin");
  const Bytes index = readFile(cache / "index.bin");
  ASSERT_TRUE(migrate());
  const auto first = listed;
  writeFile(cache / "bookmarks.bin", oldBookmarks);
  writeFile(cache / "index.bin", index);
  TxtStateMigration::Jump jump{first[1].spineIndex, first[1].pageNumber};
  ASSERT_TRUE(migrate(&jump));
  EXPECT_EQ(jump.spineIndex, listed[1].spineIndex);
  EXPECT_EQ(jump.pageNumber, listed[1].pageNumber);
}

TEST_F(TxtState, AnOffsetWhereAChapterStartsIsInThatChapter) {
  writeOldProgress(15, static_cast<uint32_t>(text.find("Chapter 2\n")), 33);
  migrate();
  const auto moved = progress();
  ASSERT_TRUE(moved);
  EXPECT_EQ(moved->spineIndex, 1);
  EXPECT_EQ(moved->visibleOffset, 0U);
}

// Power lost right after book.bin: the next open keeps index.bin for the bookmarks.
TEST_F(TxtState, ACutFirstOpenKeepsTheOldIndex) {
  fs::remove(cache / "css_rules.cache");
  writeIndex();
  fs::path record = cache / "fingerprint.bin";
  ASSERT_TRUE(fs::exists(record));
  EXPECT_LE(fs::last_write_time(record), fs::last_write_time(cache / "book.bin")) << "the record goes first";
  Epub again(epub->getPath(), (work / "cache").string());
  ASSERT_TRUE(again.load(true, false));
  EXPECT_TRUE(fs::exists(cache / "index.bin"));
}

// Clear Reading Cache with Keep, after the update and before the text is opened once.
TEST_F(TxtState, AClearBeforeTheFirstOpenKeepsTheBookmarksPlaces) {
  writeOldProgress(2, pages[2], 5);
  writeOldBookmarks({17});
  writeIndex();
  const std::string path = epub->getPath();
  epub.reset();
  ASSERT_TRUE(BookCache::clear(cache.generic_string(), BookCache::Keep::ReadingState));
  ASSERT_FALSE(fs::exists(cache / "book.bin"));
  epub = std::make_shared<Epub>(path, (work / "cache").string());
  ASSERT_TRUE(epub->load(true, false));
  ASSERT_TRUE(migrate());

  const auto moved = stars();
  ASSERT_EQ(moved.size(), 1U);
  EXPECT_EQ(moved[0].bookmark.spineIndex, 1);
  EXPECT_EQ(textAt(1, moved[0].anchor.offset, strlen(kPage17)), kPage17);
  EXPECT_FALSE(fs::exists(cache / "index.bin"));
}

// 2.60.0-rc.1 numbered the moved bookmarks of a chapter from 0, and the lists showed that as a page. The next open
// gives them the numbers they have now, and the jump that names one by the old number finds it.
TEST_F(TxtState, ABookmarkMovedByTheFirstCandidateGetsANumberThatIsNoPage) {
  writeOldBookmarks({2, 17, 18});
  writeIndex();
  ASSERT_TRUE(migrate());
  std::vector<uint32_t> offsets;
  {
    BookmarkStore store;
    store.load(cache.string());
    ASSERT_EQ(store.count(), 3U);
    ASSERT_EQ(store.change([&](const size_t i, Bookmark& bookmark, StarAnchor& anchor) {
      EXPECT_FALSE(bookmark.hasPage()) << i;
      EXPECT_EQ(bookmark.spineIndex, i == 0 ? 0 : 1);
      offsets.push_back(anchor.offset);
      bookmark.pageNumber = i == 2 ? 1 : 0;
      if (i == 1) anchor.xpath = "/body/DocFragment[2]/body/p[1]/text()[1].0";
      return BookmarkStore::Edit::Changed;
    }),
              BookmarkStore::Written::Yes);
  }
  TxtStateMigration::Jump jump{1, 1};
  EXPECT_TRUE(migrate(&jump));
  const auto moved = stars();
  ASSERT_EQ(moved.size(), 3U);
  for (size_t i = 0; i < 3; i++) {
    EXPECT_FALSE(moved[i].bookmark.hasPage()) << i;
    EXPECT_EQ(moved[i].anchor.layout, StarAnchor::kNotLaidOut) << i;
    EXPECT_EQ(moved[i].anchor.offset, offsets.at(i)) << i;
  }
  EXPECT_EQ(moved[1].anchor.xpath, "/body/DocFragment[2]/body/p[1]/text()[1].0");
  EXPECT_NE(moved[1].bookmark.pageNumber, moved[2].bookmark.pageNumber);
  EXPECT_EQ(jump.spineIndex, 1);
  EXPECT_EQ(jump.pageNumber, moved[2].bookmark.pageNumber);

  int told = 0;
  TxtStateMigration::run(*epub, nullptr, [&told] { ++told; });
  EXPECT_EQ(told, 0) << "once";
}

// The number a moved bookmark has until its chapter is laid out is no page: the page that has it was unstarred, and the
// bookmark went. One that could not be renumbered still has a low one.
TEST_F(TxtState, AMovedBookmarkIsNotOnThePageItsNumberNames) {
  writeOldBookmarks({17});
  writeIndex();
  ASSERT_TRUE(migrate());
  BookmarkStore store;
  store.load(cache.string());
  constexpr uint16_t number = 0;
  ASSERT_EQ(editStar(store, 0, [](Bookmark& bookmark, StarAnchor&) { bookmark.pageNumber = number; }),
            BookmarkStore::Written::Yes);
  EXPECT_FALSE(store.has(1, number));
  EXPECT_TRUE(store.find(1, number)) << "a jump still finds it";

  GfxRenderer renderer;
  Section section(epub, 1, renderer);
  Section::BuildParams params;
  params.viewportWidth = 460;
  params.viewportHeight = 760;
  ASSERT_TRUE(section.createSectionFile(params, {}, true));
  ASSERT_TRUE(section.loadSectionFile(params));
  EXPECT_TRUE(store.toggle(1, number, StarAnchoring::forPage(section, number)));
  ASSERT_EQ(store.count(), 2U) << "starred, and the moved one kept";
  ASSERT_TRUE(store.save());
  EXPECT_FALSE(store.toggle(1, number));
  ASSERT_EQ(store.count(), 1U);
  EXPECT_EQ(starsOf(store).at(0).anchor.layout, StarAnchor::kNotLaidOut);

  ASSERT_TRUE(StarAnchoring::settleKnown(store, section, 1));
  const uint16_t page = starsOf(store).at(0).bookmark.pageNumber;
  EXPECT_NE(page, number);
  EXPECT_TRUE(store.has(1, page));
  EXPECT_FALSE(store.toggle(1, page));
  EXPECT_TRUE(store.isEmpty());
}

TEST_F(TxtState, AMovedBookmarkIsNamedOnce) {
  writeOldBookmarks({2, 17, 34});
  writeIndex();
  ASSERT_TRUE(migrate());
  const auto parses = [this](BookmarkStore& store) {
    int count = 0;
    while (StarAnchoring::step(store, epub, nullptr, -1) == StarAnchoring::Work::Parsed) ++count;
    return count;
  };
  BookmarkStore store;
  store.load(cache.string());
  EXPECT_EQ(parses(store), 3);
  for (const StarAnchor& anchor : anchorsOf(store)) EXPECT_FALSE(anchor.xpath.empty());

  BookmarkStore reopened;
  reopened.load(cache.string());
  ASSERT_EQ(starsOf(reopened).at(0).anchor.layout, StarAnchor::kNotLaidOut) << "its chapter was not shown";
  EXPECT_FALSE(StarAnchoring::owed(reopened, nullptr, -1));
  EXPECT_EQ(parses(reopened), 0);
}

// One that has its page but not its name yet when the reader closes, which has 3 s for the names there: it looked like
// one tried before, in a chapter with no text, and never got one.
TEST_F(TxtState, ABookmarkLeftWithoutANameGetsItAtTheNextOpen) {
  writeOldBookmarks({17});
  writeIndex();
  ASSERT_TRUE(migrate());
  GfxRenderer renderer;
  Section section(epub, 1, renderer);
  Section::BuildParams params;
  params.viewportWidth = 460;
  params.viewportHeight = 760;
  ASSERT_TRUE(section.createSectionFile(params, {}, true));
  ASSERT_TRUE(section.loadSectionFile(params));
  {
    BookmarkStore store;
    store.load(cache.string());
    ASSERT_TRUE(StarAnchoring::settleKnown(store, section, 1));
  }
  BookmarkStore store;
  store.load(cache.string());
  ASSERT_TRUE(starsOf(store).at(0).anchor.xpath.empty());
  StarAnchoring::oweNames(store, *epub);
  EXPECT_EQ(StarAnchoring::step(store, epub, &section, 1), StarAnchoring::Work::Parsed);
  EXPECT_FALSE(starsOf(store).at(0).anchor.xpath.empty());
  EXPECT_EQ(StarAnchoring::step(store, epub, &section, 1), StarAnchoring::Work::None);
}

TEST_F(TxtState, ATextThatCannotBeOpenedLeavesTheOldStateAlone) {
  writeOldBookmarks({17});
  writeOldProgress(17, pages[17], 38);
  writeIndex();
  const Bytes oldProgress = readFile(cache / "progress.bin");
  const Bytes oldBookmarks = readFile(cache / "bookmarks.bin");
  fs::remove(epub->getPath());
  migrate();
  EXPECT_EQ(readFile(cache / "progress.bin"), oldProgress);
  EXPECT_EQ(readFile(cache / "bookmarks.bin"), oldBookmarks);
  EXPECT_TRUE(fs::exists(cache / "index.bin"));
}

struct MdState : TxtState {
  [[nodiscard]] std::string fileName() const override { return "Rain.md"; }
  [[nodiscard]] std::string headingMark() const override { return "# "; }
  // The offset, whether the page starts in a code block, and the table open there.
  void writePageRecord(FsFile& file, const uint32_t offset) const override {
    serialization::writePod(file, offset);
    serialization::writePod(file, uint8_t{1});
    serialization::writePod(file, uint32_t{0x01020304});
  }
  [[nodiscard]] uint32_t indexMagic() const override { return LineIndexHeader::MD_MAGIC; }
  [[nodiscard]] uint8_t indexVersion() const override { return LineIndexHeader::MD_VERSION; }
};

// The 300 lines of a chapter are one paragraph here, and old page 17 starts inside it.
TEST_F(MdState, ProgressGoesToTheSameText) {
  writeOldProgress(17, pages[17], 38);
  writeIndex();
  migrate();
  const auto moved = progress();
  ASSERT_TRUE(moved);
  EXPECT_GE(fs::file_size(cache / "progress.bin"), EpubProgressRecord::kMinTxtSize);
  EXPECT_EQ(moved->spineIndex, 1);
  EXPECT_EQ(moved->percent, 38);
  EXPECT_EQ(textAt(1, moved->visibleOffset.value_or(0), strlen(kPage17)), kPage17);
  EXPECT_FALSE(fs::exists(cache / "index.bin"));
}

TEST_F(MdState, ProgressWithOnlyAPageGoesByTheIndex) {
  writeFile(cache / "progress.bin", {17, 0, 0, 0, 0, 0});
  writeIndex();
  migrate();
  ASSERT_TRUE(progress());
  EXPECT_EQ(progress()->spineIndex, 1);
  EXPECT_EQ(textAt(1, progress()->visibleOffset.value_or(0), strlen(kPage17)), kPage17);
}

TEST_F(TxtState, ABookNeverOpenedHasNothingToMove) {
  EXPECT_FALSE(migrate());
  EXPECT_FALSE(fs::exists(cache / "progress.bin"));
  EXPECT_FALSE(fs::exists(cache / "bookmarks.bin"));
}

}  // namespace
