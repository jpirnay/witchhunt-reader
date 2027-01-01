#pragma once

// A minimal XTC book on the card: a 56-byte header, the page table right after it, then the pages, whose bitmaps are
// a pattern of their own.

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "XtcTypes.h"
#include "test/shims/HostTempDir.h"

namespace xtc_test {

constexpr uint16_t kWidth = 16;
constexpr uint16_t kHeight = 8;
constexpr uint16_t kPages = 2;

inline void putLE(std::vector<uint8_t>& out, const uint64_t v, const int bytes) {
  for (int i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

inline size_t bitmapBytes(const uint32_t pageMagic, const uint16_t width = kWidth, const uint16_t height = kHeight) {
  return pageMagic == xtc::XTH_MAGIC ? ((width * height + 7) / 8) * 2 : ((width + 7) / 8) * height;
}

inline uint8_t bitmapByte(const uint32_t page, const size_t i) { return static_cast<uint8_t>(page * 31 + i); }

// `kPages` pages that all carry `pageMagic`, whatever the container magic says.
inline std::string writeBook(const std::string& name, const uint32_t containerMagic, const uint32_t pageMagic,
                             const uint16_t width = kWidth, const uint16_t height = kHeight) {
  constexpr uint64_t kHeaderSize = 56;
  constexpr uint64_t kTableSize = kPages * 16;
  const size_t bitmapSize = bitmapBytes(pageMagic, width, height);
  const uint64_t pageSize = 22 + bitmapSize;

  std::vector<uint8_t> out;
  putLE(out, containerMagic, 4);
  out.push_back(1);  // version 1.0
  out.push_back(0);
  putLE(out, kPages, 2);
  out.push_back(0);                         // readDirection
  out.push_back(0);                         // hasMetadata
  out.push_back(0);                         // hasThumbnails
  out.push_back(0);                         // hasChapters
  putLE(out, 0, 4);                         // currentPage
  putLE(out, 0, 8);                         // metadataOffset
  putLE(out, kHeaderSize, 8);               // pageTableOffset
  putLE(out, kHeaderSize + kTableSize, 8);  // dataOffset
  putLE(out, 0, 8);                         // thumbOffset
  putLE(out, 0, 4);                         // chapterOffset
  putLE(out, 0, 4);                         // padding

  for (uint32_t p = 0; p < kPages; ++p) {
    putLE(out, kHeaderSize + kTableSize + p * pageSize, 8);
    putLE(out, pageSize, 4);
    putLE(out, width, 2);
    putLE(out, height, 2);
  }
  for (uint32_t p = 0; p < kPages; ++p) {
    putLE(out, pageMagic, 4);
    putLE(out, width, 2);
    putLE(out, height, 2);
    out.push_back(0);  // colorMode
    out.push_back(0);  // compression
    putLE(out, bitmapSize, 4);
    putLE(out, 0, 8);  // md5
    for (size_t i = 0; i < bitmapSize; ++i) out.push_back(bitmapByte(p, i));
  }

  const std::string path = (hostTempDir() / name).string();
  FILE* f = std::fopen(path.c_str(), "wb");
  EXPECT_NE(f, nullptr);
  if (f) {
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
  }
  return path;
}

}  // namespace xtc_test
