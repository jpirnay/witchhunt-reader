// PixelCache's on-disk bytes, and the batching that produces them.
//
// The cache is written through a small band buffer, and it used to flush one row per
// file.write(): a 464x618 cache went out as 618 separate 116-byte writes. Device-measured on
// X4 that was ~2.3 s per cache -- about 40% of a whole PNG decode, and why adding a second
// cache to the same decode pass cost 2274 ms despite its dither and packing being nearly free.
// Rows now accumulate and go out a band at a time.
//
// Batching changes WHEN bytes are written, so what has to be pinned is that it changes nothing
// about WHICH bytes: the file must be byte-identical to the naive row-at-a-time writer,
// including the fill used for rows a decode never covered.
#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Epub/converters/PixelCache.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

struct PixelCacheFixture : testing::Test {
  fs::path work;

  void SetUp() override {
    work = hostTempDir() / (std::string("pxc_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  std::vector<uint8_t> readFile(const std::string& p) const {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  }

  // What the file must contain: the header, then every row, with uncovered rows at FILL_BYTE.
  // Written out independently of PixelCache so the two cannot drift together.
  static std::vector<uint8_t> expected(int w, int h, int coveredRows, uint8_t value) {
    const int bytesPerRow = (w + 3) / 4;
    std::vector<uint8_t> out;
    const uint16_t magic = PixelCache::PXC_MAGIC;
    const uint16_t w16 = static_cast<uint16_t>(w);
    const uint16_t h16 = static_cast<uint16_t>(h);
    for (uint16_t v : {magic, w16, h16}) {
      out.push_back(static_cast<uint8_t>(v & 0xFF));
      out.push_back(static_cast<uint8_t>(v >> 8));
    }
    uint8_t packed = 0;
    for (int i = 0; i < 4; i++) packed = static_cast<uint8_t>((packed << 2) | (value & 0x03));
    for (int r = 0; r < h; r++) {
      const uint8_t fill = (r < coveredRows) ? packed : PixelCache::FILL_BYTE;
      out.insert(out.end(), static_cast<size_t>(bytesPerRow), fill);
    }
    return out;
  }

  // Drive the cache exactly the way PngToFramebufferConverter does: advanceTo(row) per row,
  // then paint that row. `coveredRows` short of `h` mimics a decode clipped by the screen.
  std::string writeCache(int w, int h, int coveredRows, uint8_t value, int maxBlockRows = 1) {
    const std::string path = (work / "out.pxc").string();
    PixelCache cache;
    EXPECT_TRUE(cache.begin(path, w, h, 0, 0, maxBlockRows));
    const int bytesPerRow = (w + 3) / 4;
    for (int row = 0; row < coveredRows; row++) {
      EXPECT_TRUE(cache.advanceTo(row));
      uint8_t* rowPtr = cache.buffer + static_cast<size_t>(row - cache.bandStart) * bytesPerRow;
      for (int b = 0; b < bytesPerRow; b++) {
        uint8_t packed = 0;
        for (int i = 0; i < 4; i++) packed = static_cast<uint8_t>((packed << 2) | (value & 0x03));
        rowPtr[b] = packed;
      }
    }
    EXPECT_TRUE(cache.finalize());
    return path;
  }
};

// The band is 16 rows, so this crosses it many times -- the case the batching is for.
TEST_F(PixelCacheFixture, FullyCoveredImageMatchesRowByRowOutput) {
  const std::string path = writeCache(64, 100, 100, 2);
  EXPECT_EQ(readFile(path), expected(64, 100, 100, 2));
}

// Fewer rows than the box: the tail must come out as FILL_BYTE, or a short decode replays as a
// black band under the picture on every later view (the bug FILL_BYTE was introduced for).
TEST_F(PixelCacheFixture, UncoveredTailIsFilledNotLeftShort) {
  const std::string path = writeCache(64, 100, 37, 1);
  const auto bytes = readFile(path);
  EXPECT_EQ(bytes, expected(64, 100, 37, 1));
  EXPECT_EQ(bytes.size(), PixelCache::PXC_HEADER_BYTES + 16u * 100u);
}

// Nothing decoded at all: still a complete, all-white file rather than a truncated one.
TEST_F(PixelCacheFixture, NoRowsCoveredStillWritesEveryRow) {
  const std::string path = writeCache(64, 40, 0, 0);
  EXPECT_EQ(readFile(path), expected(64, 40, 0, 0));
}

// An image shorter than one band never triggers a mid-stream flush; finalize() alone must
// produce the whole file.
TEST_F(PixelCacheFixture, ImageShorterThanTheBand) {
  const std::string path = writeCache(64, 5, 5, 3);
  EXPECT_EQ(readFile(path), expected(64, 5, 5, 3));
}

// A block-at-a-time decoder (JPEG MCU rows) reserves headroom: rows written after an
// advanceTo() must still land inside the band, so the flush cannot be deferred as far.
TEST_F(PixelCacheFixture, BlockDecoderHeadroomIsRespected) {
  const std::string path = writeCache(64, 100, 100, 2, /*maxBlockRows=*/8);
  EXPECT_EQ(readFile(path), expected(64, 100, 100, 2));
}

// bandBytesFor() is what the JPEG cache gate charges, so it must be exactly what begin()
// allocates: the band plus its spare fill row. Covers the MIN_BAND_ROWS floor (progressive,
// one-row blocks), MCU headroom, an image shorter than the band, and the MAX_BAND_BYTES cap.
TEST_F(PixelCacheFixture, BandBytesForMatchesWhatBeginAllocates) {
  struct Shape {
    int w, h, maxBlockRows;
  };
  for (const Shape s : {Shape{512, 525, 1}, Shape{307, 356, 18}, Shape{64, 5, 1}, Shape{3000, 400, 31}}) {
    const std::string path = (work / "band.pxc").string();
    PixelCache cache;
    ASSERT_TRUE(cache.begin(path, s.w, s.h, 0, 0, s.maxBlockRows)) << s.w << "x" << s.h;
    EXPECT_EQ(PixelCache::bandBytesFor(s.w, s.h, s.maxBlockRows),
              static_cast<size_t>(cache.bandRows + 1) * static_cast<size_t>(cache.bytesPerRow))
        << s.w << "x" << s.h << " block " << s.maxBlockRows;
    EXPECT_LE(PixelCache::bandBytesFor(s.w, s.h, s.maxBlockRows),
              PixelCache::MAX_BAND_BYTES + static_cast<size_t>(cache.bytesPerRow));
    cache.abort();
  }
  // A full-width page image from a progressive JPEG costs a couple of KB, not the 24 KB the gate
  // used to charge -- the premise of the gate's sizing.
  EXPECT_LT(PixelCache::bandBytesFor(512, 525, 1), 4096u);
}

// --- Where the rows go
// ------------------------------------------------------------------------------------------------ A cache is written
// at its own path under PXC_MAGIC_PENDING, which no reader takes, and stamped PXC_MAGIC once every row is in: no .part
// name and no rename, which was most of a cache's finalize on the X3 (51-66 of 55-78 ms). Only a decode that parks
// moves its rows to the .part name, and only a resumed cache is renamed back.

void paint(PixelCache& cache, const int row, const uint8_t value) {
  uint8_t packed = 0;
  for (int i = 0; i < 4; i++) packed = static_cast<uint8_t>((packed << 2) | (value & 0x03));
  memset(cache.buffer + static_cast<size_t>(row - cache.bandStart) * cache.bytesPerRow, packed,
         static_cast<size_t>(cache.bytesPerRow));
}

uint16_t magicOf(const std::vector<uint8_t>& file) {
  return file.size() < 2 ? 0 : static_cast<uint16_t>(file[0] | (file[1] << 8));
}

TEST_F(PixelCacheFixture, ACacheIsWrittenAtItsPathAndStampedLast) {
  const std::string path = (work / "inplace.pxc").string();
  PixelCache cache;
  ASSERT_TRUE(cache.begin(path, 64, 40, 0, 0, 1));
  for (int row = 0; row < 40; row++) {
    ASSERT_TRUE(cache.advanceTo(row));
    paint(cache, row, 2);
  }
  EXPECT_TRUE(fs::exists(path)) << "written where it will stay";
  EXPECT_FALSE(fs::exists(PixelCache::partPathFor(path)));
  ASSERT_TRUE(cache.finalize());
  EXPECT_EQ(readFile(path), expected(64, 40, 40, 2));
  EXPECT_FALSE(fs::exists(PixelCache::partPathFor(path)));
}

TEST_F(PixelCacheFixture, AnAbortedCacheLeavesNothing) {
  const std::string path = (work / "aborted.pxc").string();
  {
    PixelCache cache;
    ASSERT_TRUE(cache.begin(path, 64, 40, 0, 0, 1));
    ASSERT_TRUE(cache.advanceTo(30));
    cache.abort();
  }
  EXPECT_FALSE(fs::exists(path));
  EXPECT_FALSE(fs::exists(PixelCache::partPathFor(path)));
  {
    PixelCache cache;  // dropped without finalize() or abort(): the destructor's abort
    ASSERT_TRUE(cache.begin(path, 64, 40, 0, 0, 1));
    ASSERT_TRUE(cache.advanceTo(30));
  }
  EXPECT_FALSE(fs::exists(path));
}

// A decode that stops for input parks its rows under the .part name, stamped pending, and leaves the cache path free (a
// coarse picture set aside goes back there: ImageBlock::restoreCoarseCache). The resumed cache is published from there.
TEST_F(PixelCacheFixture, AParkedCacheGoesToItsPartNameAndIsPublishedFromThere) {
  const std::string path = (work / "parked.pxc").string();
  const std::string part = PixelCache::partPathFor(path);
  {
    PixelCache cache;
    ASSERT_TRUE(cache.begin(path, 64, 40, 0, 0, 1));
    for (int row = 0; row < 25; row++) {
      ASSERT_TRUE(cache.advanceTo(row));
      paint(cache, row, 1);
    }
    ASSERT_TRUE(cache.park(25));
  }
  EXPECT_FALSE(fs::exists(path));
  ASSERT_TRUE(fs::exists(part));
  EXPECT_EQ(magicOf(readFile(part)), PixelCache::PXC_MAGIC_PENDING);

  PixelCache cache;
  ASSERT_TRUE(cache.resume(path, 64, 40, 0, 0, 1, 25, false));
  for (int row = 25; row < 40; row++) {
    ASSERT_TRUE(cache.advanceTo(row));
    paint(cache, row, 1);
  }
  ASSERT_TRUE(cache.finalize());
  EXPECT_EQ(readFile(path), expected(64, 40, 40, 1));
  EXPECT_FALSE(fs::exists(part));
}

}  // namespace
