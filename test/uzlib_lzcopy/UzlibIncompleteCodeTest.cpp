// A dynamic Huffman block may define an incomplete code (uzlib builds its trees without checking
// completeness). A bit pattern that is no code of it makes tinf_decode_symbol() return
// TINF_DATA_ERROR. tinf_inflate_block_data() took that negative value for a literal (writing
// 0xFD) or, from the distance tree, for an index into dist_bits/dist_base (reading before both
// tables). Found by the image decoder review of 2026-11-30; both now end the stream with
// TINF_DATA_ERROR (scripts/uzlib_patches/0002-tinflate-negative-symbol.patch).
//
// The streams are built here bit by bit, so what each one holds is spelled out below.

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "uzlib.h"

namespace {

// Deflate's bit order (RFC 1951 3.1.1): fields and extra bits least significant bit first,
// Huffman codes most significant bit first, bytes filled from their low bit.
struct DeflateBits {
  std::vector<uint8_t> bytes;
  uint8_t acc = 0;
  int count = 0;

  void put(const unsigned bit) {
    acc = static_cast<uint8_t>(acc | (bit << count));
    if (++count == 8) {
      bytes.push_back(acc);
      acc = 0;
      count = 0;
    }
  }
  void field(const uint32_t value, const int n) {
    for (int i = 0; i < n; ++i) put((value >> i) & 1U);
  }
  void code(const uint32_t value, const int n) {
    for (int i = n - 1; i >= 0; --i) put((value >> i) & 1U);
  }
  std::vector<uint8_t> finish() {
    if (count) bytes.push_back(acc);
    return bytes;
  }
};

// One final dynamic block's header. Literal/length code: 'A' (1 bit, code 0), end of block
// (2 bits, code 10) and, with `withLength`, length symbol 257 (2 bits, code 11, a match of 3):
// without it, 11 is no code. Distance code: symbol 0 alone (1 bit, code 0), so 1 is no code.
// The code-length code gives symbols 0, 1, 2 and 18 two bits each: 00, 01, 10, 11.
void dynamicBlockHeader(DeflateBits& w, const bool withLength) {
  w.field(1, 1);                   // BFINAL
  w.field(2, 2);                   // BTYPE: dynamic Huffman
  w.field(withLength ? 1 : 0, 5);  // HLIT: 257 or 258 literal/length lengths
  w.field(0, 5);                   // HDIST: one distance length
  w.field(14, 4);                  // HCLEN: 18 code-length code lengths, in the order below
  static constexpr int ORDER[18] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1};
  for (const int symbol : ORDER) w.field(symbol == 0 || symbol == 1 || symbol == 2 || symbol == 18 ? 2 : 0, 3);
  const auto zeros = [&w](const int n) {  // code-length symbol 18: n (11-138) zero lengths
    w.code(0b11, 2);
    w.field(static_cast<uint32_t>(n - 11), 7);
  };
  zeros(65);        // literals 0-64
  w.code(0b01, 2);  // 'A' (65): length 1
  zeros(138);       // literals 66-203
  zeros(52);        // literals 204-255
  w.code(0b10, 2);  // end of block (256): length 2
  if (withLength) {
    w.code(0b10, 2);  // length symbol 257: length 2
  }
  w.code(0b01, 2);  // distance symbol 0: length 1
}

// Raw deflate in, at most out.size() bytes out. Returns uzlib's result; `produced` the bytes written.
int inflate(const std::vector<uint8_t>& stream, std::vector<uint8_t>& out, size_t& produced) {
  TINF_DATA d;
  memset(&d, 0, sizeof d);
  uzlib_uncompress_init(&d, nullptr, 0);
  d.source = stream.data();
  d.source_limit = stream.data() + stream.size();
  d.source_read_cb = nullptr;
  d.dest_start = out.data();
  d.dest = out.data();
  d.dest_limit = out.data() + out.size();
  int result = TINF_OK;
  while (result == TINF_OK && d.dest < d.dest_limit) result = uzlib_uncompress(&d);
  produced = static_cast<size_t>(d.dest - out.data());
  return result;
}

}  // namespace

// 'A', then ones: 1, 11, 111, ... match no literal/length code, and 16 bits end the search.
TEST(UzlibIncompleteCode, ALiteralThatIsNoCodeEndsTheStream) {
  DeflateBits w;
  dynamicBlockHeader(w, false);
  w.code(0, 1);             // 'A'
  w.field(0xFFFFFFFF, 32);  // no code: twice over
  w.field(0xFFFFFFFF, 32);
  const std::vector<uint8_t> stream = w.finish();

  std::vector<uint8_t> out(64, 0);
  size_t produced = 0;
  EXPECT_EQ(inflate(stream, out, produced), TINF_DATA_ERROR);
  ASSERT_EQ(produced, 1u) << "the error became a literal";
  EXPECT_EQ(out[0], 'A');
}

// 'A', a match of 3, then a distance that is no code of the distance tree.
TEST(UzlibIncompleteCode, ADistanceThatIsNoCodeEndsTheStream) {
  DeflateBits w;
  dynamicBlockHeader(w, true);
  w.code(0, 1);             // 'A'
  w.code(0b11, 2);          // length symbol 257: a match of 3, no extra bits
  w.field(0xFFFFFFFF, 32);  // distance: no code
  w.field(0xFFFFFFFF, 32);
  const std::vector<uint8_t> stream = w.finish();

  std::vector<uint8_t> out(64, 0);
  size_t produced = 0;
  EXPECT_EQ(inflate(stream, out, produced), TINF_DATA_ERROR);
  EXPECT_EQ(produced, 1u);
  EXPECT_EQ(out[0], 'A');
}

// The same header with codes that exist decodes, so the two failures above are the missing codes'.
TEST(UzlibIncompleteCode, TheSameTreesDecodeTheirOwnCodes) {
  DeflateBits w;
  dynamicBlockHeader(w, true);
  w.code(0, 1);     // 'A'
  w.code(0b11, 2);  // a match of 3
  w.code(0, 1);     // distance symbol 0: 1 back
  w.code(0b10, 2);  // end of block
  const std::vector<uint8_t> stream = w.finish();

  std::vector<uint8_t> out(64, 0);
  size_t produced = 0;
  EXPECT_EQ(inflate(stream, out, produced), TINF_DONE);
  ASSERT_EQ(produced, 4u);
  EXPECT_EQ(memcmp(out.data(), "AAAA", 4), 0);
}
