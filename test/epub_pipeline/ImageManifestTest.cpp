// Image dimensions behind a large JPEG metadata block (witchhunt-reader #249).
//
// The image manifest probes the first 4 KB of an entry. A Photoshop-style export carries
// EXIF + IPTC + XMP + ICC in front of the frame header — ~29 KB in the reporter's book — so
// the probe never reaches SOF. Finding it then means a streaming walk of the DEFLATED entry
// through an inflate ring sized to the entry (up to 32 KB), which is exactly the block the
// C3 cannot promise mid-parse: the reporter's image sits on page 54 of a 58-page chapter,
// where the heap is at its most fragmented. When that ring failed, the image was cached as
// alt text for good, indistinguishable from a corrupt file.
//
// What has to hold:
//   1. A JPEG whose SOF lies beyond the probe window is DEFERRED — it is neither resolved nor
//      written off as unreadable.
//   2. A deferred image can be resolved later (resolvePending), once, and persists like any
//      other entry, so the walk is paid once per image per book.
//   3. Mid-parse, the walk runs only when contiguous heap actually covers its ring; a refusal
//      is latched as provisional (the build can be discarded and redone), never cached.
//   4. Resolving the pending images at build end makes the next build of the same section
//      clean — the mechanism the reader uses to show the image after one rebuild.
#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "BuildArena.h"
#include "Epub.h"
#include "Epub/EpubImageManifest.h"
#include "Epub/HashUtils.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/converters/ImageToFramebufferDecoder.h"
#include "Epub/parsers/ChapterHtmlSlimParser.h"
#include "GfxRenderer.h"
#include "StoredZipWriter.h"
#include "esp_heap_caps.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

const char* kBook = CORPUS_DIR "/test_jpeg_metadata_heavy.epub";
const char* kEntry = "OEBPS/images/photo.jpg";
constexpr int16_t kPhotoWidth = 64;
constexpr int16_t kPhotoHeight = 48;
// SOF 12 KB into a 53 KB entry: inside the walk's first 16 KB stage, in an entry whose full-size
// ring would be 32 KB.
const char* kBigEntry = "OEBPS/images/photo_big.jpg";
constexpr int16_t kBigWidth = 96;
constexpr int16_t kBigHeight = 64;

// A header that IS within the probe window, for the inline control case.
const char* kPngBook = CORPUS_DIR "/test_png_images.epub";
const char* kPngEntry = "OEBPS/images/scaling_test.png";

struct ImageManifestFixture : testing::Test {
  fs::path work;
  std::string cacheDir;
  uint32_t savedFree = 0;
  uint32_t savedContig = 0;

  void SetUp() override {
    work = hostTempDir() /
           (std::string("epub_imgmanifest_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
    cacheDir = (work / "cache").string();
    fs::create_directories(cacheDir);
    savedFree = ESP.getFreeHeap();
    savedContig = ESP.getMaxAllocHeap();
  }
  void TearDown() override {
    HalFile::failWritesFrom = -1;
    HalFile::failReadIn = -1;
    HalFile::failReadInTimes = 1;
    HalFile::failReadsOf.clear();
    HalFile::failReadsOfFrom = 0;
    ESP.setFreeHeap(savedFree);
    ESP.setMaxAllocHeap(savedContig);
    fs::remove_all(work);
  }
};

// --- 1 + 2: the manifest's own contract --------------------------------------------------

TEST_F(ImageManifestFixture, SofBeyondTheProbeWindowIsDeferredNotUnreadable) {
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));

  ImageDimensions entry = {0, 0};
  EXPECT_EQ(manifest.resolve(kBook, kEntry, entry), EpubImageManifest::Resolve::Deferred)
      << "a valid JPEG whose SOF sits past the probe window is not unreadable; it needs the streaming walk";
  EXPECT_EQ(entry.width, 0);
  EXPECT_TRUE(manifest.hasPending());
  ImageDimensions none = {0, 0};
  EXPECT_FALSE(manifest.find(kEntry, none)) << "nothing may be recorded until the dimensions are known";
}

TEST_F(ImageManifestFixture, ResolvePendingWalksTheEntryOnceAndPersists) {
  {
    EpubImageManifest manifest;
    ASSERT_TRUE(manifest.load(cacheDir));
    ImageDimensions entry = {0, 0};
    ASSERT_EQ(manifest.resolve(kBook, kEntry, entry), EpubImageManifest::Resolve::Deferred);

    EXPECT_EQ(manifest.resolvePending(), 1u);
    EXPECT_FALSE(manifest.hasPending());
    ImageDimensions found = {0, 0};
    ASSERT_TRUE(manifest.find(kEntry, found));
    EXPECT_EQ(found.width, kPhotoWidth);
    EXPECT_EQ(found.height, kPhotoHeight);
    manifest.persistIfDirty();
  }
  // A fresh load sees the persisted entry: the walk is paid once per image per book.
  EpubImageManifest reloaded;
  ASSERT_TRUE(reloaded.load(cacheDir));
  ImageDimensions entry = {0, 0};
  EXPECT_EQ(reloaded.resolve(kBook, kEntry, entry), EpubImageManifest::Resolve::Resolved);
  EXPECT_EQ(entry.width, kPhotoWidth);
  EXPECT_EQ(entry.height, kPhotoHeight);
  EXPECT_FALSE(reloaded.hasPending());
}

TEST_F(ImageManifestFixture, ResolvePendingWalksFromAnArenaWhenTheHeapCannot) {
  // Device-measured (X3, #249): reader-time contig tops out at ~31.7 KB, so a heap ring of
  // 512 + 32 KB never fits at any moment of a session. The one region that size which IS idle
  // at a build's end is the borrowed secondary framebuffer, so the walk must be able to carve
  // its ring from there and leave the arena exactly as it found it.
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions entry = {0, 0};
  ASSERT_EQ(manifest.resolve(kBook, kEntry, entry), EpubImageManifest::Resolve::Deferred);

  ESP.setMaxAllocHeap(16 * 1024);  // the heap path would refuse
  BuildArena arena(40 * 1024);
  ASSERT_TRUE(arena.valid());
  EXPECT_EQ(manifest.resolvePending(&arena), 1u);
  EXPECT_EQ(arena.used(), 0u) << "the walk's ring is a scoped block; nothing may linger in the arena";
  ImageDimensions found = {0, 0};
  ASSERT_TRUE(manifest.find(kEntry, found));
  EXPECT_EQ(found.width, kPhotoWidth);
}

// --- the staged walk ---------------------------------------------------------------------------
//
// Every image in "Strange Pictures" (78 JPEGs, SOF 9.7-18.4 KB in) was unresolvable on the X3
// because the walk sized its ring to the ENTRY -- 32 KB, which that heap never holds mid-parse
// and, after a fragmented build, not even at the build's end (28660 contig vs 33280 needed).
// The header sits in the first 16 KB of output, and a 16 KB ring reads those bytes exactly.

