// The 1-bit fast path of GfxRenderer::drawBitmap1Bit reads rows in batches and expands them
// through a per-image table instead of readNextRow()'s per-pixel conversion. Drawing must not
// change by a single pixel, so this holds the two to the same bytes on every shape of 1-bit BMP
// the card can hold: widths that do and do not fill whole bytes, both row orders, and palettes
// that are not plain black and white.

#include <ImageOps.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "Bitmap.h"
#include "PackedPlaneTiles.h"
#include "RowWindow.h"

namespace {

void putLE16(std::vector<uint8_t>& out, const uint16_t v) {
  out.push_back(static_cast<uint8_t>(v));
  out.push_back(static_cast<uint8_t>(v >> 8));
}

void putLE32(std::vector<uint8_t>& out, const uint32_t v) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

// A 1-bit BMP with a two-entry palette (B, G, R, 0 each), random pixels, rows padded to 4 bytes.
// `dibSize` 108 or 124 writes a V4/V5 header, as GIMP and ImageMagick do: the 40 bytes of the
// original header, then masks and a colour-space tag that must not be read as the palette.
std::string writeOneBitBmp(const std::string& name, const int width, const int height, const bool topDown,
                           const uint8_t palette0, const uint8_t palette1, const uint32_t seed,
                           const uint32_t dibSize = 40) {
  const int rowBytes = ((width + 31) / 32) * 4;
  const uint32_t pixelOffset = 14 + dibSize + 8;
  std::vector<uint8_t> out;
  out.push_back('B');
  out.push_back('M');
  putLE32(out, pixelOffset + static_cast<uint32_t>(rowBytes * height));
  putLE32(out, 0);
  putLE32(out, pixelOffset);
  putLE32(out, dibSize);
  putLE32(out, static_cast<uint32_t>(width));
  putLE32(out, static_cast<uint32_t>(topDown ? -height : height));
  putLE16(out, 1);
  putLE16(out, 1);
  putLE32(out, 0);
  putLE32(out, static_cast<uint32_t>(rowBytes * height));
  putLE32(out, 2835);
  putLE32(out, 2835);
  putLE32(out, 2);
  putLE32(out, 2);
  if (dibSize > 40) {
    for (const uint32_t mask : {0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u}) putLE32(out, mask);
    putLE32(out, 0x73524742);  // 'sRGB'
    while (out.size() < 14 + dibSize) out.push_back(0x7F);
  }
  for (const uint8_t gray : {palette0, palette1}) {
    out.push_back(gray);
    out.push_back(gray);
    out.push_back(gray);
    out.push_back(0);
  }
  std::mt19937 rng(seed);
  for (int i = 0; i < rowBytes * height; ++i) out.push_back(static_cast<uint8_t>(rng()));

  const std::string path = (std::filesystem::temp_directory_path() / name).string();
  FILE* f = std::fopen(path.c_str(), "wb");
  std::fwrite(out.data(), 1, out.size(), f);
  std::fclose(f);
  return path;
}

// Every row both ways, compared over the bytes readNextRow() writes.
void expectSameRows(const std::string& path, const int batchRows) {
  FsFile a;
  FsFile b;
  ASSERT_TRUE(Storage.openFileForRead("T", path, a));
  ASSERT_TRUE(Storage.openFileForRead("T", path, b));
  Bitmap perPixel(a);
  Bitmap batched(b);
  ASSERT_EQ(perPixel.parseHeaders(), BmpReaderError::Ok);
  ASSERT_EQ(batched.parseHeaders(), BmpReaderError::Ok);
  ASSERT_TRUE(batched.is1Bit());

  const int width = batched.getWidth();
  const int height = batched.getHeight();
  const int rowBytes = batched.getRowBytes();
  const int packed = (width + 3) / 4;
  std::vector<uint8_t> expected(2 * ((width + 7) / 8), 0);
  std::vector<uint8_t> scratch(rowBytes);
  std::vector<uint8_t> actual(2 * ((width + 7) / 8), 0);
  std::vector<uint8_t> raw(static_cast<size_t>(batchRows) * rowBytes);
  uint16_t table[256];
  batched.oneBitExpansion(table);

  for (int y = 0; y < height; y += batchRows) {
    const int rows = std::min(batchRows, height - y);
    ASSERT_EQ(batched.readRawRows(raw.data(), rows), BmpReaderError::Ok);
    for (int r = 0; r < rows; ++r) {
      ASSERT_EQ(perPixel.readNextRow(expected.data(), scratch.data()), BmpReaderError::Ok);
      Bitmap::expandOneBitRow(table, raw.data() + static_cast<size_t>(r) * rowBytes, actual.data(), width);
      for (int i = 0; i < packed; ++i) {
        ASSERT_EQ(actual[i], expected[i]) << path << " row " << (y + r) << " byte " << i;
      }
    }
  }
}

}  // namespace

