#include "EpubNavigationTarget.h"

#include <Logging.h>

#include <algorithm>
#include <cstdlib>

std::optional<int> EpubNavigationTarget::relaidOutRestorePage(const Section& sec, const int spineIndex) const {
  if (restoreOffset != kNoOffset && cachedSpineIdx == spineIndex) {
    // The page still starts on the same text: the layout has not moved it, and the page number is
    // exact, also in a chapter that has more pages than it had (one that was cut off and is whole
    // now). The offset alone would not always say so: pages can share a start (an image before
    // the text at that offset), and it answers the last of them.
    if (sec.getVisibleTextOffsetForPage(static_cast<uint16_t>(page)) == restoreOffset) return page;
    if (const auto p = sec.getPageForVisibleTextOffset(restoreOffset)) {
      LOG_DBG("ERS", "Chapter relaid out (%d -> %d pages): restoring offset %u -> page %u", cachedPageCount,
              sec.pageCount, restoreOffset, *p);
      return *p;
    }
  }
  if (restoreParagraph == 0 || cachedSpineIdx != spineIndex || cachedPageCount <= 0 ||
      sec.pageCount == cachedPageCount) {
    return std::nullopt;
  }
  const auto p = sec.getPageForParagraphIndex(restoreParagraph);
  if (!p) return std::nullopt;
  LOG_DBG("ERS", "Chapter relaid out (%d -> %d pages): restoring p[%u] -> page %u", cachedPageCount, sec.pageCount,
          restoreParagraph, *p);
  return *p;
}

bool EpubNavigationTarget::pinToText(const Section& sec, const int spineIndex) {
  // Another page count is another layout: its page numbers say nothing here.
  if (kind != Kind::Page || restoreOffset != kNoOffset || page < 0 || cachedSpineIdx != spineIndex ||
      cachedPageCount != sec.pageCount) {
    return false;
  }
  const auto offset = sec.getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
  if (!offset) return false;
  restoreOffset = *offset;
  return true;
}

