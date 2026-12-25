#pragma once

#include <HalStorage.h>

#include <cstdint>

#include "AdaptiveTone.h"
#include "BitmapHelpers.h"
#include "RowWindow.h"

class BitmapRowCache;

#pragma pack(push, 1)
struct BmpHeader {
  struct {
    uint16_t bfType;
    uint32_t bfSize;
    uint16_t bfReserved1;
    uint16_t bfReserved2;
    uint32_t bfOffBits;
  } fileHeader;
  struct {
    uint32_t biSize;
    int32_t biWidth;
    int32_t biHeight;
    uint16_t biPlanes;
    uint16_t biBitCount;
    uint32_t biCompression;
    uint32_t biSizeImage;
    int32_t biXPelsPerMeter;
    int32_t biYPelsPerMeter;
    uint32_t biClrUsed;
    uint32_t biClrImportant;
  } infoHeader;
  struct RgbQuad {
    uint8_t rgbBlue;
    uint8_t rgbGreen;
    uint8_t rgbRed;
    uint8_t rgbReserved;
  };
  RgbQuad colors[2];
};
#pragma pack(pop)

enum class BmpReaderError : uint8_t {
  Ok = 0,
  FileInvalid,
  SeekStartFailed,

  NotBMP,
  DIBTooSmall,

  BadPlanes,
  UnsupportedBpp,
  UnsupportedCompression,

  BadDimensions,
  ImageTooLarge,
  PaletteTooLarge,

  SeekPixelDataFailed,
  BufferTooSmall,
  OomRowBuffer,
  ShortReadRow,
};

// Adaptive: derive black/white points from the image's own luminance histogram and
// stretch toward them before dithering, for images whose useful tonal range sits in a
// narrow band.
// Equalize: map through the histogram's own CDF instead, which also reaches images
// whose percentiles already span the range but whose mass does not (see AdaptiveTone.h).
// Both feed the DisplayTuned quantizer, like every other path -- see analyzeAdaptiveTone().
enum class BitmapToneMapping : uint8_t { None, Adaptive, Equalize };

// The analysis mode a tone-mapping selection implies. None never reaches derivePoints().
inline adaptive_tone::Mode toneAnalysisMode(const BitmapToneMapping toneMapping) {
  return toneMapping == BitmapToneMapping::Equalize ? adaptive_tone::Mode::Equalize : adaptive_tone::Mode::Stretch;
}

// How many levels readNextRow()'s 2-bit values take. Monochrome: black (0) and white (3) only, dithered to those two,
// for a picture drawn on the B/W plane alone (the sleep screen's 1-bit filters). GfxRenderer::drawBitmap() in BW mode
// draws every value below white black, so the four-level dither's grays came out solid black there.
enum class BitmapLevels : uint8_t { Gray4, Monochrome };

class Bitmap {
 public:
  static const char* errorToString(BmpReaderError err);

  // `eqBlendNum` reaches adaptive_tone::derivePoints for Equalize analysis; leave
  // it defaulted unless the image is bound for a panel that resolves more than the
  // dual-plane four levels. See EQ_BLEND_NUM_DEEP.
  explicit Bitmap(FsFile& file, bool dithering = false, BitmapToneMapping toneMapping = BitmapToneMapping::None,
                  int eqBlendNum = adaptive_tone::EQ_BLEND_NUM, BitmapLevels levels = BitmapLevels::Gray4)
      : file(file), dithering(dithering), toneMapping(toneMapping), eqBlendNum(eqBlendNum), levels(levels) {}
  ~Bitmap();
  BmpReaderError parseHeaders();
  // `data` receives the row packed at 2 bits per pixel, as always.
  //
  // `gray8Row`, when non-null, ALSO receives the tone-mapped 8-bit luminance of
  // every pixel -- the sample each 2-bit value is quantised from, one byte per
  // pixel, `width` bytes. Panels that resolve more than four levels consume that
  // instead and quantise for themselves at their own depth. With `data` as well, the
  // 2-bit output and the dither state are byte-for-byte what they are without it.
  //
  // `data` may be null when `gray8Row` is not: the samples alone, without the 2-bit row or the dither that makes it
  // (a canvas or level-plane draw reads nothing else). The dither state is then left as it was; rewindToData()
  // resets it before any 2-bit draw of the same bitmap.
  BmpReaderError readNextRow(uint8_t* data, uint8_t* rowBuffer, uint8_t* gray8Row = nullptr) const;
  BmpReaderError rewindToData() const;

