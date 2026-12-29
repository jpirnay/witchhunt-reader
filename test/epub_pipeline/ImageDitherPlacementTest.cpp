// Where the dots of a reader image land in the B/W pass.
//
// The B/W pass draws every reader image from its 1-bit pixel cache, an Atkinson dither of the decoded grays made at
// the size the image is drawn (ImageBlock::render, monochromeOutput). Under Images: Display the gray pass then replays
// the 4-level cache over it; under Black & White (ReaderImageMode.h) it does not, so the panel shows the 1-bit cache
// alone. These tests pin that it is shown as it was dithered: at the drawn size, one cached pixel to one screen pixel,
// never rescaled after the dither; a tall image cut across pages draws each piece's own rows of the one dither; and the
// gray planes leave such an image as drawn (an image in a table cell is drawn from the same 1-bit cache by the text
// pass of the AA planes, and must add no gray). And that the two settings keep a 1-bit cache each: the one under the
// grays, and the one that is all of the picture.
#include <gtest/gtest.h>
#include <unistd.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Epub/blocks/ImageBlock.h"
#include "Epub/converters/PixelCache.h"
#include "GfxRenderer.h"

namespace fs = std::filesystem;

namespace {

const char* kBook = CORPUS_DIR "/test_png_images.epub";
const char* kEntry = "OEBPS/images/scaling_test.png";
const char* kJpegBook = CORPUS_DIR "/test_jpeg_images.epub";
constexpr int kWidth = 120;
constexpr int kHeight = 160;
// Where the image is drawn. Landscape counter-clockwise is the identity transform on the stub's panel, so a screen
// pixel is the framebuffer pixel of the same coordinates.
constexpr int kX = 10;
constexpr int kY = 20;
constexpr int kStride = 60;  // the stub's panel: 480 px wide
constexpr int kRows = 800;

struct CachedImage {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> pixels;  // 2 bits a pixel, 4 to a byte, MSB first
  uint8_t at(const int col, const int row) const {
    const int bytesPerRow = (width + 3) / 4;
    return (pixels[static_cast<size_t>(row) * bytesPerRow + (col >> 2)] >> (6 - (col & 3) * 2)) & 0x03;
  }
};

struct ImageDitherPlacementFixture : testing::Test {
  fs::path work;
  GfxRenderer renderer;

  void SetUp() override {
    work = fs::temp_directory_path() / ("dither_placement_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
    renderer.setOrientation(GfxRenderer::LandscapeCounterClockwise);
  }
  void TearDown() override {
    ImageBlock::setOneBitRule(OneBitRule::UnderGrays);
    renderer.setRenderMode(GfxRenderer::BW);
    fs::remove_all(work);
  }

  ImageBlock block() const { return ImageBlock((work / "img.png").string(), kWidth, kHeight, "", kBook, kEntry); }
  // A baseline JPEG, extracted to the card before it is decoded (the PNG above is decoded where it lies in the book).
  ImageBlock jpegBlock() const {
    return ImageBlock((work / "img.jpg").string(), kWidth, kHeight, "", kJpegBook, "OEBPS/images/centering_test.jpg");
  }

  void fill(const uint8_t byte) const { std::memset(renderer.getWriteTarget(), byte, kStride * kRows); }
  bool black(const int x, const int y) const {
    return (renderer.getWriteTarget()[y * kStride + (x >> 3)] & (1 << (7 - (x & 7)))) == 0;
  }
  int bitsSet() const {
    int n = 0;
    for (int i = 0; i < kStride * kRows; ++i) n += __builtin_popcount(renderer.getWriteTarget()[i]);
    return n;
  }

  static CachedImage read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CachedImage image;
    if (bytes.size() < PixelCache::PXC_HEADER_BYTES) return image;
    uint16_t header[3];
    std::memcpy(header, bytes.data(), sizeof(header));
    if (header[0] != PixelCache::PXC_MAGIC) return image;
    image.width = header[1];
    image.height = header[2];
    image.pixels.assign(bytes.begin() + PixelCache::PXC_HEADER_BYTES, bytes.end());
    return image;
  }
  // The decode the warm pass does: both caches, as with Display and AA on.
  CachedImage decodeBoth(ImageBlock& image) {
    image.render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/true, /*alsoCacheOtherVariant=*/true);
    return read(image.bwCachePath());
  }
};

