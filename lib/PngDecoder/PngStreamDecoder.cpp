#include "PngStreamDecoder.h"

#include <ImageOps.h>
#include <Logging.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace {

constexpr uint8_t PNG_SIGNATURE[8] = {137, 80, 78, 71, 13, 10, 26, 10};

enum PngColorType : uint8_t {
  PNG_COLOR_GRAYSCALE = 0,
  PNG_COLOR_RGB = 2,
  PNG_COLOR_PALETTE = 3,
  PNG_COLOR_GRAYSCALE_ALPHA = 4,
  PNG_COLOR_RGBA = 6,
};

enum PngFilter : uint8_t {
  PNG_FILTER_NONE = 0,
  PNG_FILTER_SUB = 1,
  PNG_FILTER_UP = 2,
  PNG_FILTER_AVERAGE = 3,
  PNG_FILTER_PAETH = 4,
};

// Luma weights matching the rest of the image pipeline (0.30/0.586/0.114).
inline uint8_t rgbToGray(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint8_t>((r * 77 + g * 150 + b * 29) >> 8);
}

inline uint8_t compositeOverWhite(uint8_t value, uint8_t alpha) {
  if (alpha == 255) return value;
  if (alpha == 0) return 255;
  return static_cast<uint8_t>((value * alpha + 255 * (255 - alpha)) / 255);
}

// One row of 1, 2, 4 or 8-bit samples, packed most significant first, each looked up in a 256-entry table: the grey
// it stands for and, with alphaOut, its alpha. A whole byte's samples come out by shifts, with no per-pixel division.
void lookUpSamples(const uint8_t* src, const uint32_t w, const unsigned bits, const uint8_t* grayTable,
                   uint8_t* grayOut, const uint8_t* alphaTable, uint8_t* alphaOut) {
  if (bits == 8) {
    for (uint32_t x = 0; x < w; x++) {
      const uint8_t s = src[x];
      grayOut[x] = grayTable[s];
      if (alphaOut) alphaOut[x] = alphaTable[s];
    }
    return;
  }
  const unsigned mask = (1u << bits) - 1;
  const unsigned top = 8 - bits;
  const unsigned perByte = 8 / bits;
  unsigned byte = 0;
  unsigned left = 0;  // samples still in `byte`
  for (uint32_t x = 0; x < w; x++) {
    if (left == 0) {
      byte = *src++;
      left = perByte;
    }
    const unsigned s = (byte >> top) & mask;
    byte <<= bits;
    left--;
    grayOut[x] = grayTable[s];
    if (alphaOut) alphaOut[x] = alphaTable[s];
  }
}

inline uint8_t paethPredictor(uint8_t a, uint8_t b, uint8_t c) {
  int p = static_cast<int>(a) + b - c;
  int pa = p > a ? p - a : a - p;
  int pb = p > b ? p - b : b - p;
  int pc = p > c ? p - c : c - p;
  if (pa <= pb && pa <= pc) return a;
  if (pb <= pc) return b;
  return c;
}

uint32_t bigEndian32(const uint8_t* buf) {
  return (static_cast<uint32_t>(buf[0]) << 24) | (static_cast<uint32_t>(buf[1]) << 16) |
         (static_cast<uint32_t>(buf[2]) << 8) | buf[3];
}

// PNG spec table 11.1: the bit depths each colour type allows. Any other pairing is a corrupt
// IHDR that nextRow() cannot unpack: a grayscale/palette depth of 3/5/6/7 indexes past the end
// of the row buffer, and a depth above 8 on the sample-table path (grayscale 9-15, palette 16)
// indexes past the 256-entry tables (it once made ppb = 8 / bitDepth zero and divided by it,
// which RISC-V does not trap), so a corrupt EPUB image read garbage memory instead of being
// rejected.
// Ported from crosspoint-reader PR #3979 (phucisstupid).
bool isValidBitDepth(const uint8_t colorType, const uint8_t bitDepth) {
  switch (colorType) {
    case PNG_COLOR_GRAYSCALE:
      return bitDepth == 1 || bitDepth == 2 || bitDepth == 4 || bitDepth == 8 || bitDepth == 16;
    case PNG_COLOR_PALETTE:
      return bitDepth == 1 || bitDepth == 2 || bitDepth == 4 || bitDepth == 8;
    case PNG_COLOR_RGB:
    case PNG_COLOR_GRAYSCALE_ALPHA:
    case PNG_COLOR_RGBA:
      return bitDepth == 8 || bitDepth == 16;
    default:
      return false;
  }
}

