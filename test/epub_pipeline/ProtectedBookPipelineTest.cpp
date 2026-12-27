// A protected book through the whole pipeline, the real lib/BookProtection in place of the stub the
// other pipeline tests link: the index build (OPF, NCX or nav, book.bin), every section, the images,
// all read through ZipFile's decryption. A protected copy lays out exactly as the plain book does.
// And the books that must not open: no key, a damaged key, an ended loan, no clock.
#include <BookCache.h>
#include <BookKey.h>
#include <BookSession.h>
#include <CacheAtRest.h>
#include <CacheCipherFile.h>
#include <HalClock.h>
#include <HalStorage.h>
#include <ZipFile.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "Epub.h"
#include "PipelineRunner.h"
#include "ProtectedEpub.h"

namespace fs = std::filesystem;

namespace {

const std::vector<uint8_t> kKey = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                                   0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
constexpr int64_t kToday = 1795000000;  // 2026-11-18

class ProtectedBookPipelineTest : public testing::Test {
 protected:
  void SetUp() override {
    work_ = fs::temp_directory_path() / ("protected_pipeline_" + std::to_string(getpid()) + "_" +
                                         testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work_);
    fs::create_directories(work_);
    HalClock::testLoanNow() = kToday;
    Storage.setCacheKeySource(book_protection::cacheFolderKey);  // as main.cpp installs it
  }
  void TearDown() override {
    HalFile::badFrom = HalFile::badTo = -1;
    ZipFile::unprotect(book_);
    Storage.setCacheKeySource(nullptr);
    fs::remove_all(work_);
  }

  // Every file's bytes under `folder` as they are on the card, by path (the marker left out).
  static std::vector<std::pair<fs::path, std::string>> filesOnCard(const fs::path& folder) {
    std::vector<std::pair<fs::path, std::string>> files;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
      if (!entry.is_regular_file() || entry.path().filename() == cache_cipher::kMarkerName) continue;
      std::ifstream in(entry.path(), std::ios::binary);
      std::ostringstream bytes;
      bytes << in.rdbuf();
      files.emplace_back(entry.path(), bytes.str());
    }
    return files;
  }
  static bool anyHolds(const std::vector<std::pair<fs::path, std::string>>& files, const std::string& text) {
    for (const auto& [path, bytes] : files) {
      if (bytes.find(text) != std::string::npos) return true;
    }
    return false;
  }

  // `text` at `path` through Storage, as the reader writes its own files: enciphered when the folder is.
  static void writeThroughStorage(const fs::path& path, const std::string& text) {
    HalFile file;
    ASSERT_TRUE(Storage.openFileForWrite("TEST", path.string(), file));
    ASSERT_EQ(file.write(text.data(), text.size()), text.size());
    ASSERT_TRUE(file.close());
  }

  // The protected copy of `source` at book_, its key stored for it with `expires`.
  void protect(const std::string& source, const int64_t expires = 0, const bool storeKey = true) {
    book_ = (work_ / "loan.epub").string();
    ASSERT_GT(protected_epub::protectEpub(source, book_, kKey), 0);
    if (storeKey) ASSERT_TRUE(bookkey::write(book_, kKey.data(), kKey.size(), expires));
  }

  std::string dump(const std::string& epub, const std::string& cacheName) {
    std::ostringstream out;
    EXPECT_TRUE(pipeline_harness::runAndDump(epub, (work_ / cacheName).string(), pipeline_harness::Profile{}, out))
        << epub;
    return out.str();
  }

  book_protection::OpenResult openResult() {
    Epub epub(book_, (work_ / "cache").string());
    EXPECT_FALSE(epub.load(true));
    return epub.protectionResult();
  }

  // A comment of `length` bytes at the end of the book's archive, which had none.
  void addArchiveComment(const uint16_t length) const {
    std::fstream book(book_, std::ios::binary | std::ios::in | std::ios::out);
    book.seekp(-2, std::ios::end);
    const char size[2] = {static_cast<char>(length & 0xff), static_cast<char>(length >> 8)};
    book.write(size, sizeof(size));
    book << std::string(length, 'c');
    ASSERT_TRUE(book.good());
  }

