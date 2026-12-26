#include "ChapterJump.h"

#include <Epub.h>
#include <Epub/Section.h>

namespace {
ChapterJump toFile(const int spine) {
  ChapterJump jump;
  jump.spine = spine;
  jump.target = EpubNavigationTarget::makePage(0);
  return jump;
}
}  // namespace

std::optional<int> ChapterJump::entryAt(const Epub& epub, const int spine, const Section* const section,
                                        const EpubNavigationTarget& target) {
  using Kind = EpubNavigationTarget::Kind;
  const bool building = section && section->hasActiveBuild();
  if (section && !building) return section->getTocIndexForPage(section->currentPage);
  if (target.kind == Kind::TocIndex) return target.tocIndex;
  if (target.kind == Kind::Page && !target.awaitsItsText()) {
    const int page = section ? section->currentPage : target.page;
    // The page being laid out has its chapter too: a jump leads there as soon as the chapter has begun.
    if (page == 0 || (building && page <= section->activeBuildPageCount())) {
      return section ? section->getTocIndexForPage(page) : epub.getTocIndexForSpineIndex(spine);
    }
  }
  const int first = epub.getTocIndexForSpineIndex(spine);
  if (first < 0) return first;
  int last = first;
  while (last + 1 < epub.getTocItemsCount() && epub.getSpineIndexForTocIndex(last + 1) == spine) {
    ++last;
    if (target.kind != Kind::LastPage) return std::nullopt;
  }
  return last;
}

ChapterJump ChapterJump::toEntry(const Epub& epub, const int spine, const Section* const section, const int entry) {
  ChapterJump jump;
  jump.spine = epub.getSpineIndexForTocIndex(entry);
  jump.target = EpubNavigationTarget::makeTocIndex(entry);
  if (!section || jump.spine != spine) return jump;
  const bool building = section->hasActiveBuild();
  if (building) {
    if (const auto page = section->activeBuildPageForTocIndex(entry)) jump.page = *page;
  } else {
    jump.page = section->getPageForTocIndex(entry);
  }
  jump.staysInSection = building || jump.page;
  return jump;
}

std::optional<ChapterJump> ChapterJump::toNeighbour(const Epub& epub, const int spine, const Section* const section,
                                                    const int entry, const bool forward) {
  // A file that gave no page has no chapters to step through, and one without an entry none to step from.
  const bool noPages = section && !section->hasActiveBuild() && section->pageCount == 0;
  if (entry < 0 || noPages) return toFile(forward ? spine + 1 : spine - 1);
  int next;
  if (section) {
    next = forward ? section->tocIndexAfter(entry) : section->tocIndexBefore(entry);
  } else {
    next = forward ? Section::tocIndexAfter(epub, entry) : Section::tocIndexBefore(epub, entry);
  }
  // One that names no file of the book, as a sample's contents do, is no place to go.
  while (next >= 0 && next < epub.getTocItemsCount() && epub.getSpineIndexForTocIndex(next) < 0) {
    next += forward ? 1 : -1;
  }
  if (next < 0) return toFile(epub.getSpineIndexForTocIndex(entry) - 1);
  if (next >= epub.getTocItemsCount()) return toFile(epub.getSpineItemsCount());
  ChapterJump jump = toEntry(epub, spine, section, next);
  // Laid out, and the heap had no room for its chapters' pages (Section::buildTocBoundariesFromFile): laid out again it
  // would open at its start.
  if (section && jump.spine == spine && !jump.staysInSection) return std::nullopt;
  return jump;
}
