#pragma once

// JPEG files edited in a test, segment by segment: tables defined again before the scan, other tables, oversized
// segments. Each case says what it holds.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace jpeg_test {

inline std::vector<uint8_t> readFile(const std::string& path) {
  std::vector<uint8_t> bytes;
  FILE* fp = std::fopen(path.c_str(), "rb");
  if (!fp) return bytes;
  for (int c; (c = std::fgetc(fp)) != EOF;) bytes.push_back(static_cast<uint8_t>(c));
  std::fclose(fp);
  return bytes;
}

struct Segment {
  size_t at = 0;       // the marker's 0xFF
  uint8_t marker = 0;  // the byte after it
  size_t bytes = 0;    // marker, length field and contents
};

// The segments after SOI up to the first SOS, that one included. Empty for a stream that does not open with SOI.
inline std::vector<Segment> headerSegments(const std::vector<uint8_t>& jpg) {
  std::vector<Segment> out;
  if (jpg.size() < 4 || jpg[0] != 0xFF || jpg[1] != 0xD8) return out;
  size_t at = 2;
  while (at + 4 <= jpg.size() && jpg[at] == 0xFF) {
    const size_t len = (static_cast<size_t>(jpg[at + 2]) << 8) | jpg[at + 3];
    out.push_back({at, jpg[at + 1], 2 + len});
    if (jpg[at + 1] == 0xDA) break;
    at += 2 + len;
  }
  return out;
}

// `jpg` with `extra` inserted just before its first SOS: after the file's own tables.
inline std::vector<uint8_t> beforeScan(const std::vector<uint8_t>& jpg, const std::vector<uint8_t>& extra) {
  std::vector<uint8_t> out;
  for (const Segment& s : headerSegments(jpg)) {
    if (s.marker != 0xDA) continue;
    out.assign(jpg.begin(), jpg.begin() + static_cast<std::ptrdiff_t>(s.at));
    out.insert(out.end(), extra.begin(), extra.end());
    out.insert(out.end(), jpg.begin() + static_cast<std::ptrdiff_t>(s.at), jpg.end());
  }
  return out;
}

// `jpg` with `extra` inserted just after SOI: before the file's own tables.
inline std::vector<uint8_t> afterSoi(const std::vector<uint8_t>& jpg, const std::vector<uint8_t>& extra) {
  std::vector<uint8_t> out(jpg.begin(), jpg.begin() + 2);
  out.insert(out.end(), extra.begin(), extra.end());
  out.insert(out.end(), jpg.begin() + 2, jpg.end());
  return out;
}

// Every DHT and DQT segment of `jpg`, one after another.
inline std::vector<uint8_t> tableSegments(const std::vector<uint8_t>& jpg) {
  std::vector<uint8_t> out;
  for (const Segment& s : headerSegments(jpg)) {
    if (s.marker != 0xC4 && s.marker != 0xDB) continue;
    out.insert(out.end(), jpg.begin() + static_cast<std::ptrdiff_t>(s.at),
               jpg.begin() + static_cast<std::ptrdiff_t>(s.at + s.bytes));
  }
  return out;
}

// The (class, id) of each Huffman table and the id of each quantiser table `jpg` defines.
inline std::pair<std::vector<std::pair<uint8_t, uint8_t>>, std::vector<uint8_t>> tableIds(
    const std::vector<uint8_t>& jpg) {
  std::vector<std::pair<uint8_t, uint8_t>> huffman;
  std::vector<uint8_t> quantisers;
  for (const Segment& s : headerSegments(jpg)) {
    size_t at = s.at + 4;
    const size_t end = s.at + s.bytes;
    if (s.marker == 0xC4) {
      while (at + 17 <= end) {
        size_t np = 0;
        for (int i = 0; i < 16; ++i) np += jpg[at + 1 + i];
        huffman.emplace_back(static_cast<uint8_t>(jpg[at] >> 4), static_cast<uint8_t>(jpg[at] & 15));
        at += 17 + np;
      }
    } else if (s.marker == 0xDB) {
      for (; at + 65 <= end; at += 65) quantisers.push_back(static_cast<uint8_t>(jpg[at] & 15));
    }
  }
  return {huffman, quantisers};
}

inline void appendSegment(std::vector<uint8_t>& out, const uint8_t marker, const std::vector<uint8_t>& contents) {
  const size_t len = contents.size() + 2;
  out.insert(out.end(), {0xFF, marker, static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(len)});
  out.insert(out.end(), contents.begin(), contents.end());
}

// One Huffman table's part of a DHT segment: `count` codes of `length` bits, the symbols 0, 1, 2, ...
inline std::vector<uint8_t> huffmanTable(const uint8_t cls, const uint8_t id, const int length, const int count) {
  std::vector<uint8_t> t = {static_cast<uint8_t>(cls << 4 | id)};
  for (int i = 1; i <= 16; ++i) t.push_back(static_cast<uint8_t>(i == length ? count : 0));
  for (int s = 0; s < count; ++s) t.push_back(static_cast<uint8_t>(s));
  return t;
}

// A DQT segment of one 8-bit table, every entry `value`.
inline std::vector<uint8_t> flatQuantiser(const uint8_t id, const uint8_t value) {
  std::vector<uint8_t> seg;
  std::vector<uint8_t> contents(1, id);
  contents.insert(contents.end(), 64, value);
  appendSegment(seg, 0xDB, contents);
  return seg;
}

}  // namespace jpeg_test