// Bytes per pixel (for the reverse filter; sub-byte depths use 1) and the raw row length, filter byte aside, by colour
// type. False for a colour type the decoder does not know. begin() and scratchFor() size the scanline buffers by it.
bool rowLayoutFor(const uint8_t colorType, const uint8_t bitDepth, const uint32_t width, uint8_t& bytesPerPixel,
                  uint32_t& rawRowBytes) {
  switch (colorType) {
    case PNG_COLOR_GRAYSCALE:
      bytesPerPixel = (bitDepth == 16) ? 2 : 1;
      rawRowBytes = (bitDepth >= 8) ? width * bytesPerPixel : (width * bitDepth + 7) / 8;
      return true;
    case PNG_COLOR_RGB:
      bytesPerPixel = (bitDepth == 16) ? 6 : 3;
      rawRowBytes = width * bytesPerPixel;
      return true;
    case PNG_COLOR_PALETTE:
      bytesPerPixel = 1;
      rawRowBytes = (width * bitDepth + 7) / 8;
      return true;
    case PNG_COLOR_GRAYSCALE_ALPHA:
      bytesPerPixel = (bitDepth == 16) ? 4 : 2;
      rawRowBytes = width * bytesPerPixel;
      return true;
    case PNG_COLOR_RGBA:
      bytesPerPixel = (bitDepth == 16) ? 8 : 4;
      rawRowBytes = width * bytesPerPixel;
      return true;
    default:
      return false;
  }
}

// Adam7 (PNG spec 8.2): each pass's first column and row, and its step across and down.
struct Adam7Pass {
  uint8_t x0, y0, dx, dy;
};
constexpr Adam7Pass ADAM7[7] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
                                {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
constexpr int ADAM7_LAST = 6;

// The columns (or rows) of a pass: one every `step` from `start`. Zero for a pass the image is too small to reach.
uint32_t passExtent(const uint32_t size, const uint8_t start, const uint8_t step) {
  return size > start ? (size - start + step - 1) / step : 0;
}

// What pass `p` adds to the inflated stream: a filter byte and the raw bytes of each of its rows. An empty pass adds
// nothing, not even filter bytes.
size_t passBytes(const uint8_t colorType, const uint8_t bitDepth, const uint32_t width, const uint32_t height,
                 const int p) {
  const uint32_t w = passExtent(width, ADAM7[p].x0, ADAM7[p].dx);
  const uint32_t h = passExtent(height, ADAM7[p].y0, ADAM7[p].dy);
  uint8_t bytesPerPixel = 0;
  uint32_t rawRowBytes = 0;
  if (w == 0 || h == 0 || !rowLayoutFor(colorType, bitDepth, w, bytesPerPixel, rawRowBytes)) return 0;
  return static_cast<size_t>(h) * (rawRowBytes + 1);
}

// The image's whole inflated stream: a filter byte and the raw bytes of each row, or of each pass's rows when it is
// interlaced. A deflate back-reference never reaches further back than what was produced, so the inflate ring is
// capped at it (InflateReader::ringSizeFor): it must not come out short. begin() and scratchFor() size the ring by
// this.
size_t inflatedBytesFor(const uint8_t colorType, const uint8_t bitDepth, const uint32_t width, const uint32_t height,
                        const bool interlaced) {
  if (!interlaced) {
    uint8_t bytesPerPixel = 0;
    uint32_t rawRowBytes = 0;
    if (!rowLayoutFor(colorType, bitDepth, width, bytesPerPixel, rawRowBytes)) return 0;
    return static_cast<size_t>(height) * (rawRowBytes + 1);
  }
  size_t bytes = 0;
  for (int p = 0; p <= ADAM7_LAST; ++p) bytes += passBytes(colorType, bitDepth, width, height, p);
  return bytes;
}

constexpr int MAX_IMAGE_WIDTH = 2048;
constexpr int MAX_IMAGE_HEIGHT = 3072;
constexpr uint32_t MAX_RAW_ROW_BYTES = 16384;

}  // namespace

