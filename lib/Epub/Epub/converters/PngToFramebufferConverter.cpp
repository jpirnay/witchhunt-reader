#include "PngToFramebufferConverter.h"

#include <BitmapHelpers.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <HalSystem.h>  // feedWatchdog()
#include <ImageScale.h>
#include <Logging.h>
#include <Memory.h>
#include <PngStreamDecoder.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <new>

#include "../blocks/ImageBlock.h"  // image_scratch: pass-wide decode arena
#include "DirectPixelWriter.h"
#include "DitherUtils.h"
#include "PixelCache.h"

// PNG decode now runs on uzlib (PngStreamDecoder) instead of PNGdec. The PNGdec
// PNGIMAGE object was ~49.5 KB — larger than the 48 KB framebuffer the reader
// frees to make room for it — so `new PNG()` failed intermittently under heap
// fragmentation and images silently vanished. PngStreamDecoder needs only the
// DEFLATE window (≤32 KB, sized down for small images) plus a couple of scanline
// buffers, so it fits the freed framebuffer with margin.

namespace {

// Ditherer state, mirroring the modes the old PNGdec path supported:
//   monochromeOutput -> 1-bit Atkinson (reader images, the sleep screen's 1-bit filters)
//   else             -> 4-level Bayer (sleep-screen grayscale planes), plus the
//                       optional error-diffusion ditherers behind the extension flag.
struct DitherState {
  const RenderConfig* config{nullptr};
  std::unique_ptr<Atkinson1BitDitherer> atkinson1Bit;
#ifdef ENABLE_IMAGE_DITHERING_EXTENSION
  std::unique_ptr<AtkinsonDitherer> atkinson4;
  std::unique_ptr<DiffusedBayerDitherer> bayerDiff;
#endif
};

// Map one grayscale sample to a 2-bit value (0..3). Called for every destination
// column — including off-screen ones — so error-diffusion state stays consistent
// across the row; only the framebuffer/cache write is bounds-guarded by the caller.
//
// `gray` arrives already level-corrected: the caller applies the tone curve once so that a
// companion sink (below) dithers the SAME sample rather than re-deriving it.
uint8_t ditherGray(DitherState& d, uint8_t gray, int localX, int outX, int outY) {
  if (d.atkinson1Bit) return dither1Bit(*d.atkinson1Bit, d.config->baseUnderGrays, gray, localX, outX, outY);
  // A B/W decode whose Atkinson rows could not be had: still two levels (see applyBayerDither1Bit).
  if (d.config->monochromeOutput) return applyBayerDither1Bit(gray, outX, outY);
#ifdef ENABLE_IMAGE_DITHERING_EXTENSION
  if (d.config->useDithering) {
    switch (d.config->ditherMode) {
      case ImageDitherMode::Atkinson:
        if (d.atkinson4) return d.atkinson4->processPixel(gray, localX);
        break;
      case ImageDitherMode::DiffusedBayer:
        if (d.bayerDiff) return d.bayerDiff->processPixel(gray, localX, outX, outY);
        break;
      default:
        break;
    }
  }
#endif
  return applyBayerDither4Level(gray, outX, outY);
}

void advanceDitherRow(DitherState& d) {
  if (d.atkinson1Bit) d.atkinson1Bit->nextRow();
#ifdef ENABLE_IMAGE_DITHERING_EXTENSION
  if (d.atkinson4) d.atkinson4->nextRow();
  if (d.bayerDiff) d.bayerDiff->nextRow();
#endif
}

// A second rendition of the same decode, written to its own .pxc and never drawn.
//
// The reader wants two caches per image — 1-bit Atkinson for the BW plane, 4-level Bayer for
// the grayscale planes — and used to get them from two full decodes. They are the same 2 bpp
// format over the same source samples and (since in-book adaptive tone was dropped) the same
// tone, so they differ only in ditherer: one inflate can feed both. On the X4 cover that
// measured 5.72 s of the 14.93 s an uncached image page cost.
//
// Deliberately limited to the two plain ditherers. The error-diffusion modes behind
// ENABLE_IMAGE_DITHERING_EXTENSION stay primary-only: a companion is only ever asked for by
// the reader's BW+grey pair, and the extension modes are alternatives to the grey rendition,
// not a third variant anyone caches.
struct CompanionSink {
  // Non-null => 1-bit Atkinson; null => stateless ordered 4-level Bayer, which is why the
  // common case (BW primary + grey companion) costs no extra ditherer state at all.
  std::unique_ptr<Atkinson1BitDitherer> atkinson1Bit;
  bool underGrays{false};  // RenderConfig::baseUnderGrays
  PixelCache cache;
  DirectCacheWriter writer;
  bool caching{false};
  bool rowCaching{false};

