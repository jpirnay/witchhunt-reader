#include "LibraryJoin.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <optional>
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

// How the previous index's authors reach this build. Its keys are kept when they are made as ours
// are, and made again from the names it stores when they were made another way (an index from
// before library::AUTHOR_KEYS_REVISION), so an update does not look every book up again. Refresh
// library carries none: a carried key would outrank the file-as the refresh is there to pick up.
enum class Carry : uint8_t { None, Keys, Remade };

// One previous author's key and the key its stored name makes now.
struct KeyChange {
  uint32_t from;
  uint32_t to;
};

// What a carried book's key becomes.
uint32_t carriedKey(const Carry carry, const uint32_t key, const KeyChange* changes, const uint16_t count) {
  switch (carry) {
    case Carry::None:
      return library::AUTHOR_PENDING;
    case Carry::Keys:
      return key;
    case Carry::Remade: {
      const KeyChange* found = std::lower_bound(changes, changes + count, key,
                                                [](const KeyChange& c, const uint32_t k) { return c.from < k; });
      return found != changes + count && found->from == key ? found->to : library::AUTHOR_PENDING;
    }
  }
  return library::AUTHOR_PENDING;
}

// The previous index's named authors, in the names-file format, so publish finds their names without
// resolving any of their books again; with Carry::Remade, under the keys their names make now, each
// author's change of key noted in `changes` (one per previous author, in its table order).
bool carryNames(LibraryIndexReader& previous, const Carry carry, KeyChange* changes, const std::string& namesPath,
                BuildArena& arena) {
  HalFile names;
  if (!Storage.openFileForWrite("LIB", namesPath, names)) return false;
  if (carry == Carry::None) return true;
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
      uint32_t key = author.hash;
      const bool reserved = key == library::AUTHOR_UNKNOWN || key == library::AUTHOR_PENDING;
      if (carry == Carry::Remade && !reserved) {
        // A nameless author's books are looked up again; a filing name made by older rules is tidied.
        key = name.empty() ? library::AUTHOR_PENDING : LibraryKeys::authorHash(name);
        if (!name.empty()) filing = LibraryKeys::authorFilingName(name, filing);
      }
      if (changes != nullptr) changes[first + i] = {author.hash, key};
      if (reserved || key == library::AUTHOR_UNKNOWN || key == library::AUTHOR_PENDING) continue;
      // A resolved author whose name never reached the names file: carrying the blank entry would make
      // it outrank the real name when that arrives.
      if (name.empty()) continue;
      // The index keeps no flag: a filing name that is not what the name alone gives came from a file-as.
      const bool fromFileAs = filing != LibraryKeys::authorFilingName(name, "");
      if (!library::appendNameEntry(out, key, fromFileAs, name, filing)) return false;
    }
  }
  return out.flush();
}

// The previous index's search texts, read alongside its records: a second handle on the file, so that neither
// drops what the other has buffered. Books are asked for in record order, and those in between are passed over.
class PreviousTexts {
 public:
  PreviousTexts(const std::string& path, const LibraryIndexReader& previous, const library::StreamBuffer& buffer)
      : usable_(previous.hasSearchTexts() && Storage.openFileForRead("LIB", path, file_)) {
    if (!usable_) return;
    in_.emplace(file_, buffer.data(), buffer.size());
    usable_ = in_->seek(previous.searchTextsOff());
  }

  // False for a book not looked up when that index was built, and for every book after one the card did not give:
  // they are looked up again.
  bool read(const uint16_t record, std::string& text) {
    library::SearchTextEntry entry{};
    while (usable_) {
      usable_ = library::readExact(*in_, &entry, sizeof(entry));
      const bool known = entry.length != library::TEXT_PENDING_LENGTH;
      const uint16_t length = known ? entry.length : 0;
      if (!usable_ || length > library::MAX_SEARCH_TEXT) break;
      if (at_++ < record) {
        usable_ = in_->seek(in_->position() + length);
        continue;
      }
      text.resize(length);
      usable_ = library::readExact(*in_, text.data(), length);
      return usable_ && known;
    }
    usable_ = false;
    return false;
  }

