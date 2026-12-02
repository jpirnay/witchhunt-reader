#pragma once

// PNGs built in a test, so each case says what it holds: any colour type and depth, plain or Adam7-interlaced, each
// row (each pass's row) filtered None, Sub, Up, Average, Paeth in turn, deflated as stored blocks.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace png_test {

inline uint32_t crc32(const uint8_t* p, const size_t n, uint32_t crc = 0xFFFFFFFFu) {
  for (size_t i = 0; i < n; ++i) {
    crc ^= p[i];
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return crc;
}

inline void appendBE32(std::vector<uint8_t>& out, const uint32_t v) {
  for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>(v >> s));
}

inline void appendChunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
  appendBE32(out, static_cast<uint32_t>(data.size()));
  std::vector<uint8_t> body(type, type + 4);
  body.insert(body.end(), data.begin(), data.end());
  out.insert(out.end(), body.begin(), body.end());
  appendBE32(out, ~crc32(body.data(), body.size()));
}

// A zlib stream of stored deflate blocks (at most 65,535 bytes each).
inline std::vector<uint8_t> zlibStored(const std::vector<uint8_t>& raw) {
  std::vector<uint8_t> z = {0x78, 0x01};
  size_t at = 0;
  do {
    const size_t n = raw.size() - at < 65535 ? raw.size() - at : 65535;
    const auto len = static_cast<uint16_t>(n);
    z.push_back(at + n == raw.size() ? 1 : 0);  // BFINAL, BTYPE 00
    z.insert(z.end(), {static_cast<uint8_t>(len), static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(~len),
                       static_cast<uint8_t>(~len >> 8)});
    z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(at), raw.begin() + static_cast<std::ptrdiff_t>(at + n));
    at += n;
  } while (at < raw.size());
  uint32_t a = 1, b = 0;
  for (const uint8_t byte : raw) {
    a = (a + byte) % 65521;
    b = (b + a) % 65521;
  }
  appendBE32(z, (b << 16) | a);
  return z;
}

// Adam7 (PNG spec 8.2): each pass's first column and row, and its step across and down.
struct Pass {
  uint32_t x0, y0, dx, dy;
};
inline constexpr Pass kAdam7[7] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
                                   {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};

struct Image {
  uint8_t colorType = 0;
  uint8_t depth = 8;
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint16_t> samples;  // width * height * channels(), row by row
  std::vector<uint8_t> plte;      // RGB triples (colour type 3)
  std::vector<uint8_t> trns;

  int channels() const {
    switch (colorType) {
      case 2:
        return 3;
      case 4:
        return 2;
      case 6:
        return 4;
      default:
        return 1;
    }
  }
  // The filters' byte distance: a whole pixel, at least one byte.
  int filterStride() const {
    const int bits = channels() * depth;
    return bits < 8 ? 1 : bits / 8;
  }
  uint16_t sample(const uint32_t x, const uint32_t y, const int c) const {
    return samples[(static_cast<size_t>(y) * width + x) * channels() + c];
  }

  // Row y's pixels from column x0, one every dx, packed as the stream holds them (sub-byte samples MSB first).
  std::vector<uint8_t> packed(const uint32_t y, const uint32_t x0, const uint32_t dx) const {
    std::vector<uint8_t> out;
    uint32_t acc = 0;
    int bits = 0;
    for (uint32_t x = x0; x < width; x += dx) {
      for (int c = 0; c < channels(); ++c) {
        const uint16_t s = sample(x, y, c);
        if (depth == 16) {
          out.push_back(static_cast<uint8_t>(s >> 8));
          out.push_back(static_cast<uint8_t>(s));
        } else if (depth == 8) {
          out.push_back(static_cast<uint8_t>(s));
        } else {
          acc = (acc << depth) | s;
          bits += depth;
          if (bits == 8) {
            out.push_back(static_cast<uint8_t>(acc));
            acc = 0;
            bits = 0;
          }
        }
      }
    }
    if (bits) out.push_back(static_cast<uint8_t>(acc << (8 - bits)));
    return out;
  }
};

inline uint8_t paeth(const int a, const int b, const int c) {
  const int p = a + b - c;
  const int pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
  if (pa <= pb && pa <= pc) return static_cast<uint8_t>(a);
  return static_cast<uint8_t>(pb <= pc ? b : c);
}