TEST_F(ImageManifestFixture, AHeaderInsideTheFirstStageResolvesWithAStageSizedRing) {
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions entry = {0, 0};
  ASSERT_EQ(manifest.resolve(kBook, kBigEntry, entry), EpubImageManifest::Resolve::Deferred);

  // 20 KB: hosts a 16 KB stage ring plus its chunk, never a 32 KB one. The heap is closed off,
  // so the only way to the dimensions is the first stage from this arena.
  ESP.setMaxAllocHeap(4 * 1024);
  BuildArena arena(20 * 1024);
  ASSERT_TRUE(arena.valid());
  EXPECT_EQ(manifest.resolvePending(&arena), 1u);
  EXPECT_EQ(arena.used(), 0u);
  EXPECT_LE(arena.highWater(), 17u * 1024u) << "the first stage must not take an entry-sized ring";
  ImageDimensions found = {0, 0};
  ASSERT_TRUE(manifest.find(kBigEntry, found));
  EXPECT_EQ(found.width, kBigWidth);
  EXPECT_EQ(found.height, kBigHeight);
}

TEST_F(ImageManifestFixture, TheHeapBudgetAdmitsExactlyTheStagesThatFit) {
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions entry = {0, 0};
  ASSERT_EQ(manifest.resolve(kBook, kBigEntry, entry), EpubImageManifest::Resolve::Deferred);
  ASSERT_EQ(manifest.resolve(kBook, kEntry, entry), EpubImageManifest::Resolve::Deferred);

  // 18 KB of contiguous heap: the 16 KB first stage fits, so photo_big (SOF at 12 KB) resolves.
  // photo.jpg's SOF sits at 20.5 KB: its first stage ends short with the header still running,
  // and the second stage -- the whole 20.9 KB entry -- does not fit. It must stay queued, not be
  // written off: the reader retries the queue from the borrowed framebuffer before its next
  // build, and a walk dropped here would be a chapter cached without that image.
  ESP.setMaxAllocHeap(18 * 1024);
  EXPECT_EQ(manifest.resolvePending(), 1u);
  {
    ImageDimensions d = {0, 0};
    EXPECT_TRUE(manifest.find(kBigEntry, d));
  }
  {
    ImageDimensions d = {0, 0};
    EXPECT_FALSE(manifest.find(kEntry, d));
  }
  EXPECT_TRUE(manifest.hasPending()) << "a walk short of memory must stay queued";

  // Resolved once a caller can host its second stage.
  ESP.setMaxAllocHeap(100 * 1024);
  EXPECT_EQ(manifest.resolvePending(), 1u);
  EXPECT_FALSE(manifest.hasPending());
  ImageDimensions found = {0, 0};
  ASSERT_TRUE(manifest.find(kEntry, found));
  EXPECT_EQ(found.width, kPhotoWidth);
}

TEST_F(ImageManifestFixture, ResolveDeferredNowReportsWhichStageItLacked) {
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions entry = {0, 0};
  ASSERT_EQ(manifest.resolve(kBook, kEntry, entry), EpubImageManifest::Resolve::Deferred);

  // The parser's mid-parse path, with what the heap can spare passed in explicitly.
  EXPECT_EQ(manifest.resolveDeferredNow(kBook, kEntry, entry, 8 * 1024), EpubImageManifest::Walk::NeedsHeap)
      << "not even the first stage fits";
  EXPECT_EQ(manifest.resolveDeferredNow(kBook, kEntry, entry, 18 * 1024), EpubImageManifest::Walk::NeedsHeap)
      << "the first stage ran and ended with the header still open; the second does not fit";
  EXPECT_TRUE(manifest.hasPending()) << "a walk short of heap leaves the image queued";
  EXPECT_EQ(manifest.resolveDeferredNow(kBook, kEntry, entry, 24 * 1024), EpubImageManifest::Walk::Resolved);
  EXPECT_EQ(entry.width, kPhotoWidth);
  EXPECT_FALSE(manifest.hasPending());
}

TEST_F(ImageManifestFixture, ResolvePendingFallsBackToTheHeapWhenTheArenaIsTooSmall) {
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions entry = {0, 0};
  ASSERT_EQ(manifest.resolve(kBook, kEntry, entry), EpubImageManifest::Resolve::Deferred);

  ESP.setMaxAllocHeap(100 * 1024);
  BuildArena arena(8 * 1024);  // cannot host the ~21 KB ring
  ASSERT_TRUE(arena.valid());
  EXPECT_EQ(manifest.resolvePending(&arena), 1u);
  EXPECT_EQ(arena.used(), 0u);
  {
    ImageDimensions d = {0, 0};
    EXPECT_TRUE(manifest.find(kEntry, d));
  }
}

TEST_F(ImageManifestFixture, AMissingEntryIsUnreadableNotDeferred) {
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions entry = {0, 0};
  EXPECT_EQ(manifest.resolve(kBook, "OEBPS/images/absent.jpg", entry), EpubImageManifest::Resolve::Unreadable)
      << "an image that cannot exist must not be queued for a walk that can never succeed";
  EXPECT_EQ(entry.width, 0);
  EXPECT_FALSE(manifest.hasPending());
}

TEST_F(ImageManifestFixture, AJpegShorterThanTheWindowWithNoSofIsUnreadable) {
  // SOI, a complete APP0, then an APP1 whose declared length runs past the end of the file: the
  // marker walk runs out of bytes, but the whole entry was in the window, so no walk can ever
  // find a SOF. Deferring it would queue a walk that fails at every build's end.
  std::string jpeg = "\xFF\xD8\xFF\xE0\x00\x10JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00";
  jpeg += "\xFF\xE1\x40\x00Exif\x00\x00";
  jpeg += std::string(200, '\x5A');
  test_zip::StoredZipWriter zip;
  zip.add("mimetype", "application/epub+zip");
  zip.add("OEBPS/images/cut.jpg", jpeg);
  const std::string book = (work / "cut.epub").string();
  zip.write(book);

  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions entry = {0, 0};
  EXPECT_EQ(manifest.resolve(book, "OEBPS/images/cut.jpg", entry), EpubImageManifest::Resolve::Unreadable);
  EXPECT_EQ(entry.width, 0);
  EXPECT_FALSE(manifest.hasPending());
}

TEST_F(ImageManifestFixture, AHeaderWithinTheWindowResolvesInline) {
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions entry = {0, 0};
  EXPECT_EQ(manifest.resolve(kPngBook, kPngEntry, entry), EpubImageManifest::Resolve::Resolved);
  EXPECT_GT(entry.width, 0);
  EXPECT_FALSE(manifest.hasPending());
}

// --- a large number of images ----------------------------------------------------------------
//
// Nothing in memory grows with them: the queue of deferred images is a file on the
// card (it used to be 16 in memory, past which images were laid out as alt text with no retry),
// and a resolved image is a 12-byte record in another, of which only the last few are in memory.