  // 2-bit rows replayed from `cache` instead of decoded, or recorded into it (BitmapRowCache.h); null for neither.
  void useRowCache(BitmapRowCache* cache) { rowCache = cache; }
  // What readNextRow() makes of this file, as one number: the file (its first cluster, size and modification time,
  // its headers and samples of its pixels) and everything that tones and dithers it. Leaves the file at the first row,
  // so call it before a pass. False when the file cannot be read.
  bool renditionFingerprint(uint32_t& out) const;

  // The 1-bit fast path (GfxRenderer::drawBitmap1Bit), for is1Bit() only. A 1-bit image is always
  // on the native palette, never dithered and never tone-analysed (parseHeaders), so readNextRow()
  // gives every pixel a 2-bit value that depends on its palette index alone -- and a whole source
  // byte of eight pixels maps to two output bytes through one table.
  //
  // `table[b]` is the two bytes readNextRow() packs for the eight pixels of source byte `b`, the
  // first in the high byte. Built per image: the palette and the brightness settings decide it.
  void oneBitExpansion(uint16_t table[256]) const;
  // `rows` raw pixel rows, rowBytes each, in one read, advancing exactly as many readNextRow()
  // calls would -- a cover's 240 rows in a few reads instead of 240 of ~25 bytes, whose per-call
  // overhead was most of the read time (device logs, 2026-10-01: ~54 us a row on the T5S3).
  BmpReaderError readRawRows(uint8_t* buffer, int rows) const;
  // One raw 1-bit row expanded through `table` into readNextRow()'s packing, byte for byte: the
  // bits past `width` in the last byte are left 0, as readNextRow() leaves them. `out` must hold
  // 2 * ((width + 7) / 8) bytes.
  static void expandOneBitRow(const uint16_t table[256], const uint8_t* raw, uint8_t* out, int width);
  int getWidth() const { return width; }
  int getHeight() const { return height; }
  bool isTopDown() const { return topDown; }
  bool hasGreyscale() const { return bpp > 1; }
  int getRowBytes() const { return rowBytes; }
  bool is1Bit() const { return bpp == 1; }
  uint16_t getBpp() const { return bpp; }
  // True if the file actually contains every declared pixel row, i.e. it was not truncated by an
  // interrupted/aborted write (a partial thumbnail left on the SD card after a reboot mid-decode).
  // Call after parseHeaders() returns Ok. Cheap: compares file size against the pixel-data offset
  // plus rowBytes*height; readNextRow() would otherwise fail with ShortReadRow partway through.
  bool isComplete() const {
    const long need = static_cast<long>(bfOffBits) + static_cast<long>(rowBytes) * static_cast<long>(height);
    return static_cast<long>(file.size()) >= need;
  }
  // The same of the file at `path`: there, readable, and not cut short. What a cover cache asks before it calls a file
  // made: that it exists says nothing about how far its writing got.
  static bool isWholeFile(const char* module, const std::string& path);

 private:
  static uint16_t readLE16(FsFile& f);
  static uint32_t readLE32(FsFile& f);
  bool analyzeAdaptiveTone();
  uint8_t applyAdaptiveTone(uint8_t luminance) const;

  FsFile& file;
  bool dithering = false;
  BitmapToneMapping toneMapping = BitmapToneMapping::None;
  int eqBlendNum = adaptive_tone::EQ_BLEND_NUM;
  BitmapLevels levels = BitmapLevels::Gray4;
  adaptive_tone::Points adaptiveTonePoints;
  int width = 0;
  int height = 0;
  bool topDown = false;
  uint32_t bfOffBits = 0;
  uint16_t bpp = 0;
  uint32_t colorsUsed = 0;
  bool nativePalette = false;  // true if all palette entries map to native gray levels
  int rowBytes = 0;
  uint8_t paletteLum[256] = {};

  // Dithering state (mutable for const methods)
  mutable int16_t* errorCurRow = nullptr;
  mutable int16_t* errorNextRow = nullptr;
  mutable int prevRowY = -1;  // Track row progression for error propagation

  mutable AtkinsonDitherer* atkinsonDitherer = nullptr;
  mutable FloydSteinbergDitherer* fsDitherer = nullptr;
  mutable Atkinson1BitDitherer* atkinson1BitDitherer = nullptr;  // BitmapLevels::Monochrome

  BitmapRowCache* rowCache = nullptr;

  // Read-ahead window over raw pixel rows (ported from crosspoint-reader PR #4654, Jesse Vincent):
  // one file read serves many rows, amortizing per-row FATFS overhead on non-1bpp BMP draws.
  // Any method that seeks or reads `file` directly (parseHeaders, readRawRows, renditionFingerprint,
  // rewindToData) invalidates the window first. On OOM, rowWindowFailed latches until the next
  // parseHeaders() and readNextRow() falls back to per-row reads.
  mutable RowWindow rowWindow_;
  mutable bool rowWindowFailed = false;
};