  uint8_t dither(uint8_t gray, int localX, int outX, int outY) {
    if (atkinson1Bit) return dither1Bit(*atkinson1Bit, underGrays, gray, localX, outX, outY);
    return applyBayerDither4Level(gray, outX, outY);
  }
  void nextRow() {
    if (atkinson1Bit) atkinson1Bit->nextRow();
  }
};

// Below this free heap we don't even start: the uzlib ring (≤32 KB) plus scanline
// buffers won't fit. begin() also fails gracefully if a specific malloc fails.
constexpr size_t PNG_DECODE_HEAP_FLOOR = 36 * 1024;

// The ring is the whole reason for the floor above, and PngStreamDecoder draws it from the pass
// arena when one is installed (setScratchArena -> the alloc at PngStreamDecoder.cpp). With an
// arena the heap only has to cover the decoder object, the cache band and the ditherer rows —
// roughly 9 KB measured — so charging the full 36 KB refuses decodes the heap can easily serve.
// This is what would otherwise make a borrowed framebuffer (free heap ~52 KB lower than the
// released path) unusable for image pages. See docs/memory-allocation-strategy.md §9.3.
//
// The residual floor keeps real headroom rather than dropping to the measured 9 KB: the band and
// ditherer scale with image width, and begin()'s per-allocation fallbacks are graceful but not
// free.
constexpr size_t PNG_DECODE_HEAP_FLOOR_WITH_ARENA = 16 * 1024;

// Worst case the arena is asked for on this path: the ring (capped at 32 KB), which
// PngStreamDecoder::begin() takes first, and two scanline buffers of up to 4 KB, as
// WARM_PASS_SCRATCH_BYTES budgets them. The rows came first once, and a partial fit sent the ring
// back to the heap, the block the floor exists for. Now only rows can spill (pngDecodeHeapNeed
// charges wider ones), but the rule stays whole: a large picture beside a section build, whose
// tail may hold its ring but not this, still waits for the lane after the build, as measured.
constexpr size_t PNG_ARENA_WORST_CASE_BYTES = 32 * 1024 + 2 * 4096;

size_t pngDecodeHeapFloor() {
  return image_scratch::canServe(PNG_ARENA_WORST_CASE_BYTES) ? PNG_DECODE_HEAP_FLOOR_WITH_ARENA : PNG_DECODE_HEAP_FLOOR;
}

// The floors above are a worst case: a 32 KB ring and rows of any width. A small image needs a fraction of them -- its
// ring is its whole inflated stream (PngStreamDecoder::scratchFor), under 1.4 KB for an 18 px RGBA icon -- and the
// worst case refused every icon beside a section build on the X3: the build's free tail could not serve 40 KB, the heap
// had 35.2 KB of the 36 KB asked, and a page of icons took 26 refused decodes in 3.5 s, then waited for the build to
// end. So an image whose inflated stream is shorter than the window is charged what it takes (pngDecodeHeapNeed). One
// that fills the window is gated by the floors, as it always was.
//
// What a decode takes from the heap beside the decoder object, the source row, the ditherers and the cache bands, all
// counted below: the open cache files' handles, their paths (a .pxc path and its .part, each a heap string on the C3)
// and the allocator's block headers. A few hundred bytes; budgeted at 1 KB.
constexpr size_t PNG_DECODE_SMALL_BLOCKS = 1024;
// What a decode leaves free for everything else once its working set is taken: the JPEG decoder's
// JPEG_CACHE_HEAP_FLOOR. The old 16 KB arena floor was a measured ~9 KB residual plus 7 KB of it.
constexpr size_t PNG_DECODE_HEADROOM = 8 * 1024;

struct OutputSize {
  int width;
  int height;
};

// The size the decode draws at (same policy as the old decoder): the exact box, or the source scaled into the box,
// never up.
OutputSize outputSizeFor(const int srcWidth, const int srcHeight, const RenderConfig& config) {
  if (config.useExactDimensions && config.maxWidth > 0 && config.maxHeight > 0) {
    return {config.maxWidth, config.maxHeight};
  }
  const ImageScale scale = ImageScale::smaller(ImageScale::fit(srcWidth, srcHeight, config.maxWidth, config.maxHeight),
                                               ImageScale());  // never upscale
  OutputSize out{scale.apply(srcWidth), scale.apply(srcHeight)};
  if (out.width < 1) out.width = 1;
  if (out.height < 1) out.height = 1;
  return out;
}

// A downscale as an area average: each output pixel is the coverage-weighted mean of the source pixels under its
// footprint, as the JPEG converter's (JpegToFramebufferConverter, areaContribution). Taking one source pixel per output
// pixel, as this converter did, dropped every source row and column the sample grid stepped over: at 0.7, 25 of 86
// one-pixel lines of a diagram vanished (image decoder review 2026-11-30, C6).
//
// PNG rows arrive whole and in order, so the average streams, height first: one accumulator per SOURCE column holds the
// output row in progress, each source row added with its share of the row's height (8.8). The source row that finishes
// the output row walks the columns once, handing each source pixel's sum to the output columns its width falls in --
// all of a column's, or a partial first or last one's (8.8). A source row straddling two output rows finishes the first
// and starts the second: a downscale lets one source row or column reach no more than two.
//
// Height first because it is the cheap way round here: a row's add is one multiply-add a source pixel, and the work per
// output column comes once an output row instead of once a source row. Summing every source row across the output
// columns cost a 900x600 line drawing 270-310 ms on the X3, as much as its whole decode had taken without the average.
//
// Footprints are 16.16 source coordinates. Under MAX_INV per axis a pixel's weight stays under 4096 * 4096 and its
// sum, at most 255 times that plus half of it for the rounding, within uint32: larger reductions keep the nearest
// pixel.
class PngAreaRows {
 public:
  static constexpr int32_t ONE = 1 << 16;
  static constexpr int32_t MAX_INV = 16 << 16;

