#pragma once

#include "../../BookmarkStore.h"

// What of the reader's idle work waits for what else the reader is at (EpubReaderActivity::serviceBackgroundWork()).
namespace LookAheadGate {

struct Reader {
  bool hasPage = false;         // a book and a chapter are open
  bool isLayingOut = false;     // the chapter on screen: its pages come slice by slice, for minutes in a long one
  bool isSuspended = false;     // another screen is about to open, or the reader to sleep
  bool areBarsOpen = false;     // the next change on their Layout sheet would throw look-ahead away
  bool isPreRendering = false;  // the next page is armed, or drawn and not shown yet
  bool isRefreshing = false;
  bool isDecoding = false;
  bool isStale = false;  // the chapter is to be laid out anew first
};

constexpr bool isAtRest(const Reader& at) {
  return at.hasPage && !at.isSuspended && !at.areBarsOpen && !at.isPreRendering && !at.isRefreshing && !at.isDecoding &&
         !at.isStale;
}

// Room in the glyph store, the stars' upkeep, Background-B: for chapters and pages the reader may never see.
constexpr bool mayLookAhead(const Reader& at) { return isAtRest(at) && !at.isLayingOut; }

// When the star set or taken off last goes to the card. That is no look-ahead: until then a reset takes it. So not
// after the chapter's layout, but between two slices of it.
class StarSave {
 public:
  [[nodiscard]] bool isDue(const BookmarkStore& store, const Reader& at) const {
    return isAtRest(at) && (store.isSaveDue() || (isOwed && !at.isLayingOut && store.isDirty()));
  }

  // False: refused, and nothing to be told yet. A layout holds most of the memory there is, so what is refused beside
  // it gets another try after it.
  bool run(BookmarkStore& store, const Reader& at) {
    isOwed = !store.save() && at.isLayingOut;
    return !isOwed;
  }

 private:
  bool isOwed = false;
};

}  // namespace LookAheadGate
