// A baseline JPEG's rows of MCUs gathered into one full-width block (JpegContext::mcuRowStrip)
// must draw what the block-by-block path draws, up to the rounding the strip saves. A dst pixel at
// a block corner took its share of the next MCU row from the blocks on either side, each as a
// rounded mean (AreaCarry::add); in a strip that is one exact sum. The bilinear upscale clamped at
// every block's edge; a strip has no edges inside its row. On these fixtures that moves two pixels
// of a picture by one level. The Atkinson rendition passes such a step on through its diffusion,
// so it is held to its share of black instead.
//
// Each case decodes once with the strip and once with a heap too small for it (the old path).
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Epub/converters/JpegToFramebufferConverter.h"
#include "GfxRenderer.h"
#include "esp_heap_caps.h"  // HostFreeHeap
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

struct Case {
  const char* name;
  int width;
  int height;
};

// Residual downscales over block edges (area average), the 1/2..1/8 DCT scales, an upscale, 4:2:0 and gray.
constexpr Case kCases[] = {
    {"thin_lines_gray.jpg", 420, 22},  {"thin_hlines_gray.jpg", 22, 420}, {"contrast_420.jpg", 60, 40},
    {"contrast_420.jpg", 96, 64},      {"contrast_420.jpg", 13, 9},       {"odd_420.jpg", 35, 53},
    {"odd_420.jpg", 70, 106},          {"busy_gray.jpg", 48, 36},         {"prog_full_420_base.jpg", 150, 104},
    {"prog_full_420_base.jpg", 50, 35}};

constexpr size_t kHeader = 6;  // .pxc: magic, width, height

// 2-bit levels of a .pxc, row by row.
std::vector<uint8_t> levels(const std::vector<uint8_t>& pxc, const int width, const int height) {
  std::vector<uint8_t> out;
  const int bytesPerRow = (width + 3) / 4;
  if (pxc.size() != kHeader + static_cast<size_t>(bytesPerRow) * height) return out;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      out.push_back((pxc[kHeader + static_cast<size_t>(y) * bytesPerRow + x / 4] >> (6 - 2 * (x % 4))) & 3);
    }
  }
  return out;
}

struct JpegMcuRowStripFixture : testing::Test {
  fs::path work;
  GfxRenderer renderer;

  void SetUp() override {
    work = hostTempDir() / (std::string("jpg_strip_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  std::vector<uint8_t> read(const fs::path& path) const {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  }

  struct Caches {
    std::vector<uint8_t> primary;    // levels
    std::vector<uint8_t> companion;  // levels; empty unless asked
  };

  // `bw`: the reader's pair, the B/W rendition (dither band, Atkinson) with its 4-level Bayer companion.
  // Otherwise plain 4-level quantization. `blocks`: with a heap too small for the strip.
  Caches decode(const Case& c, const bool bw, const bool blocks) {
    RenderConfig config;
    config.x = 0;
    config.y = 0;
    config.maxWidth = c.width;
    config.maxHeight = c.height;
    config.useExactDimensions = true;
    config.useDithering = bw;
    config.monochromeOutput = bw;
    const std::string tag = blocks ? "blocks" : "strip";
    config.cachePath = (work / (tag + ".pxc")).string();
    if (bw) config.companionCachePath = (work / (tag + ".grey.pxc")).string();
    JpegToFramebufferConverter converter;
    bool ok = false;
    if (blocks) {
      const HostFreeHeap tight(16 * 1024);  // under the strip's headroom: the block-by-block path
      ok = converter.decodeToFramebuffer(std::string(JPEG_FIXTURE_DIR "/") + c.name, renderer, config);
    } else {
      ok = converter.decodeToFramebuffer(std::string(JPEG_FIXTURE_DIR "/") + c.name, renderer, config);
    }
    EXPECT_TRUE(ok);
    Caches out;
    out.primary = levels(read(config.cachePath), c.width, c.height);
    if (bw) out.companion = levels(read(config.companionCachePath), c.width, c.height);
    return out;
  }
};

// Pixels whose level differs, and the largest difference.
struct Diff {
  int pixels = 0;
  int maxLevels = 0;
};
Diff diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  Diff d;
  for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
    if (a[i] == b[i]) continue;
    ++d.pixels;
    d.maxLevels = std::max(d.maxLevels, std::abs(a[i] - b[i]));
  }
  return d;
}

double blackShare(const std::vector<uint8_t>& l) {
  return l.empty() ? 0 : static_cast<double>(std::count(l.begin(), l.end(), 0)) / static_cast<double>(l.size());
}

// A stateless rendition may move a few pixels by one level, never more.
void expectNearlyTheSame(const std::vector<uint8_t>& strip, const std::vector<uint8_t>& blocks) {
  ASSERT_FALSE(strip.empty());
  ASSERT_EQ(strip.size(), blocks.size());
  const Diff d = diff(strip, blocks);
  EXPECT_LE(d.maxLevels, 1);
  EXPECT_LE(d.pixels, std::max<int>(4, static_cast<int>(strip.size() / 500)));
}

TEST_F(JpegMcuRowStripFixture, PlainQuantizationIsTheBlocksUpToRounding) {
  for (const Case& c : kCases) {
    SCOPED_TRACE(std::string(c.name) + " at " + std::to_string(c.width) + "x" + std::to_string(c.height));
    expectNearlyTheSame(decode(c, false, false).primary, decode(c, false, true).primary);
  }
}

TEST_F(JpegMcuRowStripFixture, TheReadersPairIsTheBlocksUpToRounding) {
  for (const Case& c : kCases) {
    SCOPED_TRACE(std::string(c.name) + " at " + std::to_string(c.width) + "x" + std::to_string(c.height));
    const Caches strip = decode(c, true, false);
    const Caches blocks = decode(c, true, true);
    expectNearlyTheSame(strip.companion, blocks.companion);
    ASSERT_EQ(strip.primary.size(), blocks.primary.size());
    EXPECT_NEAR(blackShare(strip.primary), blackShare(blocks.primary), 0.01) << "the B/W rendition's darkness";
  }
}

}  // namespace