// A filter byte and `row` filtered by `kind` against `prev` (zeros for the first row of an image or pass).
inline void appendFiltered(std::vector<uint8_t>& out, const uint8_t kind, const std::vector<uint8_t>& row,
                           const std::vector<uint8_t>& prev, const int stride) {
  out.push_back(kind);
  for (size_t i = 0; i < row.size(); ++i) {
    const int a = i >= static_cast<size_t>(stride) ? row[i - stride] : 0;
    const int b = prev[i];
    const int c = i >= static_cast<size_t>(stride) ? prev[i - stride] : 0;
    int pred = 0;
    switch (kind) {
      case 1:
        pred = a;
        break;
      case 2:
        pred = b;
        break;
      case 3:
        pred = (a + b) / 2;
        break;
      case 4:
        pred = paeth(a, b, c);
        break;
      default:
        break;
    }
    out.push_back(static_cast<uint8_t>(row[i] - pred));
  }
}

struct Built {
  std::vector<uint8_t> png;
  size_t streamBytes = 0;  // the inflated stream: filter bytes and raw rows of every pass
};

inline Built build(const Image& im, const bool interlaced, const uint8_t interlaceMethod = 1) {
  Built out;
  out.png = {137, 80, 78, 71, 13, 10, 26, 10};
  std::vector<uint8_t> ihdr;
  appendBE32(ihdr, im.width);
  appendBE32(ihdr, im.height);
  ihdr.insert(ihdr.end(), {im.depth, im.colorType, 0, 0, static_cast<uint8_t>(interlaced ? interlaceMethod : 0)});
  appendChunk(out.png, "IHDR", ihdr);
  if (!im.plte.empty()) appendChunk(out.png, "PLTE", im.plte);
  if (!im.trns.empty()) appendChunk(out.png, "tRNS", im.trns);

  std::vector<uint8_t> raw;
  const Pass whole = {0, 0, 1, 1};
  const Pass* passes = interlaced ? kAdam7 : &whole;
  const int passCount = interlaced ? 7 : 1;
  for (int p = 0; p < passCount; ++p) {
    const Pass& ps = passes[p];
    if (ps.x0 >= im.width || ps.y0 >= im.height) continue;  // an empty pass: no bytes at all
    std::vector<uint8_t> prev;
    uint8_t kind = 0;
    for (uint32_t y = ps.y0; y < im.height; y += ps.dy) {
      const std::vector<uint8_t> row = im.packed(y, ps.x0, ps.dx);
      if (prev.empty()) prev.assign(row.size(), 0);
      appendFiltered(raw, kind, row, prev, im.filterStride());
      kind = static_cast<uint8_t>((kind + 1) % 5);
      prev = row;
    }
  }
  out.streamBytes = raw.size();
  appendChunk(out.png, "IDAT", zlibStored(raw));
  appendChunk(out.png, "IEND", {});
  return out;
}

// Samples drawn from a fixed LCG: rows and columns that differ, at every value the depth holds.
inline Image noise(const uint8_t colorType, const uint8_t depth, const uint32_t width, const uint32_t height,
                   uint32_t seed) {
  Image im;
  im.colorType = colorType;
  im.depth = depth;
  im.width = width;
  im.height = height;
  const uint32_t mask = depth == 16 ? 0xFFFFu : (1u << depth) - 1;
  im.samples.resize(static_cast<size_t>(width) * height * im.channels());
  for (uint16_t& s : im.samples) {
    seed = seed * 1103515245u + 12345u;
    s = static_cast<uint16_t>((seed >> 8) & mask);
  }
  if (colorType == 3) {
    for (uint32_t i = 0; i <= mask; ++i) {
      im.plte.insert(im.plte.end(),
                     {static_cast<uint8_t>(i * 37), static_cast<uint8_t>(255 - i * 11), static_cast<uint8_t>(i * 101)});
    }
    im.trns = {0, 90, 200};  // the first three entries part transparent
  }
  return im;
}

inline bool writeFile(const std::string& path, const std::vector<uint8_t>& bytes) {
  FILE* fp = std::fopen(path.c_str(), "wb");
  if (!fp) return false;
  const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), fp) == bytes.size();
  return std::fclose(fp) == 0 && ok;
}

}  // namespace png_test