TEST(BitmapRows, OneBitExpansionMatchesReadNextRowAtEveryWidth) {
  for (int width = 1; width <= 40; ++width) {
    const auto path = writeOneBitBmp("bmp_rows_w" + std::to_string(width) + ".bmp", width, 7, false, 0, 255, width);
    expectSameRows(path, 3);
  }
}

TEST(BitmapRows, OneBitExpansionMatchesForGridSizedCovers) {
  for (const auto& [w, h] : {std::pair{160, 240}, std::pair{196, 196}, std::pair{154, 210}, std::pair{340, 540}}) {
    const auto path = writeOneBitBmp("bmp_rows_cover.bmp", w, h, false, 0, 255, static_cast<uint32_t>(w * h));
    expectSameRows(path, 2048 / (((w + 31) / 32) * 4));  // the renderer's batch
  }
}

TEST(BitmapRows, OneBitExpansionMatchesTopDownRows) {
  const auto path = writeOneBitBmp("bmp_rows_topdown.bmp", 37, 11, true, 0, 255, 99);
  expectSameRows(path, 4);
}

// The table comes from the palette, not from an assumption that index 0 is black.
TEST(BitmapRows, OneBitExpansionMatchesInvertedAndGrayPalettes) {
  expectSameRows(writeOneBitBmp("bmp_rows_inverted.bmp", 29, 9, false, 255, 0, 5), 2);
  expectSameRows(writeOneBitBmp("bmp_rows_gray.bmp", 29, 9, false, 90, 180, 6), 5);
  expectSameRows(writeOneBitBmp("bmp_rows_same.bmp", 29, 9, false, 128, 128, 7), 9);
}

TEST(BitmapRows, BatchOfOneMatchesToo) {
  expectSameRows(writeOneBitBmp("bmp_rows_one.bmp", 17, 5, false, 0, 255, 8), 1);
}

TEST(BitmapRows, ReadingPastTheLastRowFails) {
  const auto path = writeOneBitBmp("bmp_rows_short.bmp", 16, 4, false, 0, 255, 9);
  FsFile f;
  ASSERT_TRUE(Storage.openFileForRead("T", path, f));
  Bitmap bmp(f);
  ASSERT_EQ(bmp.parseHeaders(), BmpReaderError::Ok);
  std::vector<uint8_t> raw(static_cast<size_t>(5) * bmp.getRowBytes());
  EXPECT_EQ(bmp.readRawRows(raw.data(), 5), BmpReaderError::ShortReadRow);
}

// The palette is read after the whole DIB header. With a V4 or V5 header it used to be read from
// byte 54, inside the masks, so the black and white of a GIMP export came out as two greys.
TEST(BitmapRows, ExtendedHeadersReadThePaletteAfterTheHeader) {
  for (const uint32_t dibSize : {108u, 124u}) {
    const auto plainPath = writeOneBitBmp("bmp_hdr_40.bmp", 21, 3, false, 0, 255, 11);
    const auto extPath =
        writeOneBitBmp("bmp_hdr_" + std::to_string(dibSize) + ".bmp", 21, 3, false, 0, 255, 11, dibSize);
    FsFile a;
    FsFile b;
    ASSERT_TRUE(Storage.openFileForRead("T", plainPath, a));
    ASSERT_TRUE(Storage.openFileForRead("T", extPath, b));
    Bitmap plain(a);
    Bitmap extended(b);
    ASSERT_EQ(plain.parseHeaders(), BmpReaderError::Ok);
    ASSERT_EQ(extended.parseHeaders(), BmpReaderError::Ok) << dibSize;
    uint16_t want[256];
    uint16_t got[256];
    plain.oneBitExpansion(want);
    extended.oneBitExpansion(got);
    for (int i = 0; i < 256; ++i) ASSERT_EQ(got[i], want[i]) << dibSize << " byte " << i;
    expectSameRows(extPath, 2);
  }
}