// The 1-bit cache is the drawn size and holds only black and white.
TEST_F(ImageDitherPlacementFixture, TheOneBitCacheIsADitherAtTheDrawnSize) {
  ImageBlock image = block();
  const CachedImage bw = decodeBoth(image);
  ASSERT_EQ(bw.width, kWidth);
  ASSERT_EQ(bw.height, kHeight);
  int blacks = 0;
  for (int row = 0; row < bw.height; ++row) {
    for (int col = 0; col < bw.width; ++col) {
      const uint8_t v = bw.at(col, row);
      ASSERT_TRUE(v == 0 || v == 3) << "a gray level in the 1-bit cache at " << col << "," << row;
      blacks += v == 0;
    }
  }
  EXPECT_GT(blacks, 0);
  EXPECT_LT(blacks, kWidth * kHeight) << "a dither, not a solid block";
}

// The gray pass lifts levels 1 and 2 of the 4-level cache and leaves its blacks and whites to what the B/W pass drew.
// So the 1-bit cache holds those pixels as the 4-level dither has them: dithered on its own it put black dots into
// light grays and white ones into dark grays, where the picture has neither. One decode for both caches or one for
// each.
TEST_F(ImageDitherPlacementFixture, TheOneBitCacheHasTheBlacksAndWhitesOfTheGraysOverIt) {
  for (const bool jpeg : {false, true}) {
    for (const bool oneDecode : {true, false}) {
      SCOPED_TRACE(std::string(jpeg ? "JPEG" : "PNG") + (oneDecode ? ", one decode" : ", two decodes"));
      fs::remove_all(work);
      fs::create_directories(work);
      ImageBlock image = jpeg ? jpegBlock() : block();
      image.render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/true,
                   /*alsoCacheOtherVariant=*/oneDecode);
      if (!oneDecode) image.render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/false);
      const CachedImage bw = read(image.bwCachePath());
      const CachedImage grays = read(image.grayscaleCachePath());
      ASSERT_EQ(bw.height, kHeight);
      ASSERT_EQ(grays.height, kHeight);
      int strayBlack = 0;
      int strayWhite = 0;
      int lifted = 0;
      for (int row = 0; row < kHeight; ++row) {
        for (int col = 0; col < kWidth; ++col) {
          const uint8_t level = grays.at(col, row);
          strayBlack += level == 3 && bw.at(col, row) == 0;
          strayWhite += level == 0 && bw.at(col, row) == 3;
          lifted += level == 1 || level == 2;
        }
      }
      EXPECT_EQ(strayBlack, 0);
      EXPECT_EQ(strayWhite, 0);
      EXPECT_GT(lifted, 0) << "a picture without grays proves nothing";
    }
  }
}

// A cache is written at its own path, stamped PXC_MAGIC_PENDING until its last row is in (PixelCache::partPathFor). One
// a reset cut short is left there pending: no reader replays it, the render deletes it and decodes the picture again.
TEST_F(ImageDitherPlacementFixture, ACacheAResetCutShortIsDecodedAgain) {
  ImageBlock image = block();
  const CachedImage bw = decodeBoth(image);
  ASSERT_EQ(bw.height, kHeight);
  {
    std::fstream cut(image.bwCachePath(), std::ios::binary | std::ios::in | std::ios::out);
    const uint16_t pending = PixelCache::PXC_MAGIC_PENDING;
    cut.write(reinterpret_cast<const char*>(&pending), 2);  // as begin() leaves it; the rows hardly matter
  }
  fill(0xFF);
  image.render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/true);
  const CachedImage again = read(image.bwCachePath());
  ASSERT_EQ(again.height, kHeight) << "decoded and stamped again";
  int mismatches = 0;
  for (int row = 0; row < kHeight; ++row) {
    for (int col = 0; col < kWidth; ++col) mismatches += black(kX + col, kY + row) != (bw.at(col, row) == 0);
  }
  EXPECT_EQ(mismatches, 0) << "drawn as decoded, not from the cut file";
}

// The B/W pass puts each cached pixel on its own screen pixel at the image's place, and draws nothing outside it.
TEST_F(ImageDitherPlacementFixture, TheBwPassDrawsTheCacheOnePixelToOne) {
  ImageBlock image = block();
  const CachedImage bw = decodeBoth(image);
  ASSERT_EQ(bw.width, kWidth);

  fill(0xFF);
  image.render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/true);  // from the cache now
  int mismatches = 0;
  for (int row = 0; row < kHeight; ++row) {
    for (int col = 0; col < kWidth; ++col) {
      mismatches += black(kX + col, kY + row) != (bw.at(col, row) == 0);
    }
  }
  EXPECT_EQ(mismatches, 0);
  int outside = 0;
  for (int y = 0; y < kRows; ++y) {
    for (int x = 0; x < kStride * 8; ++x) {
      const bool inBox = x >= kX && x < kX + kWidth && y >= kY && y < kY + kHeight;
      outside += !inBox && black(x, y);
    }
  }
  EXPECT_EQ(outside, 0);
}