// A minimal JPEG whose SOF sits behind `metadataBytes` of APP1: past the 4 KB probe window, so
// the manifest must defer it. Stored (not deflated) in the archive, so its walk needs no ring
// and the tests below are about the queue, not the heap.
std::string jpegWithLateSof(const size_t metadataBytes, const uint16_t width, const uint16_t height) {
  // Built byte by byte: a string literal with an embedded NUL would stop at the NUL under +=.
  std::string j;
  auto put = [&](const std::initializer_list<int> bytes) {
    for (const int b : bytes) j.push_back(static_cast<char>(b));
  };
  put({0xFF, 0xD8});
  const size_t payload = metadataBytes - 4;
  put({0xFF, 0xE1, static_cast<int>(((payload + 2) >> 8) & 0xFF), static_cast<int>((payload + 2) & 0xFF)});
  j += std::string(payload, '\x5A');
  put({0xFF, 0xC0, 0x00, 0x0B, 0x08, height >> 8, height & 0xFF, width >> 8, width & 0xFF, 0x01, 0x01, 0x11, 0x00});
  put({0xFF, 0xD9});
  return j;
}

struct ManyImagesFixture : ImageManifestFixture {
  static constexpr int kImages = 270;  // more than the added records that wait in memory at once, twice over
  std::string book;

  void SetUp() override {
    ImageManifestFixture::SetUp();
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    for (int i = 0; i < kImages; ++i) {
      zip.add(entry(i), jpegWithLateSof(6000, static_cast<uint16_t>(100 + i), static_cast<uint16_t>(50 + i)));
    }
    book = (work / "many.epub").string();
    zip.write(book);
  }
  static std::string entry(const int i) { return "OEBPS/images/p" + std::to_string(i) + ".jpg"; }
};

TEST_F(ManyImagesFixture, TheQueueHasNoCapAndSurvivesAReload) {
  {
    EpubImageManifest manifest;
    ASSERT_TRUE(manifest.load(cacheDir));
    for (int i = 0; i < kImages; ++i) {
      ImageDimensions d = {0, 0};
      ASSERT_EQ(manifest.resolve(book, entry(i), d), EpubImageManifest::Resolve::Deferred) << entry(i);
    }
    EXPECT_TRUE(manifest.hasPending());
    manifest.releaseMemory();  // what the reader does to unpin the heap: the queue must not be in it
  }
  EpubImageManifest reloaded;
  ASSERT_TRUE(reloaded.load(cacheDir));
  EXPECT_TRUE(reloaded.hasPending()) << "the queue is on the card, not in the object that was dropped";
  ImageDimensions before = {0, 0};
  EXPECT_FALSE(reloaded.find(entry(kImages - 1), before));

  // Every one of them resolves, including those past the old cap, and the records outlive both
  // a persist and a reload.
  EXPECT_EQ(reloaded.resolvePending(nullptr, book), static_cast<size_t>(kImages));
  EXPECT_FALSE(reloaded.hasPending());
  EXPECT_EQ(reloaded.entryCount(), static_cast<size_t>(kImages));
  reloaded.persistIfDirty();

  EpubImageManifest again;
  ASSERT_TRUE(again.load(cacheDir));
  EXPECT_EQ(again.entryCount(), static_cast<size_t>(kImages));
  EXPECT_FALSE(again.hasPending());
  for (int i = 0; i < kImages; ++i) {
    ImageDimensions d = {0, 0};
    ASSERT_TRUE(again.find(entry(i), d)) << entry(i);
    EXPECT_EQ(d.width, 100 + i);
    EXPECT_EQ(d.height, 50 + i);
  }
}

// An images.bin of a book of `names`, as the manifest writes it.
void writeSizes(const std::string& path, const std::vector<std::string>& names, const int cutBytes = 0) {
  std::map<uint64_t, int> byKey;
  for (size_t i = 0; i < names.size(); ++i) byKey[HashUtils::fnvHash64(names[i])] = static_cast<int>(i);
  std::string bytes(1, static_cast<char>(EpubImageManifest::VERSION));
  const auto put = [&bytes](const auto value) { bytes.append(reinterpret_cast<const char*>(&value), sizeof(value)); };
  put(static_cast<uint16_t>(byKey.size()));
  for (const auto& [key, i] : byKey) {
    put(key);
    put(static_cast<int16_t>(i + 1));
    put(static_cast<int16_t>(2 * i + 1));
  }
  bytes.resize(bytes.size() - cutBytes);
  std::ofstream(path, std::ios::binary) << bytes;
}

TEST_F(ImageManifestFixture, ALongListIsLookedUpOnTheCard) {
  for (const size_t count : {1u, 2u, 3u, 5000u}) {
    SCOPED_TRACE(count);
    std::vector<std::string> names;
    for (size_t i = 0; i < count; ++i) names.push_back("OEBPS/images/p" + std::to_string(i) + ".jpg");
    writeSizes(cacheDir + "/images.bin", names);
    EpubImageManifest manifest;
    ASSERT_TRUE(manifest.load(cacheDir));
    ASSERT_EQ(manifest.entryCount(), count);
    ImageDimensions d = {0, 0};
    for (size_t i = 0; i < count; ++i) {
      ASSERT_TRUE(manifest.find(names[i], d)) << names[i];
      ASSERT_EQ(d.width, static_cast<int16_t>(i + 1)) << names[i];
      ASSERT_EQ(d.height, static_cast<int16_t>(2 * i + 1)) << names[i];
      ASSERT_FALSE(manifest.find(names[i] + "x", d)) << names[i];
    }
    manifest.persistIfDirty();
  }
}

// One failed read does not lose a size that is known, and a card that goes on failing does not make it one that is not.
TEST_F(ImageManifestFixture, AFailedReadOfTheListIsTriedAgain) {
  const std::string name = "OEBPS/images/p.jpg";
  writeSizes(cacheDir + "/images.bin", {name});
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  constexpr long kFirstRecord = 3;  // after the version and the count
  ImageDimensions d = {0, 0};

  HalFile::failReadAt = kFirstRecord;
  HalFile::failReadAtTimes = 1;
  EXPECT_TRUE(manifest.find(name, d));
  EXPECT_EQ(d.width, 1);
  manifest.persistIfDirty();  // the next build: what this one found is no longer in memory

  HalFile::failReadAt = kFirstRecord;
  HalFile::failReadAtTimes = -1;
  EXPECT_FALSE(manifest.find(name, d));
  HalFile::failReadAt = -1;
  EXPECT_TRUE(manifest.find(name, d));
  EXPECT_EQ(manifest.entryCount(), 1u);
  manifest.persistIfDirty();
}

TEST_F(ImageManifestFixture, AListWhoseHeadIsNotReadAtOnceIsKept) {
  writeSizes(cacheDir + "/images.bin", {"OEBPS/images/a.jpg", "OEBPS/images/b.jpg"});
  HalFile::failReadAt = 0;
  HalFile::failReadAtTimes = 1;
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  HalFile::failReadAt = -1;
  EXPECT_EQ(manifest.entryCount(), 2u);
}

// A sign set as a picture, a letter or a bullet, comes hundreds of times in a chapter.
TEST_F(ImageManifestFixture, APictureUsedOverAndOverIsReadFromTheCardOnce) {
  std::vector<std::string> names;
  for (int i = 0; i < 1000; ++i) names.push_back("OEBPS/images/p" + std::to_string(i) + ".jpg");
  writeSizes(cacheDir + "/images.bin", names);
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions d = {0, 0};
  const auto findAll = [&](const int signs) {
    for (int i = 0; i < signs; ++i) {
      EXPECT_TRUE(manifest.find(names[i], d));
      EXPECT_EQ(d.width, i + 1);
    }
  };
  findAll(32);
  const size_t before = HalFile::bytesRead;
  for (int round = 0; round < 10; ++round) findAll(32);
  EXPECT_EQ(HalFile::bytesRead, before);
  findAll(40);  // more than are kept: from the card again, and right
  EXPECT_GT(HalFile::bytesRead, before);
  manifest.persistIfDirty();
}