// A file cut off inside its palette is refused rather than drawn with whatever was read.
TEST(BitmapRows, PaletteCutShortIsRefused) {
  const auto path = writeOneBitBmp("bmp_hdr_cut_src.bmp", 16, 2, false, 0, 255, 12);
  std::vector<uint8_t> bytes(14 + 40 + 6);
  FILE* in = std::fopen(path.c_str(), "rb");
  ASSERT_EQ(std::fread(bytes.data(), 1, bytes.size(), in), bytes.size());
  std::fclose(in);
  const std::string cut = (std::filesystem::temp_directory_path() / "bmp_hdr_cut.bmp").string();
  FILE* out = std::fopen(cut.c_str(), "wb");
  std::fwrite(bytes.data(), 1, bytes.size(), out);
  std::fclose(out);

  FsFile f;
  ASSERT_TRUE(Storage.openFileForRead("T", cut, f));
  Bitmap bmp(f);
  EXPECT_EQ(bmp.parseHeaders(), BmpReaderError::FileInvalid);
}

namespace {

std::string writeTwoBitBmp(const std::string& name, const int width, const int height,
                           const std::array<uint8_t, 4>& palette, const uint32_t seed) {
  const int rowBytes = ((width * 2 + 31) / 32) * 4;
  const uint32_t pixelOffset = 14 + 40 + 16;
  std::vector<uint8_t> out;
  out.push_back('B');
  out.push_back('M');
  putLE32(out, pixelOffset + static_cast<uint32_t>(rowBytes * height));
  putLE32(out, 0);
  putLE32(out, pixelOffset);
  putLE32(out, 40);
  putLE32(out, static_cast<uint32_t>(width));
  putLE32(out, static_cast<uint32_t>(-height));
  putLE16(out, 1);
  putLE16(out, 2);
  putLE32(out, 0);
  putLE32(out, static_cast<uint32_t>(rowBytes * height));
  putLE32(out, 2835);
  putLE32(out, 2835);
  putLE32(out, 4);
  putLE32(out, 4);
  for (const uint8_t gray : palette) {
    out.push_back(gray);
    out.push_back(gray);
    out.push_back(gray);
    out.push_back(0);
  }
  std::mt19937 rng(seed);
  for (int i = 0; i < rowBytes * height; ++i) out.push_back(static_cast<uint8_t>(rng()));
  const std::string path = (std::filesystem::temp_directory_path() / name).string();
  FILE* f = std::fopen(path.c_str(), "wb");
  std::fwrite(out.data(), 1, out.size(), f);
  std::fclose(f);
  return path;
}

std::string write24BitBmp(const std::string& name, const int width, const int height, const uint32_t seed) {
  const int rowBytes = ((width * 3 + 3) / 4) * 4;
  const uint32_t pixelOffset = 14 + 40;
  std::vector<uint8_t> out;
  out.push_back('B');
  out.push_back('M');
  putLE32(out, pixelOffset + static_cast<uint32_t>(rowBytes * height));
  putLE32(out, 0);
  putLE32(out, pixelOffset);
  putLE32(out, 40);
  putLE32(out, static_cast<uint32_t>(width));
  putLE32(out, static_cast<uint32_t>(-height));
  putLE16(out, 1);
  putLE16(out, 24);
  putLE32(out, 0);
  putLE32(out, static_cast<uint32_t>(rowBytes * height));
  putLE32(out, 2835);
  putLE32(out, 2835);
  putLE32(out, 0);
  putLE32(out, 0);
  std::mt19937 rng(seed);
  for (int i = 0; i < rowBytes * height; ++i) out.push_back(static_cast<uint8_t>(rng()));
  const std::string path = (std::filesystem::temp_directory_path() / name).string();
  FILE* f = std::fopen(path.c_str(), "wb");
  std::fwrite(out.data(), 1, out.size(), f);
  std::fclose(f);
  return path;
}

}  // namespace

TEST(BitmapRows, RowWindowServesRowsAcrossRefillsLeftoversAndInvalidate) {
  std::vector<uint8_t> stream(10 * 7);
  for (size_t i = 0; i < stream.size(); ++i) stream[i] = static_cast<uint8_t>(i * 13 + 5);

  size_t cursor = 0;
  int reads = 0;
  auto reader = [&](uint8_t* dst, const size_t want) -> int {
    ++reads;
    const size_t avail = stream.size() - cursor;
    const size_t n = want < avail ? want : avail;
    if (n > 0) memcpy(dst, stream.data() + cursor, n);
    cursor += n;
    return static_cast<int>(n);
  };

  RowWindow win;
  // Capacity 17 is not a multiple of rowBytes=7, exercising leftover memmove across refills.
  ASSERT_TRUE(win.allocate(17));
  uint8_t row[7];
  for (size_t r = 0; r < 10; ++r) {
    ASSERT_TRUE(win.serveRow(row, 7, reader)) << r;
    for (size_t c = 0; c < 7; ++c) ASSERT_EQ(row[c], stream[r * 7 + c]) << r << "," << c;
  }
  EXPECT_LT(reads, 10);
  EXPECT_FALSE(win.serveRow(row, 7, reader));

  // Seek back to row 3 and invalidate: window must serve from the new file position.
  cursor = 3 * 7;
  win.invalidate();
  ASSERT_TRUE(win.serveRow(row, 7, reader));
  for (size_t c = 0; c < 7; ++c) ASSERT_EQ(row[c], stream[3 * 7 + c]) << c;
}

