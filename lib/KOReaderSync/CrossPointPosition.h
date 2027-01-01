#pragma once

#include <Epub/ProgressPpb.h>

#include <cstdint>
#include <optional>
#include <string>

/**
 * A reading position in CrossPoint's terms: a spine item and a page within it, plus whatever
 * anchors the section cache's LUTs can snap to a page. Produced by ProgressMapper from a KOReader
 * record; consumed by the reader (to land) and by ProgressComparison (to decide which side is
 * further).
 */
struct CrossPointPosition {
  int spineIndex;                  // Current spine item (chapter) index
  int pageNumber;                  // Current page within the spine item (estimated if no paragraph LUT)
  int totalPages;                  // Total pages in the current spine item
  uint16_t paragraphIndex = 0;     // 1-based <p> index (0 if unavailable)
  bool hasParagraphIndex = false;  // True when paragraphIndex is valid
  uint16_t listItemIndex = 0;      // 1-based running <li> count when target XPath ends in /li[N]
  bool hasListItemIndex = false;   // True when listItemIndex is valid
  // The page's start as a visible-text offset in the chapter (Section::getVisibleTextOffsetForPage;
  // VisibleText.h's rule). Exact: a push names the text at this offset to the character, a pull
  // resolves to the page this offset falls on. Absent when the chapter is not laid out, or when the
  // pull found neither the /text()[N].M point nor the element the record names (an inexact match).
  uint32_t visibleTextOffset = 0;
  bool hasVisibleTextOffset = false;
  // The id of the element a followed link leads to, as the link writes it; empty: the record names none.
  std::string anchor;
  // True when spineIndex came from the record's own DocFragment (or from local state), not from
  // the percentage. A percentage-derived spine is an estimate that must not outrank one.
  bool hasResolvedSpineIndex = false;
  // A pull's place as a share of the spine item. pageNumber is that share of totalPages, which is a guess from another
  // chapter's count, or 0 where no chapter was laid out: only the share still says where the place is.
  std::optional<ProgressPpb> spineShare;
  // Whether a record gave a place at all. One without a usable XPath or percentage does not, and spineIndex and
  // pageNumber, 0 then, are not the start of the book.
  [[nodiscard]] bool isPlaced() const { return hasResolvedSpineIndex || spineShare.has_value(); }
  // The item's text goes on after those totalPages pages (a chapter cut short, Section::endsBeforeItsText()): the last
  // of them is not its end, and a page's share of them is not its share of the item. A push takes that from the text.
  bool pagesEndEarly = false;
};