// Alt text for good is only for a picture that was looked at. An EPUB that cannot be opened says nothing about it.
TEST_F(ImageManifestFixture, AnEpubThatCannotBeOpenedLeavesItsPicturesForLater) {
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions d = {0, 0};
  EXPECT_EQ(manifest.resolve(cacheDir + "/gone.epub", "OEBPS/images/p.jpg", d), EpubImageManifest::Resolve::Deferred);
  EXPECT_FALSE(manifest.hasPending());
  manifest.persistIfDirty();
}

// The sizes found since come into it, wherever they stand among the others.
TEST_F(ManyImagesFixture, NewImagesComeIntoALongList) {
  std::vector<std::string> names;
  for (int i = 0; i < 1000; ++i) names.push_back("OEBPS/images/other" + std::to_string(i) + ".jpg");
  writeSizes(cacheDir + "/images.bin", names);
  {
    EpubImageManifest manifest;
    ASSERT_TRUE(manifest.load(cacheDir));
    ImageDimensions d = {0, 0};
    for (int i = 0; i < kImages; ++i) {
      ASSERT_EQ(manifest.resolve(book, entry(i), d), EpubImageManifest::Resolve::Deferred);
      ASSERT_EQ(manifest.resolveDeferredNow(book, entry(i), d, 64 * 1024), EpubImageManifest::Walk::Resolved);
      ASSERT_EQ(manifest.resolve(book, entry(i / 2), d), EpubImageManifest::Resolve::Resolved);
      ASSERT_EQ(d.width, 100 + i / 2);
    }
    EXPECT_EQ(manifest.entryCount(), names.size() + kImages);
    manifest.persistIfDirty();
  }
  EpubImageManifest reloaded;
  ASSERT_TRUE(reloaded.load(cacheDir));
  EXPECT_EQ(reloaded.entryCount(), names.size() + kImages);
  ImageDimensions d = {0, 0};
  for (int i = 0; i < kImages; ++i) {
    ASSERT_TRUE(reloaded.find(entry(i), d)) << entry(i);
    EXPECT_EQ(d.width, 100 + i);
  }
  for (int i = 0; i < 1000; ++i) {
    ASSERT_TRUE(reloaded.find(names[i], d)) << names[i];
    EXPECT_EQ(d.width, i + 1);
  }
  EXPECT_FALSE(fs::exists(cacheDir + "/images.bin.tmp"));
  EXPECT_FALSE(fs::exists(cacheDir + "/images.bin.old"));
}

// Every merge writes the whole list, so what a new image costs grows with it: few merges, in large pieces.
TEST_F(ImageManifestFixture, NewImagesCostLittleMoreInALongList) {
  constexpr int kNew = 256;
  test_zip::StoredZipWriter zip;
  zip.add("mimetype", "application/epub+zip");
  const auto entry = [](const int i) { return "OEBPS/images/p" + std::to_string(i) + ".jpg"; };
  for (int i = 0; i < kNew; ++i) zip.add(entry(i), jpegWithLateSof(100, static_cast<uint16_t>(100 + i), 50));
  const std::string book = (work / "new.epub").string();
  zip.write(book);

  size_t bytesWithNone = 0;
  size_t callsWithNone = 0;
  for (const int known : {0, 1000, 3000}) {
    SCOPED_TRACE(known);
    std::vector<std::string> names;
    for (int i = 0; i < known; ++i) names.push_back("OEBPS/images/other" + std::to_string(i) + ".jpg");
    writeSizes(cacheDir + "/images.bin", names);
    EpubImageManifest manifest;
    ASSERT_TRUE(manifest.load(cacheDir));
    ImageDimensions d = {0, 0};
    const size_t bytesBefore = HalFile::bytesRead;
    const size_t callsBefore = HalFile::calls;
    for (int i = 0; i < kNew; ++i) {
      ASSERT_EQ(manifest.resolve(book, entry(i), d), EpubImageManifest::Resolve::Resolved) << entry(i);
    }
    const size_t callsBeforeMerge = HalFile::calls;
    manifest.persistIfDirty();
    const size_t mergeCalls = HalFile::calls - callsBeforeMerge;
    const size_t bytes = HalFile::bytesRead - bytesBefore;
    const size_t calls = HalFile::calls - callsBefore;
    if (known == 0) {
      bytesWithNone = bytes;
      callsWithNone = calls;
    }
    printf("%d known, %d new: %u calls and %u bytes read more than with none, %u calls for the last merge\n", known,
           kNew, static_cast<unsigned>(calls - callsWithNone), static_cast<unsigned>(bytes - bytesWithNone),
           static_cast<unsigned>(mergeCalls));
    EXPECT_EQ(manifest.entryCount(), static_cast<size_t>(known + kNew));
    EXPECT_LE(bytes - bytesWithNone, 3u * known * 12 + kNew * 120u) << "two merges, and a dozen records for each image";
    EXPECT_LE(mergeCalls, 40u) << "36 KB in pieces of 4";
  }
}

// Without room for that, in memory and for the files: slower, and the list is the same.
TEST_F(ImageManifestFixture, AShortHeapWritesTheListInSmallPieces) {
  std::vector<std::string> names;
  for (int i = 0; i < 1000; ++i) names.push_back("OEBPS/images/other" + std::to_string(i) + ".jpg");
  writeSizes(cacheDir + "/images.bin", names);
  const HostLargestFreeBlock block(8 * 1024);
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions d = {0, 0};
  ASSERT_EQ(manifest.resolve(kPngBook, kPngEntry, d), EpubImageManifest::Resolve::Resolved);
  manifest.persistIfDirty();
  EpubImageManifest reloaded;
  ASSERT_TRUE(reloaded.load(cacheDir));
  EXPECT_EQ(reloaded.entryCount(), names.size() + 1);
  EXPECT_TRUE(reloaded.find(kPngEntry, d));
  for (int i = 0; i < 1000; ++i) {
    ASSERT_TRUE(reloaded.find(names[i], d)) << names[i];
    EXPECT_EQ(d.width, i + 1);
  }
}