  // The card does not read the first byte of the archive's directory, and then it does.
  void waitsForItsDirectory() {
    {
      ZipFile zip(book_);
      ASSERT_NE(zip.loadDetails(), nullptr);
      HalFile::badFrom = zip.details().centralDirOffset;
      HalFile::badTo = HalFile::badFrom + 1;
    }
    EXPECT_EQ(openResult(), book_protection::OpenResult::Unreadable);
    HalFile::badFrom = HalFile::badTo = -1;
    Epub epub(book_, (work_ / "cache").string());
    EXPECT_TRUE(epub.load(true));
    EXPECT_EQ(epub.protectionResult(), book_protection::OpenResult::Protected);
  }

  fs::path work_;
  std::string book_;
};

}  // namespace

TEST_F(ProtectedBookPipelineTest, LaysOutAsThePlainBook) {
  for (const std::string source : {std::string(FIXTURE_EPUB), std::string(CORPUS_DIR "/test_inline_images.epub"),
                                   std::string(CORPUS_DIR "/test_jpeg_images.epub")}) {
    SCOPED_TRACE(source);
    protect(source);
    const std::string plain = dump(source, "plain");
    const std::string protectedDump = dump(book_, "protected");
    EXPECT_GT(plain.size(), 1000u);
    EXPECT_EQ(protectedDump, plain);
    EXPECT_TRUE(ZipFile::isProtected(book_));

    // The protected copy's cache is enciphered on the card (D2): every file of it, so no text of the book.
    const fs::path folder = Epub::cachePathFor(book_, (work_ / "protected").string());
    EXPECT_TRUE(Storage.cacheFolderEnciphered(folder.string().c_str()));
    const auto files = filesOnCard(folder);
    EXPECT_GE(files.size(), 3u);
    for (const auto& [path, bytes] : files) {
      if (bytes.empty()) continue;
      EXPECT_EQ(bytes.compare(0, 4, "WCC1"), 0) << path << " is on the card in the clear";
    }
    if (source == FIXTURE_EPUB) {
      EXPECT_TRUE(anyHolds(filesOnCard(Epub::cachePathFor(source, (work_ / "plain").string())), "Ishmael"))
          << "the plain book's cache should hold its text: the check below would prove nothing";
      EXPECT_FALSE(anyHolds(files, "Ishmael")) << "the protected book's text is on the card in the clear";
    }
    ZipFile::unprotect(book_);
    // Through Storage, as the firmware removes a cache: it forgets what it knew of the folder.
    Storage.removeDir((work_ / "plain").string().c_str());
    Storage.removeDir((work_ / "protected").string().c_str());
  }
}

// A protected book opened before its cache was enciphered: the folder holds its text in the clear. The next open
// empties it, keeps where the reader was, and builds the rest again enciphered.
TEST_F(ProtectedBookPipelineTest, AnOlderCacheIsEncipheredAndKeepsTheReadingState) {
  protect(FIXTURE_EPUB);
  const std::string cacheRoot = (work_ / "cache").string();
  const fs::path folder = Epub::cachePathFor(book_, cacheRoot);
  const std::string progress = "\x01\x02\x03 where the reader was";
  {
    // What the firmware before D2 left: the book's derived text, a progress file and the manifest, in the clear.
    fs::create_directories(folder / "spines" / "0");
    std::ofstream(folder / "spines" / "0" / "html_1.bin", std::ios::binary) << "Call me Ishmael. Some years ago";
    std::ofstream(folder / "progress.bin", std::ios::binary) << progress;
  }
  ASSERT_FALSE(Storage.cacheFolderEnciphered(folder.string().c_str()));

  Epub epub(book_, cacheRoot);
  ASSERT_TRUE(epub.load(true));
  EXPECT_EQ(epub.protectionResult(), book_protection::OpenResult::Protected);
  EXPECT_TRUE(Storage.cacheFolderEnciphered(folder.string().c_str()));
  const auto files = filesOnCard(folder);
  EXPECT_FALSE(anyHolds(files, "Ishmael")) << "the older cache's text is still on the card in the clear";
  for (const auto& [path, bytes] : files) {
    if (!bytes.empty()) EXPECT_EQ(bytes.compare(0, 4, "WCC1"), 0) << path << " is on the card in the clear";
  }
  std::string kept;
  ASSERT_TRUE(Storage.readFileToString("TEST", (folder / "progress.bin").string(), 4096, kept));
  EXPECT_EQ(kept, progress) << "the reading state did not survive";
}

