#pragma once

#include <BuildArena.h>     // optional caller-owned scratch (see setScratchArena)
#include <HalStorage.h>     // FsFile
#include <InflateReader.h>  // uzlib streaming inflate

#include <cstddef>
#include <cstdint>

// Streaming PNG decoder built on uzlib (InflateReader) instead of PNGdec.
//
// Why: PNGdec's PNGIMAGE object is ~49.5 KB (32 KB zlib window + ~7 KB inflate
// state + 6.5 KB pixel buffer + 2 KB file buffer), which is *larger* than the
// 48 KB framebuffer the reader frees to make room for it — so `new PNG()` fails
// intermittently under heap fragmentation and images silently vanish. This
// decoder needs only the inherent DEFLATE window (≤32 KB, sized down for small
// images) plus a couple of scanline buffers — ~35 KB peak, comfortably inside
// the freed framebuffer. It reuses the same uzlib path already used for cover
// thumbnails.
//
// Pull/iterator model: begin() parses the header and primes the inflate stream;
// nextRow() returns one source scanline at a time, top to bottom. Callers keep
// their own scaling/dithering/output loops.
//
// Supported: colour types 0/2/3/4/6, bit depths 1/2/4/8/16, all five scanline
// filters. Alpha (channel alpha or tRNS) is honoured. An Adam7-interlaced image
// comes out at half its rows: see nextRow().
class PngStreamDecoder {
 public:
  struct Info {
    uint32_t width = 0;
    uint32_t height = 0;
    uint8_t bitDepth = 0;
    uint8_t colorType = 0;
    bool interlaced = false;  // Adam7 (IHDR interlace method 1)
  };

  PngStreamDecoder()
      : file_(nullptr),
        width_(0),
        height_(0),
        bitDepth_(0),
        colorType_(0),
        bytesPerPixel_(0),
        rawRowBytes_(0),
        rowsProduced_(0),
        interlaced_(false),
        lastPassReached_(false),
        lastPassRows_(0),
        currentRow_(nullptr),
        previousRow_(nullptr),
        chunkBytesRemaining_(0),
        idatFinished_(false),
        readBuf_{},
        sampleGray_{},
        sampleAlpha_{},
        sampleOut_{},
        paletteSize_(0),
        hasColorKey_(false),
        keyGray_(0),
        keyR_(0),
        keyG_(0),
        keyB_(0),
        started_(false),
        outOfMemory_(false),
        readFailed_(false) {}
  ~PngStreamDecoder();
  PngStreamDecoder(const PngStreamDecoder&) = delete;
  PngStreamDecoder& operator=(const PngStreamDecoder&) = delete;

  // Parse signature + IHDR + PLTE/tRNS up to the first IDAT and initialise the
  // inflate stream. Fills `info`. Returns false on a malformed, unsupported or
  // oversized image, or if buffer allocation fails.
  bool begin(FsFile& file, Info& info);
  // begin() failed because a buffer could not be allocated: the image may well decode with more memory.
  bool outOfMemory() const { return outOfMemory_; }
  // A read from the card failed (an error, not the short count of a file that ends) since begin(): begin() or a row
  // that failed may well succeed next time. Any other failure is the file's: its header or data, the same each try.
  bool readFailed() const { return readFailed_; }

  // The blocks begin() takes for an image with this header, from the scratch arena when it has room for all of them
  // and otherwise from the heap: two scanline buffers of rowBytes, then the inflate ring. The ring is the image's whole
  // inflated stream, at most the 32 KB DEFLATE window (wholeWindow), so an icon's is a few hundred bytes. All zero for
  // a header begin() refuses. A caller's memory gate charges these, so they are sized here, where begin() sizes them.
  struct Scratch {
    size_t rowBytes = 0;
    size_t ringBytes = 0;
    bool wholeWindow = false;
  };
  static Scratch scratchFor(const Info& info);

  // Draw the inflate ring and the two scanline buffers from `arena` instead of the heap.
  // Call BEFORE begin(); ignored once begin() has allocated.
  //
  // These three are the largest per-decode blocks (ring ≤32 KB + 2 x rawRowBytes), and a warm
  // pass decodes many images back to back — on a no-compaction heap that churn is what breaks
  // up the contiguous region a later framebuffer realloc needs (see
  // docs/memory-allocation-strategy.md, rule 4). Sourcing them from a caller-owned arena keeps
  // the whole pass to one allocation.
  //
  // The arena must outlive this decoder. Allocation is scoped to one reserveBlock() released
  // by end()/~PngStreamDecoder, so consecutive decoders over the same arena reuse the bytes
  // rather than stacking. Falls back to the heap for any block the arena cannot satisfy, so a
  // too-small arena degrades in speed, never in correctness.
  void setScratchArena(BuildArena* arena) { scratchArena_ = arena; }

