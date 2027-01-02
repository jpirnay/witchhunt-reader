#pragma once

#include <cstdint>

// When the book index is reused and when it is built again (docs/design/library-index.md, "When it
// rebuilds"). The index lives on the card it describes, so it is kept across boots and wakes -- a
// different card brings its own -- and built again only for a reason.
namespace LibraryStaleness {

struct Facts {
  bool indexValid = false;      // there, with the right magic and version, its sections in the file
  bool sameHiddenRule = false;  // built under the Show Hidden Files setting now in force
  bool sameAuthorKeys = false;  // its author hashes made as this firmware makes them (AUTHOR_KEYS_REVISION)
  bool sameSearchText = false;  // and its search texts (SEARCH_TEXT_REVISION): an older index has none
  // The build that made it had looked at every book. One that ended before -- the Library was left, a book opened --
  // leaves books without their author and their search text.
  bool finished = false;
  // The firmware changed the card since the last finished build, in this boot or an earlier one
  // (HalStorage::contentChangedSinceMark): an upload, a download, a move or removal on the device,
  // a USB Drive session -- or the Books tab found a change it did not make (unseenChange).
  bool cardChanged = false;
};

constexpr bool rebuildNeeded(const Facts& facts) {
  return !facts.indexValid || !facts.sameHiddenRule || !facts.sameAuthorKeys || !facts.sameSearchText ||
         !facts.finished || facts.cardChanged;
}

// The Books tab listed a book or folder dated `entryDate` (FAT, the later of modified and created)
// while the newest indexed book is dated `newestIndexed`: anything later is not in the index, so it
// was put on the card where the firmware did not see it. An index without books compares with
// nothing.
constexpr bool unseenChange(const uint32_t entryDate, const uint32_t newestIndexed) {
  return newestIndexed != 0 && entryDate > newestIndexed;
}

}  // namespace LibraryStaleness