PngStreamDecoder::Scratch PngStreamDecoder::scratchFor(const Info& info) {
  uint8_t bytesPerPixel = 0;
  uint32_t rawRowBytes = 0;
  if (info.width == 0 || info.height == 0 || info.width > MAX_IMAGE_WIDTH || info.height > MAX_IMAGE_HEIGHT ||
      !rowLayoutFor(info.colorType, info.bitDepth, info.width, bytesPerPixel, rawRowBytes) ||
      !isValidBitDepth(info.colorType, info.bitDepth) || rawRowBytes == 0 || rawRowBytes > MAX_RAW_ROW_BYTES ||
      (info.interlaced && info.height < 2)) {
    return {};
  }
  Scratch scratch;
  scratch.rowBytes = rawRowBytes;
  scratch.ringBytes = InflateReader::ringSizeFor(
      inflatedBytesFor(info.colorType, info.bitDepth, info.width, info.height, info.interlaced));
  scratch.wholeWindow = scratch.ringBytes == InflateReader::ringSizeFor(0);  // 0: the full window
  return scratch;
}

PngStreamDecoder::~PngStreamDecoder() { end(); }

bool PngStreamDecoder::readExactly(void* dst, const size_t bytes) {
  const int got = file_->read(dst, bytes);
  if (got < 0) readFailed_ = true;
  return got >= 0 && static_cast<size_t>(got) == bytes;
}

bool PngStreamDecoder::readBE32(uint32_t& value) {
  uint8_t buf[4];
  if (!readExactly(buf, sizeof(buf))) return false;
  value = bigEndian32(buf);
  return true;
}

void PngStreamDecoder::end() {
  reader_.deinit();  // no-op on the ring when it was supplied externally (ownsRing_ == false)
  if (!arenaOwnsBuffers_) {
    free(currentRow_);
    free(previousRow_);
  }
  currentRow_ = nullptr;
  previousRow_ = nullptr;
  // Release the whole scope in one go. Newest-first is satisfied because the decoder reserves
  // and releases within its own lifetime and nothing else allocates from the arena in between.
  if (scratchBlock_.valid()) {
    scratchArena_->release(scratchBlock_);
  }
  arenaOwnsBuffers_ = false;
  started_ = false;
}

