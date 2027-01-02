#pragma once

#include <cstdint>

// The book index the Library's New and Authors tabs read, and the working files a build assembles
// it from. Design: docs/design/library-index.md; the layout: docs/file-formats.md, `library.bin`.
namespace library {

constexpr char MAGIC[4] = {'W', 'L', 'I', 'B'};
constexpr uint8_t VERSION = 3;  // 2: authors' filing names; 3: the newest book date in the header

// Books beyond this are left out and the index is marked partial: publish sorts the whole author
// table in one pass through the lent framebuffer, which this many books fit.
constexpr uint16_t MAX_BOOKS = 2000;
// How many books the New tab lists.
constexpr uint16_t NEW_COUNT = 10;
// Reserved author hashes: a book with no author at all, and one not resolved yet.
constexpr uint32_t AUTHOR_UNKNOWN = 0;
constexpr uint32_t AUTHOR_PENDING = 0xFFFFFFFFu;
// Sidecar signatures: no metadata sidecar, and one the walk could not pair with its book (the
// folder's sidecar table overflowed), which always goes back through details.bin.
constexpr uint32_t SIDECAR_NONE = 0;
constexpr uint32_t SIDECAR_UNKNOWN = 0xFFFFFFFFu;
// Header flags.
constexpr uint8_t FLAG_PARTIAL = 0x01;
// Longest blob string: a path, an author's name or filing name.
constexpr uint16_t MAX_STRING = 1024;

// The header's acceptRules: bit 0 is the Show Hidden Files setting the walk used, the bits above it
// the revision of what the walk always leaves out. Either changing lists other books, so an index
// recorded under another value is rebuilt. Revision 1: ProtectedPaths::holdsNoBooks at any depth
// (revision 0 skipped only the root's .crosspoint and System Volume Information). Revision 2: also
// the firmware's own files at the root, its resource folders and the crash report (FirmwareFiles).
// Revision 3: macOS metadata (AppleDouble ._* and .DS_Store/.Trashes/.Spotlight-V100/.fseventsd)
// excluded by holdsNoBooks even when Show Hidden Files is on.
constexpr uint8_t ACCEPT_RULES_REVISION = 3;
constexpr uint8_t acceptRules(const bool showHidden) {
  return static_cast<uint8_t>((ACCEPT_RULES_REVISION << 1) | (showHidden ? 1 : 0));
}
// The setting changes the value, and neither value is what revision 0 recorded (the setting alone): an index
// from then is rebuilt.
static_assert(acceptRules(false) != acceptRules(true) && acceptRules(false) != 0 && acceptRules(true) != 1,
              "acceptRules must tell the setting and the rule revision apart");

// The header's authorKeys: how the index's author hashes were made (LibraryKeys::authorHash). An
// index whose hashes were made another way is rebuilt, and its join makes each author's hash again
// from the name the index stores: the old ones would not meet the new. Revision 0 hashed the folded
// name as written, so "Abel,Barbara" and "Barbara Abel" were two authors; 1 reads a name with one
// comma surname first and keeps only its letters and digits; 2 normalizes typographic punctuation,
// folds Cyrillic/Greek/Vietnamese case/diacritics, and handles generational suffixes (Jr./Sr./II-IV).
constexpr uint8_t AUTHOR_KEYS_REVISION = 2;
// Where the index and a build's working files live on the card. A host test keeps them in a folder of its own.
#ifndef LIBRARY_INDEX_DIR
#define LIBRARY_INDEX_DIR "/.crosspoint/library"
#endif
constexpr const char* DIR = LIBRARY_INDEX_DIR;
constexpr const char* INDEX_PATH = LIBRARY_INDEX_DIR "/library.bin";

#pragma pack(push, 1)
struct Header {
  char magic[4];
  uint8_t version;
  uint8_t flags;
  uint8_t acceptRules;  // acceptRules() of the walk: another value lists other books
  uint8_t authorKeys;   // AUTHOR_KEYS_REVISION of its author hashes; 0 in an index from before the field
  uint32_t buildGen;
  uint16_t bookCount;
  uint16_t authorCount;
  uint16_t newCount;
  uint16_t reserved2;
  uint32_t recordsOff;
  uint32_t newOff;
  uint32_t authorsOff;
  uint32_t authorBooksOff;
  uint32_t blobOff;
  uint32_t blobLen;
  // The newest `date` among the books (0 for none): a book or folder the Books tab lists with a later
  // date is not in the index, so the card changed where the firmware did not see it.
  uint32_t newestDate;
};

// One book, in identity order. pathOff is into the blob.
struct BookRecord {
  uint32_t identity;
  uint32_t authorHash;
  uint32_t date;  // FAT (date << 16) | time, the later of modified and created
  uint32_t pathOff;
  uint32_t sidecarSig;
  uint32_t firstSeen;  // buildGen of the build that first saw this identity
};

// One author, in sort-key order. nameOff (into the blob) holds the name as the books spell it and then
// the filing name the list shows ("Pratchett, Terry"; LibraryKeys::authorFilingName), whose fold is
// the sort key; the author's books are the author-books table's slots [firstBook, firstBook + count).
struct AuthorRecord {
  uint32_t hash;
  uint32_t nameOff;
  uint16_t firstBook;
  uint16_t count;
};

// One book as the walk found it, before any metadata. pathOff is into the paths working file.
struct StagedBook {
  uint32_t identity;
  uint32_t date;
  uint32_t sidecarSig;
  uint32_t pathOff;
};
#pragma pack(pop)

static_assert(sizeof(Header) == 48, "header layout");
static_assert(sizeof(BookRecord) == 24, "book record layout");
static_assert(sizeof(AuthorRecord) == 12, "author record layout");
static_assert(sizeof(StagedBook) == 16, "staged book layout");

}  // namespace library
