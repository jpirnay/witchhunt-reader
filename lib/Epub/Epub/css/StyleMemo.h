#pragma once

#include <ChunkedVector.h>

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../HashUtils.h"
#include "CssStyle.h"

// What a chapter's elements resolved to, by what they were resolved from: a tag with its class, or the text of a style
// attribute. A pure memo: a style that is not in it is resolved again, which costs time and changes nothing.
//
// It holds a hash of the text, not the text. An attribute may be 383 bytes long (SaxParserYxml.cpp, kAttrValueLen), and
// in a chapter made from a PDF every run of text has a style of its own: with the texts as keys two full memos took
// about 70 KB of the C3's heap for the length of the build.
class StyleMemo {
 public:
  static constexpr size_t kMaxEntries = 64;

  // 64 bits, because nothing would tell when two texts share a key: the element is set in the other's style, and the
  // page is saved so. In 32 bits that is one chapter in 13,000 (5,000 styles asked for against 64 kept), in 64 bits one
  // in 10^13. The length is little help: "left:123px;top:456px" is as long as the next run's.
  struct Key {
    uint64_t hash;
    uint32_t length;
    bool operator==(const Key& other) const { return hash == other.hash && length == other.length; }
  };
  static Key keyOf(const std::string_view text) {
    return {HashUtils::fnvHash64(text.data(), text.size()), static_cast<uint32_t>(text.size())};
  }
  // As keyOf("tag|classes"), without a string of the two.
  static Key keyOf(const std::string_view tag, const std::string_view classes) {
    uint64_t hash = HashUtils::fnvHash64(tag.data(), tag.size());
    hash = HashUtils::fnvHash64("|", 1, hash);
    return {HashUtils::fnvHash64(classes.data(), classes.size(), hash),
            static_cast<uint32_t>(tag.size() + 1 + classes.size())};
  }

  // Null: not in the memo. Good until the memo goes: an entry never moves.
  const CssStyle* find(const Key& key) const {
    for (size_t i = 0; i < entries_.size(); ++i) {
      const Entry& entry = entries_[i];
      if (entry.key == key) return &entry.style;
    }
    return nullptr;
  }
  // False when it is full or the heap has no block for it.
  bool keep(const Key& key, const CssStyle& style) {
    return entries_.size() < kMaxEntries && entries_.push_back({key, style});
  }
  size_t size() const { return entries_.size(); }

 private:
  struct Entry {
    Key key;
    CssStyle style;
  };
  // Four entries a block, 608 bytes: a memo of eight takes two, and no block is a large one.
  ChunkedVector<Entry, 4, 4, kMaxEntries> entries_;
};