  // Whether this resize is a downscale the average covers. A row's footprints are worked in 32 bits: under 65536
  // source columns its 16.16 end fits.
  static bool covers(const int srcWidth, const int srcHeight, const int dstWidth, const int dstHeight) {
    if (dstWidth > srcWidth || dstHeight > srcHeight || (dstWidth == srcWidth && dstHeight == srcHeight)) return false;
    if (srcWidth >= 65536) return false;
    return (static_cast<int64_t>(srcWidth) << 16) / dstWidth < MAX_INV &&
           (static_cast<int64_t>(srcHeight) << 16) / dstHeight < MAX_INV;
  }

  // False without the heap for its two rows (4 bytes a source column, 1 an output column): the decode keeps the nearest
  // pixel then.
  bool begin(const int srcWidth, const int srcHeight, const int dstWidth, const int dstHeight) {
    srcWidth_ = srcWidth;
    srcHeight_ = srcHeight;
    dstWidth_ = dstWidth;
    dstHeight_ = dstHeight;
    invX_ = static_cast<int32_t>((static_cast<int64_t>(srcWidth) << 16) / dstWidth);
    invY_ = static_cast<int32_t>((static_cast<int64_t>(srcHeight) << 16) / dstHeight);
    acc_ = makeUniqueNoThrow<uint32_t[]>(static_cast<size_t>(srcWidth));
    row_ = makeUniqueNoThrow<uint8_t[]>(static_cast<size_t>(dstWidth));
    if (!acc_ || !row_) return false;
    memset(acc_.get(), 0, static_cast<size_t>(srcWidth) * sizeof(uint32_t));
    return true;
  }

  // Output row `dstY` (each in turn, from 0) into row(): source rows are pulled from `next` (it fills a gray row of
  // srcWidth, false on a decode error) until the row is complete. False on a decode error.
  template <typename Next>
  bool produce(const int dstY, Next&& next, uint8_t* gray) {
    while (done_ <= dstY) {
      if (srcY_ >= srcHeight_ || !next(gray)) return false;
      addSourceRow(gray);
      ++srcY_;
      if ((srcY_ & 31) == 0) HalSystem::feedWatchdog();
    }
    return true;
  }

  const uint8_t* row() const { return row_.get(); }

 private:
  // The source row srcY_ in `gray`: its share of output row done_ (and of done_ + 1 where it straddles them). Finishes
  // row done_ into row_ when the source row reaches the row's end.
  void addSourceRow(const uint8_t* gray) {
    const int64_t top = static_cast<int64_t>(srcY_) << 16;
    const int64_t bottom = top + ONE;
    const int64_t rowTop = static_cast<int64_t>(done_) * invY_;
    const int64_t rowEnd = rowTop + invY_;
    const uint32_t shareHere = static_cast<uint32_t>(std::min(bottom, rowEnd) - std::max(top, rowTop)) >> 8;
    const bool finishes = bottom >= rowEnd;
    const bool straddles = bottom > rowEnd && done_ + 1 < dstHeight_;
    const uint32_t shareNext = straddles ? static_cast<uint32_t>(bottom - rowEnd) >> 8 : 0;
    const uint32_t rowShares = rowShares_ + shareHere;

    uint32_t* acc = acc_.get();
    const int width = srcWidth_;
    if (!finishes) {
      for (int x = 0; x < width; ++x) acc[x] += shareHere * gray[x];
      rowShares_ = rowShares;
      return;
    }
    // Across the source columns, each pixel's sum (its height done) to the output column its width falls in, a pixel
    // straddling two output columns to both: 16.16 positions in 32 bits (covers() keeps them under 65536 columns).
    uint8_t* out = row_.get();
    const uint32_t inv = static_cast<uint32_t>(invX_);
    uint32_t columnEnd = inv;  // where output column d ends
    uint32_t sum = 0;          // output column d so far: weighted sums, and its width's weights
    uint32_t columnShares = 0;
    int d = 0;
    int x = 0;
    for (; x < width && d < dstWidth_; ++x) {
      const uint32_t total = acc[x] + shareHere * gray[x];
      acc[x] = shareNext * gray[x];
      const uint32_t left = static_cast<uint32_t>(x) << 16;
      const uint32_t right = left + ONE;
      if (right < columnEnd) {
        sum += total << 8;
        columnShares += 256;
        continue;
      }
      // The pixel ends output column d: its share of it, then the column out, then the rest of it to column d + 1.
      const uint32_t here = (columnEnd - left) >> 8;
      sum += here * total;
      columnShares += here;
      const uint32_t weight = columnShares * rowShares;
      // A footprint every weight of which truncated to zero (no real picture has one): the pixel under its end.
      out[d] = weight > 0 ? static_cast<uint8_t>((sum + weight / 2) / weight) : gray[x];
      ++d;
      const uint32_t next = (right - columnEnd) >> 8;
      sum = next * total;
      columnShares = next;
      columnEnd += inv;
    }
    // The source columns past the last output column's end (the 16.16 scale truncated): no output column takes them,
    // but their carry into the next row is reset like the others'.
    for (; x < width; ++x) acc[x] = shareNext * gray[x];
    ++done_;
    rowShares_ = shareNext;
  }

