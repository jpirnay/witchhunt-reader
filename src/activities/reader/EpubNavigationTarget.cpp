#include "EpubNavigationTarget.h"

#include <Arduino.h>
#include <CrossPointPosition.h>
#include <Epub.h>
#include <Epub/PagePreview.h>
#include <HeapFit.h>
#include <Logging.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "BookEnd.h"

namespace {
// A page read only to be looked at. Null where the heap has too little: Page::deserialize() cannot be refused its list
// of elements or a table's rows without a reboot (-fno-exceptions). A page drawn beside a section build put about 10.5
// KB on the heap (EpubReaderActivity::renderSectionBuildingPass): twice that has to be free.
std::unique_ptr<Page> readPage(Section& section, const int page) {
  if (!heapHasFree(21 * 1024) || !heapHasBlockFor(Page::MAX_ELEMENTS * sizeof(void*))) {
    LOG_INF("ERS", "No heap to look at page %d", page + 1);
    return nullptr;
  }
  if (section.hasActiveBuild()) return section.loadPageFromActiveBuild(static_cast<uint16_t>(page));
  const int current = std::exchange(section.currentPage, page);
  auto read = section.loadPageFromSectionFile();
  section.currentPage = current;
  return read;
}

// Whether the page starts, or `ends`, with a line of the chapter's text, as far as the page tells. One short word can
// be a list item's marker. A bracket at that end of the page can be the name of a picture that is not shown; and as a
// name can go on over the page break, so can one that closes on this page and did not open on it, or that stays open at
// its end. A name longer than a page is not seen.
bool hasTextAt(const Page& page, const bool ends) {
  const char opens = ends ? ']' : '[';  // met first on the way in from that end of the page
  const char closes = ends ? '[' : ']';
  int open = 0;
  bool anyLine = false;
  bool anyChar = false;
  const size_t count = page.elements.size();
  for (size_t i = 0; i < count; ++i) {
    const PageElement& element = *page.elements[ends ? count - 1 - i : i];
    if (element.getTag() == TAG_PageBox) continue;
    if (element.getTag() != TAG_PageLine) break;
    const auto& line = static_cast<const PageLine&>(element).getBlock();
    if (!line) break;
    if (!anyLine && (line->wordCount() == 0 || (line->wordCount() == 1 && line->wordTextLen(0) <= 4))) return false;
    anyLine = true;
    for (uint16_t k = 0; k < line->wordCount(); ++k) {
      const uint16_t word = ends ? line->wordCount() - 1 - k : k;
      const char* const text = line->wordText(word);
      const uint16_t length = line->wordTextLen(word);
      for (uint16_t n = 0; n < length; ++n) {
        const char c = text[ends ? length - 1 - n : n];
        if (c == opens) {
          if (!anyChar) return false;
          ++open;
        } else if (c == closes && --open < 0) {
          return false;
        }
        anyChar = true;
      }
    }
  }
  return anyLine;
}
}  // namespace

EpubNavigationTarget EpubNavigationTarget::makeFromRecord(const EpubProgressRecord& record) {
  // A share is no page number: a build shows a page target as soon as it has a page of that number. None of the chapter
  // is its first page, which the build has at once.
  if (record.pageCount == EpubProgressRecord::kShareParts) {
    const ProgressPpb share = ProgressPpb::of(record.page, record.pageCount);
    if (!record.paragraph) return record.page == 0 ? makePage(0) : makePercent(share);
    EpubNavigationTarget t = makeParagraph(*record.paragraph);
    t.fallbackShare = share;
    t.cachedSpineIdx = record.spineIndex;
    return t;
  }
  return makeSavedPage(record.spineIndex, record.page, record.pageCount, record.paragraph.value_or(0),
                       record.visibleOffset.value_or(kNoOffset), record.picture);
}

void EpubNavigationTarget::turnOff(Section& shown, const PagePreview& place, const bool startsWithPicture,
                                   const bool forward) {
  visibleOffset = forward ? place.end : place.offset;
  if (forward && place.endsAtText) return;
  if (!forward && startsWithPicture) {
    visibleOffset--;  // the picture is the first after that text
    return;
  }
  turn = forward ? Turn::Forward : Turn::Back;
  turnsFromText = place.hasText;
  if (const auto shownPage = readPage(shown, 0)) {
    const PageLook look(*shownPage);
    turnsFrom = forward ? look.last : look.first;
  }
}