 private:
  HalFile file_;
  bool usable_;
  std::optional<serialization::BufferedFileReader> in_;
  uint16_t at_ = 0;
};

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

  // Declared before the reader that reads through it, so it outlives it; made after the key changes,
  // which have the first claim on the room the staged books leave (at the cap, 2,000 authors fill it).
  std::optional<library::StreamBuffer> windowBuffer;
  LibraryIndexReader previous;
  const bool hasPrevious = previous.open(in.previousPath);
  const uint32_t previousGen = hasPrevious ? previous.header().buildGen : 0;
  Carry carry = Carry::None;
  if (hasPrevious && !in.resolveAll) {
    carry = previous.header().authorKeys == library::AUTHOR_KEYS_REVISION ? Carry::Keys : Carry::Remade;
  }
  KeyChange* changes = nullptr;
  const uint16_t changeCount = carry == Carry::Remade ? previous.header().authorCount : 0;
  if (carry == Carry::Remade) {
    changes = arena.allocArray<KeyChange>(changeCount);
    if (changes == nullptr) {
      // Every book is looked up again instead, as a Refresh library would.
      LOG_INF("LIB", "join: no room to remake %u author keys", static_cast<unsigned>(changeCount));
      carry = Carry::None;
    }
  }
  windowBuffer.emplace(arena);
  previous.setReadWindow(windowBuffer->data(), windowBuffer->size());
  // Each book keeps its firstSeen whatever reaches it of its author.
  if (!carryNames(previous, carry, changes, in.namesPath, arena)) return false;
  if (changes != nullptr) {
    std::sort(changes, changes + changeCount, [](const KeyChange& a, const KeyChange& b) { return a.from < b.from; });
  }

  HalFile recordsFile;
  HalFile textsFile;
  HalFile textIndexFile;
  if (!Storage.openFileForWrite("LIB", in.recordsPath, recordsFile) ||
      !Storage.openFileForWrite("LIB", in.textsPath, textsFile) ||
      !Storage.openFileForWrite("LIB", in.textIndexPath, textIndexFile)) {
    return false;
  }
  bool written = false;
  {
    library::StreamBuffer recordsBuffer(arena);
    library::StreamBuffer knownTextsBuffer(arena);
    library::StreamBuffer textsBuffer(arena);
    library::StreamBuffer textIndexBuffer(arena);
    serialization::BufferedFileWriter records(recordsFile, recordsBuffer.data(), recordsBuffer.size());
    PreviousTexts knownTexts(in.previousPath, previous, knownTextsBuffer);
    serialization::BufferedFileWriter texts(textsFile, textsBuffer.data(), textsBuffer.size());
    serialization::BufferedFileWriter textIndex(textIndexFile, textIndexBuffer.data(), textIndexBuffer.size());
    std::string text;
    const uint32_t newGen = previousGen + 1;
    const uint16_t previousCount = hasPrevious ? previous.header().bookCount : 0;
    uint16_t at = 0;
    library::BookRecord known{};
    // A record that cannot be read fails the join: taking it for the end of the index would make every
    // later book new, flooding New and losing their firstSeen at the next publish.
    if (previousCount > 0 && !previous.book(0, known)) return false;
    bool haveKnown = previousCount > 0;
    bool anyNew = false;
    uint32_t textOf = UINT32_MAX;  // the previous record `text` was read for
    bool textKnown = false;
    for (uint16_t i = 0; i < count; ++i) {
      const library::StagedBook& book = staged[i];
      while (haveKnown && known.identity < book.identity) {
        ++at;
        haveKnown = at < previousCount;
        if (haveKnown && !previous.book(at, known)) return false;
      }
      library::BookRecord record{book.identity, library::AUTHOR_PENDING, book.date,
                                 book.pathOff,  book.sidecarSig,         newGen};
      library::StagedText textEntry{book.pathOff, library::TEXT_PENDING};
      if (haveKnown && known.identity == book.identity) {
        record.firstSeen = known.firstSeen;
        const bool sameSidecar = known.sidecarSig == book.sidecarSig && book.sidecarSig != library::SIDECAR_UNKNOWN;
        if (sameSidecar) record.authorHash = carriedKey(carry, known.authorHash, changes, changeCount);
        // Two copies of a book share a record's identity: the second finds the text read already.
        if (sameSidecar && carry != Carry::None) {
          if (textOf != at) {
            textKnown = knownTexts.read(at, text);
            textOf = at;
          }
          if (textKnown) {
            textEntry.textAt = out.textsBytes;
            if (!library::writeBlobString(texts, text)) return false;
            out.textsBytes += static_cast<uint32_t>(sizeof(uint16_t) + text.size());
          }
        }
      } else {
        anyNew = true;
      }
      if (record.authorHash == library::AUTHOR_PENDING || textEntry.textAt == library::TEXT_PENDING) ++out.pending;
      if (!library::writeExact(records, &record, sizeof(record)) ||
          !library::writeExact(textIndex, &textEntry, sizeof(textEntry))) {
        return false;
      }
    }
    out.buildGen = (anyNew || !hasPrevious) ? newGen : previousGen;
    written = records.flush() && texts.flush() && textIndex.flush();
  }
  return written;
}

}  // namespace LibraryJoin
