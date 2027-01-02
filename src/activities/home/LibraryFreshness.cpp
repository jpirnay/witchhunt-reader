#include "LibraryFreshness.h"

#include <HalStorage.h>
#include <LibraryIndexReader.h>
#include <LibraryKeys.h>
#include <LibraryPresence.h>
#include <LibraryStaleness.h>
#include <Logging.h>
#include <Memory.h>

#include <memory>
#include <utility>

#include "CrossPointSettings.h"

namespace {

// What the listings are compared with, read from the index once.
struct Compared {
  bool read = false;
  bool usable = false;
  uint8_t acceptRules = 0;
  uint32_t newestDate = 0;
};
Compared compared;

bool lastWalkCut = false;  // the last build's, in this boot

// The identities of listed books not compared yet, and behind them the window the index is read
// through. Held only while a folder is listed.
constexpr size_t LISTED_BATCH = 256;
constexpr size_t WINDOW_WORDS = 256;
std::unique_ptr<uint32_t[]> listed;
size_t listedCount = 0;

// Whether an entry the index lacks says that the card changed.
bool comparable() {
  if (Storage.contentChangedSinceMark()) return false;  // a rebuild is due already
  if (!compared.read) {
    compared = Compared{};
    compared.read = true;
    LibraryIndexReader index;
    if (index.open(library::INDEX_PATH)) {
      // A partial index (more books than it holds) leaves books out whatever their date: no comparison.
      compared.usable = !index.partial();
      compared.acceptRules = index.header().acceptRules;
      compared.newestDate = index.header().newestDate;
    }
  }
  // An index made by other rules lists other books, and is rebuilt for that (stale()).
  return compared.usable && compared.acceptRules == library::acceptRules(SETTINGS.showHiddenFiles);
}

void compareListed() {
  const size_t count = std::exchange(listedCount, 0);
  if (count == 0 || !comparable()) return;
  LibraryIndexReader index;
  if (!index.open(library::INDEX_PATH)) return;
  index.setReadWindow(reinterpret_cast<uint8_t*>(listed.get() + LISTED_BATCH), WINDOW_WORDS * sizeof(uint32_t));
  if (!LibraryPresence::anyMissing(index, listed.get(), count)) return;
  LOG_INF("LIB", "a listed book is not in the index: it is built again");
  Storage.noteFoundChange();
}

}  // namespace

namespace LibraryFreshness {

bool stale(const LibraryIndexReader& index) {
  LibraryStaleness::Facts facts;
  facts.indexValid = index.isOpen();
  facts.sameHiddenRule =
      facts.indexValid && index.header().acceptRules == library::acceptRules(SETTINGS.showHiddenFiles);
  facts.sameAuthorKeys = facts.indexValid && index.header().authorKeys == library::AUTHOR_KEYS_REVISION;
  facts.sameSearchText = index.hasSearchTexts();
  facts.finished = index.finished();
  facts.cardChanged = Storage.contentChangedSinceMark();
  return LibraryStaleness::rebuildNeeded(facts);
}

void built(const uint32_t generationAtStart) {
  // A change while the build ran may have come after the walk passed it: the marker stays for it.
  Storage.markContentSeen(generationAtStart);
  lastWalkCut = false;
  // From here to the next boot every change goes through the firmware, which notes its own: a listing
  // has nothing to find out. So a book this index cannot hold asks for one build, not one a visit.
  compared = Compared{};
  compared.read = true;
}

bool takesCutWalk(const LibraryIndexReader& index) { return lastWalkCut || !index.isOpen(); }

void walkWasCut() {
  lastWalkCut = true;
  Storage.noteFoundChange();
}

void published() { compared = Compared{}; }

void checkListedEntry(const uint32_t entryDate) {
  if (comparable() && LibraryStaleness::unseenChange(entryDate, compared.newestDate)) Storage.noteFoundChange();
}

void checkListedBook(const char* name, const uint32_t size) {
  if (!comparable()) return;
  if (!listed) {
    listed = makeUniqueNoThrow<uint32_t[]>(LISTED_BATCH + WINDOW_WORDS);
    if (!listed) return;  // the listing matters more than the comparison
  }
  listed[listedCount++] = LibraryKeys::bookIdentity(name, size);
  if (listedCount == LISTED_BATCH) compareListed();
}

void listingDone() {
  compareListed();
  listed.reset();
}

}  // namespace LibraryFreshness