bool PngStreamDecoder::begin(FsFile& file, Info& info) {
  file_ = &file;
  outOfMemory_ = false;
  readFailed_ = false;
  rowsProduced_ = 0;
  interlaced_ = false;
  lastPassReached_ = false;
  lastPassRows_ = 0;
  paletteSize_ = 0;
  hasColorKey_ = false;
  idatFinished_ = false;
  chunkBytesRemaining_ = 0;
  sampleGray_[0] = 0;  // a palette image without PLTE: every index draws entry 0, black
  memset(sampleAlpha_, 255, sizeof(sampleAlpha_));

  // Signature + IHDR
  uint8_t sig[8];
  if (!readExactly(sig, 8) || memcmp(sig, PNG_SIGNATURE, 8) != 0) {
    LOG_ERR("PNG", "Invalid PNG signature");
    return false;
  }

  uint32_t ihdrLen;
  if (!readBE32(ihdrLen)) return false;
  uint8_t ihdrType[4];
  if (!readExactly(ihdrType, 4) || memcmp(ihdrType, "IHDR", 4) != 0) {
    LOG_ERR("PNG", "Missing IHDR chunk");
    return false;
  }
  if (!readBE32(width_) || !readBE32(height_)) return false;
  uint8_t ihdrRest[5];
  if (!readExactly(ihdrRest, 5)) return false;
  bitDepth_ = ihdrRest[0];
  colorType_ = ihdrRest[1];
  const uint8_t compression = ihdrRest[2];
  const uint8_t filter = ihdrRest[3];
  const uint8_t interlace = ihdrRest[4];
  if (!file.seekCur(4)) {  // IHDR CRC
    LOG_ERR("PNG", "File ends inside IHDR");
    return false;
  }

  if (compression != 0 || filter != 0) {
    LOG_ERR("PNG", "Unsupported compression/filter method");
    return false;
  }
  if (interlace > 1) {
    LOG_ERR("PNG", "Unknown interlace method %u", interlace);
    return false;
  }
  if (width_ == 0 || height_ == 0 || width_ > MAX_IMAGE_WIDTH || height_ > MAX_IMAGE_HEIGHT) {
    LOG_ERR("PNG", "Image too large or zero (%ux%u)", width_, height_);
    return false;
  }
  interlaced_ = interlace == 1;
  if (interlaced_ && height_ < 2) {
    // Pass 7 starts at row 1: a one-row image's pixels are all in passes 1, 2, 4 and 6.
    LOG_ERR("PNG", "Interlaced PNG one row tall: not supported");
    return false;
  }
  lastPassRows_ = interlaced_ ? height_ / 2 : 0;

  if (!rowLayoutFor(colorType_, bitDepth_, width_, bytesPerPixel_, rawRowBytes_)) {
    LOG_ERR("PNG", "Unsupported color type: %d", colorType_);
    return false;
  }
  if (!isValidBitDepth(colorType_, bitDepth_)) {
    LOG_ERR("PNG", "Invalid bit depth %d for color type %d", bitDepth_, colorType_);
    return false;
  }
  if (rawRowBytes_ == 0 || rawRowBytes_ > MAX_RAW_ROW_BYTES) {
    LOG_ERR("PNG", "Row too large: %u bytes", rawRowBytes_);
    return false;
  }

  // From the scratch arena when one was supplied: first the inflate ring, the largest block on this path (up to
  // 32 KB) and the one a fragmented heap is least likely to hold, then both scanline buffers, or neither (end()
  // frees heap rows, never arena ones). What the arena cannot hold comes from the heap. The rows used to go first,
  // so rows over 4,224 bytes (RGB wider than 1,408 px, RGBA than 1,056) left the warm pass's 41,216-byte arena too
  // short for the ring, which then had to find 32 KB in one piece on the heap: "Inflate ring alloc failed", image
  // dropped. A deflate back-reference never points further back than the bytes produced so far, so the ring is
  // capped at the exact uncompressed size (filter byte + raw bytes per row): small images pay only a few KB.
  const size_t uncompressed = inflatedBytesFor(colorType_, bitDepth_, width_, height_, interlaced_);
  uint8_t* arenaRing = nullptr;
  if (scratchArena_ && scratchArena_->valid()) {
    scratchBlock_ = scratchArena_->reserveBlock();
    if (scratchBlock_.valid()) {
      constexpr size_t PAD = alignof(std::max_align_t);  // alloc() aligns each block up to this
      const auto room = [this](const size_t bytes) {
        return scratchArena_->capacity() - scratchArena_->used() >= bytes + PAD;
      };
      const size_t ringSize = InflateReader::ringSizeFor(uncompressed);
      if (room(ringSize)) arenaRing = static_cast<uint8_t*>(scratchArena_->alloc(ringSize));
      if (room(2 * static_cast<size_t>(rawRowBytes_) + PAD)) {
        currentRow_ = static_cast<uint8_t*>(scratchArena_->alloc(rawRowBytes_));
        previousRow_ = static_cast<uint8_t*>(scratchArena_->alloc(rawRowBytes_));
        arenaOwnsBuffers_ = currentRow_ && previousRow_;
        if (arenaOwnsBuffers_) memset(previousRow_, 0, rawRowBytes_);  // calloc equivalent: the filter reads row -1
      }
      // Nothing of this decode's in the scope: hand it straight back.
      if (!arenaRing && !arenaOwnsBuffers_) scratchArena_->release(scratchBlock_);
    }
  }
  if (!arenaOwnsBuffers_) {
    currentRow_ = static_cast<uint8_t*>(malloc(rawRowBytes_));
    previousRow_ = static_cast<uint8_t*>(calloc(rawRowBytes_, 1));
    if (!currentRow_ || !previousRow_) {
      LOG_ERR("PNG", "Failed to allocate scanline buffers (%u bytes each)", rawRowBytes_);
      outOfMemory_ = true;
      end();
      return false;
    }
  }

  // Walk chunks collecting PLTE / tRNS until the first IDAT. `rest` is what is left of a chunk
  // after the bytes read from it, its CRC included, in 64 bits: chunkLen + 4 wrapped to a short
  // seek. A seek past the end of the file fails and leaves the position where it was (SdFat), and
  // walking on from there read the chunk's own data as chunk headers, 8 bytes at a time, to the
  // end of the file (of the whole EPUB, for a PNG decoded where it lies in the archive), taking
  // any "IDAT" on the way for the picture's: a damaged file, refused.
  bool foundIdat = false;
  while (!foundIdat) {
    uint32_t chunkLen;
    if (!readBE32(chunkLen)) break;
    uint8_t chunkType[4];
    if (!readExactly(chunkType, 4)) break;
    const auto rest = [chunkLen](const uint32_t read) { return static_cast<int64_t>(chunkLen) - read + 4; };

    bool skipped = true;
    if (memcmp(chunkType, "PLTE", 4) == 0) {
      int entries = chunkLen / 3;
      if (entries > 256) entries = 256;
      paletteSize_ = entries;
      const size_t palBytes = static_cast<size_t>(entries) * 3;
      // Through readBuf_, which feeds IDAT to uzlib only once this walk has found it.
      static_assert(sizeof(readBuf_) >= 256 * 3, "PLTE is read through readBuf_");
      const bool read = readExactly(readBuf_, palBytes);
      for (int i = 0; i < entries; ++i) {
        const uint8_t* rgb = readBuf_ + i * 3;
        sampleGray_[i] = rgbToGray(rgb[0], rgb[1], rgb[2]);
      }
      skipped = read && file.seekCur(rest(static_cast<uint32_t>(palBytes)));
    } else if (memcmp(chunkType, "tRNS", 4) == 0) {
      if (colorType_ == PNG_COLOR_PALETTE) {
        uint32_t n = chunkLen;
        if (n > 256) n = 256;
        // Remaining entries stay 255 (opaque).
        skipped = readExactly(sampleAlpha_, n) && file.seekCur(rest(n));
      } else if (colorType_ == PNG_COLOR_GRAYSCALE && chunkLen >= 2) {
        uint8_t b[2] = {};
        skipped = readExactly(b, 2) && file.seekCur(rest(2));
        keyGray_ = (static_cast<uint16_t>(b[0]) << 8) | b[1];
        hasColorKey_ = true;
      } else if (colorType_ == PNG_COLOR_RGB && chunkLen >= 6) {
        uint8_t b[6] = {};
        skipped = readExactly(b, 6) && file.seekCur(rest(6));
        keyR_ = (static_cast<uint16_t>(b[0]) << 8) | b[1];
        keyG_ = (static_cast<uint16_t>(b[2]) << 8) | b[3];
        keyB_ = (static_cast<uint16_t>(b[4]) << 8) | b[5];
        hasColorKey_ = true;
      } else {
        skipped = file.seekCur(rest(0));
      }
    } else if (memcmp(chunkType, "IDAT", 4) == 0) {
      chunkBytesRemaining_ = chunkLen;
      foundIdat = true;
    } else if (memcmp(chunkType, "IEND", 4) == 0) {
      break;
    } else {
      skipped = file.seekCur(rest(0));
    }
    if (!skipped) {
      LOG_ERR("PNG", "Chunk %.4s of %u bytes runs past the end of the file", reinterpret_cast<const char*>(chunkType),
              static_cast<unsigned>(chunkLen));
      end();
      return false;
    }
  }

  if (!foundIdat) {
    LOG_ERR("PNG", "No IDAT chunk found");
    end();
    return false;
  }
  buildSampleTables();

  // The ring taken from the arena above, if it had room: initWithExternalRing leaves ownership with us, so deinit()
  // will not free arena memory. Otherwise the heap's.
  bool ringReady = false;
  if (arenaRing) {
    const size_t ringSize = InflateReader::ringSizeFor(uncompressed);
    memset(arenaRing, 0, ringSize);
    ringReady = reader_.initWithExternalRing(arenaRing, ringSize);
  }
  if (!ringReady && !reader_.init(true, uncompressed)) {
    // The ring CANNOT be retried smaller: ringSizeFor's contract is "total output <= ring size
    // guarantees no back-reference can outrun the ring", so a short ring on a large image would
    // silently produce corrupt pixels. Failing is correct — but say why, loudly. This path is
    // how an image disappears from a page with no user-visible explanation (observed on X3 at
    // contig~30 KB), and "Failed to init inflate reader" gave no clue that it was a contiguous-
    // memory problem rather than a malformed PNG.
    LOG_ERR("PNG", "Inflate ring alloc failed: need %u contiguous bytes (scratch arena: %s); image dropped",
            static_cast<unsigned>(InflateReader::ringSizeFor(uncompressed)),
            scratchArena_ && scratchArena_->valid() ? "present but too small" : "none supplied");
    outOfMemory_ = true;
    end();
    return false;
  }
  reader_.setReadCallback(idatReadCallback);
  reader_.skipZlibHeader();  // PNG IDAT is a zlib stream (CMF + FLG)

  info.width = width_;
  info.height = height_;
  info.bitDepth = bitDepth_;
  info.colorType = colorType_;
  info.interlaced = interlaced_;
  if (interlaced_) {
    LOG_DBG("PNG", "Interlaced %ux%u: drawn from Adam7 pass 7, every second row", width_, height_);
  }
  started_ = true;
  return true;
}

