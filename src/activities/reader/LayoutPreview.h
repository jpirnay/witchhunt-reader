#pragma once

#include <Epub/PagePreview.h>
#include <Epub/Section.h>

#include <cstdint>
#include <memory>

#include "ReaderLayoutControls.h"
#include "ReaderLayoutValues.h"

// The page on the reader's screen laid out again, alone, for a change on the Layout tab
// (docs/design/layout-preview.md).
//
// A change shows on the page the reader has open: that one page is laid out from its place in the chapter, and the
// chapter's own section stays as it is under the bars. Once they close and the page is on the glass, the chapter is
// laid out anew behind it, and the page goes on standing for the one of the new layout it lies on (`page`) until the
// reader turns it.
//
// Owned by EpubReaderActivity (layoutPreview_), read and changed under the render lock.
struct LayoutPreview {
  static constexpr int kNoPage = -1;
  enum class Place : uint8_t { Looking, Found, None };

  int spine = -1;
  // The page of the chapter's section that this one stands for: the one it was on as the tab opened, then the one of
  // the new layout. kNoPage while that layout has not reached it.
  int page = kNoPage;
  // The chapter's section has the page as it is: the layout the tab opened on, going back to which needs nothing laid
  // out.
  bool pageIsSections = true;
  bool startsWithPicture = false;

  Place state = Place::Looking;
  std::unique_ptr<PagePreviewFinder> finder;  // while Looking
  PagePreview place;                          // once Found

  // What the chapter's section is laid out with, and what the page is to be.
  ReaderLayoutValues sectionValues;
  ReaderLayoutValues wanted;
  // The page, laid out with laidOutValues; its place must outlive it.
  std::unique_ptr<Section> laidOut;
  ReaderLayoutValues laidOutValues;
  uint32_t laidOutKey = 0;  // Section::layoutFingerprintFor of the whole of its parameters
  // Nothing is over it on the panel as the chapter is about to be laid out anew: the build leaves it there.
  bool onGlass = false;

  // The section's pages are of another layout than the one the book is read with now.
  bool sectionStale() const { return ReaderLayout::laysOutDifferently(sectionValues, wanted); }
  bool awaitsPage() const { return page == kNoPage; }
  // Nothing in the section is the page as wanted.
  bool needed() const { return state == Place::Found && (sectionStale() || awaitsPage() || !pageIsSections); }
  bool ready() const { return laidOut && !ReaderLayout::laysOutDifferently(laidOutValues, wanted); }
};
