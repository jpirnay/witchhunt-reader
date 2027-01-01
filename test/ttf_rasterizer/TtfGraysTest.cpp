// The vendored FreeType rasterizer (lib/EpdFont/ttf/third_party/freetype): it renders in the caller's cell
// pool, never on the stack, the pool's size changes nothing but the number of bands, and the outline is the caller's
// own.
#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <utility>
#include <vector>

#include "TtfGrays.h"

namespace {

// An outline of straight-edged contours in 26.6, every point on the curve, which hands its lines out itself.
struct Polygon {
  std::vector<std::vector<FT_Vector>> contours;
  int walks = 0;

  void add(const std::initializer_list<std::pair<long, long>> corners) {
    contours.emplace_back();
    for (const auto& [x, y] : corners) contours.back().push_back({x, y});
  }
  static int walk(void* source, const FT_Outline_Funcs* funcs, void* raster) {
    Polygon& polygon = *static_cast<Polygon*>(source);
    ++polygon.walks;
    for (const std::vector<FT_Vector>& contour : polygon.contours) {
      if (const int error = funcs->move_to(&contour.front(), raster)) return error;
      for (size_t i = 1; i <= contour.size(); ++i) {
        if (const int error = funcs->line_to(&contour[i % contour.size()], raster)) return error;
      }
    }
    return 0;
  }
};

// Coverage per pixel, top row first, from the spans ftgrays emits (it counts rows from the bottom).
struct Image {
  int width;
  int height;
  std::vector<int> coverage;
};

void accumulate(const int y, const int count, const FT_Span* spans, void* user) {
  auto* image = static_cast<Image*>(user);
  for (int i = 0; i < count; ++i) {
    for (int x = spans[i].x; x < spans[i].x + spans[i].len; ++x) {
      image->coverage[(image->height - 1 - y) * image->width + x] += spans[i].coverage;
    }
  }
}

int render(Polygon& polygon, Image* image, unsigned char* pool, const unsigned long poolBytes) {
  image->coverage.assign(static_cast<size_t>(image->width * image->height), 0);
  const FT_Outline outline{};  // its flags alone are read
  FT_Raster_Params params{};
  params.source = &outline;
  params.flags = FT_RASTER_FLAG_AA | FT_RASTER_FLAG_DIRECT | FT_RASTER_FLAG_CLIP;
  params.gray_spans = accumulate;
  params.user = image;
  params.clip_box.xMax = image->width;
  params.clip_box.yMax = image->height;
  FT_Raster raster = nullptr;
  ttf_grays_raster.raster_new(nullptr, &raster);
  ttf_grays_raster.raster_reset(raster, pool, poolBytes);
  TTF_Grays_Walk walk{Polygon::walk, &polygon};
  ttf_grays_raster.raster_set_mode(raster, TTF_GRAYS_WALK, &walk);
  return ttf_grays_raster.raster_render(raster, &params);
}

// A diamond 60 px across with a diamond hole: enough edge cells to need several bands in a 2 KB pool.
Polygon diamond() {
  Polygon polygon;
  polygon.add({{32 * 64, 2 * 64}, {62 * 64, 32 * 64}, {32 * 64, 62 * 64}, {2 * 64, 32 * 64}});
  polygon.add({{32 * 64, 22 * 64}, {22 * 64, 32 * 64}, {32 * 64, 42 * 64}, {42 * 64, 32 * 64}});  // reversed
  return polygon;
}

}  // namespace

TEST(TtfGrays, RendersInTheCallersPool) {
  Polygon square;
  square.add({{0, 0}, {256, 0}, {256, 256}, {0, 256}});  // 4 x 4 px
  alignas(8) unsigned char pool[4096];
  std::memset(pool, 0xA5, sizeof pool);
  Image image{4, 4, {}};
  ASSERT_EQ(0, render(square, &image, pool, sizeof pool));
  for (const int c : image.coverage) EXPECT_EQ(255, c);
  bool used = false;
  for (const unsigned char byte : pool) used |= byte != 0xA5;
  EXPECT_TRUE(used);
}

TEST(TtfGrays, WithoutAPoolNothingIsRendered) {
  Polygon square;
  square.add({{0, 0}, {256, 0}, {256, 256}, {0, 256}});
  Image image{4, 4, {}};
  EXPECT_NE(0, render(square, &image, nullptr, 0));
  alignas(8) unsigned char small[1024];
  EXPECT_NE(0, render(square, &image, small, sizeof small));  // under the 2 KB minimum
  for (const int c : image.coverage) EXPECT_EQ(0, c);
}

TEST(TtfGrays, ThePoolSizeChangesOnlyTheBands) {
  Polygon shape = diamond();
  alignas(8) static unsigned char pool[16384];
  Image small{64, 64, {}};
  Image large{64, 64, {}};
  ASSERT_EQ(0, render(shape, &small, pool, 2048));
  EXPECT_GT(shape.walks, 1);  // once for each band
  shape.walks = 0;
  ASSERT_EQ(0, render(shape, &large, pool, sizeof pool));
  EXPECT_EQ(1, shape.walks);
  EXPECT_EQ(large.coverage, small.coverage);
  int inked = 0;
  for (const int c : large.coverage) inked += c > 0;
  EXPECT_GT(inked, 1500);  // 2 * 30^2 less the hole's 2 * 10^2, plus the edges
}

TEST(TtfGrays, APoolPastWhatACellsOffsetReachesIsUsedAsFar) {
  // A cell names the next by a 16-bit offset into the pool: what lies past 64 KB is left alone. The picture is as wide
  // and as high as a glyph can be, with a cell in every column of its edges.
  Polygon shape;
  shape.add({{1, 1}, {255 * 64 - 1, 77}, {255 * 64 - 9, 255 * 64 - 1}, {13, 255 * 64 - 50}});
  shape.add({{127 * 64, 20 * 64}, {20 * 64, 127 * 64}, {127 * 64, 234 * 64}, {234 * 64, 127 * 64}});
  std::vector<uint64_t> block(100000 / 8, 0xA5A5A5A5A5A5A5A5);
  auto* const pool = reinterpret_cast<unsigned char*>(block.data());
  Image small{255, 255, {}};
  Image large{255, 255, {}};
  ASSERT_EQ(0, render(shape, &large, pool, 100000));
  for (size_t i = 65536 / 8; i < block.size(); ++i) ASSERT_EQ(0xA5A5A5A5A5A5A5A5, block[i]) << i;
  ASSERT_EQ(0, render(shape, &small, pool, 2048));
  EXPECT_EQ(large.coverage, small.coverage);
}

TEST(TtfGrays, WithoutAWalkNothingIsRendered) {
  alignas(8) unsigned char pool[2048];
  const FT_Outline outline{};
  Image image{4, 4, std::vector<int>(16)};
  FT_Raster_Params params{};
  params.source = &outline;
  params.flags = FT_RASTER_FLAG_AA | FT_RASTER_FLAG_DIRECT | FT_RASTER_FLAG_CLIP;
  params.gray_spans = accumulate;
  params.user = &image;
  params.clip_box.xMax = params.clip_box.yMax = 4;
  FT_Raster raster = nullptr;
  ttf_grays_raster.raster_new(nullptr, &raster);
  ttf_grays_raster.raster_reset(raster, pool, sizeof pool);
  EXPECT_NE(0, ttf_grays_raster.raster_render(raster, &params));
}