// A list cut short is not used, and the next save puts a whole one in its place.
std::string bytesOf(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A card without room for the list written anew: the old one stands, and the new sizes wait for the next build's end.
TEST_F(ManyImagesFixture, ARefusedMergeLosesNeitherTheListNorTheNewSizes) {
  std::vector<std::string> names;
  for (int i = 0; i < 1000; ++i) names.push_back("OEBPS/images/other" + std::to_string(i) + ".jpg");
  const std::string list = cacheDir + "/images.bin";
  writeSizes(list, names);
  const std::string before = bytesOf(list);
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions d = {0, 0};
  const auto resolveFrom = [&](const int first, const int end) {
    for (int i = first; i < end; ++i) {
      ASSERT_EQ(manifest.resolve(book, entry(i), d), EpubImageManifest::Resolve::Deferred) << entry(i);
      ASSERT_EQ(manifest.resolveDeferredNow(book, entry(i), d, 64 * 1024), EpubImageManifest::Walk::Resolved);
      ASSERT_EQ(d.width, 100 + i);
    }
  };

  HalFile::failWritesFrom = 8000;  // the list has 12 KB, the queue less than 6
  resolveFrom(0, 10);
  manifest.persistIfDirty();
  EXPECT_EQ(bytesOf(list), before);
  EXPECT_FALSE(fs::exists(list + ".tmp"));
  EXPECT_EQ(manifest.entryCount(), 1010u);
  ASSERT_TRUE(manifest.find(entry(3), d));
  EXPECT_EQ(d.width, 103);

  // With the added records full, one merge a build is tried: the list is not read again for each further image.
  manifest.persistIfDirty();
  resolveFrom(10, 128);
  EXPECT_EQ(manifest.entryCount(), 1128u);
  const auto readFor = [&](const int i) {
    const size_t already = HalFile::bytesRead;
    resolveFrom(i, i + 1);
    return HalFile::bytesRead - already;
  };
  const size_t withMerge = readFor(128);
  EXPECT_LT(readFor(129) + 6000, withMerge);
  EXPECT_EQ(bytesOf(list), before);

  HalFile::failWritesFrom = -1;
  manifest.persistIfDirty();
  EpubImageManifest reloaded;
  ASSERT_TRUE(reloaded.load(cacheDir));
  EXPECT_EQ(reloaded.entryCount(), 1128u);
  for (int i = 0; i < 128; ++i) {
    ASSERT_TRUE(reloaded.find(entry(i), d)) << entry(i);
    EXPECT_EQ(d.width, 100 + i);
  }
  ASSERT_TRUE(reloaded.find(names[999], d));
  EXPECT_EQ(d.width, 1000);
}

// Resolved is one the next build finds: its chapter is laid out again for it.
TEST_F(ManyImagesFixture, AnImageThatCouldNotBeKeptStaysInTheQueue) {
  std::vector<std::string> names;
  for (int i = 0; i < 1000; ++i) names.push_back("OEBPS/images/other" + std::to_string(i) + ".jpg");
  writeSizes(cacheDir + "/images.bin", names);
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions d = {0, 0};
  for (int i = 0; i < kImages; ++i) {
    ASSERT_EQ(manifest.resolve(book, entry(i), d), EpubImageManifest::Resolve::Deferred) << entry(i);
  }
  HalFile::failWritesFrom = 8000;
  EXPECT_EQ(manifest.resolvePending(nullptr, book), 128u) << "as many as wait in memory";
  EXPECT_TRUE(manifest.hasPending());
  manifest.persistIfDirty();
  const size_t already = HalFile::bytesRead;
  EXPECT_EQ(manifest.resolvePending(nullptr, book), 0u);
  EXPECT_LT(HalFile::bytesRead - already, 200000u) << "none is read that could not be kept: 142 of 6 KB each";
  EXPECT_TRUE(manifest.hasPending());

  // Nor does one leave the queue that is resolved while its chapter is laid out.
  ASSERT_EQ(manifest.resolveDeferredNow(book, entry(kImages - 1), d, 64 * 1024), EpubImageManifest::Walk::Resolved);
  EXPECT_FALSE(manifest.find(entry(kImages - 1), d));

  HalFile::failWritesFrom = -1;
  manifest.persistIfDirty();
  EXPECT_EQ(manifest.resolvePending(nullptr, book), static_cast<size_t>(kImages) - 128u);
  EXPECT_FALSE(manifest.hasPending());
  manifest.persistIfDirty();
  EpubImageManifest reloaded;
  ASSERT_TRUE(reloaded.load(cacheDir));
  EXPECT_EQ(reloaded.entryCount(), names.size() + kImages);
  for (int i = 0; i < kImages; ++i) ASSERT_TRUE(reloaded.find(entry(i), d)) << entry(i);
}

TEST_F(ManyImagesFixture, AQueueThatCannotBeWrittenAnewStaysWhole) {
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions d = {0, 0};
  for (int i = 0; i < kImages; ++i) {
    ASSERT_EQ(manifest.resolve(book, entry(i), d), EpubImageManifest::Resolve::Deferred) << entry(i);
  }
  const std::string queue = cacheDir + "/images.pending";
  const std::string before = bytesOf(queue);
  ESP.setMaxAllocHeap(512);  // no walk has room: all of them stay
  HalFile::failWritesFrom = 1000;
  EXPECT_EQ(manifest.resolvePending(nullptr, book), 0u);
  EXPECT_EQ(bytesOf(queue), before);
  EXPECT_TRUE(manifest.hasPending());
  EXPECT_FALSE(fs::exists(queue + ".tmp"));

  // One that a full card cut short does not shift those after it.
  HalFile::failWritesFrom = static_cast<long>(before.size()) - 5;
  fs::resize_file(queue, before.size() - 22);
  EXPECT_EQ(manifest.resolve(book, entry(kImages - 1), d), EpubImageManifest::Resolve::Deferred);
  HalFile::failWritesFrom = -1;
  EXPECT_EQ(manifest.resolve(book, entry(kImages - 1), d), EpubImageManifest::Resolve::Deferred);
  EXPECT_EQ(bytesOf(queue), before);

  ESP.setMaxAllocHeap(savedContig);
  EXPECT_EQ(manifest.resolvePending(nullptr, book), static_cast<size_t>(kImages));
  EXPECT_FALSE(manifest.hasPending());
}

// Until their sizes are on the card the queue is all that is left of them after a power cut.
TEST_F(ManyImagesFixture, AnImageLeavesTheQueueOnlyWithItsSizeOnTheCard) {
  constexpr int kFew = 20;
  const std::string queue = cacheDir + "/images.pending";
  ImageDimensions d = {0, 0};
  std::string before;
  {
    EpubImageManifest manifest;
    ASSERT_TRUE(manifest.load(cacheDir));
    for (int i = 0; i < kFew; ++i) {
      ASSERT_EQ(manifest.resolve(book, entry(i), d), EpubImageManifest::Resolve::Deferred) << entry(i);
    }
    before = bytesOf(queue);
    HalFile::failWritesFrom = 100;  // of the list's 243 bytes
    EXPECT_EQ(manifest.resolvePending(nullptr, book), static_cast<size_t>(kFew));
    EXPECT_FALSE(manifest.hasPending()) << "nothing is left to walk";
    EXPECT_EQ(bytesOf(queue), before);
    HalFile::failWritesFrom = -1;
  }  // the power cut: no persistIfDirty()
  {
    EpubImageManifest manifest;
    ASSERT_TRUE(manifest.load(cacheDir));
    EXPECT_EQ(manifest.entryCount(), 0u);
    EXPECT_EQ(manifest.resolvePending(nullptr, book), static_cast<size_t>(kFew));
    EXPECT_FALSE(fs::exists(queue));
  }  // and one right behind the queue's end
  EpubImageManifest reloaded;
  ASSERT_TRUE(reloaded.load(cacheDir));
  EXPECT_FALSE(reloaded.hasPending());
  for (int i = 0; i < kFew; ++i) {
    ASSERT_TRUE(reloaded.find(entry(i), d)) << entry(i);
    EXPECT_EQ(d.width, 100 + i);
  }
}

// The reader hung there: a read that fails leaves the file where it is, with as much to come as before.
TEST_F(ManyImagesFixture, AQueueWithAPlaceTheCardCannotReadComesToItsEnd) {
  constexpr int kFew = 20;
  const std::string queue = cacheDir + "/images.pending";
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions d = {0, 0};
  for (int i = 0; i < kFew; ++i) {
    ASSERT_EQ(manifest.resolve(book, entry(i), d), EpubImageManifest::Resolve::Deferred) << entry(i);
  }
  const std::string before = bytesOf(queue);
  HalFile::failReadsOf = "images.pending";
  HalFile::failReadsOfFrom = 10 * 22 + 5;

  EXPECT_EQ(manifest.resolveDeferredNow(book, entry(15), d, 64 * 1024), EpubImageManifest::Walk::NeedsHeap)
      << "not a verdict on the image";
  EXPECT_EQ(manifest.resolve(book, entry(15), d), EpubImageManifest::Resolve::Deferred);
  EXPECT_EQ(bytesOf(queue), before) << "it may be there already";

  EXPECT_EQ(manifest.resolvePending(nullptr, book), 10u);
  EXPECT_EQ(bytesOf(queue), before) << "it may have been for a moment only";
  EXPECT_TRUE(manifest.hasPending());
  EXPECT_FALSE(fs::exists(queue + ".tmp"));
  manifest.persistIfDirty();

  // The next walk gives up what is behind it. Those images queue again.
  EXPECT_EQ(manifest.resolvePending(nullptr, book), 0u);
  EXPECT_FALSE(manifest.hasPending());
  EXPECT_FALSE(fs::exists(queue));
  HalFile::failReadsOf.clear();
  for (int i = 0; i < kFew; ++i) {
    EXPECT_EQ(manifest.resolve(book, entry(i), d),
              i < 10 ? EpubImageManifest::Resolve::Resolved : EpubImageManifest::Resolve::Deferred)
        << entry(i);
  }
  EXPECT_EQ(manifest.resolvePending(nullptr, book), 10u);
  EXPECT_FALSE(manifest.hasPending());
}

// Each read of a walk fails in turn, once and twice in a row. No image gets another's size, and none is lost but the
// one whose own header the card did not give: that one queues again.
TEST_F(ManyImagesFixture, NoFailedReadSpoilsTheQueue) {
  constexpr int kFew = 6;
  const std::string queue = cacheDir + "/images.pending";
  const std::string list = cacheDir + "/images.bin";
  ImageDimensions d = {0, 0};
  {
    EpubImageManifest manifest;
    ASSERT_TRUE(manifest.load(cacheDir));
    ASSERT_EQ(manifest.resolve(kPngBook, kPngEntry, d), EpubImageManifest::Resolve::Resolved);  // a list to look in
    for (int i = 0; i < kFew; ++i) {
      ASSERT_EQ(manifest.resolve(book, entry(i), d), EpubImageManifest::Resolve::Deferred) << entry(i);
    }
    manifest.persistIfDirty();
  }
  const std::string queueBefore = bytesOf(queue);
  const std::string listBefore = bytesOf(list);
  const auto put = [](const std::string& path, const std::string& bytes) {
    std::ofstream(path, std::ios::binary) << bytes;
  };

  int failed = 0;
  for (const bool noRoom : {false, true}) {  // walked, or written into the new queue
    for (const int times : {1, 2}) {
      for (long at = 1;; ++at) {
        SCOPED_TRACE(testing::Message() << "read " << at << (times == 2 ? " and the next" : "") << " fails"
                                        << (noRoom ? ", no room to walk" : ""));
        put(queue, queueBefore);
        put(list, listBefore);
        EpubImageManifest manifest;
        ASSERT_TRUE(manifest.load(cacheDir));
        ESP.setMaxAllocHeap(noRoom ? 512 : savedContig);
        HalFile::failReadIn = at;
        HalFile::failReadInTimes = times;
        manifest.resolvePending(nullptr, book);
        const bool reached = HalFile::failReadIn < 0 || HalFile::failReadInTimes < times;
        HalFile::failReadIn = -1;
        HalFile::failReadInTimes = 1;
        ESP.setMaxAllocHeap(savedContig);
        manifest.persistIfDirty();

        int missing = 0;
        for (int i = 0; i < kFew; ++i) {
          const uint64_t key = HashUtils::fnvHash64(entry(i));
          const std::string record(queueBefore, static_cast<size_t>(i) * 22, 22);
          ASSERT_EQ(memcmp(record.data(), &key, sizeof(key)), 0);
          if (manifest.find(entry(i), d)) {
            ASSERT_EQ(d.width, 100 + i);
          } else if (!fs::exists(queue) || bytesOf(queue).find(record) == std::string::npos) {
            ++missing;
          }
        }
        ASSERT_LE(missing, 1);
        if (fs::exists(queue)) {
          ASSERT_EQ(bytesOf(queue).size() % 22, 0u);
        }
        for (int i = 0; i < kFew; ++i) manifest.resolve(book, entry(i), d);
        manifest.resolvePending(nullptr, book);
        ASSERT_FALSE(manifest.hasPending());
        for (int i = 0; i < kFew; ++i) {
          ASSERT_TRUE(manifest.find(entry(i), d)) << entry(i);
          ASSERT_EQ(d.width, 100 + i);
        }
        ASSERT_EQ(manifest.entryCount(), kFew + 1u);
        if (!reached) break;
        ++failed;
      }
    }
  }
  EXPECT_GT(failed, 50);
}

// What a power cut between the two renames of a replaced file leaves.
TEST_F(ManyImagesFixture, AListAndAQueueSetAsideArePutBack) {
  writeSizes(cacheDir + "/images.bin.old", {"OEBPS/images/a.jpg", "OEBPS/images/b.jpg"});
  {
    EpubImageManifest manifest;
    ASSERT_TRUE(manifest.load(cacheDir));
    EXPECT_EQ(manifest.entryCount(), 2u);
    ImageDimensions d = {0, 0};
    ASSERT_EQ(manifest.resolve(book, entry(0), d), EpubImageManifest::Resolve::Deferred);
    manifest.releaseMemory();
  }
  fs::rename(cacheDir + "/images.pending", cacheDir + "/images.pending.old");
  EpubImageManifest reloaded;
  ASSERT_TRUE(reloaded.load(cacheDir));
  EXPECT_TRUE(reloaded.hasPending());
  EXPECT_EQ(reloaded.resolvePending(nullptr, book), 1u);
  EXPECT_FALSE(fs::exists(cacheDir + "/images.bin.old"));
  EXPECT_FALSE(fs::exists(cacheDir + "/images.pending.old"));
}

TEST_F(ImageManifestFixture, AListCutShortIsNotUsed) {
  writeSizes(cacheDir + "/images.bin", {"a.png", "b.png", "c.png"}, /*cutBytes=*/5);
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  EXPECT_EQ(manifest.entryCount(), 0u);
  ImageDimensions d = {0, 0};
  EXPECT_FALSE(manifest.find("a.png", d));
  ASSERT_EQ(manifest.resolve(kPngBook, kPngEntry, d), EpubImageManifest::Resolve::Resolved);
  manifest.persistIfDirty();
  EpubImageManifest reloaded;
  ASSERT_TRUE(reloaded.load(cacheDir));
  EXPECT_EQ(reloaded.entryCount(), 1u);
  EXPECT_TRUE(reloaded.find(kPngEntry, d));
}

TEST_F(ManyImagesFixture, AnImageResolvedInlineLeavesTheQueueAndTheCompactionDropsIt) {
  EpubImageManifest manifest;
  ASSERT_TRUE(manifest.load(cacheDir));
  ImageDimensions d = {0, 0};
  ASSERT_EQ(manifest.resolve(book, entry(0), d), EpubImageManifest::Resolve::Deferred);
  ASSERT_EQ(manifest.resolve(book, entry(1), d), EpubImageManifest::Resolve::Deferred);
  ASSERT_EQ(manifest.resolve(book, entry(0), d), EpubImageManifest::Resolve::Deferred) << "queued once, not twice";

  EXPECT_EQ(manifest.resolveDeferredNow(book, entry(0), d, 64 * 1024), EpubImageManifest::Walk::Resolved);
  EXPECT_EQ(d.width, 100);
  EXPECT_TRUE(manifest.hasPending()) << "entry(1) is still queued";

  // The build-end pass finds one live record; entry(0)'s is dead and must not be walked again.
  EXPECT_EQ(manifest.resolvePending(), 1u);
  EXPECT_FALSE(manifest.hasPending());
  EXPECT_EQ(manifest.entryCount(), 2u);
  EXPECT_EQ(manifest.resolvePending(), 0u) << "an empty queue is a no-op";

  EpubImageManifest reloaded;
  ASSERT_TRUE(reloaded.load(cacheDir));
  EXPECT_FALSE(reloaded.hasPending()) << "a compacted-empty queue leaves nothing behind";
}

// --- 3 + 4: the parser and the build ------------------------------------------------------

struct DeferredImageBuildFixture : ImageManifestFixture {
  std::shared_ptr<Epub> epub;
  GfxRenderer renderer;

  void TearDown() override {
    epub.reset();  // release book.bin and the manifest's resolve handle before the dir goes
    ImageManifestFixture::TearDown();
  }

  Section::BuildParams params() const {
    Section::BuildParams p;
    p.viewportWidth = 480;
    p.viewportHeight = 800;
    p.lineCompression = TextScale();
    return p;
  }

  void openBook() {
    epub = std::make_shared<Epub>(kBook, cacheDir);
    ASSERT_TRUE(epub->load(true));
    epub->loadImageManifest();  // as the reader does before its first section build
    ASSERT_NE(epub->getImageManifest(), nullptr);
  }

  bool buildAndReportDegraded() {
    Section section(epub, 0, renderer);
    section.clearCache();
    EXPECT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));
    EXPECT_GT(section.pageCount, 0);
    return section.isImageHeaderDegraded();
  }
};