// A clear that keeps the reading state (Clear Cache in Settings, Delete Book Cache in the file browser, both answered
// Keep) or the covers (the reader's Delete Book Cache, which leaves them either way) keeps the folder's marker too:
// what it keeps is enciphered under the marker's salt. Without the marker the folder read as plain, and the next open
// enciphered the kept files' ciphertext once more under a new salt: the place in the book and the bookmarks were lost.
TEST_F(ProtectedBookPipelineTest, AClearThatKeepsTheReadingStateLeavesItReadable) {
  protect(FIXTURE_EPUB);
  const std::string cacheRoot = (work_ / "cache").string();
  const fs::path folder = Epub::cachePathFor(book_, cacheRoot);
  const std::string progress = "\x01\x02\x03 where the reader was";
  const std::string bookmarks = "\x04\x05 the reader's bookmarks";
  for (const bool fromTheReader : {false, true}) {
    SCOPED_TRACE(fromTheReader ? "the reader's Delete Book Cache" : "Clear Cache in Settings");
    {
      Epub epub(book_, cacheRoot);
      ASSERT_TRUE(epub.load(true));
      ASSERT_TRUE(Storage.cacheFolderEnciphered(folder.string().c_str()));
      writeThroughStorage(folder / "progress.bin", progress);
      writeThroughStorage(folder / "bookmarks.bin", bookmarks);
      if (fromTheReader) {
        ASSERT_TRUE(epub.clearCache(BookCache::Keep::ReadingState, /*preserveThumbs=*/true));
      } else {
        book_protection::closeBook(book_);  // as clearBookCacheIfNeeded() does: the protection holds the manifest
        ASSERT_TRUE(BookCache::clear(folder.string(), BookCache::Keep::ReadingState));
      }
    }
    EXPECT_TRUE(fs::exists(folder / cache_cipher::kMarkerName)) << "the clear took the marker of the files it kept";
    EXPECT_FALSE(fs::exists(folder / "book.bin"));
    EXPECT_FALSE(fs::exists(folder / "protect.bin"));

    // The book's next open, which enciphers its folder again when it finds it plain.
    Epub epub(book_, cacheRoot);
    ASSERT_TRUE(epub.load(true));
    EXPECT_EQ(epub.protectionResult(), book_protection::OpenResult::Protected);
    std::string kept;
    ASSERT_TRUE(Storage.readFileToString("TEST", (folder / "progress.bin").string(), 4096, kept));
    EXPECT_EQ(kept, progress) << "where the reader was did not survive the clear";
    ASSERT_TRUE(Storage.readFileToString("TEST", (folder / "bookmarks.bin").string(), 4096, kept));
    EXPECT_EQ(kept, bookmarks) << "the bookmarks did not survive the clear";
    for (const auto& [path, bytes] : filesOnCard(folder)) {
      if (!bytes.empty()) EXPECT_EQ(bytes.compare(0, 4, "WCC1"), 0) << path << " is on the card in the clear";
    }
    ZipFile::unprotect(book_);
  }
}

// Another device's card, or a marker whose key cannot be had: nothing in the folder opens, so nothing of it is read
// as if it were plain, nor written in the clear.
TEST_F(ProtectedBookPipelineTest, AFolderWithoutItsKeyOpensNothing) {
  protect(FIXTURE_EPUB);
  const std::string cacheRoot = (work_ / "cache").string();
  {
    Epub epub(book_, cacheRoot);
    ASSERT_TRUE(epub.load(true));
  }
  ZipFile::unprotect(book_);
  const fs::path folder = Epub::cachePathFor(book_, cacheRoot);
  Storage.setCacheKeySource(nullptr);
  HalFile file;
  EXPECT_FALSE(Storage.openFileForRead("TEST", (folder / "book.bin").string(), file));
  EXPECT_FALSE(Storage.openFileForWrite("TEST", (folder / "progress.bin").string(), file));
  Storage.setCacheKeySource(book_protection::cacheFolderKey);
  EXPECT_TRUE(Storage.openFileForRead("TEST", (folder / "book.bin").string(), file));
}