bool PngStreamDecoder::findNextIdatChunk() {
  while (true) {
    uint32_t chunkLen;
    if (!readBE32(chunkLen)) return false;
    uint8_t chunkType[4];
    if (!readExactly(chunkType, 4)) return false;
    if (memcmp(chunkType, "IDAT", 4) == 0) {
      chunkBytesRemaining_ = chunkLen;
      return true;
    }
    if (!file_->seekCur(static_cast<int64_t>(chunkLen) + 4)) return false;  // data + CRC, unwrapped (see begin())
    if (memcmp(chunkType, "IEND", 4) == 0) return false;
  }
}

int PngStreamDecoder::idatReadCallback(uzlib_uncomp* uncomp) {
  auto* self = reinterpret_cast<PngStreamDecoder*>(uncomp);
  if (self->idatFinished_) return -1;

  while (self->chunkBytesRemaining_ == 0) {
    if (!self->file_->seekCur(4)) {  // skip CRC of the IDAT just consumed
      self->idatFinished_ = true;
      return -1;
    }
    if (!self->findNextIdatChunk()) {
      self->idatFinished_ = true;
      return -1;
    }
  }

  size_t toRead = sizeof(self->readBuf_);
  if (toRead > self->chunkBytesRemaining_) toRead = self->chunkBytesRemaining_;
  const int bytesRead = self->file_->read(self->readBuf_, toRead);
  if (bytesRead < 0) self->readFailed_ = true;
  if (bytesRead <= 0) {
    self->idatFinished_ = true;
    return -1;
  }
  self->chunkBytesRemaining_ -= bytesRead;

  // Hand uzlib the buffer; return the first byte directly per its callback ABI.
  uncomp->source = self->readBuf_ + 1;
  uncomp->source_limit = self->readBuf_ + bytesRead;
  return self->readBuf_[0];
}

