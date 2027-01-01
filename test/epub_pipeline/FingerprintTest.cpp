// Fingerprint invalidation:
// the cache key is path-derived, so a book replaced in place must invalidate
// the cache, while an mtime-only touch must not. Observability: a canary file
// planted inside the cache dir survives iff the cache was NOT wiped.
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "Epub.h"
#include "Epub/BookFonts.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

const char* kBookA = CORPUS_DIR "/test_headings.epub";
const char* kBookB = CORPUS_DIR "/test_font_sizes.epub";

struct FingerprintFixture : testing::Test {
  fs::path work;
  fs::path bookPath;
  std::string cacheDir;

  void SetUp() override {
    // Per-test dir: ctest -j runs these cases as parallel processes, so a
    // shared path would make them clobber each other's caches.
    work = hostTempDir() /
           (std::string("epub_fingerprint_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
    bookPath = work / "book.epub";
    cacheDir = (work / "cache").string();
    fs::create_directories(cacheDir);
  }
  void TearDown() override { fs::remove_all(work); }

  // Loads the book at bookPath, returns its parsed title ("" on failure).
  std::string loadTitle() {
    Epub epub(bookPath.string(), cacheDir);
    if (!epub.load(true)) return {};
    return epub.getTitle();
  }

  fs::path epubCacheRoot() {
    // Epub keys its cache dir by path hash; there is exactly one entry under cacheDir.
    for (const auto& e : fs::directory_iterator(cacheDir)) {
      if (e.is_directory()) return e.path();
    }
    return {};
  }

  void plantCanary() { std::ofstream(epubCacheRoot() / "canary") << "x"; }
  bool canaryAlive() { return fs::exists(epubCacheRoot() / "canary"); }
};

TEST_F(FingerprintFixture, ContentSwapAtSamePathRebuildsCache) {
  fs::copy_file(kBookA, bookPath);
  ASSERT_EQ(loadTitle(), "Heading Font Size Test");
  plantCanary();

  fs::remove(bookPath);
  fs::copy_file(kBookB, bookPath);
  // Same path, different bytes: the stale cache must be wiped and rebuilt —
  // the title MUST come from the new book, not the cached old one.
  EXPECT_EQ(loadTitle(), "Inline Font Size Test");
  EXPECT_FALSE(canaryAlive()) << "cache dir was not wiped on content change";
}

// A newer copy of the book at its path, put there by a computer: it opens where the old one was left, with its
// bookmarks. Both went with the cache.
TEST_F(FingerprintFixture, ContentSwapKeepsTheReadingState) {
  fs::copy_file(kBookA, bookPath);
  ASSERT_EQ(loadTitle(), "Heading Font Size Test");
  plantCanary();
  for (const char* name : {"progress.bin", "bookmarks.bin"}) std::ofstream(epubCacheRoot() / name) << "kept " << name;

  fs::remove(bookPath);
  fs::copy_file(kBookB, bookPath);
  EXPECT_EQ(loadTitle(), "Inline Font Size Test");
  EXPECT_FALSE(canaryAlive());
  for (const char* name : {"progress.bin", "bookmarks.bin"}) {
    std::ifstream in(epubCacheRoot() / name);
    EXPECT_EQ(std::string(std::istreambuf_iterator<char>(in), {}), std::string("kept ") + name);
  }
}

TEST_F(FingerprintFixture, MtimeTouchKeepsCache) {
  fs::copy_file(kBookA, bookPath);
  ASSERT_EQ(loadTitle(), "Heading Font Size Test");
  plantCanary();

  fs::last_write_time(bookPath, fs::file_time_type::clock::now());
  EXPECT_EQ(loadTitle(), "Heading Font Size Test");
  EXPECT_TRUE(canaryAlive()) << "mtime-only touch must not invalidate the cache";
}

TEST_F(FingerprintFixture, PreFingerprintCacheIsAdoptedNotWiped) {
  fs::copy_file(kBookA, bookPath);
  ASSERT_EQ(loadTitle(), "Heading Font Size Test");
  // Simulate a cache created by older firmware: no sidecar yet.
  fs::remove(epubCacheRoot() / "fingerprint.bin");
  plantCanary();

  EXPECT_EQ(loadTitle(), "Heading Font Size Test");
  EXPECT_TRUE(canaryAlive()) << "upgrade must adopt existing caches, not mass-invalidate";
  EXPECT_TRUE(fs::exists(epubCacheRoot() / "fingerprint.bin")) << "sidecar not written on adoption";
}

// The reader chooses a book's fonts from what BookFonts found in it (fonts.bin, in the cache) before load(). A book
// replaced under the same name must not be drawn in the old book's fonts: its stale cache goes first, and the new
// book is examined at this open.
TEST_F(FingerprintFixture, AReplacedBookForgetsTheOldBooksFontsBeforeLoad) {
  fs::copy_file(kBookA, bookPath);
  std::string cachePath;
  {
    Epub epub(bookPath.string(), cacheDir);
    ASSERT_TRUE(epub.load(true));
    ASSERT_EQ(BookFonts::State::None, BookFonts::prepare(epub, nullptr));
    cachePath = epub.getCachePath();
  }
  {
    const Epub same(bookPath.string(), cacheDir);
    EXPECT_FALSE(same.clearCacheIfContentChanged());
    EXPECT_EQ(BookFonts::State::None, BookFonts::read(cachePath)) << "the book as it was keeps what was found";
  }

  fs::remove(bookPath);
  fs::copy_file(kBookB, bookPath);
  ASSERT_EQ(BookFonts::State::None, BookFonts::read(cachePath)) << "until then the old book's answer stands";
  const Epub replaced(bookPath.string(), cacheDir);
  EXPECT_TRUE(replaced.clearCacheIfContentChanged());
  EXPECT_EQ(BookFonts::State::Pending, BookFonts::read(cachePath)) << "the old book's fonts.bin is gone";
  EXPECT_TRUE(replaced.needsFirstOpenIndexing());
}

TEST_F(FingerprintFixture, NeedsFirstOpenIndexingReportsContentSwap) {
  fs::copy_file(kBookA, bookPath);
  ASSERT_EQ(loadTitle(), "Heading Font Size Test");
  {
    Epub epub(bookPath.string(), cacheDir);
    EXPECT_FALSE(epub.needsFirstOpenIndexing());
  }
  fs::remove(bookPath);
  fs::copy_file(kBookB, bookPath);
  {
    Epub epub(bookPath.string(), cacheDir);
    EXPECT_TRUE(epub.needsFirstOpenIndexing()) << "caller must get its progress popup before the rebuild";
  }
}

// fingerprint.bin as written: "XFP2", the fingerprint (8), the file size (4), the central directory's offset (4) and
// size (4), the entry count (2), the modify stamp (4), the flags (1).
constexpr size_t kRecordBytes = 4 + 27;

std::string readBytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void writeBytes(const fs::path& path, const std::string& bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << bytes;
}

// A warm open takes the fingerprint recorded with the archive's EOCD facts instead of walking the whole central
// directory to compute it again.
TEST_F(FingerprintFixture, AWarmOpenTakesTheRecordedFingerprintWithoutAWalk) {
  fs::copy_file(kBookA, bookPath);
  ASSERT_EQ(loadTitle(), "Heading Font Size Test");
  ASSERT_EQ(readBytes(epubCacheRoot() / "fingerprint.bin").substr(0, 4), "XFP2");
  plantCanary();
  zipScanStats() = {};
  {
    Epub epub(bookPath.string(), cacheDir);
    EXPECT_FALSE(epub.clearCacheIfContentChanged());
    EXPECT_FALSE(epub.needsFirstOpenIndexing());
    ASSERT_TRUE(epub.load(true));
    EXPECT_EQ(epub.getTitle(), "Heading Font Size Test");
  }
  EXPECT_EQ(zipScanStats().walks, 0u);
  EXPECT_TRUE(canaryAlive());
}

// A record from before the EOCD facts ("XFP1", the fingerprint alone) is walked once, as every open was before, and
// takes the facts, so the next open does without the walk.
TEST_F(FingerprintFixture, AFingerprintRecordedAloneTakesTheArchiveFactsAtTheNextOpen) {
  fs::copy_file(kBookA, bookPath);
  ASSERT_EQ(loadTitle(), "Heading Font Size Test");
  const fs::path record = epubCacheRoot() / "fingerprint.bin";
  const std::string written = readBytes(record);
  ASSERT_EQ(written.size(), kRecordBytes);
  writeBytes(record, "XFP1" + written.substr(4, 8));
  plantCanary();

  zipScanStats() = {};
  EXPECT_EQ(loadTitle(), "Heading Font Size Test");
  EXPECT_GE(zipScanStats().walks, 1u) << "no facts to compare: walked";
  EXPECT_TRUE(canaryAlive()) << "the same content keeps its cache";
  EXPECT_EQ(readBytes(record), written) << "the record takes the facts";

  zipScanStats() = {};
  EXPECT_EQ(loadTitle(), "Heading Font Size Test");
  EXPECT_EQ(zipScanStats().walks, 0u);
}

// One fact that differs sends the open to the walk. The content, the same, keeps its cache, and the record its facts.
TEST_F(FingerprintFixture, ARecordWhoseArchiveFactsDifferIsWalked) {
  fs::copy_file(kBookA, bookPath);
  ASSERT_EQ(loadTitle(), "Heading Font Size Test");
  const fs::path record = epubCacheRoot() / "fingerprint.bin";
  const std::string written = readBytes(record);
  ASSERT_EQ(written.size(), kRecordBytes);
  for (const size_t field : {4 + 8, 4 + 12, 4 + 16, 4 + 20, 4 + 22}) {
    std::string changed = written;
    changed[field] = static_cast<char>(changed[field] ^ 0x01);
    writeBytes(record, changed);
    plantCanary();
    zipScanStats() = {};
    EXPECT_EQ(loadTitle(), "Heading Font Size Test");
    EXPECT_GE(zipScanStats().walks, 1u) << "field at " << field;
    EXPECT_TRUE(canaryAlive()) << "field at " << field;
    EXPECT_EQ(readBytes(record), written) << "field at " << field;
  }
}

// An edit that leaves every size where it was (a one-word fix whose chapter deflates to the same length) matches all
// four EOCD facts. Copying the book over from a computer changes its stamp, which sends the open to the walk, and the
// walk sees the new content. Here the edit is the mimetype entry's CRC in the central directory: the walk hashes it,
// and nothing reads that entry, so the book still opens.
TEST_F(FingerprintFixture, AnEditThatKeepsEverySizeIsCaughtByTheStamp) {
  fs::copy_file(kBookA, bookPath);
  ASSERT_EQ(loadTitle(), "Heading Font Size Test");
  plantCanary();
  const auto before = fs::last_write_time(bookPath);

  std::string bytes = readBytes(bookPath);
  const size_t eocd = bytes.size() - 22;
  ASSERT_EQ(bytes.substr(eocd, 4), std::string("PK\x05\x06", 4)) << "no archive comment";
  uint32_t centralDir = 0;
  std::memcpy(&centralDir, bytes.data() + eocd + 16, 4);
  ASSERT_EQ(bytes.substr(centralDir + 46, 8), "mimetype");
  bytes[centralDir + 16] = static_cast<char>(bytes[centralDir + 16] ^ 0x01);
  writeBytes(bookPath, bytes);
  fs::last_write_time(bookPath, before + std::chrono::hours(1));

  EXPECT_EQ(loadTitle(), "Heading Font Size Test");
  EXPECT_FALSE(canaryAlive()) << "the edited book kept the cache built from the one before";
}

TEST_F(FingerprintFixture, LoadForMetadataInvalidatesStaleCacheAfterContentSwap) {
  fs::copy_file(kBookA, bookPath);
  ASSERT_EQ(loadTitle(), "Heading Font Size Test");
  plantCanary();

  fs::remove(bookPath);
  fs::copy_file(kBookB, bookPath);

  Epub epub(bookPath.string(), cacheDir);
  ASSERT_TRUE(epub.loadForMetadata());
  EXPECT_FALSE(canaryAlive()) << "loadForMetadata must clear stale cache after external overwrite";
  EXPECT_NE(epub.getTitle(), "Heading Font Size Test");
}

}  // namespace