std::optional<EpubNavigationTarget> EpubNavigationTarget::turnOffPage(Section& shown, const int spineIndex,
                                                                      const bool forward) {
  const int page = shown.currentPage;
  const bool last = page + 1 >= shown.pageCount;
  if (page < 0 || shown.pageCount == 0 || (forward ? last && !shown.isTruncatedCache() : page == 0)) {
    return std::nullopt;
  }
  const auto start = shown.getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
  const auto next = last ? start : shown.getVisibleTextOffsetForPage(static_cast<uint16_t>(page + 1));
  if (!start || !next) return std::nullopt;

  EpubNavigationTarget t = makeVisibleOffset(forward ? *next : *start, page);
  t.cachedPageCount = shown.pageCount;
  t.cachedSpineIdx = spineIndex;
  if (forward && !last) {
    // The text the next page starts with is found by its offset. What else it can start with is not, and a line can be
    // a picture's name in brackets, which the text does not have.
    const auto after = readPage(shown, page + 1);
    if (after && hasTextAt(*after, /*ends=*/false)) return t;
  }
  t.turn = forward ? Turn::Forward : Turn::Back;
  t.turnsFromCut = forward && last;
  t.turnsFromText = *next > *start;
  if (const auto left = readPage(shown, page)) {
    const PageLook look(*left);
    t.turnsFrom = forward ? look.last : look.first;
    if (last) t.turnsFromText = look.first.kind == TAG_PageLine || look.last.kind == TAG_PageLine;
  }
  return t;
}

std::optional<int> EpubNavigationTarget::pageIn(Section& section) const {
  if (turn == Turn::None) {
    const auto place = placeIn(section);
    return place && picture.number >= 0 ? pageOfPicture(section, *place) : place;
  }

  const auto pageAt = [&section](const uint32_t offset) {
    return std::optional<int>(section.hasActiveBuild() ? section.activeBuildPageForVisibleOffset(offset)
                                                       : section.getPageForVisibleTextOffset(offset));
  };
  const auto at = pageAt(visibleOffset);
  if (!at) return std::nullopt;
  if (turnsFromCut) {
    // The page left lies on the page with its start and the next, or the next two.
    LayoutPreviewPages::Pages pages;
    for (int n = *at; n < section.pageCount && n < *at + LayoutPreviewPages::Pages::kInARow; ++n) {
      pages.add(n);
    }
    const auto end = findElement(turnsFrom, pages, [&](const int page) { return readPage(section, page); });
    LOG_DBG("ERS", "Turn on from a cut chapter's end, at page %d: %s", *at + 1, end ? "found" : "not found");
    return end ? end->page + (end->last ? 1 : 0) : *at;
  }

  namespace Rule = LayoutPreviewPages;
  const bool forward = turn == Turn::Forward;
  const auto before = visibleOffset > 0 ? pageAt(visibleOffset - 1) : std::optional<int>(forward ? 0 : -1);
  if (!before) return std::nullopt;
  const unsigned long startMs = millis();
  int read = 0;
  const auto load = [&](const int page) {
    ++read;
    return readPage(section, page);
  };
  std::optional<Rule::Found> found;
  // A page without text starts with an item's marker as a rule, which is like any other, and the page of its offset can
  // be past it. So one that ends the page of the text before comes first. Not for a page with text: the line it starts
  // with can be there twice, with a picture between.
  if (!forward && !turnsFromText && turnsFrom.kind != 0 && *before >= 0 && *before < *at) {
    const auto textBefore = load(*before);
    if (textBefore && PageLook(*textBefore).last == turnsFrom) found = Rule::Found{*before, false, true};
  }
  const auto pages =
      forward ? Rule::pagesForward(*before, *at, turnsFromText) : Rule::pagesBack(*before, *at, turnsFromText);
  if (!found) found = findElement(turnsFrom, pages, load);
  // Its last line is broken otherwise here. A page that ends with text, before the text after the turn, ends with what
  // was read: what comes next begins the one after it.
  if (!found && forward && turnsFromText && *before < *at) {
    const auto textBefore = load(*before);
    if (textBefore && hasTextAt(*textBefore, /*ends=*/true)) found = Rule::Found{*before, false, true};
  }
  const int turnedTo =
      forward ? Rule::pageForward(*before, *at, found) : Rule::pageBack(*before, *at, turnsFromText, found);
  LOG_DBG("ERS", "Turn %s at text %lu, between pages %d and %d: %d read in %lu ms, %s, to page %d",
          forward ? "on" : "back", static_cast<unsigned long>(visibleOffset), *before + 1, *at + 1, read,
          millis() - startMs, found ? "found" : "not found", turnedTo + 1);
  return turnedTo;
}