  int srcWidth_ = 0, srcHeight_ = 0, dstWidth_ = 0, dstHeight_ = 0;
  int32_t invX_ = ONE, invY_ = ONE;
  std::unique_ptr<uint32_t[]> acc_;
  std::unique_ptr<uint8_t[]> row_;
  int srcY_ = 0;            // the next source row
  int done_ = 0;            // output rows finished so far
  uint32_t rowShares_ = 0;  // height shares (8.8) the output row in progress has from its source rows so far
};

// Free heap a decode of an image with this header must find before it starts, drawn as `config` asks.
size_t pngDecodeHeapNeed(const PngStreamDecoder::Info& info, const RenderConfig& config) {
  const size_t worstCase = pngDecodeHeapFloor();
  const PngStreamDecoder::Scratch scratch = PngStreamDecoder::scratchFor(info);
  // A header begin() will refuse: the worst case, unchanged.
  if (scratch.rowBytes == 0) return worstCase;

  // Where begin() puts them: the ring in the arena when it has room, then both scanline buffers in what is left of it
  // (with the alignment padding before each), else on the heap.
  constexpr size_t PAD = alignof(std::max_align_t);
  const size_t rows = 2 * scratch.rowBytes;
  const bool ringInArena = image_scratch::canServe(scratch.ringBytes);
  const bool rowsInArena = image_scratch::canServe((ringInArena ? scratch.ringBytes + PAD : 0) + rows + PAD);

  // A ring that fills the window is gated by the floors, as it always was. They were measured with rows of up to 4 KB
  // beside the ring in the arena (PNG_ARENA_WORST_CASE_BYTES) or, without one, of up to 2 KB each beside it on the
  // heap: wider rows that must come from the heap are charged on top.
  if (scratch.wholeWindow) {
    if (worstCase == PNG_DECODE_HEAP_FLOOR_WITH_ARENA) return rowsInArena ? worstCase : worstCase + rows;
    return worstCase + (rows > 4096 ? rows - 4096 : 0);
  }
  const size_t heapBlocks = (ringInArena ? 0 : scratch.ringBytes) + (rowsInArena ? 0 : rows);

  // The rest, as decodeOpenFile() takes it: the decoder object, one source row, and for each 2-bit rendition (the
  // primary, and the companion when one is asked for) at most one ditherer of three error rows and a cache band.
  const OutputSize out = outputSizeFor(static_cast<int>(info.width), static_cast<int>(info.height), config);
  const bool gray8Out = config.gray8 != nullptr;
  const size_t renditions = gray8Out ? 0 : (config.companionCachePath.empty() ? 1 : 2);
  const size_t bands = gray8Out ? 0 : (config.cachePath.empty() ? 0 : 1) + (config.companionCachePath.empty() ? 0 : 1);
  const size_t residual =
      sizeof(PngStreamDecoder) + info.width +
      renditions * (sizeof(Atkinson1BitDitherer) + Atkinson1BitDitherer::errorRowBytesFor(out.width)) +
      bands * PixelCache::bandBytesFor(out.width, out.height, 1) + PNG_DECODE_SMALL_BLOCKS;
  return std::min(worstCase, heapBlocks + residual + PNG_DECODE_HEADROOM);
}

// The header of the PNG at the file's read position, which is put back: the gate reads it before the decoder exists.
bool peekHeader(FsFile& file, PngStreamDecoder::Info& info) {
  // Signature, IHDR's length and type, width and height (what getDimensionsFromBuffer checks), bit depth, colour type,
  // compression and filter method, interlace method: an interlaced stream is longer, and the ring is sized by it.
  uint8_t header[29];
  const size_t start = file.position();
  const int n = file.read(header, sizeof(header));
  if (!file.seekSet(start)) return false;
  ImageDimensions dims;
  if (n != static_cast<int>(sizeof(header)) ||
      !PngToFramebufferConverter::getDimensionsFromBuffer(header, sizeof(header), dims)) {
    return false;
  }
  info.width = static_cast<uint32_t>(dims.width);
  info.height = static_cast<uint32_t>(dims.height);
  info.bitDepth = header[24];
  info.colorType = header[25];
  info.interlaced = header[28] != 0;
  return true;
}

}  // namespace

