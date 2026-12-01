#include "InflateReader.h"

#include <algorithm>
#include <cstring>
#include <type_traits>

namespace {
constexpr size_t INFLATE_DICT_SIZE = 32768;
}

// Guarantee the cast pattern in the header comment is valid.
static_assert(std::is_standard_layout<InflateReader>::value,
              "InflateReader must be standard-layout for the uzlib callback cast to work");

InflateReader::~InflateReader() { deinit(); }

size_t InflateReader::ringSizeFor(const size_t expectedOutputSize) {
  // Total output ≤ ring size guarantees no back-reference can outrun the ring, so a
  // known-small stream gets a correspondingly small ring. The 512 B floor guards
  // degenerate sizes (0 = unknown-empty entries) without meaningfully costing heap.
  return (expectedOutputSize == 0) ? INFLATE_DICT_SIZE
                                   : std::min(INFLATE_DICT_SIZE, std::max<size_t>(expectedOutputSize, 512));
}

bool InflateReader::init(const bool streaming, const size_t expectedOutputSize) {
  deinit();  // free any previously allocated ring buffer and reset state

  size_t dictSize = 0;
  if (streaming) {
    dictSize = ringSizeFor(expectedOutputSize);
    ringBuffer = static_cast<uint8_t*>(malloc(dictSize));
    if (!ringBuffer) return false;
    ownsRing_ = true;
    memset(ringBuffer, 0, dictSize);
  }

  uzlib_uncompress_init(&decomp, ringBuffer, ringBuffer ? dictSize : 0);
  takeFastTables();
  return true;
}

bool InflateReader::initWithExternalRing(uint8_t* ring, const size_t ringSize) {
  deinit();
  if (!ring || ringSize == 0) return false;
  ringBuffer = ring;
  ownsRing_ = false;
  memset(ringBuffer, 0, ringSize);
  uzlib_uncompress_init(&decomp, ringBuffer, ringSize);
  takeFastTables();
  return true;
}

// uzlib decodes a Huffman code bit by bit, a call and a loop pass per bit; with the tables most codes take one lookup
// (scripts/uzlib_patches/0003-tinflate-table-huffman.patch). Taken per stream and given back by deinit(), so a reader
// holds nothing between streams; a heap without 2 KB leaves the stream on the bit-by-bit decode.
void InflateReader::takeFastTables() {
  fastTables_ = static_cast<unsigned short*>(malloc(TINF_FAST_ENTRIES * sizeof(unsigned short)));
  decomp.fast_buf = fastTables_;
}

void InflateReader::deinit() {
  if (ringBuffer) {
    if (ownsRing_) free(ringBuffer);
    ringBuffer = nullptr;
  }
  ownsRing_ = true;
  free(fastTables_);
  fastTables_ = nullptr;
  memset(&decomp, 0, sizeof(decomp));
}

void InflateReader::setSource(const uint8_t* src, size_t len) {
  decomp.source = src;
  decomp.source_limit = src + len;
}

void InflateReader::setReadCallback(int (*cb)(struct uzlib_uncomp*)) { decomp.source_read_cb = cb; }

void InflateReader::skipZlibHeader() {
  uzlib_get_byte(&decomp);
  uzlib_get_byte(&decomp);
}

bool InflateReader::read(uint8_t* dest, size_t len) {
  if (!ringBuffer) {
    // One-shot mode: back-references use absolute offset from dest_start.
    // Valid only when read() is called once with the full output buffer.
    decomp.dest_start = dest;
  }
  decomp.dest = dest;
  decomp.dest_limit = dest + len;

  const int res = uzlib_uncompress(&decomp);
  if (res < 0) return false;
  return decomp.dest == decomp.dest_limit;
}

InflateStatus InflateReader::readAtMost(uint8_t* dest, size_t maxLen, size_t* produced) {
  if (!ringBuffer) {
    // One-shot mode: back-references use absolute offset from dest_start.
    // Valid only when readAtMost() is called once with the full output buffer.
    decomp.dest_start = dest;
  }
  decomp.dest = dest;
  decomp.dest_limit = dest + maxLen;

  const int res = uzlib_uncompress(&decomp);
  *produced = static_cast<size_t>(decomp.dest - dest);

  if (res == TINF_DONE) return InflateStatus::Done;
  if (res < 0) return InflateStatus::Error;
  return InflateStatus::Ok;
}
