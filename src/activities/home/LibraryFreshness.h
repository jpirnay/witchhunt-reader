#pragma once

#include <cstdint>

class LibraryIndexReader;

// When the book index has to be built again before New or Authors show it
// (docs/design/library-index.md, "When it rebuilds").
namespace LibraryFreshness {

// True when there is no valid index, the card changed since the last finished build -- in this boot or
// an earlier one (HalStorage::contentChangedSinceMark) -- or the index was built under the other
// hidden-files setting. A boot or a wake on its own is no reason: the index lives on its card.
bool stale(const LibraryIndexReader& index);

// A build that started at `generationAtStart` (HalStorage::contentGeneration) has finished. With no
// change since it started, the card counts as seen.
void built(uint32_t generationAtStart);

// Whether a build may publish a walk the card broke off, which leaves books out (LibraryBuilder::Config::publishCut).
// Not over an index that is there, at first: the next build would take the books that came back for new ones. When it
// happens again the folder is likely to stay unreadable, and New and Authors would show no new book any more.
bool takesCutWalk(const LibraryIndexReader& index);
// A build had such a walk. Whatever it published, the next visit builds again.
void walkWasCut();

// A build published a new index (its newest book date may have moved).
void published();

// The Books tab lists a book or folder dated `entryDate` (FAT, the later of modified and created).
// One newer than every indexed book was put on the card where the firmware did not see it -- on a
// computer -- and is noted as a change, so New and Authors build again.
void checkListedEntry(uint32_t entryDate);

// The Books tab lists a book the index's walk takes, or found it in a folder it lists. One the index
// does not hold, by name and size, is noted as a change too: a copy that kept its old date (macOS
// Finder keeps both of a file's dates) passes the check above. Books are compared a batch at a time;
// listingDone() compares the rest and gives the memory back.
void checkListedBook(const char* name, uint32_t size);
void listingDone();

}  // namespace LibraryFreshness
