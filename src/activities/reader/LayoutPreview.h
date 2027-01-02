#pragma once

#include <Epub/PagePreview.h>
#include <Epub/Section.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

#include "PageStart.h"
#include "ReaderLayoutControls.h"
#include "ReaderLayoutValues.h"

// The page on the reader's screen laid out again, alone, for a change on the Layout sheet
// (docs/design/layout-preview.md).
//
// A change shows on the page the reader has open: that one page is laid out from its place in the chapter, and the
// chapter's own section stays as it is. Once the page is on the glass, under the bars or not, the chapter is laid out
// anew behind it, and the page goes on standing for the one of the new layout it lies on (`page`) until the reader
// turns it. Turned forward it is followed by pages laid out the same way, each from where the one before ended, until
// one ends where a page of the chapter's own begins.
//
// Owned by EpubReaderActivity (layoutPreview_), read and changed under the render lock.
struct LayoutPreview {
  static constexpr int kNoPage = -1;
  enum class Place : uint8_t { Looking, Found, None };

  int spine = -1;
  // The page of the chapter's section that this one stands for: the one it was on as the tab opened, then the one of
  // the new layout. kNoPage while that layout has not reached it.
  int page = kNoPage;
  // The page of the new layout that begins with the text after this one, which a turn forward then goes to. kNoPage
  // where none does, or while that layout has not reached it: the next page is laid out alone as well (turnOnAlone).
  // Nor where no text comes next: the page is looked for once the reader turns (EpubNavigationTarget::turnOff).
  int leadsTo = kNoPage;
  // The pages laid out alone before this one, for a turn back to them: where the first of them starts, and the offset
  // each does, the last one last. The oldest go when there are more.
  struct Behind {
    uint32_t offset : 31;
    uint32_t startsAtBreak : 1;  // PagePreview::startsAtBreak
  };
  static constexpr uint8_t kMaxBehind = 16;
  PagePreview first;
  bool firstStartsWithPicture = false;
  bool firstIsBehind = false;  // false once it went: the places of the others are still read on from it
  std::array<Behind, kMaxBehind> behind{};
  uint8_t behindCount = 0;
  // The chapter's section has the page as it is: the layout the tab opened on, going back to which needs nothing laid
  // out.
  bool pageIsSections = true;
  bool startsWithPicture = false;

  Place state = Place::Looking;
  std::unique_ptr<PagePreviewFinder> finder;  // while Looking
  PageStart lookedFor;                        // how the page it looks for starts
  PagePreview place;                          // once Found

  // The last layout the chapter's section had whole, and the page in it. A change that comes while the chapter is laid
  // out anew gives that up and has this one from the card again: its page goes up as at any change, and the chapter
  // waits for idle time once more (EpubReaderActivity::goBackToWholeSection). None where its key is not known.
  struct Whole {
    ReaderLayoutValues values;
    Section::BuildParams params;
    int page = kNoPage;
    bool pageIsSections = true;
    bool turned = false;  // since: `page` is counted on at best, and the page on screen is looked up by its text
  };
  std::optional<Whole> whole;

  // What the chapter's section is laid out with, and what the page is to be.
  ReaderLayoutValues sectionValues;
  ReaderLayoutValues wanted;
  // The page, laid out with laidOutValues; its place must outlive it.
  std::unique_ptr<Section> laidOut;
  ReaderLayoutValues laidOutValues;
  uint32_t laidOutKey = 0;  // Section::layoutFingerprintFor of the whole of its parameters
  // Laying the chapter out anew failed under the bars: it is tried again once they close, with the heap they held.
  bool waitsForBars = false;
  // Nothing is over it on the panel as the chapter is about to be laid out anew: the build leaves it there.
  bool onGlass = false;
  // The TOC entry of the page, by the last section that had it: the status bar's chapter while the new layout has not
  // reached it (awaitsPage), whose page of that number is another. -1: none known.
  int tocIndex = -1;

  // The section's pages are of another layout than the one the book is read with now.
  bool sectionStale() const { return ReaderLayout::laysOutDifferently(sectionValues, wanted); }
  bool awaitsPage() const { return page == kNoPage; }
  // Nothing in the section is the page as wanted.
  bool needed() const { return state == Place::Found && (sectionStale() || awaitsPage() || !pageIsSections); }
  bool ready() const { return laidOut && !ReaderLayout::laysOutDifferently(laidOutValues, wanted); }
};
