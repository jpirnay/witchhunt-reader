// PNG downscaling keeps thin strokes: an area average, as JPEG's (JpegDownscaleTest, JpegAreaAverageTest).
//
// The converter used to take the nearest source pixel per output pixel, so every source row and column the sample grid
// stepped over vanished: diagrams and line art, mostly PNG in EPUBs, lost their 1-px lines (image decoder review
// 2026-11-30, C6). Output pixels now average the source pixels their footprint covers.
//
// Fixtures (test/png_decoder/fixtures/generate_fixtures.py): thin_lines.png, 600x32 white with a 1-px black line every
// 7 px, and thin_hlines.png, the same transposed, decoded to 0.7 (JpegDownscaleTest's lines and sizes); noise_gray.png
// and gradient_rgb.png for the exact mean, read through the native gray sink (RenderConfig::gray8).
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "Epub/converters/DirectPixelWriter.h"
#include "Epub/converters/PngToFramebufferConverter.h"
#include "GfxRenderer.h"

namespace fs = std::filesystem;

namespace {

constexpr int kSrcLength = 600;
constexpr int kSrcBreadth = 32;
constexpr int kLinePitch = 7;
constexpr int kFirstLine = 3;
constexpr int kDstLength = 420;
constexpr int kDstBreadth = 22;

struct Levels {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> px;  // 2-bit levels, 0 black .. 3 white
  uint8_t at(const int x, const int y) const { return px[static_cast<size_t>(y) * width + x]; }
};

struct PngDownscaleFixture : testing::Test {
  fs::path work;
  GfxRenderer renderer;