std::optional<int> EpubNavigationTarget::relaidOutRestorePage(const Section& sec, const int spineIndex) const {
  if (restoreOffset != kNoOffset && cachedSpineIdx == spineIndex) {
    if (const auto p = atItsText().placeIn(sec)) {
      LOG_DBG("ERS", "Chapter relaid out (%d -> %d pages): restoring offset %u -> page %d", cachedPageCount,
              sec.pageCount, restoreOffset, *p);
      return *p;
    }
  }
  // No page count: the page is a guess beside the paragraph (placeToSave).
  if (restoreParagraph == 0 || cachedSpineIdx != spineIndex || sec.pageCount == cachedPageCount) {
    return std::nullopt;
  }
  const auto p = sec.getPageForParagraphIndex(restoreParagraph);
  if (!p) return std::nullopt;
  LOG_DBG("ERS", "Chapter relaid out (%d -> %d pages): restoring p[%u] -> page %u", cachedPageCount, sec.pageCount,
          restoreParagraph, *p);
  return *p;
}

bool EpubNavigationTarget::isIn(const Section& section, const int spineIndex) const {
  if (!section.isTruncatedCache()) return true;
  const auto beforeTheLast = [&section](const std::optional<int> at) { return at && *at + 1 < section.pageCount; };
  switch (kind) {
    case Kind::Page:
      // A page of this very file, or the chapter's start.
      if (cachedSpineIdx == spineIndex && cachedPageCount == section.pageCount) return page < section.pageCount;
      return awaitsItsText() ? beforeTheLast(atItsText().placeIn(section)) : page <= 0;
    case Kind::VisibleOffset:
      return turn == Turn::None && beforeTheLast(placeIn(section));
    // The last page also has the ids of what was read when the memory ran out, and is not in the file.
    case Kind::Anchor:
      return beforeTheLast(section.getPageForAnchor(anchorStr));
    case Kind::TocIndex:
      return beforeTheLast(section.findPageForTocIndex(tocIndex));
    case Kind::Paragraph:
      return beforeTheLast(section.getPageForParagraphIndex(lutIndex));
    case Kind::ListItem:
      return beforeTheLast(section.getPageForListItemIndex(lutIndex));
    case Kind::LastPage:  // the chapter's, not this file's
    case Kind::Percent:   // of all of it
      break;
  }
  return false;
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
  picture = picturePageOf(sec, *offset, page);
  return true;
}

bool EpubNavigationTarget::isLaidOut(const Section* section) {
  return section && !section->hasActiveBuild() && section->pageCount > 0;
}

std::optional<EpubNavigationTarget::PlaceToSave> EpubNavigationTarget::placeToSave(const int spineIndex,
                                                                                   const Section* building) const {
  constexpr int kParts = EpubProgressRecord::kShareParts;
  if (asOpened) return std::nullopt;
  const int count = cachedSpineIdx == spineIndex ? cachedPageCount : 0;
  if (const auto text = awaitedText(spineIndex)) {
    return PlaceToSave{text->page, text->pageCount, {}, TextPlace{text->offset, picture}};
  }
  if (awaitsItsText()) return PlaceToSave{page, count, {}, TextPlace{restoreOffset, picture}};
  const int built = building && building->hasActiveBuild() ? building->activeBuildPageCount() : 0;
  const auto partsOf = [](const ProgressPpb share) { return static_cast<int>(share.partOf(kParts)); };
  switch (kind) {
    case Kind::Percent:
      return PlaceToSave{partsOf(ProgressPpb(spineProgress)), kParts};
    case Kind::LastPage:
      return PlaceToSave{kParts - 1, kParts};
    case Kind::Paragraph:
      if (fallbackShare) return PlaceToSave{partsOf(*fallbackShare), kParts, lutIndex};
      return PlaceToSave{fallbackPage, 0, lutIndex};
    case Kind::ListItem:
      // The build finds it at its end only, and the record has no place for it: the share the synced record names, or
      // the page estimated for it.
      if (fallbackShare) return PlaceToSave{partsOf(*fallbackShare), kParts};
      return PlaceToSave{fallbackPage, count};
    case Kind::Page: {
      if (ofAnotherLayout()) {
        return PlaceToSave{page, count,
                           restoreParagraph != 0 ? std::optional<uint16_t>(restoreParagraph) : std::nullopt};
      }
      if (page >= built && page > 0) return PlaceToSave{page, 0};  // turned to, and not laid out yet
      break;
    }
    case Kind::Anchor:
      // The record has no place for the id either. Only a synced one comes with a share.
      if (fallbackShare) return PlaceToSave{partsOf(*fallbackShare), kParts};
      break;
    case Kind::TocIndex:
    case Kind::VisibleOffset:  // awaitedText()
      break;
  }
  // What is waited for comes after every page the build has, so the last of them is the nearest place known.
  const int known = kind == Kind::Page ? page : built - 1;
  if (known > 0) {
    if (const auto offset = building->activeBuildVisibleOffsetForPage(static_cast<uint16_t>(known))) {
      return PlaceToSave{
          known, building->estimatedTotalPages(), {}, TextPlace{*offset, picturePageOf(*building, *offset, known)}};
    }
    return PlaceToSave{known, 0};
  }
  return PlaceToSave{0, kParts};
}

