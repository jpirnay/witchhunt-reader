#pragma once

#include <cstdint>
#include <functional>

class BookmarkStore;
class Epub;

// The reading state a TXT or a Markdown file was left with by the reader that laid it out line by line, turned into
// what the EPUB reader keeps. Both have the same cache folder and the same file names, so what is there is told apart
// by its form:
//  - progress.bin: the old record has 7 bytes at most (page, byte offset in the file, percent). The reader's own for a
//    text is never shorter than EpubProgressRecord::kMinTxtSize.
//  - bookmarks.bin: an old bookmark is a page of the whole book with nothing to find its text by (StarAnchor::layout
//    0). The old Markdown reader had none.
//  - index.bin: where each old page starts in the file, there once the old reader had laid out the whole book. Goes
//    last, so that a power cut before that leaves everything needed to do it again.
namespace TxtStateMigration {

// The page a jump from the global bookmarks screen names.
struct Jump {
  uint16_t spineIndex = 0;
  uint16_t pageNumber = 0;
};

// Before the reader reads the state of `epub`, a loaded text file. `jump`, where given, follows the bookmark it names.
// `moving` gets the bookmarks at their new places before they are saved, for the global index: after a power cut
// between the two, its places are the ones the next open gives the bookmarks, not pages that no bookmark has any more.
//
// False when a file it goes by is there and could not be read (a card error): nothing is moved, the next open tries
// again, and the place in progress.bin is not to be written over until then.
bool run(const Epub& epub, Jump* jump, const std::function<void(const BookmarkStore&)>& moving);

}  // namespace TxtStateMigration