TEST_F(DeferredImageBuildFixture, AmpleContiguousHeapResolvesInlineAndIsNotFlagged) {
  openBook();
  ESP.setMaxAllocHeap(100 * 1024);
  EXPECT_FALSE(buildAndReportDegraded());
  ImageDimensions d = {0, 0};
  EXPECT_TRUE(epub->getImageManifest()->find(kEntry, d)) << "an inline walk records its result like any other";
}

TEST_F(DeferredImageBuildFixture, RingRefusedMidParseIsLatchedAsProvisional) {
  openBook();
  // 16 KB clears the 8 KB header-read gate but cannot host this entry's ~21 KB inflate ring.
  // Before the fix the walk was attempted regardless (host malloc never fails), so this
  // reported clean — and on the device the failed ring was cached as permanent alt text.
  ESP.setMaxAllocHeap(16 * 1024);
  EXPECT_TRUE(buildAndReportDegraded()) << "a walk the heap cannot host must be latched, never cached as final";
  ImageDimensions d = {0, 0};
  EXPECT_FALSE(epub->getImageManifest()->find(kEntry, d));
  EXPECT_TRUE(epub->getImageManifest()->hasPending());
}

TEST_F(DeferredImageBuildFixture, ResolvingPendingAtBuildEndMakesTheNextBuildClean) {
  openBook();
  ESP.setMaxAllocHeap(16 * 1024);
  ASSERT_TRUE(buildAndReportDegraded());

  // Build end: the parser and its arena are gone, the heap is at its best. The reader calls
  // this after every completed build; it must report that a deferred image was resolved so
  // the caller knows a rebuild will now come out clean.
  ESP.setMaxAllocHeap(100 * 1024);
  EXPECT_TRUE(epub->persistImageManifest());
  EXPECT_FALSE(epub->persistImageManifest()) << "nothing left to resolve: the second call must not claim progress";

  ESP.setMaxAllocHeap(16 * 1024);  // the rebuild needs no ring at all: the manifest answers
  EXPECT_FALSE(buildAndReportDegraded());
}