uint8_t EpubNavigationTarget::percentToSave(const Epub& epub, const int spineIndex, const PlaceToSave& place) const {
  ProgressPpb share;
  if (fallbackShare) {
    share = *fallbackShare;
  } else if (place.pageCount > 0) {
    share = ProgressPpb::of(place.page, place.pageCount);
  }
  const int percent = epub.calculateProgress(spineIndex, share).percentHalfUp();
  return static_cast<uint8_t>(BookEnd::pagePercent(percent, spineIndex, epub.getSpineItemsCount(), 0, 0));
}

EpubNavigationTarget EpubNavigationTarget::makeSynced(const CrossPointPosition& remote) {
  EpubNavigationTarget t;
  if (!remote.anchor.empty()) {
    t = makeAnchor(FsHelpers::placeName(remote.anchor), remote.pageNumber);  // as for a link (makeOfLink)
  } else if (remote.hasVisibleTextOffset) {
    t = makeVisibleOffset(remote.visibleTextOffset, remote.pageNumber);
  } else if (remote.hasListItemIndex) {
    t = makeListItem(remote.listItemIndex, remote.pageNumber);
  } else if (remote.hasParagraphIndex) {
    t = makeParagraph(remote.paragraphIndex, remote.pageNumber);
  } else if (remote.spineShare && *remote.spineShare != ProgressPpb()) {
    t = makePercent(*remote.spineShare);
    t.fallbackPage = remote.pageNumber;
  } else {
    t = makePage(remote.pageNumber);  // the chapter's start: shown as soon as it is laid out
  }
  t.fallbackShare = remote.spineShare;
  t.cachedSpineIdx = remote.spineIndex;
  return t;
}