size_t PngToFramebufferConverter::decodeHeapNeed(FsFile& file, const RenderConfig& config) {
  PngStreamDecoder::Info info;
  return peekHeader(file, info) ? pngDecodeHeapNeed(info, config) : pngDecodeHeapFloor();
}

bool PngToFramebufferConverter::getDimensionsFromBuffer(const uint8_t* buf, const size_t len, ImageDimensions& out) {
  if (!buf || len < 24) return false;
  static constexpr uint8_t kPngSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
  if (memcmp(buf, kPngSig, 8) != 0) return false;
  if (buf[12] != 'I' || buf[13] != 'H' || buf[14] != 'D' || buf[15] != 'R') return false;
  const uint32_t w =
      ((uint32_t)buf[16] << 24) | ((uint32_t)buf[17] << 16) | ((uint32_t)buf[18] << 8) | (uint32_t)buf[19];
  const uint32_t h =
      ((uint32_t)buf[20] << 24) | ((uint32_t)buf[21] << 16) | ((uint32_t)buf[22] << 8) | (uint32_t)buf[23];
  if (w == 0 || h == 0 || w > 0x7FFF || h > 0x7FFF) return false;
  out.width = static_cast<int16_t>(w);
  out.height = static_cast<int16_t>(h);
  return true;
}

bool PngToFramebufferConverter::getDimensionsStatic(const std::string& imagePath, ImageDimensions& out) {
  // PNG file layout: 8-byte signature, then chunks. The IHDR chunk is mandatory and
  // must be the first chunk: 4 bytes length + "IHDR" + 13 bytes IHDR data + 4 bytes CRC.
  // Width and height live at bytes 16..23 (big-endian uint32s) of the file. Reading
  // those bytes directly avoids allocating any decode buffers.
  FsFile f;
  if (!Storage.openFileForRead("PNG", imagePath, f)) {
    LOG_ERR("PNG", "Failed to open file for dimensions: %s", imagePath.c_str());
    return false;
  }

  uint8_t hdr[24];
  int n = f.read(hdr, sizeof(hdr));
  f.close();
  if (n < (int)sizeof(hdr)) {
    LOG_ERR("PNG", "Short read on PNG header: %s", imagePath.c_str());
    return false;
  }

  static constexpr uint8_t kPngSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
  if (memcmp(hdr, kPngSig, 8) != 0) {
    LOG_ERR("PNG", "Not a PNG file: %s", imagePath.c_str());
    return false;
  }
  if (hdr[12] != 'I' || hdr[13] != 'H' || hdr[14] != 'D' || hdr[15] != 'R') {
    LOG_ERR("PNG", "First chunk not IHDR: %s", imagePath.c_str());
    return false;
  }

  uint32_t width = ((uint32_t)hdr[16] << 24) | ((uint32_t)hdr[17] << 16) | ((uint32_t)hdr[18] << 8) | (uint32_t)hdr[19];
  uint32_t height =
      ((uint32_t)hdr[20] << 24) | ((uint32_t)hdr[21] << 16) | ((uint32_t)hdr[22] << 8) | (uint32_t)hdr[23];
  if (width == 0 || height == 0 || width > 0x7FFF || height > 0x7FFF) {
    LOG_ERR("PNG", "Implausible PNG dimensions %ux%u: %s", width, height, imagePath.c_str());
    return false;
  }

  out.width = (int16_t)width;
  out.height = (int16_t)height;
  return true;
}