// A tall image cut across pages draws each piece from the one cache, from the row the piece starts at: the dither runs
// on across the cut instead of starting again at each piece.
TEST_F(ImageDitherPlacementFixture, ASplitImageContinuesTheSameDither) {
  ImageBlock image = block();
  const CachedImage bw = decodeBoth(image);
  ASSERT_EQ(bw.height, kHeight);

  constexpr int kFrom = 60;
  constexpr int kRowsDrawn = 50;
  const auto piece = image.makeCrop(kFrom, kRowsDrawn);
  fill(0xFF);
  piece->render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/true);
  int mismatches = 0;
  for (int row = 0; row < kRowsDrawn; ++row) {
    for (int col = 0; col < kWidth; ++col) {
      mismatches += black(kX + col, kY + row) != (bw.at(col, kFrom + row) == 0);
    }
  }
  EXPECT_EQ(mismatches, 0);
  for (int col = 0; col < kWidth; ++col) {
    EXPECT_FALSE(black(kX + col, kY + kRowsDrawn)) << "drawn past the piece at column " << col;
  }
}

// A piece drawn before any cache of its picture exists (a pre-rendered page, the sleep screen) is decoded, and the
// decoders know only the whole picture: they drew it all from the piece's place, its top rows where the piece's belong
// and the rest over what follows the piece on the page. The piece draws its own rows, as from the cache.
TEST_F(ImageDitherPlacementFixture, APieceDecodedWithoutItsCacheDrawsItsOwnRows) {
  constexpr int kFrom = 60;
  constexpr int kRowsDrawn = 50;
  for (const bool jpeg : {false, true}) {
    SCOPED_TRACE(jpeg ? "JPEG, extracted" : "PNG, decoded in place");
    fs::remove_all(work);
    fs::create_directories(work);
    ImageBlock image = jpeg ? jpegBlock() : block();
    ASSERT_FALSE(image.hasPixelCache());
    const auto piece = image.makeCrop(kFrom, kRowsDrawn);
    fill(0xFF);
    piece->render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/true);
    const CachedImage bw = read(image.bwCachePath());
    ASSERT_EQ(bw.height, kHeight) << "the decode caches the whole picture";
    int mismatches = 0;
    for (int row = 0; row < kRowsDrawn; ++row) {
      for (int col = 0; col < kWidth; ++col) {
        mismatches += black(kX + col, kY + row) != (bw.at(col, kFrom + row) == 0);
      }
    }
    EXPECT_EQ(mismatches, 0) << "the piece's own rows of the dither";
    int outside = 0;
    for (int y = 0; y < kRows; ++y) {
      for (int x = 0; x < kStride * 8; ++x) {
        const bool inPiece = x >= kX && x < kX + kWidth && y >= kY && y < kY + kRowsDrawn;
        outside += !inPiece && black(x, y);
      }
    }
    EXPECT_EQ(outside, 0) << "drawn outside the piece";
  }
}

// The image lane warms the caches of the next pages with the framebuffer shut (ScopedCacheOnlyImageWrites). A piece
// shuts it again for its own decode and opens it to draw from the cache: inside the lane it must stay shut, for the
// piece and for every picture decoded after it, or they drew over the page on screen.
TEST_F(ImageDitherPlacementFixture, APieceInTheImageLaneDrawsNothing) {
  ImageBlock image = block();
  ImageBlock other = jpegBlock();
  const auto piece = image.makeCrop(60, 50);
  fill(0xFF);
  {
    const GfxRenderer::ScopedCacheOnlyImageWrites lane(renderer);
    piece->render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/true);
    EXPECT_EQ(renderer.getWriteRows(), 0) << "the piece reopened the lane's framebuffer";
    other.render(renderer, kX, kY + 200, /*forceLoad=*/true, /*monochromeOutput=*/true);
  }
  EXPECT_TRUE(image.hasPixelCache());
  EXPECT_TRUE(other.hasPixelCache());
  EXPECT_EQ(bitsSet(), kStride * kRows * 8) << "a picture drawn into the framebuffer the lane keeps shut";
  EXPECT_GT(renderer.getWriteRows(), 0);
}