  // Decode the next source scanline (top to bottom).
  //   grayOut  : receives `info.width` 8-bit grayscale samples. When alphaOut is
  //              null, transparent pixels are composited over white (the opaque
  //              "draw onto a blank page" behaviour the reader and BMP paths want).
  //   alphaOut : optional; when non-null, receives `info.width` 8-bit alpha
  //              values and grayOut holds the *uncomposited* brightness, so an
  //              overlay caller can skip transparent pixels and keep the pixels
  //              underneath. Pass null when you don't need alpha.
  // Returns false when all rows have been produced or on a decode error.
  //
  // An interlaced image gives `info.height` rows too, from its last Adam7 pass alone: pass 7 holds the picture's odd
  // rows (1, 3, 5, ...) whole, and rows 2k and 2k + 1 both come out as row 2k + 1. The even rows are spread over passes
  // 1-6, which come first in the stream: joining them to pass 7 would mean keeping half the picture until it arrives.
  // Their bytes are inflated and dropped, so a downscaled picture loses little, but a 1-px horizontal line on an even
  // row is gone at any scale.
  bool nextRow(uint8_t* grayOut, uint8_t* alphaOut = nullptr);

  // Inflate and reverse-filter the next row without converting it to grayscale.
  // This preserves PNG filter history for rows discarded by a downscaler.
  bool skipRow();

  // Release buffers. Idempotent; also called by the destructor.
  void end();

 private:
  // uzlib read callback. InflateReader (hence its uzlib_uncomp) is the first
  // member, so uzlib_uncomp* casts back to PngStreamDecoder*.
  static int idatReadCallback(uzlib_uncomp* uncomp);
  bool readExactly(void* dst, size_t bytes);  // from file_; an error sets readFailed_
  bool readBE32(uint32_t& value);
  bool findNextIdatChunk();
  bool decodeFilteredRow();     // inflate + reverse-filter into currentRow_
  const uint8_t* advanceRow();  // the next row's reverse-filtered bytes, or null at the end or on an error
  bool skipToLastPass();        // an interlaced image: inflate and drop passes 1-6
  void buildSampleTables();

  InflateReader reader_;  // MUST be first member (see idatReadCallback)
  FsFile* file_ = nullptr;

  uint32_t width_ = 0;
  uint32_t height_ = 0;
  uint8_t bitDepth_ = 0;
  uint8_t colorType_ = 0;
  uint8_t bytesPerPixel_ = 0;  // for the reverse filter (sub-byte depths use 1)
  uint32_t rawRowBytes_ = 0;
  uint32_t rowsProduced_ = 0;
  bool interlaced_ = false;
  bool lastPassReached_ = false;  // interlaced: passes 1-6 are behind the inflate stream
  uint32_t lastPassRows_ = 0;     // interlaced: rows in pass 7, height / 2

  uint8_t* currentRow_ = nullptr;
  uint8_t* previousRow_ = nullptr;
  // Optional caller-owned scratch (see setScratchArena). When set and the reservation
  // succeeds, currentRow_/previousRow_/the ring point INTO the arena and must not be freed;
  // arenaOwnsBuffers_ records that so end() frees the right things.
  BuildArena* scratchArena_ = nullptr;
  BuildArena::Block scratchBlock_;
  bool arenaOwnsBuffers_ = false;

  uint32_t chunkBytesRemaining_ = 0;
  bool idatFinished_ = false;

  uint8_t readBuf_[2048];  // IDAT feed buffer for uzlib

  // Palette and grayscale images of up to 8 bits a sample: what each sample value stands for, so a row converts with
  // one table lookup per pixel. The grey (a palette entry's luma), its alpha (tRNS: the palette's alpha, or 0 for
  // the grayscale colour key; 255 otherwise) and the two composited over white. Palette entries are converted to
  // grey as PLTE is read: the RGB palette itself is never kept.
  uint8_t sampleGray_[256];
  uint8_t sampleAlpha_[256];
  uint8_t sampleOut_[256];
  int paletteSize_ = 0;

  // tRNS colour-key for grayscale / truecolour images.
  bool hasColorKey_ = false;
  uint16_t keyGray_ = 0;
  uint16_t keyR_ = 0, keyG_ = 0, keyB_ = 0;

  bool started_ = false;
  bool outOfMemory_ = false;
  bool readFailed_ = false;
};