  void SetUp() override {
    work = fs::temp_directory_path() / ("png_downscale_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // Plain 4-level quantization into a .pxc, unpacked: a darkened pixel shows as < 3.
  Levels decode(const char* name, const int width, const int height) {
    RenderConfig config;
    config.x = 0;  // RenderConfig leaves the position uninitialised
    config.y = 0;
    config.maxWidth = width;
    config.maxHeight = height;
    config.useExactDimensions = true;
    config.useDithering = false;
    config.monochromeOutput = false;
    config.cachePath = (work / "out.pxc").string();
    PngToFramebufferConverter converter;
    EXPECT_TRUE(converter.decodeToFramebuffer(std::string(PNG_FIXTURE_DIR "/") + name, renderer, config));
    std::ifstream in(config.cachePath, std::ios::binary);
    const std::vector<uint8_t> file{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const int bytesPerRow = (width + 3) / 4;
    constexpr size_t kHeader = 6;  // magic, width, height
    Levels out;
    if (file.size() != kHeader + static_cast<size_t>(bytesPerRow) * height) {
      ADD_FAILURE() << "unexpected .pxc size " << file.size();
      return out;
    }
    out.width = width;
    out.height = height;
    out.px.resize(static_cast<size_t>(width) * height);
    for (int y = 0; y < height; ++y) {
      const uint8_t* row = file.data() + kHeader + static_cast<size_t>(bytesPerRow) * y;
      for (int x = 0; x < width; ++x)
        out.px[static_cast<size_t>(y) * width + x] = (row[x / 4] >> (6 - 2 * (x % 4))) & 3;
    }
    return out;
  }

  // Lines with no darkened output pixel across them; `at(i)` reads output position i along the spaced axis.
  template <typename At>
  static std::vector<int> lostLines(const At& at) {
    std::vector<int> lost;
    for (int src = kFirstLine; src < kSrcLength; src += kLinePitch) {
      const int first = src * kDstLength / kSrcLength;
      const int last = std::min(kDstLength - 1, (src + 1) * kDstLength / kSrcLength);
      bool seen = false;
      for (int i = first; i <= last; ++i) seen |= at(i) < 3;
      if (!seen) lost.push_back(src);
    }
    return lost;
  }
};

std::string join(const std::vector<int>& v) {
  std::string s;
  for (const int x : v) s += std::to_string(x) + " ";
  return s;
}

// At 0.7 the nearest pixel kept 61 of the 86 lines.
TEST_F(PngDownscaleFixture, VerticalLinesSurvive) {
  const Levels l = decode("thin_lines.png", kDstLength, kDstBreadth);
  ASSERT_EQ(l.width, kDstLength);
  for (const int y : {0, kDstBreadth / 2, kDstBreadth - 1}) {
    const auto lost = lostLines([&](const int i) { return l.at(i, y); });
    EXPECT_TRUE(lost.empty()) << "row " << y << " lost the lines at " << join(lost);
  }
}

TEST_F(PngDownscaleFixture, HorizontalLinesSurvive) {
  const Levels l = decode("thin_hlines.png", kDstBreadth, kDstLength);
  ASSERT_EQ(l.height, kDstLength);
  for (const int x : {0, kDstBreadth / 2, kDstBreadth - 1}) {
    const auto lost = lostLines([&](const int i) { return l.at(x, i); });
    EXPECT_TRUE(lost.empty()) << "column " << x << " lost the lines at " << join(lost);
  }
}

// --- The exact mean ----------------------------------------------------------------------------------------------

// The stub's panel: 480 x 800 one byte a pixel; in this orientation its screen is 480 x 480.
constexpr int kPanelW = 480;
constexpr int kPanelH = 800;

struct Samples {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> px;
  uint8_t at(const int x, const int y) const { return px[static_cast<size_t>(y) * width + x]; }
};

bool decodeGray(const std::string& name, const int width, const int height, Samples& out) {
  if (width > kPanelW || height > kPanelW) {
    ADD_FAILURE() << "a " << width << "x" << height << " box does not fit the stub's screen";
    return false;
  }
  GfxRenderer renderer;
  renderer.setOrientation(GfxRenderer::LandscapeCounterClockwise);  // the identity on the stub's panel
  std::vector<uint8_t> canvas(static_cast<size_t>(kPanelW) * kPanelH, 0);
  DirectGray8Writer writer;
  writer.init(renderer, canvas.data(), kPanelW);
  RenderConfig config;
  config.x = 0;  // RenderConfig leaves the position uninitialised
  config.y = 0;
  config.maxWidth = width;
  config.maxHeight = height;
  config.useExactDimensions = true;
  config.useDithering = false;
  config.monochromeOutput = false;
  config.gray8 = &writer;
  PngToFramebufferConverter converter;
  if (!converter.decodeToFramebuffer(std::string(PNG_FIXTURE_DIR "/") + name, renderer, config)) return false;
  out.width = width;
  out.height = height;
  out.px.resize(static_cast<size_t>(width) * height);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      out.px[static_cast<size_t>(y) * width + x] = canvas[static_cast<size_t>(y) * kPanelW + x];
    }
  }
  return true;
}

// The coverage-weighted mean under output pixel (d, r), over the converter's 16.16 footprint.
double exactMean(const Samples& src, const int dstW, const int dstH, const int d, const int r) {
  const int64_t invX = (static_cast<int64_t>(src.width) << 16) / dstW;
  const int64_t invY = (static_cast<int64_t>(src.height) << 16) / dstH;
  const double x0 = static_cast<double>(d * invX) / 65536.0, x1 = static_cast<double>((d + 1) * invX) / 65536.0;
  const double y0 = static_cast<double>(r * invY) / 65536.0, y1 = static_cast<double>((r + 1) * invY) / 65536.0;
  double sum = 0;
  double weight = 0;
  for (int iy = static_cast<int>(y0); iy < src.height && iy < y1; ++iy) {
    const double wy = std::min<double>(iy + 1, y1) - std::max<double>(iy, y0);
    for (int ix = static_cast<int>(x0); ix < src.width && ix < x1; ++ix) {
      const double w = wy * (std::min<double>(ix + 1, x1) - std::max<double>(ix, x0));
      sum += w * src.at(ix, iy);
      weight += w;
    }
  }
  return sum / weight;
}

// Each output pixel within two levels of the exact mean, a mean difference under 0.3: rounding alone gives 0.25, and
// the 8.8 weights truncate the partial source pixels at a footprint's edges. Unlike JPEG's there is no carry between
// blocks to round. A neighbour's column instead of the footprint's gives tens of levels.
TEST(PngAreaAverage, EveryPixelIsTheMeanUnderItsFootprint) {
  struct Case {
    const char* name;
    int srcW, srcH, dstW, dstH;
  };
  constexpr Case kCases[] = {{"noise_gray.png", 200, 150, 167, 116},  {"noise_gray.png", 200, 150, 109, 73},
                             {"noise_gray.png", 200, 150, 190, 90},   {"noise_gray.png", 200, 150, 13, 10},
                             {"gradient_rgb.png", 160, 120, 130, 82}, {"gradient_rgb.png", 160, 120, 61, 47}};
  for (const Case& c : kCases) {
    SCOPED_TRACE(std::string(c.name) + " -> " + std::to_string(c.dstW) + "x" + std::to_string(c.dstH));
    Samples src;
    Samples dst;
    ASSERT_TRUE(decodeGray(c.name, c.srcW, c.srcH, src));
    ASSERT_TRUE(decodeGray(c.name, c.dstW, c.dstH, dst));
    double worst = 0;
    double total = 0;
    for (int y = 0; y < c.dstH; ++y) {
      for (int x = 0; x < c.dstW; ++x) {
        const double diff = std::fabs(dst.at(x, y) - exactMean(src, c.dstW, c.dstH, x, y));
        worst = std::max(worst, diff);
        total += diff;
      }
    }
    EXPECT_LT(worst, 2.0);
    EXPECT_LT(total / (c.dstW * c.dstH), 0.3);
  }
}

// An Adam7-interlaced PNG through the converter (decoder review 2026-11-30, C5; it was refused): drawn from its last
// pass, which holds the odd rows, rows 2k and 2k + 1 both showing row 2k + 1. noise_gray_adam7.png holds
// noise_gray.png's pixels: at 1:1 each row is its twin's shown row, and downscaled each pixel is the mean of those rows
// under its footprint, as EveryPixelIsTheMeanUnderItsFootprint asks of a plain picture.
TEST(PngInterlaced, TheConverterDrawsEachOddRowTwice) {
  constexpr int kW = 200;
  constexpr int kH = 150;
  Samples plain;
  Samples interlaced;
  ASSERT_TRUE(decodeGray("noise_gray.png", kW, kH, plain));
  ASSERT_TRUE(decodeGray("noise_gray_adam7.png", kW, kH, interlaced));
  Samples shown = plain;
  for (int y = 0; y < kH; ++y) {
    const int src = (y | 1) < kH ? (y | 1) : y - 1;
    for (int x = 0; x < kW; ++x) shown.px[static_cast<size_t>(y) * kW + x] = plain.at(x, src);
  }
  ASSERT_EQ(shown.px, interlaced.px);

  for (const auto& [dstW, dstH] : {std::pair{109, 73}, std::pair{167, 116}, std::pair{13, 10}}) {
    SCOPED_TRACE(std::to_string(dstW) + "x" + std::to_string(dstH));
    Samples dst;
    ASSERT_TRUE(decodeGray("noise_gray_adam7.png", dstW, dstH, dst));
    double worst = 0;
    double total = 0;
    for (int y = 0; y < dstH; ++y) {
      for (int x = 0; x < dstW; ++x) {
        const double diff = std::fabs(dst.at(x, y) - exactMean(shown, dstW, dstH, x, y));
        worst = std::max(worst, diff);
        total += diff;
      }
    }
    EXPECT_LT(worst, 2.0);
    EXPECT_LT(total / (dstW * dstH), 0.3);
  }
}

}  // namespace