adaptive_tone::Points PngToFramebufferConverter::analyzeAdaptiveTone(const std::string& imagePath,
                                                                     const adaptive_tone::Mode mode,
                                                                     const int eqBlendNum) {
  adaptive_tone::Points points;

  const size_t freeHeap = ESP.getFreeHeap();
  if (freeHeap < pngDecodeHeapFloor()) {
    LOG_DBG("PNG", "Skipping adaptive tone analysis, low heap (%u free)", (unsigned)freeHeap);
    return points;
  }

  FsFile file;
  if (!Storage.openFileForRead("PNG", imagePath, file)) return points;

  auto decoder = std::unique_ptr<PngStreamDecoder>(new (std::nothrow) PngStreamDecoder());
  if (!decoder) {
    file.close();
    return points;
  }
  // This analysis is a FULL second inflate of the image (see the loop below), so it pays the
  // same ring cost as a real decode — route it through the pass scratch too.
  decoder->setScratchArena(image_scratch::get());
  PngStreamDecoder::Info info;
  if (!decoder->begin(file, info)) {
    file.close();
    return points;
  }

  auto histogram = makeUniqueNoThrow<uint32_t[]>(256);
  auto grayLine = makeUniqueNoThrow<uint8_t[]>(info.width);
  if (!histogram || !grayLine) {
    file.close();
    return points;
  }

  // Inflate is sequential, so every row must be decoded even when it is not sampled.
  // ROW_STEP therefore only saves the per-pixel histogram work, not the decode --
  // which is why this whole function costs a full extra decode.
  uint64_t sampled = 0;
  bool ok = true;
  for (uint32_t y = 0; y < info.height; y++) {
    const bool sample = (y % adaptive_tone::ROW_STEP) == 0;
    if (!(sample ? decoder->nextRow(grayLine.get()) : decoder->skipRow())) {
      ok = false;
      break;
    }
    if (!sample) continue;
    for (uint32_t x = 0; x < info.width; x++) histogram[grayLine[x]]++;
    sampled += info.width;
  }

  file.close();
  if (!ok || sampled == 0) return points;

  points = adaptive_tone::derivePoints(histogram.get(), sampled, mode, eqBlendNum);
  if (points.active) {
    LOG_TRC("PNG", "Adaptive tone (%s) enabled: black=%u white=%u",
            mode == adaptive_tone::Mode::Equalize ? "equalize" : "stretch", (unsigned)points.blackPoint,
            (unsigned)points.whitePoint);
  } else {
    LOG_TRC("PNG", "Adaptive tone (%s) declined: line art or range too narrow",
            mode == adaptive_tone::Mode::Equalize ? "equalize" : "stretch");
  }
  return points;
}

bool PngToFramebufferConverter::decodeToFramebuffer(const std::string& imagePath, GfxRenderer& renderer,
                                                    const RenderConfig& config) {
  FsFile file;
  if (!Storage.openFileForRead("PNG", imagePath, file)) {
    LOG_ERR("PNG", "Failed to open PNG: %s", imagePath.c_str());
    return false;
  }
  const Outcome outcome = decode(file, imagePath, renderer, config);
  file.close();
  if (outcome != Outcome::FileFault) return outcome == Outcome::Drawn;
  // The file's fault: the same on every try, so the reader remembers it (ImageBlock::render) and draws this frame on
  // later passes instead of decoding it again. It used to return a plain failure, as for a lack of memory: a blank
  // box, decoded again on every pass over the page (image decoder review 2026-11-30, follow-up to C8).
  image_scratch::noteDecodeFailed();
  return framedGap(renderer, config);
}

bool PngToFramebufferConverter::decodeOpenFile(FsFile& file, const std::string& label, GfxRenderer& renderer,
                                               const RenderConfig& config) {
  return decode(file, label, renderer, config) == Outcome::Drawn;
}

