#pragma once

#include <BuildArena.h>

#include <cstdint>
#include <string>

// Merges a new walk with the previous index (docs/design/library-index.md, "Building": Join).
namespace LibraryJoin {

struct Input {
  std::string stagePath;  // library::StagedBook x stageCount, in walk order
  uint16_t stageCount = 0;
  std::string previousPath;   // the published index to carry from; missing or invalid = a first build
  bool resolveAll = false;    // Refresh library: carry no author, but keep firstSeen
  std::string recordsPath;    // out: library::BookRecord x stageCount, identity order
  std::string namesPath;      // out: the previous index's authors, so their names are not looked up again
  std::string textsPath;      // out: the search texts carried over, each a blob string
  std::string textIndexPath;  // out: library::StagedText x stageCount, identity order
};

struct Result {
  uint16_t pending = 0;     // books whose author or search text has to be resolved
  uint32_t buildGen = 0;    // this build's generation: one up when any book is new
  uint32_t textsBytes = 0;  // how long the texts file is: where the first text looked up in this build goes
};

// The staged books are sorted by identity in `arena` (16 bytes each) and merged with the previous
// index's records, which are already in identity order, in one sequential pass. A book the index
// knows keeps when it was first seen, and its author and search text too unless its metadata sidecar
// changed; a new book is first seen in this build. An index from before the search texts gives none, and
// every book is looked up for its own. An index whose author keys were made another way has them made
// again from the names it stores (8 more bytes in `arena` per author; without them every book is
// looked up again). False when the arena is too small for the books or a file fails.
bool join(const Input& in, BuildArena& arena, Result& out);

}  // namespace LibraryJoin
