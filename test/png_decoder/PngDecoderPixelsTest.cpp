// What PngStreamDecoder::nextRow() makes of palette and grayscale samples: the grey each one stands for, its alpha,
// and the grey composited over white. Palette pixels take the entry's luma (r*77 + g*150 + b*29 >> 8) and its tRNS
// alpha (255 past the tRNS entries); an index past the palette takes entry 0's. Grayscale samples scale to 0-255
// (s * 255 / mask) and are transparent where they match the tRNS colour key. Composited: alpha 255 keeps the grey,
// 0 is white, anything between is (v * a + 255 * (255 - a)) / 255.
//
// Every palette and grayscale depth (1, 2, 4, 8), rows 13 pixels wide so each depth ends on a part-filled byte, with
// and without tRNS. The PNGs are built here, stored deflate, so each case says what it holds.
#include <HalStorage.h>
#include <PngStreamDecoder.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kWidth = 13;
constexpr uint32_t kHeight = 3;

uint32_t crc32(const uint8_t* p, const size_t n, uint32_t crc = 0xFFFFFFFFu) {
  for (size_t i = 0; i < n; ++i) {
    crc ^= p[i];
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return crc;
}

void appendBE32(std::vector<uint8_t>& out, const uint32_t v) {
  for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>(v >> s));
}

void appendChunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
  appendBE32(out, static_cast<uint32_t>(data.size()));
  std::vector<uint8_t> body(type, type + 4);
  body.insert(body.end(), data.begin(), data.end());
  out.insert(out.end(), body.begin(), body.end());
  appendBE32(out, ~crc32(body.data(), body.size()));
}

std::vector<uint8_t> zlibStored(const std::vector<uint8_t>& raw) {
  std::vector<uint8_t> z = {0x78, 0x01, 0x01};
  const auto len = static_cast<uint16_t>(raw.size());
  z.insert(z.end(), {static_cast<uint8_t>(len), static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(~len),
                     static_cast<uint8_t>(~len >> 8)});
  z.insert(z.end(), raw.begin(), raw.end());
  uint32_t a = 1, b = 0;
  for (const uint8_t byte : raw) {
    a = (a + byte) % 65521;
    b = (b + a) % 65521;
  }
  appendBE32(z, (b << 16) | a);
  return z;
}

struct Rgb {
  uint8_t r, g, b;
};

// A colour type 0 or 3 PNG of 8 / depth samples a byte, MSB first.
std::vector<uint8_t> buildPng(const uint8_t colorType, const uint8_t depth, const std::vector<std::vector<int>>& rows,
                              const std::vector<Rgb>& palette, const std::vector<uint8_t>& trns) {
  std::vector<uint8_t> png = {137, 80, 78, 71, 13, 10, 26, 10};
  std::vector<uint8_t> ihdr;
  appendBE32(ihdr, kWidth);
  appendBE32(ihdr, static_cast<uint32_t>(rows.size()));
  ihdr.insert(ihdr.end(), {depth, colorType, 0, 0, 0});
  appendChunk(png, "IHDR", ihdr);
  if (!palette.empty()) {
    std::vector<uint8_t> plte;
    for (const Rgb& c : palette) plte.insert(plte.end(), {c.r, c.g, c.b});
    appendChunk(png, "PLTE", plte);
  }
  if (!trns.empty()) appendChunk(png, "tRNS", trns);
  std::vector<uint8_t> raw;
  for (const auto& row : rows) {
    raw.push_back(0);  // filter None
    uint32_t acc = 0;
    int bits = 0;
    for (const int s : row) {
      acc = (acc << depth) | static_cast<uint32_t>(s);
      bits += depth;
      if (bits == 8) {
        raw.push_back(static_cast<uint8_t>(acc));
        acc = 0;
        bits = 0;
      }
    }
    if (bits) raw.push_back(static_cast<uint8_t>(acc << (8 - bits)));
  }
  appendChunk(png, "IDAT", zlibStored(raw));
  appendChunk(png, "IEND", {});
  return png;
}

uint8_t composite(const uint8_t v, const uint8_t a) {
  if (a == 255) return v;
  if (a == 0) return 255;
  return static_cast<uint8_t>((v * a + 255 * (255 - a)) / 255);
}

class PngDecoderPixels : public ::testing::Test {
 protected:
  void SetUp() override {
    path_ = (std::filesystem::temp_directory_path() /
             (std::string("png-pixels-") + ::testing::UnitTest::GetInstance()->current_test_info()->name() + "-" +
              std::to_string(getpid()) + ".png"))
                .string();
  }
  void TearDown() override { std::remove(path_.c_str()); }