PngToFramebufferConverter::Outcome PngToFramebufferConverter::decode(FsFile& file, const std::string& label,
                                                                     GfxRenderer& renderer,
                                                                     const RenderConfig& config) {
  LOG_TRC("PNG", "Decoding PNG: %s", label.c_str());
  const std::string& imagePath = label;  // logging only; the stream is the caller's

  const size_t freeHeap = ESP.getFreeHeap();
  const size_t need = decodeHeapNeed(file, config);
  if (freeHeap < need) {
    LOG_ERR("PNG", "Not enough heap for PNG decode (%u free, need %u)", (unsigned)freeHeap, (unsigned)need);
    image_scratch::noteHeapShort();
    return Outcome::Retry;
  }

  auto decoder = std::unique_ptr<PngStreamDecoder>(new (std::nothrow) PngStreamDecoder());
  if (!decoder) {
    LOG_ERR("PNG", "Failed to allocate PNG decoder");
    image_scratch::noteHeapShort();
    return Outcome::Retry;
  }
  decoder->setScratchArena(image_scratch::get());
  PngStreamDecoder::Info info;
  if (!decoder->begin(file, info)) {
    LOG_ERR("PNG", "Failed to start PNG decode: %s", imagePath.c_str());
    if (decoder->outOfMemory()) {
      image_scratch::noteHeapShort();
      return Outcome::Retry;
    }
    return decoder->readFailed() ? Outcome::Retry : Outcome::FileFault;
  }

  const int srcWidth = static_cast<int>(info.width);
  const int srcHeight = static_cast<int>(info.height);
  // Native grayscale (RenderConfig::gray8) short-circuits most of the machinery below: no ditherer, no pixel cache,
  // no companion rendition. All three exist to make 2 bits per pixel carry as much as they can, and this path is not
  // spending 2 bits per pixel. It clips to its writer's extent, which a plain buffer sets to the picture's own
  // (DirectGray8Writer). Compiled out of a build whose panel cannot lend a canvas.
  const bool gray8Out = HalDisplay::kMayLendGray8Canvas && config.gray8 != nullptr;
  const int screenWidth = gray8Out ? config.gray8->logicalWidth : renderer.getScreenWidth();
  const int screenHeight = gray8Out ? config.gray8->logicalHeight : renderer.getScreenHeight();

  const OutputSize out = outputSizeFor(srcWidth, srcHeight, config);
  const int dstWidth = out.width;
  const int dstHeight = out.height;
  // No single scale factor: the axes map independently below (Bresenham across, pull-per-row
  // down), so nothing here relies on the caller having handed us an aspect-correct box.
  LOG_TRC("PNG", "PNG %dx%d -> %dx%d, colorType=%d bitDepth=%d", srcWidth, srcHeight, dstWidth, dstHeight,
          info.colorType, info.bitDepth);

  auto grayLine = std::unique_ptr<uint8_t[]>(new (std::nothrow) uint8_t[srcWidth]);
  if (!grayLine) {
    LOG_ERR("PNG", "Failed to allocate gray line buffer");
    image_scratch::noteHeapShort();
    return Outcome::Retry;
  }

  DitherState dither;
  dither.config = &config;
  if (gray8Out) {
    // no ditherer
  } else if (config.monochromeOutput) {
    dither.atkinson1Bit.reset(new (std::nothrow) Atkinson1BitDitherer(dstWidth));
  }
#ifdef ENABLE_IMAGE_DITHERING_EXTENSION
  else if (config.useDithering) {
    switch (config.ditherMode) {
      case ImageDitherMode::Atkinson:
        dither.atkinson4.reset(new (std::nothrow) AtkinsonDitherer(dstWidth));
        break;
      case ImageDitherMode::DiffusedBayer:
        dither.bayerDiff.reset(new (std::nothrow) DiffusedBayerDitherer(dstWidth));
        break;
      default:
        break;
    }
  }
#endif

  // Stream the 2-bit pixel cache to disk one row band at a time.
  PixelCache cache;
  bool caching = !config.cachePath.empty() && !gray8Out;
  if (caching && !cache.begin(config.cachePath, dstWidth, dstHeight, config.x, config.y, 1)) {
    LOG_ERR("PNG", "Failed to start cache stream, continuing without caching");
    caching = false;
  }

  // Optional second rendition off the same inflate (see CompanionSink). Its failures are
  // independent of the primary's: losing the companion costs a later second decode, which is
  // exactly the status quo, so it must never take the primary cache or the render down with it.
  CompanionSink companion;
  if (!config.companionCachePath.empty() && !gray8Out) {
    if (!config.monochromeOutput) {
      companion.atkinson1Bit.reset(new (std::nothrow) Atkinson1BitDitherer(dstWidth));
      companion.underGrays = config.baseUnderGrays;
    }
    companion.caching = companion.cache.begin(config.companionCachePath, dstWidth, dstHeight, config.x, config.y, 1);
    if (!companion.caching) {
      LOG_ERR("PNG", "Failed to start companion cache stream, continuing with one variant");
    } else {
      LOG_TRC("PNG", "Companion variant streaming to %s", config.companionCachePath.c_str());
    }
  }

  DirectPixelWriter pw;
  pw.init(renderer);

  // A downscale averages its source pixels (PngAreaRows); an upscale, a 1:1 decode and a reduction past 16 keep the
  // nearest one, as does a heap without the average's two rows.
  PngAreaRows area;
  const bool averaging = PngAreaRows::covers(srcWidth, srcHeight, dstWidth, dstHeight) &&
                         area.begin(srcWidth, srcHeight, dstWidth, dstHeight);
  if (!averaging && PngAreaRows::covers(srcWidth, srcHeight, dstWidth, dstHeight)) {
    LOG_DBG("PNG", "No heap for the %d-column area average; nearest pixel instead", dstWidth);
  }

  // The decode's whole working set is in place here (the rows below allocate nothing): what it took of the free heap
  // it started from, against its gate. Its low point is the difference.
  const size_t freeDuring = ESP.getFreeHeap();
  const size_t heapTaken = freeHeap > freeDuring ? freeHeap - freeDuring : 0;

  bool ok = true;
  int decodedSrcY = -1;  // source row currently held in grayLine
  const unsigned long decodeStart = millis();

  // Driven by the DESTINATION rows, pulling the source row each one needs. Deriving dstY from
  // srcY (the obvious direction) leaves output rows unwritten whenever dstHeight differs from
  // srcHeight * scale — one row to integer rounding, or everything below the picture when the
  // caller passes a box of another aspect ratio. An unwritten row is not merely missing: it is
  // filled in by PixelCache and baked into the .pxc, so it is replayed under the image on every
  // later view (and before PixelCache::FILL_BYTE that fill was black). Pulling also makes an
  // upscale replicate rows instead of leaving gaps between them.
  for (int dstY = 0; dstY < dstHeight; dstY++) {
    const int outY = config.y + dstY;
    if (outY >= screenHeight) break;

    if (averaging) {
      // Every source row under this output row, each converted: all of them count.
      if (!area.produce(dstY, [&](uint8_t* gray) { return decoder->nextRow(gray); }, grayLine.get())) {
        LOG_ERR("PNG", "Decode failed before output row %d", dstY);
        ok = false;
        break;
      }
    } else {
      const int wantSrcY = (int)((int64_t)dstY * srcHeight / dstHeight);
      while (decodedSrcY < wantSrcY) {
        // Only the row about to be drawn needs its pixels. The ones a downscale collapses still
        // have to be inflated — DEFLATE is sequential — but not converted.
        const bool needPixels = (decodedSrcY + 1 == wantSrcY);
        if (!(needPixels ? decoder->nextRow(grayLine.get()) : decoder->skipRow())) {
          LOG_ERR("PNG", "Decode failed at row %d", decodedSrcY + 1);
          ok = false;
          break;
        }
        decodedSrcY++;
        // Feed the WDT periodically: a large image can take seconds to inflate.
        if ((decodedSrcY & 31) == 0) HalSystem::feedWatchdog();
      }
      if (!ok) break;
    }

    pw.beginRow(outY);
    if (gray8Out) config.gray8->beginRow(outY);

    DirectCacheWriter cw;
    bool rowCaching = caching;
    if (rowCaching) {
      if (!cache.advanceTo(dstY)) {
        caching = false;
        rowCaching = false;
      } else {
        cw.init(cache.buffer, cache.bytesPerRow, cache.originX, config.y + cache.bandStart, cache.width,
                cache.bandRows);
        cw.beginRow(outY);
      }
    }

    companion.rowCaching = companion.caching;
    if (companion.rowCaching) {
      if (!companion.cache.advanceTo(dstY)) {
        companion.caching = false;
        companion.rowCaching = false;
      } else {
        companion.writer.init(companion.cache.buffer, companion.cache.bytesPerRow, companion.cache.originX,
                              config.y + companion.cache.bandStart, companion.cache.width, companion.cache.bandRows);
        companion.writer.beginRow(outY);
      }
    }

    // Bresenham-style horizontal scaling: advance srcX by srcWidth/dstWidth per dst column (the nearest pixel; an
    // averaged row is already at the output's width).
    const uint8_t* averaged = averaging ? area.row() : nullptr;
    int srcX = 0;
    int error = 0;
    for (int dstX = 0; dstX < dstWidth; dstX++) {
      const int outX = config.x + dstX;
      // Level-correct once, then hand the SAME sample to both ditherers: the two renditions must
      // differ only in dither, never in the tone they were dithered from. Identity when the
      // caller supplied no points (every reader image; only the sleep screen supplies any).
      const uint8_t gray = adaptive_tone::apply(config.adaptiveTone, averaged ? averaged[dstX] : grayLine[srcX]);
      if (gray8Out) {
        // The tone-mapped sample IS the output; the panel quantises it later at its
        // own depth. No ditherer runs, so unlike the branch below there is no
        // diffusion state that has to be advanced across off-screen columns.
        if (outX >= 0 && outX < screenWidth) config.gray8->writePixel(outX, gray);
      } else {
        const uint8_t value = ditherGray(dither, gray, dstX, outX, outY);
        // Both ditherers see every destination column, on-screen or not, so their diffusion state
        // stays in step across the row; only the writes below are bounds-guarded.
        const uint8_t companionValue = companion.caching ? companion.dither(gray, dstX, outX, outY) : 0;
        if (outX >= 0 && outX < screenWidth) {
          pw.writePixel(outX, value);
          if (rowCaching) cw.writePixel(outX, value);
          if (companion.rowCaching) companion.writer.writePixel(outX, companionValue);
        }
      }
      error += srcWidth;
      while (error >= dstWidth) {
        error -= dstWidth;
        srcX++;
      }
    }
    advanceDitherRow(dither);
    if (companion.caching) companion.nextRow();
  }

  decoder->end();

  if (caching) {
    if (ok) {
      cache.finalize();
    } else {
      cache.abort();
    }
  }
  if (companion.caching) {
    if (ok) {
      companion.cache.finalize();
    } else {
      companion.cache.abort();
    }
  }

  if (!ok) return decoder->readFailed() ? Outcome::Retry : Outcome::FileFault;
  LOG_DBG("PNG", "PNG decoding complete - render time: %lu ms%s, heap: took %u of %u free, gate %u",
          millis() - decodeStart, companion.caching ? " (both variants)" : "", (unsigned)heapTaken, (unsigned)freeHeap,
          (unsigned)need);
  return Outcome::Drawn;
}

bool PngToFramebufferConverter::supportsFormat(const std::string& extension) {
  return FsHelpers::hasPngExtension(extension);
}