// --- 5: the line objects' walk reserve, end to end (memory-and-parsing 9b) ---------------------------------------
//
// The X4 lends a build 48,000 B. A deferred header whose SOF lies past the walk's first 16 KB stage takes the
// whole-entry ring, 32 KB, from that region mid-parse, and it fits there only beside a small page block. The lines laid
// out before the image on its page must not have taken that room with their TextBlock objects
// (EpubImageManifest::kWalkArenaReserve): with the heap too short for the ring, as it is mid-parse on the X4, the lent
// build must still resolve the header in the region, as the heap build does with an ample heap.

struct LentWalkFixture : ImageManifestFixture {
  struct Built {
    bool degraded = true;
    int imagePage = -1;  // the page the picture is on; -1: none
  };

  // `linesBefore` paragraphs, then, with `tableCellWords`, a one-row table of three cells of that many two-letter words
  // and `linesAfter` paragraphs more, then the picture, then one paragraph more. Each paragraph is one short line, or,
  // with `wordsEach`, that many two-letter words (dense lines: many words, many bytes a line). The picture's entry is
  // deflated (in stored DEFLATE blocks), so the walk needs a ring; larger than 32 KB, so that ring is the whole 32 KB;
  // with SOF 34 KB in, past the first stage.
  std::string writeBook(const int linesBefore, const int wordsEach = 0, const int tableCellWords = 0,
                        const int linesAfter = 0) const {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile "
            "full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");
    zip.add("content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\">\n<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
            "<dc:identifier id=\"id\">late-sof</dc:identifier><dc:title>Late SOF</dc:title>"
            "<dc:language>en</dc:language></metadata>\n<manifest>\n"
            "<item id=\"c\" href=\"chapter.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
            "<item id=\"p\" href=\"images/late.jpg\" media-type=\"image/jpeg\"/>\n"
            "</manifest>\n<spine><itemref idref=\"c\"/></spine>\n</package>\n");
    std::string body;
    const auto paragraphs = [&](const int count) {
      for (int i = 0; i < count; ++i) {
        if (wordsEach == 0) {
          body += "<p>Line " + std::to_string(i) + " before the picture.</p>\n";
          continue;
        }
        body += "<p>";
        for (int w = 0; w < wordsEach; ++w) body += "ab ";
        body += "</p>\n";
      }
    };
    paragraphs(linesBefore);
    if (tableCellWords > 0) {
      body += "<table><tr>";
      for (int c = 0; c < 3; ++c) {
        body += "<td>";
        for (int w = 0; w < tableCellWords; ++w) body += "cd ";
        body += "</td>";
      }
      body += "</tr></table>\n";
      paragraphs(linesAfter);
    }
    body += "<p><img src=\"images/late.jpg\" alt=\"late\"/></p>\n<p>After the picture.</p>\n";
    zip.add("chapter.xhtml",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head>"
            "<title>c</title></head><body>\n" +
                body + "</body></html>\n");
    zip.addDeflateStoredBlocks("images/late.jpg", jpegWithLateSof(34 * 1024, kPhotoWidth, kPhotoHeight), 16000);
    const std::string path = (work / ("late" + std::to_string(linesBefore) + "_" + std::to_string(wordsEach) + "_" +
                                      std::to_string(tableCellWords) + "_" + std::to_string(linesAfter) + ".epub"))
                                 .string();
    zip.write(path);
    return path;
  }

  // One cold build of `book` into its own cache: lent `lentBytes` (0: none), with `contig` the largest heap block.
  Built build(const std::string& book, const std::string& tag, const size_t lentBytes, const uint32_t contig) const {
    Built built;
    GfxRenderer renderer;
    auto epub = std::make_shared<Epub>(book, (work / tag).string());
    EXPECT_TRUE(epub->load(true));
    epub->loadImageManifest();
    std::unique_ptr<BuildArena> lent;
    if (lentBytes != 0) lent = std::make_unique<BuildArena>(lentBytes);
    Section::BuildParams p;
    p.viewportWidth = 480;
    p.viewportHeight = 800;
    p.lineCompression = TextScale();
    {
      Section section(epub, 0, renderer);
      if (lent) section.setExternalBuildScratch(lent.get());
      ESP.setMaxAllocHeap(contig);
      const bool ok = section.createSectionFile(p, {}, /*skipEviction=*/true);
      ESP.setMaxAllocHeap(savedContig);
      EXPECT_TRUE(ok);
      if (!ok) return built;
      built.degraded = section.isImageHeaderDegraded();
      EXPECT_TRUE(section.loadSectionFile(p));
      for (int pg = 0; pg < section.pageCount && built.imagePage < 0; ++pg) {
        section.currentPage = pg;
        const auto page = section.loadPageFromSectionFile();
        if (!page) break;
        for (const auto& el : page->elements) {
          if (el->getTag() == TAG_PageImage) built.imagePage = pg;
        }
      }
    }
    return built;
  }
};