// A piece shown as a placeholder (here mid-build, where nothing is decoded) is a box of the piece's rows. The whole
// picture's height ran it over what follows the piece on the page.
TEST_F(ImageDitherPlacementFixture, APiecesPlaceholderIsThePiecesBox) {
  ImageBlock image = block();
  const auto piece = image.makeCrop(60, 50);
  static std::vector<std::array<int, 4>> frames;
  frames.clear();
  GfxRenderer::onFrame = [](const int x, const int y, const int w, const int h) { frames.push_back({x, y, w, h}); };
  {
    const ImageBlock::PlaceholderOnlyScope scope(ImageBlock::Placeholder::Loading);
    piece->render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/true);
  }
  GfxRenderer::onFrame = nullptr;
  ASSERT_EQ(frames.size(), 1u);
  EXPECT_EQ(frames[0], (std::array<int, 4>{kX, kY, kWidth, 50}));
}

// A gray plane starts clear and a pixel is set where it takes that gray. The 1-bit cache has no gray to give, so an
// image drawn from it, as a table cell's is by the text pass, leaves both planes clear: the image stays as the B/W
// pass drew it. The 4-level replay Display adds is what sets them, and what Black & White leaves out.
TEST_F(ImageDitherPlacementFixture, TheGrayPlanesLeaveTheOneBitImageAsDrawn) {
  ImageBlock image = block();
  decodeBoth(image);
  ASSERT_TRUE(image.hasPixelCache());
  ASSERT_TRUE(image.hasGrayscaleCache());

  int grayFromDisplay = 0;
  for (const auto mode : {GfxRenderer::GRAYSCALE_MSB, GfxRenderer::GRAYSCALE_LSB}) {
    renderer.setRenderMode(mode);
    fill(0x00);
    image.render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/true);
    EXPECT_EQ(bitsSet(), 0) << "plane " << mode;

    fill(0x00);
    image.renderGrayscaleFromCache(renderer, kX, kY);
    grayFromDisplay += bitsSet();
  }
  EXPECT_GT(grayFromDisplay, 0) << "the test image has grays for Display's replay to draw";
}

// Images: Black & White dithers a picture into a cache of its own. The base under Display's grays is neither shown for
// it nor written over, and is there again when the setting goes back.
TEST_F(ImageDitherPlacementFixture, BlackAndWhiteKeepsItsPicturesApartFromTheBaseUnderTheGrays) {
  for (const bool jpeg : {false, true}) {
    SCOPED_TRACE(jpeg ? "JPEG" : "PNG");
    fs::remove_all(work);
    fs::create_directories(work);
    ImageBlock::setOneBitRule(OneBitRule::UnderGrays);
    ImageBlock image = jpeg ? jpegBlock() : block();
    const CachedImage underGrays = decodeBoth(image);
    const fs::path base = image.bwCachePath();
    ASSERT_EQ(base.filename().string(), "img.120x160.1bit.pxc");
    {
      // Marked, all white: a draw from it shows.
      std::fstream mark(base, std::ios::binary | std::ios::in | std::ios::out);
      mark.seekp(PixelCache::PXC_HEADER_BYTES);
      const std::string white(static_cast<size_t>((kWidth + 3) / 4) * kHeight, '\xFF');
      mark.write(white.data(), static_cast<std::streamsize>(white.size()));
    }

    ImageBlock::setOneBitRule(OneBitRule::BlackAndWhite);
    EXPECT_NE(image.bwCachePath(), base.string());
    EXPECT_FALSE(image.hasPixelCache()) << "the base is not this setting's picture";
    fill(0xFF);
    image.render(renderer, kX, kY, /*forceLoad=*/true, /*monochromeOutput=*/true);
    EXPECT_TRUE(image.hasPixelCache());
    const CachedImage own = read(image.bwCachePath());
    ASSERT_EQ(own.height, kHeight);
    int mismatches = 0;
    int blacks = 0;
    for (int row = 0; row < kHeight; ++row) {
      for (int col = 0; col < kWidth; ++col) {
        mismatches += black(kX + col, kY + row) != (own.at(col, row) == 0);
        blacks += own.at(col, row) == 0;
      }
    }
    EXPECT_EQ(mismatches, 0) << "drawn from its own cache";
    EXPECT_GT(blacks, 0) << "and not from the marked one";
    EXPECT_NE(own.pixels, underGrays.pixels) << "very light grays have their dots (DitherUtils.h, light_gray)";

    ImageBlock::setOneBitRule(OneBitRule::UnderGrays);
    EXPECT_EQ(image.bwCachePath(), base.string());
    const CachedImage after = read(base);
    ASSERT_EQ(after.height, kHeight);
    int touched = 0;
    for (int row = 0; row < kHeight; ++row) {
      for (int col = 0; col < kWidth; ++col) touched += after.at(col, row) != 3;
    }
    EXPECT_EQ(touched, 0) << "the base is as it was";
  }
}

}  // namespace