void EpubNavigationTarget::resolveInto(Section& sec, int spineIndex) const {
  // Resolve to a baseline page first. Each branch records whether it produced a
  // precise page (LUT/anchor hit, percent jump, explicit page) or only an estimate.
  // The estimate path runs cross-spine rescale + clamp at the end; the precise path
  // skips both because LUT pages are already in the target spine's coordinate system.
  bool isEstimate = false;

  switch (kind) {
    case Kind::LastPage: {
      sec.currentPage = (sec.pageCount > 0) ? sec.pageCount - 1 : 0;
      break;
    }

    case Kind::TocIndex: {
      if (const auto p = sec.getPageForTocIndex(tocIndex)) {
        sec.currentPage = *p;
      }
      break;
    }

    case Kind::Anchor: {
      if (const auto p = sec.getPageForAnchor(anchorStr)) {
        sec.currentPage = *p;
        LOG_DBG("ERS", "Resolved anchor '%s' -> page %d", anchorStr.c_str(), *p);
      } else if (sec.isTruncatedCache()) {
        // The chapter did not finish building, so its anchor map stops where the parse stopped and
        // a miss says nothing about whether the id exists. Distinct log level because the two
        // cases want opposite fixes: a genuine miss is a bad href in the book, this one is the
        // build running out of heap -- and the destination below is then meaningless rather than
        // merely approximate. Device 2026-09-09: a note 46% into a 90-page notes chapter that had
        // built 31 pages landed the reader on page 0.
        LOG_ERR("ERS", "Anchor '%s' missing from a TRUNCATED spine cache (%u pages built); the jump is a guess",
                anchorStr.c_str(), static_cast<uint32_t>(sec.pageCount));
        sec.currentPage = fallbackPage;
        isEstimate = true;
      } else {
        LOG_DBG("ERS", "Anchor '%s' not found; using fallback page %d", anchorStr.c_str(), fallbackPage);
        sec.currentPage = fallbackPage;
        isEstimate = true;
      }
      break;
    }

    case Kind::ListItem: {
      if (const auto p = sec.getPageForListItemIndex(lutIndex)) {
        sec.currentPage = *p;
        LOG_DBG("ERS", "Resolved li[%u] -> page %d", lutIndex, *p);
      } else if (const auto pp = sec.getPageForParagraphIndex(lutIndex)) {
        // Some <li>-anchored XPaths land in books where the LI LUT is empty (no <li>
        // inside <body>'s direct children, or all <li>s skipped). Fall back to the
        // paragraph LUT — the running indices coincide often enough to help, and
        // it's strictly better than dropping back to the estimate.
        sec.currentPage = *pp;
        LOG_DBG("ERS", "Li LUT miss for li[%u]; paragraph LUT -> page %d", lutIndex, *pp);
      } else {
        LOG_DBG("ERS", "Li[%u] not in LUT; using fallback page %d", lutIndex, fallbackPage);
        sec.currentPage = fallbackPage;
        isEstimate = true;
      }
      break;
    }

    case Kind::VisibleOffset: {
      if (const auto p = placeIn(sec)) {
        sec.currentPage = *p;
        LOG_DBG("ERS", "Resolved offset %u -> page %d", visibleOffset, *p);
      } else {
        LOG_DBG("ERS", "No offset LUT for offset %u; using fallback page %d", visibleOffset, fallbackPage);
        sec.currentPage = fallbackPage;
        isEstimate = true;
      }
      break;
    }

    case Kind::Paragraph: {
      if (const auto p = sec.getPageForParagraphIndex(lutIndex)) {
        sec.currentPage = *p;
        LOG_DBG("ERS", "Resolved p[%u] -> page %d", lutIndex, *p);
      } else {
        LOG_DBG("ERS", "Paragraph LUT miss for p[%u]; using fallback page %d", lutIndex, fallbackPage);
        sec.currentPage = fallbackPage;
        isEstimate = true;
      }
      break;
    }

    case Kind::Percent: {
      if (sec.pageCount > 0) {
        int newPage = static_cast<int>(ProgressPpb(spineProgress).partOf(sec.pageCount));
        if (newPage >= sec.pageCount) newPage = sec.pageCount - 1;
        sec.currentPage = newPage;
      }
      break;
    }

    case Kind::Page: {
      sec.currentPage = page;
      isEstimate = true;
      if (const auto p = relaidOutRestorePage(sec, spineIndex)) {
        sec.currentPage = *p;
        isEstimate = false;
      }
      break;
    }
  }

  // Cross-font / cross-spine rescaling: only for estimated pages. cachedPageCount
  // is the page count at the time the estimate was made — when it disagrees with
  // the section's current page count (reflow / different spine entirely), rescale
  // the estimate proportionally before clamping.
  if (isEstimate && cachedPageCount > 0 && cachedSpineIdx == spineIndex && sec.pageCount != cachedPageCount) {
    sec.currentPage = static_cast<int>(static_cast<int64_t>(sec.currentPage) * sec.pageCount / cachedPageCount);
  }

  // Safety clamp for all paths — a LUT-derived page is also defensively clamped in
  // case the cache is somehow stale.
  if (sec.currentPage < 0) {
    LOG_DBG("ERS", "Clamping negative page %d to 0 (spine=%d cachedPageCount=%d)", sec.currentPage, spineIndex,
            cachedPageCount);
    sec.currentPage = 0;
  }
  if (sec.pageCount > 0 && sec.currentPage >= sec.pageCount) {
    LOG_DBG("ERS", "Clamping page %d to last page %d", sec.currentPage, sec.pageCount - 1);
    sec.currentPage = sec.pageCount - 1;
  }
}