// The book's first header, met on its first build: nothing on the card says yet that the book has pictures. 28 lines
// before it, all on its page. Measured on the host with this fixture: with the objects in the region and no reserve
// (the per-book flag this replaced), the walk misses the region and the header is degraded at 28 and 30 lines; with
// the objects on the heap, as before 9b, it never is.
TEST_F(LentWalkFixture, TheLinesBeforeABooksFirstLateHeaderLeaveItsWalkTheRegion) {
  const std::string book = writeBook(28);
  const Built heap = build(book, "heap", 0, 100 * 1024);
  ASSERT_FALSE(heap.degraded);
  ASSERT_EQ(0, heap.imagePage) << "the lines must share the picture's page";
  const Built lent = build(book, "lent", 48000, 16 * 1024);
  EXPECT_FALSE(lent.degraded) << "the lines' objects took the room of the picture's walk";
  EXPECT_EQ(0, lent.imagePage);
}

// Dense lines: when the reserve was tested only as each object was placed, the bytes of the lines after the page's last
// arena object took the walk's stage out of the region where the objects on the heap had left it room. Measured on
// the host with this fixture, lent 48,000 B: the header was degraded at 12 words a paragraph from 28 paragraphs, at 18
// from 21 and at 24 from 14 (with the objects on the heap, only at 18 words from 27). Now line bytes that would cross
// the reserve give back to the heap the room the page's objects took (TextBlock::ArenaRoom); the header is degraded
// only where it was with the objects on the heap. The cases below are some of those that degraded.
TEST_F(LentWalkFixture, DenseLinesBeforeALateHeaderLeaveItsWalkTheRegion) {
  struct Dense {
    int words;
    int paragraphs;
  };
  for (const Dense d : {Dense{12, 29}, Dense{18, 22}, Dense{18, 25}, Dense{24, 15}}) {
    SCOPED_TRACE(std::to_string(d.words) + " words, " + std::to_string(d.paragraphs) + " paragraphs");
    const std::string book = writeBook(d.paragraphs, d.words);
    const std::string tag = std::to_string(d.words) + "_" + std::to_string(d.paragraphs);
    const Built heap = build(book, "heap" + tag, 0, 100 * 1024);
    ASSERT_FALSE(heap.degraded);
    const Built lent = build(book, "lent" + tag, 48000, 16 * 1024);
    EXPECT_FALSE(lent.degraded) << "the line bytes after the page's arena objects took the room of the picture's walk";
    EXPECT_EQ(heap.imagePage, lent.imagePage);
  }
}

// A grid row laid out, then refused (here its first cell's line list, TABLE_CELL_FAULT_INJECTION), goes out as
// paragraphs on the same page: its block is released, and with it the room its lines took and the give-back their
// bytes made against the prose objects above it. When that give-back stayed counted, the paragraphs after it took the
// walk's room where the objects on the heap had left it. Measured on the host with this fixture (18-word paragraphs
// before and after the table, lent 48,000 B, 16 KB contiguous): six of 197 cases were degraded with the objects on the
// heap resolving them; none is now. The cases below are three of the six.
TEST_F(LentWalkFixture, ARowSentOutAsParagraphsGivesBackItsShareOfTheWalksRoom) {
  struct Row {
    int before;
    int cellWords;
    int after;
  };
  for (const Row r : {Row{10, 60, 5}, Row{12, 30, 9}, Row{12, 60, 3}}) {
    SCOPED_TRACE(std::to_string(r.before) + " paragraphs, cells of " + std::to_string(r.cellWords) + " words, " +
                 std::to_string(r.after) + " paragraphs");
    const std::string book = writeBook(r.before, 18, r.cellWords, r.after);
    const std::string tag =
        std::to_string(r.before) + "_" + std::to_string(r.cellWords) + "_" + std::to_string(r.after);
    cellLinesLeft() = 0;  // every grid row is refused its first cell's line list
    const Built heap = build(book, "heap" + tag, 0, 100 * 1024);
    const Built lent = build(book, "lent" + tag, 48000, 16 * 1024);
    cellLinesLeft() = SIZE_MAX;
    ASSERT_FALSE(heap.degraded);
    EXPECT_FALSE(lent.degraded) << "the row's released bytes kept their give-back: the paragraphs took the walk's room";
    EXPECT_EQ(heap.imagePage, lent.imagePage);
  }
}

}  // namespace
