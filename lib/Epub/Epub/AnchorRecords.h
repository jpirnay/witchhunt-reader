#pragma once

#include <BufferedFileIO.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

// The records of a chapter's anchor map in its section file: an id (u32 length, bytes) and its page (u16). A chapter
// can have tens of thousands, so a lookup reads them through a small window and compares in pieces, with no string made
// of any.
namespace anchor_records {

constexpr size_t kWindowBytes = 256;

// Reads past the string at the reader's place: whether it is `id`. False at the end of the file.
inline bool matchId(serialization::BufferedFileReader& in, const std::string_view id, bool& same) {
  uint32_t length = 0;
  if (!in.readPod(length)) return false;
  const uint32_t end = in.position() + length;
  same = length == id.size();
  char piece[32];
  for (size_t at = 0; same && at < id.size(); at += sizeof(piece)) {
    const size_t bytes = std::min(sizeof(piece), id.size() - at);
    if (!in.read(piece, bytes)) return false;
    same = memcmp(piece, id.data() + at, bytes) == 0;
  }
  in.seek(end);
  return true;
}

// Reads the record at the reader's place: whether its id is `id`, and its page. False at the end of the file.
inline bool next(serialization::BufferedFileReader& in, const std::string_view id, bool& same, uint16_t& page) {
  return matchId(in, id, same) && in.readPod(page);
}

}  // namespace anchor_records