  // Every row as nextRow() gives it: composited, and as grey and alpha.
  struct Rows {
    std::vector<std::vector<uint8_t>> composited, gray, alpha;
  };
  Rows decode(const std::vector<uint8_t>& png) {
    FILE* fp = std::fopen(path_.c_str(), "wb");
    std::fwrite(png.data(), 1, png.size(), fp);
    std::fclose(fp);
    Rows out;
    for (const bool withAlpha : {false, true}) {
      FsFile file;
      EXPECT_TRUE(Storage.openFileForRead("TST", path_, file));
      PngStreamDecoder decoder;
      PngStreamDecoder::Info info;
      EXPECT_TRUE(decoder.begin(file, info));
      for (uint32_t y = 0; y < info.height; ++y) {
        std::vector<uint8_t> g(kWidth, 0x5B), a(kWidth, 0x5B);
        EXPECT_TRUE(decoder.nextRow(g.data(), withAlpha ? a.data() : nullptr));
        if (withAlpha) {
          out.gray.push_back(g);
          out.alpha.push_back(a);
        } else {
          out.composited.push_back(g);
        }
      }
      decoder.end();
      file.close();
    }
    return out;
  }

  std::string path_;
};

// Samples running through every value of the depth (and past a short palette), from a different start each row.
std::vector<std::vector<int>> samples(const int depth) {
  const int count = 1 << depth;
  std::vector<std::vector<int>> rows;
  for (uint32_t y = 0; y < kHeight; ++y) {
    std::vector<int> row;
    for (uint32_t x = 0; x < kWidth; ++x) row.push_back(static_cast<int>((x * 7 + y * 5) % count));
    rows.push_back(row);
  }
  return rows;
}

TEST_F(PngDecoderPixels, PaletteSamplesAtEveryDepth) {
  const std::vector<Rgb> colours = {{0, 0, 0},     {255, 255, 255}, {200, 40, 40},  {40, 160, 60},
                                    {50, 70, 200}, {230, 200, 60},  {128, 128, 128}};
  for (const uint8_t depth : {1, 2, 4, 8}) {
    const int count = 1 << depth;
    // A one-entry palette, one shorter than the depth's indexes reach (or as long), and tRNS none, partial, full.
    for (const int entries : {1, std::min(count, 3), std::min(count, 7)}) {
      std::vector<Rgb> palette(colours.begin(), colours.begin() + entries);
      for (const int trnsCount : {0, 1, entries}) {
        SCOPED_TRACE("depth " + std::to_string(depth) + ", " + std::to_string(entries) + " entries, tRNS " +
                     std::to_string(trnsCount));
        std::vector<uint8_t> trns;
        for (int i = 0; i < trnsCount; ++i) trns.push_back(static_cast<uint8_t>(i == 0 ? 0 : 90 + 60 * i));
        const auto rows = samples(depth);
        const Rows got = decode(buildPng(3, depth, rows, palette, trns));
        ASSERT_EQ(got.composited.size(), kHeight);
        for (uint32_t y = 0; y < kHeight; ++y) {
          for (uint32_t x = 0; x < kWidth; ++x) {
            const int index = rows[y][x] < entries ? rows[y][x] : 0;  // past the palette: entry 0
            const Rgb& c = palette[static_cast<size_t>(index)];
            const auto v = static_cast<uint8_t>((c.r * 77 + c.g * 150 + c.b * 29) >> 8);
            const uint8_t a = index < trnsCount ? trns[static_cast<size_t>(index)] : 255;
            EXPECT_EQ(got.gray[y][x], v) << "gray at " << x << "," << y;
            EXPECT_EQ(got.alpha[y][x], a) << "alpha at " << x << "," << y;
            EXPECT_EQ(got.composited[y][x], composite(v, a)) << "composited at " << x << "," << y;
          }
        }
      }
    }
  }
}

TEST_F(PngDecoderPixels, GraySamplesAtEveryDepth) {
  for (const uint8_t depth : {1, 2, 4, 8}) {
    const int mask = (1 << depth) - 1;
    for (const int key : {-1, 0, mask / 2, mask}) {
      SCOPED_TRACE("depth " + std::to_string(depth) + ", colour key " + std::to_string(key));
      std::vector<uint8_t> trns;
      if (key >= 0) trns = {0, static_cast<uint8_t>(key)};
      const auto rows = samples(depth);
      const Rows got = decode(buildPng(0, depth, rows, {}, trns));
      ASSERT_EQ(got.composited.size(), kHeight);
      for (uint32_t y = 0; y < kHeight; ++y) {
        for (uint32_t x = 0; x < kWidth; ++x) {
          const int s = rows[y][x];
          const auto v = static_cast<uint8_t>(s * 255 / mask);
          const uint8_t a = (key >= 0 && s == key) ? 0 : 255;
          EXPECT_EQ(got.gray[y][x], v) << "gray at " << x << "," << y;
          EXPECT_EQ(got.alpha[y][x], a) << "alpha at " << x << "," << y;
          EXPECT_EQ(got.composited[y][x], composite(v, a)) << "composited at " << x << "," << y;
        }
      }
    }
  }
}

}  // namespace