TEST(BitmapRows, ParseHeadersResetsDitherersWhenBitmapReused) {
  const auto narrow = write24BitBmp("bmp_reparse_narrow.bmp", 16, 4, 101);
  const auto wide = write24BitBmp("bmp_reparse_wide.bmp", 48, 4, 202);

  // First parse a narrow dithered 24bpp image, then reopen the same FsFile on a wider image
  // and re-parse with the same Bitmap instance. Without #4653, the stale 16-px ditherer overflows.
  FsFile reusedFile;
  ASSERT_TRUE(Storage.openFileForRead("T", narrow, reusedFile));
  Bitmap reused(reusedFile, /*dithering=*/true);
  ASSERT_EQ(reused.parseHeaders(), BmpReaderError::Ok);
  std::vector<uint8_t> out((reused.getWidth() + 3) / 4);
  std::vector<uint8_t> scratch(reused.getRowBytes());
  ASSERT_EQ(reused.readNextRow(out.data(), scratch.data()), BmpReaderError::Ok);
  reusedFile.close();

  ASSERT_TRUE(Storage.openFileForRead("T", wide, reusedFile));
  ASSERT_EQ(reused.parseHeaders(), BmpReaderError::Ok);

  FsFile freshFile;
  ASSERT_TRUE(Storage.openFileForRead("T", wide, freshFile));
  Bitmap fresh(freshFile, /*dithering=*/true);
  ASSERT_EQ(fresh.parseHeaders(), BmpReaderError::Ok);

  std::vector<uint8_t> outReused((wide.empty() ? 0 : reused.getWidth() + 3) / 4);
  std::vector<uint8_t> outFresh((fresh.getWidth() + 3) / 4);
  std::vector<uint8_t> scratchA(reused.getRowBytes());
  std::vector<uint8_t> scratchB(fresh.getRowBytes());
  for (int y = 0; y < fresh.getHeight(); ++y) {
    ASSERT_EQ(reused.readNextRow(outReused.data(), scratchA.data()), BmpReaderError::Ok);
    ASSERT_EQ(fresh.readNextRow(outFresh.data(), scratchB.data()), BmpReaderError::Ok);
    EXPECT_EQ(outReused, outFresh) << "row " << y;
  }
}

TEST(BitmapRows, TwoBitIdentityFastPathMatchesPerPixelAndRewind) {
  const std::array<uint8_t, 4> identityPal = {0, 85, 170, 255};
  const std::array<uint8_t, 4> reversedPal = {255, 170, 85, 0};

  for (int width = 1; width <= 40; ++width) {
    const auto path = writeTwoBitBmp("bmp_2bpp_id_w" + std::to_string(width) + ".bmp", width, 5, identityPal, width);
    FsFile f;
    ASSERT_TRUE(Storage.openFileForRead("T", path, f));
    Bitmap bmp(f);
    ASSERT_EQ(bmp.parseHeaders(), BmpReaderError::Ok);
    const int packed = (width + 3) / 4;
    std::vector<uint8_t> fastOut(packed, 0xAA);
    std::vector<uint8_t> slowOut(packed, 0xAA);
    std::vector<uint8_t> gray8(width, 0);
    std::vector<uint8_t> raw(bmp.getRowBytes());

    // Passing gray8Row forces the per-pixel path; compare byte-for-byte with fast path after rewind.
    std::vector<std::vector<uint8_t>> fastRows(5, std::vector<uint8_t>(packed));
    for (int y = 0; y < 5; ++y) {
      ASSERT_EQ(bmp.readNextRow(fastOut.data(), raw.data()), BmpReaderError::Ok);
      fastRows[y] = fastOut;
    }
    uint32_t fp = 0;
    ASSERT_TRUE(bmp.renditionFingerprint(fp));
    ASSERT_EQ(bmp.rewindToData(), BmpReaderError::Ok);
    for (int y = 0; y < 5; ++y) {
      ASSERT_EQ(bmp.readNextRow(slowOut.data(), raw.data(), gray8.data()), BmpReaderError::Ok);
      ASSERT_EQ(fastRows[y], slowOut) << "width=" << width << " row=" << y;
    }
  }

  // Non-identity palette must NOT take the memcpy shortcut.
  const auto revPath = writeTwoBitBmp("bmp_2bpp_rev.bmp", 17, 3, reversedPal, 77);
  FsFile f;
  ASSERT_TRUE(Storage.openFileForRead("T", revPath, f));
  Bitmap bmp(f);
  ASSERT_EQ(bmp.parseHeaders(), BmpReaderError::Ok);
  std::vector<uint8_t> out((17 + 3) / 4), outWithGray((17 + 3) / 4), gray(17), raw(bmp.getRowBytes());
  ASSERT_EQ(bmp.readNextRow(out.data(), raw.data()), BmpReaderError::Ok);
  ASSERT_EQ(bmp.rewindToData(), BmpReaderError::Ok);
  ASSERT_EQ(bmp.readNextRow(outWithGray.data(), raw.data(), gray.data()), BmpReaderError::Ok);
  EXPECT_EQ(out, outWithGray);
}

