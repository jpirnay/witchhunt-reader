#pragma once

#include <cstdint>
#include <string>
#include <string_view>

// A book's cache folder (/.crosspoint/epub_<hash>, xtc_<hash> or txt_<hash>) holds two kinds of
// file. Most of it is derived from the book and made again on the next open: book.bin, the spine
// caches, the compiled CSS, the decoded images, the covers. A few files hold what the reader made
// there, which nothing can make again. Every clear of a cache folder goes through here, so that
// the two are told apart in one place.
//
// A NEW FILE THE READER KEEPS IN A BOOK'S CACHE FOLDER, AND THAT A CLEAR MUST NOT LOSE, IS ADDED
// TO isReadingState() AND NOWHERE ELSE.
namespace BookCache {

// What a clear leaves in the folder.
enum class Keep : uint8_t {
  Nothing,       // the folder goes, and the book's reading state with it
  ReadingState,  // the isReadingState() files stay; the next open rebuilds everything else
};

// When what a clear removes is deleted.
enum class Removal : uint8_t {
  Now,
  // Folders are moved to kSetAsideFolder and deleted by sweepSetAside(). For a caller somebody waits for: a removal
  // takes as long as the folder has files (502 of a book's laid-out chapters took 6.6 s on the Murphy M3, and a book
  // can have thousands), a move is one rename. The book's folder is as clear as after Now.
  SetAside,
};

// Where Removal::SetAside moves folders to, beside the books' cache folders. What a restart leaves in it does no harm:
// nothing reads it, and the next USB Transfer session or Clear Reading Cache deletes it.
// Named like a book's folder (letters, '_', digits), so that HalStorage finds it once and not anew for each file
// (HeldFolder): beside 300 book folders on the X3 a file goes in 20 ms instead of 50.
inline constexpr char kSetAsideFolder[] = "aside_0";

// A folder in a protected book's cache folder, there only while an older one is being enciphered: copies of the
// reader's own files in the clear (book_protection::encipherCache()). After a cut they can be the only ones, so a clear
// that keeps the reading state keeps it too.
inline constexpr char kPlainStateFolder[] = "plain";

// The reader's own files: where the book was left (progress.bin) and the link Back stack that
// leads back from there (linkstack.bin), its bookmarks (bookmarks.bin), which document id the
// KOReader sync server keeps it under (koreader_syncmethod.txt), learned from the server, and the
// settings chosen for this book alone (overrides.bin, BookReaderOverridesFile in src/). Also the
// page offsets the old reader left for a TXT or a Markdown file (index.bin): nothing writes them
// any more, and until the file's first open its old bookmarks are found by nothing else
// (TxtStateMigration in src/, which then removes them).
// None of them needs what a clear removes. A position and a bookmark name a page of the book's layout, and
// the next open lays the book out again the same way from the same book and settings; a position
// also carries its page's paragraph, which finds it in a layout that did change.
// The same files set aside (".old", ".unread"): after a save cut short that is the only copy.
bool isReadingState(std::string_view name);

// Covers and thumbnails. They are derived from the book, but slow to make again (an inflate and an
// image conversion), so a clear can leave them for a book that Home is about to show.
bool isCoverImage(std::string_view name);

// Clears `cacheDir` as `keep` says, and also leaves the covers when `keepCovers` is set. An
// enciphered folder's marker (cipher.bin) stays with whatever is left, which is enciphered under
// it. The folder itself goes when nothing is left in it. True when it is clear: there was no
// folder, or every removal succeeded. False too when the card gave an error in the folder's listing: what
// it did not name is still there, and may be the reader's.
bool clear(const std::string& cacheDir, Keep keep, bool keepCovers = false, Removal removal = Removal::Now);

enum class Sweep : uint8_t {
  Done,    // nothing is left
  More,    // the time was up first
  Failed,  // something would not go; it stays
};

// Deletes what clears have set aside under `cacheRoot` (the folder the books' cache folders are in), for about
// `budgetMs`: at least one file a call, and none started once the time is up.
Sweep sweepSetAside(const std::string& cacheRoot, unsigned long budgetMs);

}  // namespace BookCache
