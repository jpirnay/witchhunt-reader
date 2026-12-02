// A PNG or GIF the decoder cannot draw for a fault of its file (a header or data it cannot read, the same on every
// try): its frame, and one decode attempt a session (DecodeFailures), as a JPEG's (FailedDecodeFixture). They used to
// return a plain failure, as for a lack of memory: a blank box, decoded again on every pass over the page. Seen on the
// X3 with interlaced PNGs before #996 (image decoder review 2026-11-30, follow-up to C8). A card read that fails and a
// heap that refuses the decode are no fault of the file: no frame, not counted, and the next pass decodes it.
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../png_decoder/PngTestImage.h"
#include "Epub/blocks/ImageBlock.h"
#include "Epub/converters/GifToFramebufferConverter.h"
#include "Epub/converters/PngToFramebufferConverter.h"
#include "GfxRenderer.h"
#include "HalStorage.h"
#include "StoredZipWriter.h"

namespace fs = std::filesystem;

namespace {

struct ImageFileFaultFixture : testing::Test {
  fs::path work;
  GfxRenderer renderer;
  DecodeFailures failures;
  std::vector<std::unique_ptr<ImageBlock>> blocks;

  void SetUp() override {
    work = fs::temp_directory_path() / (std::string("img_file_fault_") + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
    ImageBlock::setDecodeFailures(&failures);
  }
  void TearDown() override {
    ImageBlock::setDecodeFailures(nullptr);
    FsFile::failOneReadFrom = -1;
    ESP.setFreeHeap(200 * 1024);
    fs::remove_all(work);
  }

  std::string write(const std::string& name, const std::vector<uint8_t>& bytes) const {
    const fs::path path = work / name;
    std::ofstream(path, std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return path.string();
  }

  struct Passes {
    uint32_t failed = 0;     // decodes counted as the file's fault
    uint32_t heapShort = 0;  // decodes counted short of memory
    int frames = 0;          // frames drawn
  };
  // `passes` renders of a fresh ImageBlock for `path`, as the reader draws a page again and again.
  Passes render(const std::string& path, const int passes, ImageBlock** keep = nullptr) {
    blocks.push_back(std::make_unique<ImageBlock>(path, 150, 104, ""));
    if (keep) *keep = blocks.back().get();
    const uint32_t failedBefore = image_scratch::decodeFailedCount();
    const uint32_t shortBefore = image_scratch::heapShortCount();
    const int framesBefore = renderer.rectsDrawn;
    for (int pass = 0; pass < passes; ++pass) blocks.back()->render(renderer, 12, 30, true, true);
    return {image_scratch::decodeFailedCount() - failedBefore, image_scratch::heapShortCount() - shortBefore,
            renderer.rectsDrawn - framesBefore};
  }

  // A grey PNG of stored deflate blocks, so its layout is known: the zlib stream starts at byte 41 (signature, IHDR,
  // the IDAT's length and type), its first stored block's LEN and NLEN at 44.
  static std::vector<uint8_t> grayPng() { return png_test::build(png_test::noise(0, 8, 40, 30, 3), false).png; }

  // A box at (12, 30) as ImageBlock gives one, caching to `name`.
  RenderConfig box(const std::string& name) const {
    RenderConfig c;
    c.x = 12;
    c.y = 30;
    c.maxWidth = 150;
    c.maxHeight = 104;
    c.useExactDimensions = true;
    c.monochromeOutput = true;
    c.cachePath = (work / name).string();
    return c;
  }

  // One decode of `path` while the first read from byte `at` on fails, then one with the card readable: the first
  // fails plainly (no frame, nothing counted), the second draws and caches the picture. Through the converter, so the
  // failing read is the picture's: ImageBlock reads other files first.
  void expectACardReadIsRetried(ImageToFramebufferDecoder& decoder, const std::string& path, const long at) {
    SCOPED_TRACE("a read failing from byte " + std::to_string(at));
    const uint32_t failedBefore = image_scratch::decodeFailedCount();
    const int framesBefore = renderer.rectsDrawn;
    const RenderConfig c = box("card_" + std::to_string(at) + ".pxc");
    FsFile::failOneReadFrom = at;
    EXPECT_FALSE(decoder.decodeToFramebuffer(path, renderer, c));
    ASSERT_EQ(-1, FsFile::failOneReadFrom) << "the failing read happened";
    EXPECT_EQ(failedBefore, image_scratch::decodeFailedCount());
    EXPECT_EQ(framesBefore, renderer.rectsDrawn);
    EXPECT_TRUE(decoder.decodeToFramebuffer(path, renderer, c));
    EXPECT_TRUE(fs::exists(c.cachePath)) << "decoded once the card reads again";
  }
};

constexpr size_t kPngColorType = 25;
constexpr size_t kPngFirstStoredNlen = 41 + 2 + 1 + 2;

TEST_F(ImageFileFaultFixture, APngWithABrokenHeaderDrawsTheFrameAndIsAttemptedOnce) {
  std::vector<uint8_t> png = grayPng();
  png[kPngColorType] = 7;  // no such colour type
  const Passes p = render(write("header.png", png), 4);
  EXPECT_EQ(1u, p.failed) << "one decode attempt, not one per pass";
  EXPECT_EQ(4, p.frames) << "the frame on every pass, not an empty space";
  EXPECT_EQ(0u, p.heapShort);
}

// Rows decode, then the data runs out or will not inflate: the rows drawn so far are framed over, as a cut JPEG's.
TEST_F(ImageFileFaultFixture, APngWhoseDataBreaksOffDrawsTheFrameAndIsAttemptedOnce) {
  std::vector<uint8_t> cut = grayPng();
  cut.resize(cut.size() * 6 / 10);
  std::vector<uint8_t> corrupt = grayPng();
  corrupt[kPngFirstStoredNlen] ^= 0xFF;  // NLEN no longer the complement of LEN
  for (const auto& [name, bytes] : {std::pair{"cut.png", cut}, std::pair{"corrupt.png", corrupt}}) {
    SCOPED_TRACE(name);
    ImageBlock* block = nullptr;
    const Passes p = render(write(name, bytes), 3, &block);
    EXPECT_EQ(1u, p.failed);
    EXPECT_EQ(3, p.frames);
    EXPECT_EQ(0u, p.heapShort);
    EXPECT_FALSE(block->hasPixelCache()) << "a broken picture is not cached";
  }
}

// A card read that fails, in the header or in the data. 200 x 150 grey, about 30 KB: the decoder reads the data in
// 2 KB pieces, so one of them starts past the middle.
TEST_F(ImageFileFaultFixture, APngCardReadThatFailsIsNotTheFilesFault) {
  const std::vector<uint8_t> png = png_test::build(png_test::noise(0, 8, 200, 150, 4), false).png;
  const std::string path = write("card.png", png);
  PngToFramebufferConverter converter;
  for (const long at : {8L, static_cast<long>(png.size() / 2)}) expectACardReadIsRetried(converter, path, at);
}

TEST_F(ImageFileFaultFixture, APngTheHeapRefusesIsNotTheFilesFault) {
  const std::string path = write("heap.png", grayPng());
  ESP.setFreeHeap(4 * 1024);
  ImageBlock* block = nullptr;
  const Passes p = render(path, 1, &block);
  EXPECT_EQ(0u, p.failed);
  EXPECT_EQ(1u, p.heapShort);
  ESP.setFreeHeap(200 * 1024);
  block->render(renderer, 12, 30, true, true);
  EXPECT_TRUE(block->hasPixelCache()) << "decoded once the memory is back";
}

// A PNG the book stores uncompressed is first decoded where it lies in the archive. That attempt draws nothing of its
// own: the entry is then extracted, and the decode of the extracted file draws the frame and counts the failure.
TEST_F(ImageFileFaultFixture, ABrokenStoredPngIsFramedOnceThroughItsExtractedCopy) {
  std::vector<uint8_t> png = grayPng();
  png[kPngColorType] = 7;
  const char* entry = "OEBPS/images/broken.png";
  test_zip::StoredZipWriter zip;
  zip.add("mimetype", "application/epub+zip");
  zip.add(entry, std::string(png.begin(), png.end()));
  const std::string book = (work / "stored.epub").string();
  zip.write(book);

  const fs::path target = work / "img_broken.png";
  ImageBlock block(target.string(), 150, 104, "", book, entry);
  const uint32_t failedBefore = image_scratch::decodeFailedCount();
  const int framesBefore = renderer.rectsDrawn;
  for (int pass = 0; pass < 3; ++pass) block.render(renderer, 12, 30, true, true);
  EXPECT_EQ(failedBefore + 1, image_scratch::decodeFailedCount());
  EXPECT_EQ(framesBefore + 3, renderer.rectsDrawn) << "one frame a pass: the in-place attempt draws none";
  EXPECT_TRUE(fs::exists(target)) << "the in-place attempt fell through to the extract";
}

// --- GIF ------------------------------------------------------------------------------------------------------------

// A 1 x 1 GIF: black, from a two-entry global table. LZW minimum code size 2: clear, 0, end (0x44 0x01).
std::vector<uint8_t> onePixelGif() {
  return {'G',  'I',  'F', '8', '9', 'a', 1, 0, 1, 0, 0x80, 0, 0, 0,    0,    0, 0xFF, 0xFF,
          0xFF, 0x2C, 0,   0,   0,   0,   1, 0, 1, 0, 0,    2, 2, 0x44, 0x01, 0, 0x3B};
}
constexpr size_t kGifFlags = 10;    // the logical screen's flags: bit 7, a global colour table
constexpr size_t kGifLzwMin = 29;   // the LZW minimum code size, after the image descriptor
constexpr size_t kGifLzwData = 31;  // the first data sub-block's two bytes

TEST_F(ImageFileFaultFixture, AGifThatWillNotDecodeDrawsTheFrameAndIsAttemptedOnce) {
  std::vector<uint8_t> noTable = onePixelGif();
  noTable[kGifFlags] = 0;  // no colour table at all; its six bytes are read as blocks
  std::vector<uint8_t> codeSize = onePixelGif();
  codeSize[kGifLzwMin] = 12;
  std::vector<uint8_t> noRows = onePixelGif();
  noRows[kGifLzwData] = 0x05;  // the end code first: no pixel
  noRows[kGifLzwData + 1] = 0;
  const std::pair<const char*, std::vector<uint8_t>> cases[] = {
      {"table.gif", noTable}, {"code.gif", codeSize}, {"rows.gif", noRows}};
  for (const auto& [name, bytes] : cases) {
    SCOPED_TRACE(name);
    const Passes p = render(write(name, bytes), 3);
    EXPECT_EQ(1u, p.failed);
    EXPECT_EQ(3, p.frames);
    EXPECT_EQ(0u, p.heapShort);
  }
}

// A card read that fails, in the header (the logical screen descriptor) or in the picture's data.
TEST_F(ImageFileFaultFixture, AGifCardReadThatFailsIsNotTheFilesFault) {
  const std::string path = write("card.gif", onePixelGif());
  GifToFramebufferConverter converter;
  for (const long at : {6L, static_cast<long>(kGifLzwData)}) expectACardReadIsRetried(converter, path, at);
}

}  // namespace