bool PngStreamDecoder::decodeFilteredRow() {
  uint8_t filterType;
  if (!reader_.read(&filterType, 1)) return false;
  if (!reader_.read(currentRow_, rawRowBytes_)) return false;

  const int bpp = bytesPerPixel_;
  switch (filterType) {
    case PNG_FILTER_NONE:
      break;
    case PNG_FILTER_SUB:
      for (uint32_t i = bpp; i < rawRowBytes_; i++) currentRow_[i] += currentRow_[i - bpp];
      break;
    case PNG_FILTER_UP:
      for (uint32_t i = 0; i < rawRowBytes_; i++) currentRow_[i] += previousRow_[i];
      break;
    case PNG_FILTER_AVERAGE:
      for (uint32_t i = 0; i < rawRowBytes_; i++) {
        const uint8_t a = (i >= static_cast<uint32_t>(bpp)) ? currentRow_[i - bpp] : 0;
        currentRow_[i] += (a + previousRow_[i]) / 2;
      }
      break;
    case PNG_FILTER_PAETH:
      for (uint32_t i = 0; i < rawRowBytes_; i++) {
        const uint8_t a = (i >= static_cast<uint32_t>(bpp)) ? currentRow_[i - bpp] : 0;
        const uint8_t b = previousRow_[i];
        const uint8_t c = (i >= static_cast<uint32_t>(bpp)) ? previousRow_[i - bpp] : 0;
        currentRow_[i] += paethPredictor(a, b, c);
      }
      break;
    default:
      LOG_ERR("PNG", "Unknown filter type: %d", filterType);
      return false;
  }
  return true;
}

