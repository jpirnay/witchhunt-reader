// A JPEG downscale (the residual after the DCT step, below 1) is an area average: each output pixel the coverage-
// weighted mean of the source pixels under its footprint, across the edges of the decoder's blocks and rows of blocks
// (AreaCarry). These tests read both through the native gray sink (RenderConfig::gray8), which takes the resampled
// sample with no dither: the source as the decoder hands it over (a decode at its own size, 1:1), and the downscale.
// Each output pixel is held to the exact mean, worked out here in floating point from the footprint the converter
// uses (16.16 source coordinates). Rounding to a level alone puts the mean difference at 0.25. Beyond that the
// converter weighs in 8.8 per axis, truncating the partial source pixels at a footprint's edges, and a pixel straddling
// two rows of blocks takes the first row's share as a rounded mean: on these pictures that moves the worst pixel 1.51
// levels off and the mean difference to 0.21-0.27. A wrong tap (a neighbour's column) gives 130-230 and 8-15.
//
// The pictures fit the stub's screen at 1:1 in this orientation (480 x 480): the source is read from there.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "Epub/converters/DirectPixelWriter.h"
#include "Epub/converters/JpegToFramebufferConverter.h"
#include "GfxRenderer.h"

namespace {

// The stub's panel: 480 x 800, one byte a pixel on the canvas.
constexpr int kPanelW = 480;
constexpr int kPanelH = 800;

struct Samples {
  int width{0};
  int height{0};
  std::vector<uint8_t> px;
  uint8_t at(const int x, const int y) const { return px[static_cast<size_t>(y) * width + x]; }
};

// The gray samples of a decode into a width x height box at the panel's corner.
bool decodeGray(const std::string& name, const int width, const int height, Samples& out) {
  // Past 480 in either direction the stub's screen ends and the canvas keeps what it held: no sample to read.
  if (width > kPanelW || height > kPanelW) {
    ADD_FAILURE() << "a " << width << "x" << height << " box does not fit the stub's screen";
    return false;
  }
  GfxRenderer renderer;
  // Landscape counter-clockwise is the identity transform on the stub's panel.
  renderer.setOrientation(GfxRenderer::LandscapeCounterClockwise);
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
  JpegToFramebufferConverter converter;
  if (!converter.decodeToFramebuffer(std::string(JPEG_FIXTURE_DIR "/") + name, renderer, config)) return false;
  out.width = width;
  out.height = height;
  out.px.resize(static_cast<size_t>(width) * height);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x)
      out.px[static_cast<size_t>(y) * width + x] = canvas[static_cast<size_t>(y) * kPanelW + x];
  }
  return true;
}

// The exact coverage-weighted mean under dst pixel (d, r), its footprint in the converter's 16.16 source coordinates.
double exactMean(const Samples& src, const int dstW, const int dstH, const int d, const int r) {
  const int64_t invX = (static_cast<int64_t>(src.width) << 16) / dstW;
  const int64_t invY = (static_cast<int64_t>(src.height) << 16) / dstH;
  const double x0 = static_cast<double>(d * invX) / 65536.0;
  const double x1 = static_cast<double>((d + 1) * invX) / 65536.0;
  const double y0 = static_cast<double>(r * invY) / 65536.0;
  const double y1 = static_cast<double>((r + 1) * invY) / 65536.0;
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

struct Case {
  const char* name;
  int srcW;  // the source as the decoder hands it over: the file's size, or half of it at the DCT's 1/2
  int srcH;
  int dstW;
  int dstH;
};

// Baseline 4:2:0 (16-row MCUs) and gray (8-row), progressive bands, a tall strip, unequal axes, and a residual after
// the DCT's 1/2 step.
constexpr Case kCases[] = {{"prog_full_420_base.jpg", 203, 141, 167, 116},
                           {"prog_full_420_base.jpg", 203, 141, 150, 104},
                           {"prog_full_420_base.jpg", 203, 141, 109, 73},
                           {"prog_full_420_base.jpg", 203, 141, 190, 90},
                           {"busy_gray.jpg", 64, 48, 53, 40},
                           {"busy_gray.jpg", 64, 48, 35, 26},
                           {"odd_420.jpg", 35, 53, 29, 43},
                           {"thin_hlines_gray.jpg", 16, 300, 13, 246},
                           {"prog_full_gray.jpg", 157, 99, 130, 82},
                           {"prog_noisy_420_index.jpg", 400, 300, 333, 250},
                           {"prog_noisy_420_index.jpg", 200, 150, 160, 120}};

TEST(JpegAreaAverage, EveryPixelIsTheMeanUnderItsFootprint) {
  for (const Case& c : kCases) {
    SCOPED_TRACE(std::string(c.name) + " " + std::to_string(c.srcW) + "x" + std::to_string(c.srcH) + " -> " +
                 std::to_string(c.dstW) + "x" + std::to_string(c.dstH));
    Samples src;
    Samples dst;
    ASSERT_TRUE(decodeGray(c.name, c.srcW, c.srcH, src));
    ASSERT_TRUE(decodeGray(c.name, c.dstW, c.dstH, dst));
    double worst = 0;
    double total = 0;
    int worstX = 0;
    int worstY = 0;
    for (int y = 0; y < c.dstH; ++y) {
      for (int x = 0; x < c.dstW; ++x) {
        const double diff = std::fabs(dst.at(x, y) - exactMean(src, c.dstW, c.dstH, x, y));
        total += diff;
        if (diff > worst) {
          worst = diff;
          worstX = x;
          worstY = y;
        }
      }
    }
    EXPECT_LT(worst, 2.0) << "at " << worstX << "," << worstY;
    EXPECT_LT(total / (c.dstW * c.dstH), 0.3) << "mean difference per pixel";
  }
}

}  // namespace
