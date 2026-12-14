#include "LibraryJoin.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <string>

#include "LibraryBlob.h"
#include "LibraryFormat.h"
#include "LibraryIndexReader.h"
#include "LibraryKeys.h"

namespace {

bool readStage(const std::string& path, library::StagedBook* staged, const uint16_t count) {
  if (count == 0) return true;
  HalFile stage;
  return Storage.openFileForRead("LIB", path, stage) &&
         library::readExact(stage, staged, count * sizeof(library::StagedBook));
}

// Authors read from the previous index at a time when carrying names: their records in one read, then
// their names, which lie in author order, through the read window.
constexpr uint16_t AUTHOR_BATCH = 64;

// The previous index's named authors, in the names-file format, so publish finds their names without
// resolving any of their books again. None at all for Refresh library, which carries no author: a
// carried key would outrank the file-as the refresh is there to pick up.
bool carryNames(LibraryIndexReader& previous, const bool carry, const std::string& namesPath, BuildArena& arena) {
  HalFile names;
  if (!Storage.openFileForWrite("LIB", namesPath, names)) return false;
  if (!carry) return true;
  library::StreamBuffer batchBuffer(arena, AUTHOR_BATCH * sizeof(library::AuthorRecord));
  library::StreamBuffer namesBuffer(arena);
  library::AuthorRecord one{};  // the batch when no memory could be had for one
  const bool batched = batchBuffer.data() != nullptr;
  auto* batch = batched ? reinterpret_cast<library::AuthorRecord*>(batchBuffer.data()) : &one;
  const uint16_t perBatch = batched ? AUTHOR_BATCH : 1;
  serialization::BufferedFileWriter out(names, namesBuffer.data(), namesBuffer.size());
  std::string name;
  std::string filing;
  const uint16_t count = previous.header().authorCount;
  for (uint16_t first = 0; first < count; first = static_cast<uint16_t>(first + perBatch)) {
    const auto n = static_cast<uint16_t>(std::min<uint16_t>(perBatch, count - first));
    if (!previous.authors(first, n, batch)) return false;
    for (uint16_t i = 0; i < n; ++i) {
      const library::AuthorRecord& author = batch[i];
      if (!previous.authorName(author, name, &filing)) return false;
      if (author.hash == library::AUTHOR_UNKNOWN || author.hash == library::AUTHOR_PENDING) continue;
      // A resolved author whose name never reached the names file: carrying the blank entry would make
      // it outrank the real name when that arrives.
      if (name.empty()) continue;
      // The index keeps no flag: a filing name that is not what the name alone gives came from a file-as.
      const bool fromFileAs = filing != LibraryKeys::authorFilingName(name, "");
      if (!library::appendNameEntry(out, author.hash, fromFileAs, name, filing)) return false;
    }
  }
  return out.flush();
}

}  // namespace

namespace LibraryJoin {

bool join(const Input& in, BuildArena& arena, Result& out) {
  out = {};
  const uint16_t count = in.stageCount;
  if (count > library::MAX_BOOKS || !arena.valid()) return false;
  arena.reset();
  auto* staged = arena.allocArray<library::StagedBook>(count);
  if (staged == nullptr) {
    LOG_ERR("LIB", "join: arena too small for %u books", static_cast<unsigned>(count));
    return false;
  }
  if (!readStage(in.stagePath, staged, count)) return false;
  std::sort(staged, staged + count, [](const library::StagedBook& a, const library::StagedBook& b) {
    return a.identity != b.identity ? a.identity < b.identity : a.pathOff < b.pathOff;
  });

  // Declared before the reader that reads through it, so it outlives it.
  library::StreamBuffer windowBuffer(arena);
  LibraryIndexReader previous;
  const bool hasPrevious = previous.open(in.previousPath);
  previous.setReadWindow(windowBuffer.data(), windowBuffer.size());
  const uint32_t previousGen = hasPrevious ? previous.header().buildGen : 0;

  HalFile recordsFile;
  if (!Storage.openFileForWrite("LIB", in.recordsPath, recordsFile)) return false;
  bool written = false;
  {
    library::StreamBuffer recordsBuffer(arena);
    serialization::BufferedFileWriter records(recordsFile, recordsBuffer.data(), recordsBuffer.size());
    const uint32_t newGen = previousGen + 1;
    const uint16_t previousCount = hasPrevious ? previous.header().bookCount : 0;
    uint16_t at = 0;
    library::BookRecord known{};
    // A record that cannot be read fails the join: taking it for the end of the index would make every
    // later book new, flooding New and losing their firstSeen at the next publish.
    if (previousCount > 0 && !previous.book(0, known)) return false;
    bool haveKnown = previousCount > 0;
    bool anyNew = false;
    for (uint16_t i = 0; i < count; ++i) {
      const library::StagedBook& book = staged[i];
      while (haveKnown && known.identity < book.identity) {
        ++at;
        haveKnown = at < previousCount;
        if (haveKnown && !previous.book(at, known)) return false;
      }
      library::BookRecord record{book.identity, library::AUTHOR_PENDING, book.date,
                                 book.pathOff,  book.sidecarSig,         newGen};
      if (haveKnown && known.identity == book.identity) {
        record.firstSeen = known.firstSeen;
        const bool sameSidecar = known.sidecarSig == book.sidecarSig && book.sidecarSig != library::SIDECAR_UNKNOWN;
        if (!in.resolveAll && sameSidecar) record.authorHash = known.authorHash;
      } else {
        anyNew = true;
      }
      if (record.authorHash == library::AUTHOR_PENDING) ++out.pending;
      if (!library::writeExact(records, &record, sizeof(record))) return false;
    }
    out.buildGen = (anyNew || !hasPrevious) ? newGen : previousGen;
    written = records.flush();
  }
  return written && carryNames(previous, hasPrevious && !in.resolveAll, in.namesPath, arena);
}

}  // namespace LibraryJoin