// Passes 1-6 of an interlaced image, inflated through currentRow_ and dropped (see nextRow()). previousRow_, still the
// row of zeros begin() made it, is what pass 7's first row filters against.
bool PngStreamDecoder::skipToLastPass() {
  size_t left = 0;
  for (int p = 0; p < ADAM7_LAST; ++p) left += passBytes(colorType_, bitDepth_, width_, height_, p);
  while (left > 0) {
    const size_t n = left < rawRowBytes_ ? left : rawRowBytes_;
    if (!reader_.read(currentRow_, n)) return false;
    left -= n;
  }
  lastPassReached_ = true;
  return true;
}

const uint8_t* PngStreamDecoder::advanceRow() {
  if (!started_ || rowsProduced_ >= height_) return nullptr;
  bool decode = true;
  if (interlaced_) {
    if (!lastPassReached_ && !skipToLastPass()) return nullptr;
    // Rows 2k and 2k + 1 are both pass 7's row k, the picture's row 2k + 1. An odd height's last row repeats the one
    // above it.
    decode = (rowsProduced_ & 1) == 0 && rowsProduced_ / 2 < lastPassRows_;
  }
  if (decode) {
    if (!decodeFilteredRow()) return nullptr;
    uint8_t* const decoded = currentRow_;  // the next row's filter history
    currentRow_ = previousRow_;
    previousRow_ = decoded;
  }
  rowsProduced_++;
  return previousRow_;
}

void PngStreamDecoder::buildSampleTables() {
  const unsigned count = 1u << bitDepth_;
  if (colorType_ == PNG_COLOR_PALETTE) {
    // An index past the palette draws entry 0, its alpha included.
    for (unsigned i = paletteSize_ > 0 ? paletteSize_ : 1; i < count; i++) {
      sampleGray_[i] = sampleGray_[0];
      sampleAlpha_[i] = sampleAlpha_[0];
    }
  } else if (colorType_ == PNG_COLOR_GRAYSCALE && bitDepth_ <= 8) {
    // The colour key is compared at the image's depth.
    const unsigned mask = count - 1;
    for (unsigned s = 0; s < count; s++) {
      sampleGray_[s] = static_cast<uint8_t>(s * 255 / mask);
      sampleAlpha_[s] = (hasColorKey_ && s == (keyGray_ & mask)) ? 0 : 255;
    }
  } else {
    return;
  }
  for (unsigned s = 0; s < count; s++) sampleOut_[s] = compositeOverWhite(sampleGray_[s], sampleAlpha_[s]);
}

bool PngStreamDecoder::skipRow() { return advanceRow() != nullptr; }