namespace {
std::optional<int> pageOfText(const Section& section, const uint32_t offset) {
  const auto page = section.hasActiveBuild() ? section.activeBuildPageForVisibleOffset(offset)
                                             : section.getPageForVisibleTextOffset(offset);
  return page ? std::optional<int>(*page) : std::nullopt;
}

std::optional<uint32_t> startOfPage(const Section& section, const int page) {
  return section.hasActiveBuild() ? section.activeBuildVisibleOffsetForPage(static_cast<uint16_t>(page))
                                  : section.getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
}

// The first page that starts at `offset`, or the one after the text before it where none does.
std::optional<int> firstPageFrom(const Section& section, const uint32_t offset) {
  if (offset == 0) return 0;
  const auto before = pageOfText(section, offset - 1);
  if (!before) return std::nullopt;
  // A chapter that opens with hidden text: page 0 starts behind it, and answers for it too.
  return startOfPage(section, *before) == offset ? *before : *before + 1;
}

// EpubNavigationTarget::picture for a place at `offset` on `page`.
EpubNavigationTarget::PicturePage picturePageOf(const Section& section, const uint32_t offset, const int page) {
  if (startOfPage(section, page) != offset) return {};
  auto text = pageOfText(section, offset);
  // The last page of a chapter cut off where the heap ran out answers for a text that may come after it, with more
  // pictures before that: not known, as in a build that has not come to it. The next layout can get further.
  if (section.isCutForHeap() && text == section.pageCount - 1) text.reset();
  if (text == page) return {};
  const auto first = firstPageFrom(section, offset);
  if (!first) return {};
  return {page - *first, text ? *text - *first : 0};
}
}  // namespace

std::optional<int> EpubNavigationTarget::placeIn(const Section& section) const {
  const auto text = pageOfText(section, visibleOffset);
  if (picture.number < 0) return text;
  const auto first = firstPageFrom(section, visibleOffset);
  if (!first) return std::nullopt;
  if (text) {
    // This layout can have more of these pages, or fewer: two wide pictures share an upright page. Down to none. One
    // more or less is the last picture on the page of the text, and the others are the pages they were.
    const int count = *text - *first;
    const bool scaled = picture.of > 0 && std::abs(count - picture.of) > 1;
    return std::min(*first + (scaled ? picture.number * count / picture.of : picture.number), *text);
  }
  // A build that has not come to that text, as in a chapter of pictures: not worth the wait for its end.
  const int picturePage = *first + picture.number;
  return startOfPage(section, picturePage) == visibleOffset ? std::optional<int>(picturePage) : std::nullopt;
}

EpubNavigationTarget EpubNavigationTarget::acrossRelayout(const Section& shown, const int spineIndex,
                                                          const std::optional<TextPlace>& landed,
                                                          const std::optional<uint32_t> pageStart) const {
  const bool building = shown.hasActiveBuild();
  const bool savedElsewhere = awaitsItsText() || (cachedPageCount > 0 && cachedSpineIdx == spineIndex);
  EpubNavigationTarget t = *this;
  if (building && (kind != Kind::Page || (savedElsewhere && !landed))) {
    // The build has not reached what it was started for, or the page is one saved in a finished layout and not turned
    // from since: the next layout goes by the same. The page shown meanwhile has a number from the layout given up.
    LOG_DBG("ERS", "Keeping the target the build was waiting for across a relayout (page %d shown)", shown.currentPage);
  } else if (landed || pageStart) {
    // The text, which outlives the layout. The page's number does not: a build shows the page of that number unscaled.
    t = makeVisibleOffset(landed ? landed->offset : *pageStart, shown.currentPage);
    // What was landed on by its picture stays that: turned back, it is the page it was.
    t.picture = landed && landed->picture.number >= 0 ? landed->picture
                                                      : picturePageOf(shown, t.visibleOffset, shown.currentPage);
  } else if (const auto paragraph =
                 building ? std::nullopt : shown.getParagraphIndexForPage(static_cast<uint16_t>(shown.currentPage))) {
    // For a cache too old to have the text: it lands where the paragraph starts, and a Calibre book has none.
    t = makeParagraph(*paragraph, shown.currentPage);
  } else {
    // During a build, a page turned to that it has not laid out yet.
    t = makePage(shown.currentPage);
  }
  // A build's pageCount is the number of pages so far. Taken for the chapter's, it scales the page far ahead. With the
  // text known the page is not scaled, and the estimate serves the percent of a book left or synced meanwhile.
  if (!building) {
    t.cachedPageCount = shown.pageCount;
  } else if (t.kind == Kind::VisibleOffset && t.cachedPageCount == 0) {
    t.cachedPageCount = shown.estimatedTotalPages();
  }
  t.cachedSpineIdx = spineIndex;
  return t;
}