// A card that does not give the archive's directory does not say that the book is protected either. Taken for a plain
// one, it was laid out from its ciphertext, at that open and, by the note made of it, at every later one.
TEST_F(ProtectedBookPipelineTest, WithADirectoryTheCardDoesNotGiveItWaits) {
  protect(FIXTURE_EPUB);
  waitsForItsDirectory();
}

// The book's directory lies within the last 4 KB, where the reader looks for its end: there the end is not found
// either. Behind a comment it begins ahead of them, and only the walk through it meets the bad place.
TEST_F(ProtectedBookPipelineTest, WithADirectoryTheCardCutsShortItWaits) {
  protect(FIXTURE_EPUB);
  addArchiveComment(3000);
  waitsForItsDirectory();
}

TEST_F(ProtectedBookPipelineTest, WithoutItsKeyItDoesNotOpen) {
  protect(FIXTURE_EPUB, 0, /*storeKey=*/false);
  EXPECT_EQ(openResult(), book_protection::OpenResult::NoKey);
  EXPECT_FALSE(ZipFile::isProtected(book_));

  // A key file this device did not wrap, or one damaged.
  std::ofstream(book_ + ".key", std::ios::binary) << "FIBK\x02\x10 garbage that is no wrapped key at all....";
  EXPECT_EQ(openResult(), book_protection::OpenResult::OtherDevice);
}

// encryption.xml lists obfuscated fonts too. One whose address holds a '%' of its own, or is long, made the book count
// as a protected one without its key.
TEST_F(ProtectedBookPipelineTest, ABookOpensWhateverItsObfuscatedFontsAreCalled) {
  for (const std::string& font : {std::string("100%.otf"), std::string(600, 'f') + ".otf"}) {
    SCOPED_TRACE(font);
    book_ = (work_ / ("fonts" + std::to_string(font.size()) + ".epub")).string();
    test_zip::writeZip(
        book_,
        {{"mimetype", "application/epub+zip"},
         {"META-INF/container.xml",
          R"(<container xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile )"
          R"(full-path="content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>)"},
         {"META-INF/encryption.xml",
          R"(<encryption xmlns:enc="http://www.w3.org/2001/04/xmlenc#"><enc:EncryptedData><enc:EncryptionMethod )"
          R"(Algorithm="http://www.idpf.org/2008/embedding"/><enc:CipherData><enc:CipherReference URI=")" +
              font + R"("/></enc:CipherData></enc:EncryptedData></encryption>)"},
         {"content.opf",
          R"(<package xmlns="http://www.idpf.org/2007/opf" version="3.0"><metadata )"
          R"(xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>Fonts</dc:title></metadata><manifest>)"
          R"(<item id="one" href="one.xhtml" media-type="application/xhtml+xml"/></manifest><spine>)"
          R"(<itemref idref="one"/></spine></package>)"},
         {"one.xhtml", R"(<html xmlns="http://www.w3.org/1999/xhtml"><body><p>One</p></body></html>)"},
         {font, "obfuscated"}});
    Epub epub(book_, (work_ / "cache").string());
    EXPECT_TRUE(epub.load(true));
    EXPECT_EQ(epub.protectionResult(), book_protection::OpenResult::Plain);
    EXPECT_EQ(epub.getSpineItemsCount(), 1);
  }
}

TEST_F(ProtectedBookPipelineTest, LoanDates) {
  protect(FIXTURE_EPUB, kToday - 3600);
  EXPECT_EQ(openResult(), book_protection::OpenResult::Expired);

  protect(FIXTURE_EPUB, kToday + 3600);
  HalClock::testLoanNow() = 0;  // a clock never set
  EXPECT_EQ(openResult(), book_protection::OpenResult::NeedsTime);

  HalClock::testLoanNow() = kToday;
  Epub epub(book_, (work_ / "cache").string());
  EXPECT_TRUE(epub.load(true));
  EXPECT_EQ(epub.protectionResult(), book_protection::OpenResult::Protected);
}
