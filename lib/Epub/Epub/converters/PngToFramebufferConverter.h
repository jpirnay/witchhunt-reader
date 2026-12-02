#pragma once

#include "ImageToFramebufferDecoder.h"

class PngToFramebufferConverter final : public ImageToFramebufferDecoder {
 public:
  static bool getDimensionsStatic(const std::string& imagePath, ImageDimensions& out);
  // Parse dimensions from already-read header bytes (only needs first 24 bytes).
  static bool getDimensionsFromBuffer(const uint8_t* buf, size_t len, ImageDimensions& out);

  bool decodeToFramebuffer(const std::string& imagePath, GfxRenderer& renderer, const RenderConfig& config) override;

  // Decode from an ALREADY-OPEN file whose read position is the PNG's first byte. The decoder
  // only ever reads forward and seeks relatively, so the stream does not have to start at offset
  // 0 of the file -- which is what lets a PNG stored uncompressed inside an EPUB be decoded in
  // place, with no extraction to SD first (see Epub::getStoredItemRange).
  //
  // `label` names the source in logs only. The caller owns the file and must keep it open for
  // the whole call; this never closes it.
  //
  // A PNG this cannot draw leaves its box alone, whatever the reason: the in-place caller falls
  // through to extracting the entry, and decodeToFramebuffer() then draws the frame of a file at
  // fault and counts it (framedGap).
  static bool decodeOpenFile(FsFile& file, const std::string& label, GfxRenderer& renderer, const RenderConfig& config);

  // The free heap a decode of the PNG at the file's read position must find before it starts (its memory gate), from
  // the image's header, which is read and the position put back. An image whose inflated stream is shorter than the
  // 32 KB DEFLATE window is charged what it takes, with headroom; any other, or a header that cannot be read, the
  // worst-case floor. Never more than that floor. Depends on the installed image_scratch arena.
  static size_t decodeHeapNeed(FsFile& file, const RenderConfig& config);

  // Builds a luminance histogram for adaptive tone mapping and returns the derived
  // black/white points, or an inactive result if the image does not need (or cannot
  // support) the correction.
  //
  // Costs a FULL EXTRA DECODE: unlike a BMP, a PNG cannot be rewound, so there is no
  // cheap pre-pass -- inflate must run over every row. Call this once and reuse the
  // result across render passes; do not call it per pass.
  // `mode` selects the endpoint stretch or the CDF equalization; see AdaptiveTone.h.
  // `eqBlendNum` is the Equalize strength; see adaptive_tone::EQ_BLEND_NUM_DEEP for
  // when a caller should raise it.
  static adaptive_tone::Points analyzeAdaptiveTone(const std::string& imagePath,
                                                   adaptive_tone::Mode mode = adaptive_tone::Mode::Stretch,
                                                   int eqBlendNum = adaptive_tone::EQ_BLEND_NUM);

  bool getDimensions(const std::string& imagePath, ImageDimensions& dims) const override {
    return getDimensionsStatic(imagePath, dims);
  }

  static bool supportsFormat(const std::string& extension);
  const char* getFormatName() const override { return "PNG"; }

 private:
  // What a decode came to: the picture drawn; refused for a fault of the file, a header or data the decoder cannot
  // read, the same on every try; or stopped by what a later try may not meet, the heap or a card read.
  enum class Outcome : uint8_t { Drawn, FileFault, Retry };
  static Outcome decode(FsFile& file, const std::string& label, GfxRenderer& renderer, const RenderConfig& config);
};