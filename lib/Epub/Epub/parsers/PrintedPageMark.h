#pragma once

#include <HalStorage.h>

#include <cstdint>
#include <string>

// Where a printed page of the paper book starts in a chapter, as the chapter's build keeps it on the card. The page of
// the reader it is on is known once the chapter's pages are: the one that holds the text at `offset`.
struct PrintedPageMark {
  static constexpr uint16_t kPageOfOffset = UINT16_MAX;

  uint32_t offset = 0;            // visible bytes (VisibleText.h) before what follows the mark
  uint16_t page = kPageOfOffset;  // the page itself where a picture follows: it has no offset of its own
  std::string label;              // the number, or empty
  std::string id;                 // what links find the mark by, or empty

  bool write(FsFile& out) const { return put(out, offset) && put(out, page) && put(out, label) && put(out, id); }

  template <typename Reader>
  bool read(Reader& in) {
    return in.readPod(offset) && in.readPod(page) && in.readString(label) && in.readString(id);
  }

  // serialization::writePod() and writeString(), which do not say when the card refuses.
  template <typename T>
  static bool put(FsFile& out, const T value) {
    return out.write(reinterpret_cast<const uint8_t*>(&value), sizeof(value)) == sizeof(value);
  }
  static bool put(FsFile& out, const std::string& text) {
    return put(out, static_cast<uint32_t>(text.size())) &&
           out.write(reinterpret_cast<const uint8_t*>(text.data()), text.size()) == text.size();
  }
};