void EpubNavigationTarget::resolveInto(Section& sec, int spineIndex) const {
  // Resolve to a baseline page first. Each branch records whether it produced a
  // precise page (LUT/anchor hit, percent jump, explicit page) or only an estimate.
  // The estimate path runs cross-spine rescale + clamp at the end; the precise path
  // skips both because LUT pages are already in the target spine's coordinate system.
  bool isEstimate = false;
  const int lastPage = sec.pageCount > 0 ? sec.pageCount - 1 : 0;

  switch (kind) {
    case Kind::LastPage: {
      sec.currentPage = lastPage;
      break;
    }

    case Kind::TocIndex: {
      if (const auto p = sec.findPageForTocIndex(tocIndex)) {
        sec.currentPage = *p;
      } else if (sec.isTruncatedCache()) {
        sec.currentPage = lastPage;  // where the text stops; from the start, Next Section came back here each time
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
        // A link has no page to fall back to: where the text stops, not the start.
        isEstimate = fallbackPage > 0;
        sec.currentPage = isEstimate ? fallbackPage : lastPage;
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
      } else if (const auto pp = fallbackShare ? std::nullopt : sec.getPageForParagraphIndex(lutIndex)) {
        // Some <li>-anchored XPaths land in books where the LI LUT is empty (no <li>
        // inside <body>'s direct children, or all <li>s skipped). Fall back to the
        // paragraph LUT — the running indices coincide often enough to help, and
        // it's strictly better than dropping back to the estimate. Not where the record's
        // share of the chapter is known: that is its place, the paragraph's number a chance.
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
      if (const auto p = pageIn(sec)) {
        sec.currentPage = *p + thenPages;  // outside the chapter: its first page or its last, by the clamps below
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
  if (isEstimate && kind != Kind::Page && fallbackShare && sec.pageCount > 0) {
    sec.currentPage = static_cast<int>(fallbackShare->partOf(sec.pageCount));
  } else if (isEstimate && cachedPageCount > 0 && cachedSpineIdx == spineIndex && sec.pageCount != cachedPageCount) {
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
}  // namespace

EpubNavigationTarget::PicturePage EpubNavigationTarget::picturePageOf(const Section& section, const uint32_t offset,
                                                                      const int page) {
  constexpr PicturePage kNoPicture{PicturePage::kNone, 0};
  const auto start = startOfPage(section, page);
  if (!start) return {};
  if (*start != offset) return kNoPicture;
  auto text = pageOfText(section, offset);
  // The last page of a chapter cut off where the heap ran out answers for a text that may come after it, with more
  // pictures before that: not known, as in a build that has not come to it. The next layout can get further.
  if (section.isCutForHeap() && text == section.pageCount - 1) text.reset();
  if (text == page) return kNoPicture;
  const auto first = firstPageFrom(section, offset);
  if (!first) return {};
  return {page - *first, text ? *text - *first : 0};
}

bool EpubNavigationTarget::isFirstAfterText(Section& section) {
  const int before = section.currentPage - 1;
  if (before < 0) return true;
  // The pages of a run of pictures all start at the same text.
  const auto start = startOfPage(section, before + 1);
  if (!start || startOfPage(section, before) == start) return false;
  const auto page = readPage(section, before);
  if (!page) return false;
  const uint8_t last = PageLook(*page).last.kind;
  return last == TAG_PageLine || (last == TAG_PageTable && !page->hasImages());
}

std::optional<int> EpubNavigationTarget::placeIn(const Section& section) const {
  // Pages can share a start, pictures and the text after them, and the lookup answers the last of them. Of a saved
  // place that does not say which it was, the page of its number is, if it still starts there: the layout has not moved
  // it, or one like it has its place. A build is asked the same, or it went on to the text, past every picture.
  if (savedPage && picture.number == PicturePage::kUnknown && startOfPage(section, fallbackPage) == visibleOffset) {
    return fallbackPage;
  }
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

std::optional<int> EpubNavigationTarget::pageOfPicture(Section& section, const int estimate) const {
  if (pictureShown.kind == 0) return estimate;
  // The build may have begun again, with the pages looked at gone.
  const auto text = pageOfText(section, visibleOffset);
  const int first = firstPageFrom(section, visibleOffset).value_or(estimate);
  const int last = text ? *text : section.activeBuildPageCount() - 1;
  if (!section.hasActiveBuild() || last < pictureLookedTo) pictureLookedTo = -1;
  // As far on as twice the pages there were before it, which is where it comes when two pictures shared a page. A
  // picture that is not found, one that cannot be read now, does not hold up the page for longer.
  const int furthest = estimate + picture.number + kPicturePagesOn;
  const int until = std::min(last, furthest);
  // The nearest one first: a picture can be there twice.
  for (int step = 0; estimate - step / 2 >= first || estimate + step / 2 <= until; ++step) {
    const int candidate = step % 2 == 0 ? estimate + step / 2 : estimate - step / 2 - 1;
    if (candidate < first || candidate > until || candidate <= pictureLookedTo) continue;
    const auto read = readPage(section, candidate);
    if (!read) return estimate;
    if (!PageLook(*read, pictureShown).found) continue;
    if (candidate != estimate) LOG_DBG("ERS", "The picture shown is on page %d, not %d", candidate + 1, estimate + 1);
    return candidate;
  }
  if (text || last >= furthest) return estimate;
  pictureLookedTo = last;
  return std::nullopt;  // it may come on one of the next pages
}

EpubNavigationTarget EpubNavigationTarget::acrossRebuild(Section& given, const int spineIndex,
                                                         const std::optional<TextPlace>& landed,
                                                         const std::optional<uint32_t> pageStart) const {
  if (kind != Kind::Page || ofAnotherLayout()) return *this;
  // The chapter's start is its start in every layout.
  if (!landed && (!pageStart || given.currentPage <= 0)) return *this;
  return atPageOf(given, spineIndex, landed, pageStart);
}

EpubNavigationTarget EpubNavigationTarget::acrossRelayout(Section& shown, const int spineIndex,
                                                          const std::optional<TextPlace>& landed,
                                                          const std::optional<uint32_t> pageStart) const {
  if (!shown.hasActiveBuild() && shown.pageCount == 0) {
    EpubNavigationTarget t = *this;
    t.pictureLookedTo = -1;
    return t;
  }
  return atPageOf(shown, spineIndex, landed, pageStart);
}

EpubNavigationTarget EpubNavigationTarget::atPageOf(Section& shown, const int spineIndex,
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
    const bool byPicture = landed && landed->picture.number >= 0;
    t.picture = byPicture ? landed->picture : picturePageOf(shown, t.visibleOffset, shown.currentPage);
    if (byPicture) t.pictureShown = landed->pictureShown;
    if (t.picture.number >= 0 && t.pictureShown.kind == 0) {
      if (const auto read = readPage(shown, shown.currentPage)) t.pictureShown = PageLook(*read).first;
    }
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
  t.pictureLookedTo = -1;
  t.cachedSpineIdx = spineIndex;
  return t;
}