bool PngStreamDecoder::nextRow(uint8_t* grayOut, uint8_t* alphaOut) {
  if (!started_ || rowsProduced_ >= height_) return false;
  const uint8_t* src = advanceRow();
  if (!src) {
    LOG_ERR("PNG", "Failed to decode scanline %u", rowsProduced_);
    return false;
  }

  const uint32_t w = width_;
  const bool wantAlpha = (alphaOut != nullptr);

  switch (colorType_) {
    case PNG_COLOR_GRAYSCALE: {
      if (bitDepth_ == 16) {
        for (uint32_t x = 0; x < w; x++) {
          const uint16_t sample = (static_cast<uint16_t>(src[x * 2]) << 8) | src[x * 2 + 1];
          const uint8_t v = src[x * 2];  // high byte
          const uint8_t a = (hasColorKey_ && sample == keyGray_) ? 0 : 255;
          if (wantAlpha) {
            grayOut[x] = v;
            alphaOut[x] = a;
          } else {
            grayOut[x] = compositeOverWhite(v, a);
          }
        }
      } else {
        lookUpSamples(src, w, bitDepth_, wantAlpha ? sampleGray_ : sampleOut_, grayOut, sampleAlpha_, alphaOut);
      }
      break;
    }

    case PNG_COLOR_RGB: {
#if USE_SIMD_S3_PIE
      if (bitDepth_ == 8 && !hasColorKey_) {
        imageops::rgb24ToGraySpan(src, grayOut, w);
        if (wantAlpha) memset(alphaOut, 255, w);
        break;
      }
#endif
      const int stride = (bitDepth_ == 16) ? 6 : 3;
      for (uint32_t x = 0; x < w; x++) {
        const uint8_t* p = src + x * stride;
        const uint8_t r = p[0], g = (bitDepth_ == 16) ? p[2] : p[1], b = (bitDepth_ == 16) ? p[4] : p[2];
        const uint8_t v = rgbToGray(r, g, b);
        uint8_t a = 255;
        if (hasColorKey_) {
          // Compare at native depth: for 8-bit the key's low byte holds the sample.
          if (bitDepth_ == 16) {
            const uint16_t pr = (static_cast<uint16_t>(p[0]) << 8) | p[1];
            const uint16_t pg = (static_cast<uint16_t>(p[2]) << 8) | p[3];
            const uint16_t pb = (static_cast<uint16_t>(p[4]) << 8) | p[5];
            if (pr == keyR_ && pg == keyG_ && pb == keyB_) a = 0;
          } else if (r == (keyR_ & 0xFF) && g == (keyG_ & 0xFF) && b == (keyB_ & 0xFF)) {
            a = 0;
          }
        }
        if (wantAlpha) {
          grayOut[x] = v;
          alphaOut[x] = a;
        } else {
          grayOut[x] = compositeOverWhite(v, a);
        }
      }
      break;
    }

    case PNG_COLOR_PALETTE:
      lookUpSamples(src, w, bitDepth_, wantAlpha ? sampleGray_ : sampleOut_, grayOut, sampleAlpha_, alphaOut);
      break;

    case PNG_COLOR_GRAYSCALE_ALPHA: {
      const int stride = (bitDepth_ == 16) ? 4 : 2;
      for (uint32_t x = 0; x < w; x++) {
        const uint8_t v = src[x * stride];
        const uint8_t a = (bitDepth_ == 16) ? src[x * stride + 2] : src[x * stride + 1];
        if (wantAlpha) {
          grayOut[x] = v;
          alphaOut[x] = a;
        } else {
          grayOut[x] = compositeOverWhite(v, a);
        }
      }
      break;
    }

    case PNG_COLOR_RGBA: {
      const int stride = (bitDepth_ == 16) ? 8 : 4;
      for (uint32_t x = 0; x < w; x++) {
        const uint8_t* p = src + x * stride;
        const uint8_t r = p[0], g = (bitDepth_ == 16) ? p[2] : p[1], b = (bitDepth_ == 16) ? p[4] : p[2];
        const uint8_t v = rgbToGray(r, g, b);
        const uint8_t a = (bitDepth_ == 16) ? p[6] : p[3];
        if (wantAlpha) {
          grayOut[x] = v;
          alphaOut[x] = a;
        } else {
          grayOut[x] = compositeOverWhite(v, a);
        }
      }
      break;
    }

    default:
      memset(grayOut, 128, w);
      if (wantAlpha) memset(alphaOut, 255, w);
      break;
  }
  return true;
}
