// uzlib's inflate with a 32-bit bit buffer and lookup tables for the Huffman codes
// (scripts/uzlib_patches/0003-tinflate-table-huffman.patch). The buffer reads up to four bytes ahead of the bits it
// has used, so the end of the input is where it differs from the bit-at-a-time reader it replaced: zero bits past the
// end are counted and a decode that takes one fails, and a stored block takes its bytes from the buffer first. The
// tables decode only codes of at most TINF_FAST_BITS bits of a tree that is not over-subscribed, and must decode them
// as the bit-by-bit walk does; a stream without tables (fast_buf NULL) is decoded by that walk alone.
//
// Real streams come from the test corpus: every deflated entry of every EPUB under test/epubs, checked against the
// CRC-32 and size the archive gives for it.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "uzlib.h"

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

namespace {

uint32_t crc32(const Bytes& data) {
  uint32_t crc = 0xFFFFFFFFu;
  for (const uint8_t byte : data) {
    crc ^= byte;
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

uint32_t le16(const Bytes& b, const size_t at) { return b[at] | (b[at + 1] << 8); }
uint32_t le32(const Bytes& b, const size_t at) { return le16(b, at) | (le16(b, at + 2) << 16); }

struct Entry {
  std::string name;
  Bytes deflated;
  uint32_t crc;
  uint32_t size;
};

// The deflated entries of a ZIP, from its central directory.
std::vector<Entry> deflatedEntries(const fs::path& zip) {
  std::ifstream in(zip, std::ios::binary);
  const Bytes b{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  std::vector<Entry> out;
  size_t eocd = b.size() >= 22 ? b.size() - 22 : 0;
  while (eocd > 0 && le32(b, eocd) != 0x06054b50u) --eocd;
  if (le32(b, eocd) != 0x06054b50u) return out;
  size_t at = le32(b, eocd + 16);
  for (uint32_t n = le16(b, eocd + 10); n > 0 && at + 46 <= b.size() && le32(b, at) == 0x02014b50u; --n) {
    const uint32_t method = le16(b, at + 10), crc = le32(b, at + 16), csize = le32(b, at + 20);
    const uint32_t usize = le32(b, at + 24), nameLen = le16(b, at + 28), extra = le16(b, at + 30);
    const uint32_t comment = le16(b, at + 32), local = le32(b, at + 42);
    const std::string name(b.begin() + static_cast<long>(at) + 46, b.begin() + static_cast<long>(at + 46 + nameLen));
    at += 46 + nameLen + extra + comment;
    if (method != 8 || usize == 0 || local + 30 > b.size()) continue;
    const size_t data = local + 30 + le16(b, local + 26) + le16(b, local + 28);
    if (data + csize > b.size()) continue;
    out.push_back(
        {name, Bytes(b.begin() + static_cast<long>(data), b.begin() + static_cast<long>(data + csize)), crc, usize});
  }
  return out;
}

// How a stream is read: the whole output in one buffer (no ring) or through a 32 KB ring `window` bytes at a time; the
// input in memory (chunk 0) or from a callback `chunk` bytes at a time; with lookup tables or without.
struct Mode {
  bool ring;
  size_t window;
  size_t chunk;
  bool tables;
  const char* name;
};

constexpr Mode kModes[] = {
    {false, 0, 0, true, "one buffer, input in memory, tables"},
    {false, 0, 0, false, "one buffer, input in memory, bit by bit"},
    {true, 1, 1, true, "ring, 1 byte out, 1 byte in, tables"},
    {true, 7, 4096, true, "ring, 7 bytes out, 4 KB in, tables"},
    {true, 4096, 7, false, "ring, 4 KB out, 7 bytes in, bit by bit"},
    {true, 65536, 0, true, "ring, 64 KB out, input in memory, tables"},
};

struct Feed {
  TINF_DATA d;  // first: the callback gets a TINF_DATA*
  const Bytes* in;
  size_t pos;
  size_t chunk;
};

// uzlib's read callback: the next byte, with the rest of a `chunk`-byte piece left in source/source_limit.
int feed(TINF_DATA* d) {
  Feed* f = reinterpret_cast<Feed*>(d);
  if (f->pos >= f->in->size()) return -1;
  const size_t n = std::min(f->chunk, f->in->size() - f->pos);
  const uint8_t* at = f->in->data() + f->pos;
  d->source = at + 1;
  d->source_limit = at + n;
  f->pos += n;
  return at[0];
}

struct Inflated {
  Bytes out;
  int status = TINF_OK;  // TINF_DONE, an error (< 0), or TINF_OK when `limit` bytes came out first
};

Inflated inflate(const Bytes& in, const Mode& m, const size_t limit) {
  static unsigned short tables[TINF_FAST_ENTRIES];
  Feed f;
  memset(&f, 0, sizeof f);
  f.in = &in;
  f.chunk = m.chunk;
  Bytes ring(m.ring ? 32768 : 0);
  uzlib_uncompress_init(&f.d, m.ring ? ring.data() : nullptr, m.ring ? 32768u : 0u);
  f.d.fast_buf = m.tables ? tables : nullptr;
  if (m.chunk) {
    f.d.source_read_cb = feed;
  } else {
    f.d.source = in.data();
    f.d.source_limit = in.data() + in.size();
  }
  Inflated r;
  if (!m.ring) {
    r.out.assign(limit, 0);
    f.d.dest_start = f.d.dest = r.out.data();
    f.d.dest_limit = r.out.data() + limit;
    r.status = uzlib_uncompress(&f.d);
    r.out.resize(static_cast<size_t>(f.d.dest - r.out.data()));
    return r;
  }
  Bytes window(m.window);
  while (r.out.size() < limit) {
    f.d.dest_start = f.d.dest = window.data();
    f.d.dest_limit = window.data() + std::min(m.window, limit - r.out.size());
    r.status = uzlib_uncompress(&f.d);
    r.out.insert(r.out.end(), window.data(), f.d.dest);
    if (r.status != TINF_OK) break;
  }
  return r;
}

std::vector<Entry> corpus() {
  std::vector<Entry> all;
  for (const auto& e : fs::directory_iterator(CORPUS_DIR)) {
    if (e.path().extension() != ".epub") continue;
    for (Entry& entry : deflatedEntries(e.path())) all.push_back(std::move(entry));
  }
  return all;
}

bool isPrefix(const Bytes& a, const Bytes& b) {
  return a.size() <= b.size() && std::equal(a.begin(), a.end(), b.begin());
}

// Deflate's bit order (RFC 1951 3.1.1): fields least significant bit first, Huffman codes most significant first.
struct DeflateBits {
  Bytes bytes;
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
  void align() {
    while (count) put(0);
  }
};

}  // namespace

// Every real stream, every way of reading it: the archive's bytes, and uzlib's end of stream.
TEST(UzlibTableHuffman, EveryEpubEntryInflatesInEveryMode) {
  const std::vector<Entry> entries = corpus();
  ASSERT_GT(entries.size(), 100u);
  for (const Entry& entry : entries) {
    for (const Mode& m : kModes) {
      const Inflated r = inflate(entry.deflated, m, entry.size + 1);
      ASSERT_EQ(r.status, TINF_DONE) << entry.name << ", " << m.name;
      ASSERT_EQ(r.out.size(), entry.size) << entry.name << ", " << m.name;
      ASSERT_EQ(crc32(r.out), entry.crc) << entry.name << ", " << m.name;
    }
  }
}

// A stream cut anywhere fails, and what it wrote is the stream's own beginning: no byte made of the zero bits the
// buffer holds past the end. (The bit-at-a-time reader copied one last back-reference out of them before it failed.)
TEST(UzlibTableHuffman, ACutStreamFailsWithOnlyItsOwnBytes) {
  const std::vector<Entry> entries = corpus();
  int cuts = 0;
  for (size_t i = 0; i < entries.size(); i += 7) {
    const Entry& entry = entries[i];
    const Inflated whole = inflate(entry.deflated, kModes[0], entry.size + 1);
    ASSERT_EQ(whole.status, TINF_DONE);
    const size_t step = entry.deflated.size() / 41 + 1;
    for (size_t len = 0; len < entry.deflated.size(); len += step) {
      const Bytes cut(entry.deflated.begin(), entry.deflated.begin() + static_cast<long>(len));
      for (const Mode& m : {kModes[0], kModes[1], kModes[2], kModes[4]}) {
        const Inflated r = inflate(cut, m, entry.size + 1);
        ++cuts;
        EXPECT_LT(r.status, 0) << entry.name << " cut at " << len << ", " << m.name;
        EXPECT_TRUE(isPrefix(r.out, whole.out)) << entry.name << " cut at " << len << ", " << m.name;
      }
    }
  }
  EXPECT_GT(cuts, 1000);
}

// A stored block that ends the input: its length fields and first bytes are already in the bit buffer when it starts,
// at any bit offset the block before it ends on, and its last byte is the input's.
TEST(UzlibTableHuffman, AStoredBlockAtTheEndOfTheInputInflates) {
  for (int lead = 0; lead < 9; ++lead) {
    for (const int stored : {0, 1, 3, 4, 5, 300}) {
      DeflateBits w;
      w.field(0, 1);  // a fixed-Huffman block, not final, of `lead` literals 'a'
      w.field(1, 2);
      for (int k = 0; k < lead; ++k) w.code(0x30 + 'a', 8);  // literals 0-143: 8 bits, 0x30 + value
      w.code(0, 7);                                          // end of block (256): 7 bits, 0
      w.field(1, 1);                                         // the final block, stored
      w.field(0, 2);
      w.align();
      w.field(static_cast<uint32_t>(stored), 16);
      w.field(static_cast<uint32_t>(~stored & 0xFFFF), 16);
      Bytes want(static_cast<size_t>(lead), 'a');
      for (int k = 0; k < stored; ++k) {
        w.field(static_cast<uint32_t>('0' + k % 10), 8);
        want.push_back(static_cast<uint8_t>('0' + k % 10));
      }
      for (const Mode& m : kModes) {
        const Inflated r = inflate(w.bytes, m, want.size() + 1);
        EXPECT_EQ(r.status, TINF_DONE) << lead << " literals, " << stored << " stored, " << m.name;
        EXPECT_EQ(r.out, want) << lead << " literals, " << stored << " stored, " << m.name;
        if (stored > 0) {  // one byte short: the block's last byte is missing
          const Bytes cut(w.bytes.begin(), w.bytes.end() - 1);
          EXPECT_LT(inflate(cut, m, want.size() + 1).status, 0) << lead << ", " << stored << ", " << m.name;
        }
      }
    }
  }
}

// Trees no valid stream has: incomplete (a bit pattern that is no code) and over-subscribed (more codes of a length
// than there is room for, which gets no table). With and without tables the same bytes come out and the same error.
TEST(UzlibTableHuffman, TablesDecodeOddTreesAsTheBitWalkDoes) {
  // Literal/length lengths: 'A' 1 bit, 'B' 1 bit, end of block 2 bits (over-subscribed: three codes where two 1-bit
  // ones fill the tree), or 'A' 2 bits, end of block 2 bits (incomplete: codes 10 and 11 are none).
  for (const bool overSubscribed : {true, false}) {
    DeflateBits w;
    w.field(1, 1);
    w.field(2, 2);
    w.field(0, 5);   // HLIT 257
    w.field(0, 5);   // HDIST 1
    w.field(14, 4);  // HCLEN 18
    static constexpr int ORDER[18] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1};
    for (const int symbol : ORDER) w.field(symbol == 0 || symbol == 1 || symbol == 2 || symbol == 18 ? 2 : 0, 3);
    const auto zeros = [&w](const int n) {
      w.code(0b11, 2);
      w.field(static_cast<uint32_t>(n - 11), 7);
    };
    zeros(65);  // 0-64
    if (overSubscribed) {
      w.code(0b01, 2);  // 'A': 1
      w.code(0b01, 2);  // 'B': 1
      zeros(138);       // 67-204
      zeros(51);        // 205-255
    } else {
      w.code(0b10, 2);  // 'A': 2
      zeros(138);       // 66-203
      zeros(52);        // 204-255
    }
    w.code(0b10, 2);                                                           // end of block: 2
    w.code(0b01, 2);                                                           // distance symbol 0: 1
    for (int k = 0; k < 40; ++k) w.code(static_cast<uint32_t>(k * 7 % 4), 2);  // some codes, some no code
    const Bytes stream = w.bytes;
    for (const Mode& m : kModes) {
      if (!m.tables) continue;
      Mode walk = m;
      walk.tables = false;
      const Inflated withTables = inflate(stream, m, 1000);
      const Inflated bitByBit = inflate(stream, walk, 1000);
      EXPECT_EQ(withTables.status, bitByBit.status)
          << (overSubscribed ? "over-subscribed, " : "incomplete, ") << m.name;
      EXPECT_EQ(withTables.out, bitByBit.out) << (overSubscribed ? "over-subscribed, " : "incomplete, ") << m.name;
    }
  }
}
