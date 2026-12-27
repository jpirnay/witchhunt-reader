#pragma once

#include <BufferedFileIO.h>

#include <cstdint>
#include <string>
#include <string_view>

#include "../AnchorRecords.h"

// A place in a chapter that is asked for by name, as the chapter's build keeps it on the card: what links find by its
// id, or where a printed page of the paper book starts. The page of the reader it is on is known once the chapter's
// pages are: the one that holds the text at `offset`.
struct PlaceMark {
  static constexpr uint16_t kPageOfOffset = UINT16_MAX;

  uint32_t offset = 0;            // visible bytes (VisibleText.h) before what follows the mark
  uint16_t page = kPageOfOffset;  // the page itself where a picture follows: it has no offset of its own
  std::string label;              // the printed page's number, or empty
  std::string id;                 // or empty

  bool write(serialization::BufferedFileWriter& out) const {
    return out.writePod(offset) && out.writePod(page) && out.writeString(label) && out.writeString(id);
  }

  bool read(serialization::BufferedFileReader& in) {
    return in.readPod(offset) && in.readPod(page) && in.readString(label) && in.readString(id);
  }

  // The place alone, and whether its id is `wanted`, with no string made of either.
  bool readPlace(serialization::BufferedFileReader& in, const std::string_view wanted, bool& same) {
    uint32_t labelBytes = 0;
    if (!in.readPod(offset) || !in.readPod(page) || !in.readPod(labelBytes)) return false;
    in.seek(in.position() + labelBytes);
    return anchor_records::matchId(in, wanted, same);
  }
};