TEST(BitmapRows, ImageOpsPackedTileAndRgb24MatchReference) {
  std::mt19937 rng(4575);
  // Test packed2BitTile8x8ToPlanes against packed_plane::drawByteColumn for all 6 Ops.
  uint8_t rowData[8][4];
  const uint8_t* rows[8];
  for (int r = 0; r < 8; ++r) {
    for (int c = 0; c < 4; ++c) rowData[r][c] = static_cast<uint8_t>(rng());
    rows[r] = rowData[r];
  }
  uint8_t planes[16];
  imageops::packed2BitTile8x8ToPlanes(rows, planes);

  const packed_plane::Op ops[] = {packed_plane::Op::BlackUnlessWhite, packed_plane::Op::BlackWhereWhite,
                                  packed_plane::Op::SetDarkGray,      packed_plane::Op::SetAnyGray,
                                  packed_plane::Op::WriteLowBit,      packed_plane::Op::WriteHighBit};
  for (const packed_plane::Op op : ops) {
    uint8_t fbRef[8];
    uint8_t fbOps[8];
    for (int k = 0; k < 8; ++k) fbRef[k] = fbOps[k] = static_cast<uint8_t>(rng());
    packed_plane::drawByteColumn(rows, 4, 0, 8, fbRef, 1, op);
    for (int k = 0; k < 8; ++k) {
      const uint8_t lo = planes[k];
      const uint8_t hi = planes[8 + k];
      uint8_t bits;
      switch (op) {
        case packed_plane::Op::SetDarkGray:
          bits = static_cast<uint8_t>(lo & ~hi);
          break;
        case packed_plane::Op::SetAnyGray:
          bits = static_cast<uint8_t>(lo ^ hi);
          break;
        case packed_plane::Op::WriteLowBit:
          bits = lo;
          break;
        case packed_plane::Op::WriteHighBit:
          bits = hi;
          break;
        default:
          bits = static_cast<uint8_t>(lo & hi);
          break;
      }
      if (op == packed_plane::Op::BlackUnlessWhite) {
        fbOps[k] &= bits;
      } else if (op == packed_plane::Op::BlackWhereWhite) {
        fbOps[k] = static_cast<uint8_t>(~bits);
      } else if (op == packed_plane::Op::WriteLowBit || op == packed_plane::Op::WriteHighBit) {
        fbOps[k] = bits;
      } else {
        fbOps[k] |= bits;
      }
      EXPECT_EQ(fbOps[k], fbRef[k]) << "op=" << static_cast<int>(op) << " k=" << k;
    }
  }

  // Test rgb24ToGraySpan and bgr24ToGraySpan across lengths 0..67.
  for (size_t n = 0; n <= 67; ++n) {
    std::vector<uint8_t> src(n * 3), rgbOut(n), bgrOut(n);
    for (uint8_t& b : src) b = static_cast<uint8_t>(rng());
    imageops::rgb24ToGraySpan(src.data(), rgbOut.data(), n);
    imageops::bgr24ToGraySpan(src.data(), bgrOut.data(), n);
    for (size_t i = 0; i < n; ++i) {
      const uint8_t wantRgb =
          static_cast<uint8_t>((77u * src[i * 3] + 150u * src[i * 3 + 1] + 29u * src[i * 3 + 2]) >> 8);
      const uint8_t wantBgr =
          static_cast<uint8_t>((29u * src[i * 3] + 150u * src[i * 3 + 1] + 77u * src[i * 3 + 2]) >> 8);
      ASSERT_EQ(rgbOut[i], wantRgb) << n << ":" << i;
      ASSERT_EQ(bgrOut[i], wantBgr) << n << ":" << i;
    }
  }
}
