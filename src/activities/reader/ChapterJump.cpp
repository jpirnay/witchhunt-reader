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

// Whether the page the reader is at, a finished one, comes before the place `entry` names.
bool isBefore(const Section& section, const EpubNavigationTarget& target, const int entry) {
  if (!section.hasActiveBuild()) {
    const auto page = section.getPageForTocIndex(entry);
    return page && section.currentPage < *page;
  }
  const bool atItsPage = target.kind == EpubNavigationTarget::Kind::Page && !target.awaitsItsText();
  if (!atItsPage || section.currentPage >= section.activeBuildPageCount()) return false;
  const auto page = section.activeBuildPageForTocIndex(entry);
  return !page || section.currentPage < static_cast<int>(*page);
}

// The first entry of the file from `entry` on whose place the finished `section`, cut short, does not have. `entry`
// itself is one where it is the file's first: the pages before its place have its name, wherever that is. -1 where all
// are there, or where the heap had no room for the entries' pages.
int behindTheCut(const Epub& epub, const Section& section, const int spine, const int entry) {
  if (!section.isTruncatedCache() || !section.getPageForTocIndex(entry)) return -1;
  if (!section.findPageForTocIndex(entry)) return entry;
  for (int next = entry + 1; epub.getSpineIndexForTocIndex(next) == spine; ++next) {
    if (!section.getPageForTocIndex(next)) return next;
  }
  return -1;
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
  } else if (jump.target.isIn(*section, spine)) {
    jump.page = section->findPageForTocIndex(entry);
  }
  jump.staysInSection = building || jump.page;
  return jump;
}

std::optional<ChapterJump> ChapterJump::toNeighbour(const Epub& epub, const int spine, const Section* const section,
                                                    const EpubNavigationTarget& target, const int entry,
                                                    const bool forward, const bool restToCome) {
  // A file that gave no page has no chapters to step through, and one without an entry none to step from.
  const bool noPages = section && !section->hasActiveBuild() && section->pageCount == 0;
  if (entry < 0 || noPages) return toFile(forward ? spine + 1 : spine - 1);
  if (forward && section && isBefore(*section, target, entry)) return toEntry(epub, spine, section, entry);
  int next;
  if (section) {
    next = forward ? section->tocIndexAfter(entry) : section->tocIndexBefore(entry);
  } else {
    next = forward ? Section::tocIndexAfter(epub, entry) : Section::tocIndexBefore(epub, entry);
  }
  if (restToCome && forward && section && !section->hasActiveBuild() && epub.getSpineIndexForTocIndex(next) != spine) {
    if (const int behind = behindTheCut(epub, *section, spine, entry); behind >= 0) {
      return toEntry(epub, spine, section, behind);
    }
  }
  // One that names no file of the book, as a sample's contents do, is no place to go.
  while (next >= 0 && next < epub.getTocItemsCount() && epub.getSpineIndexForTocIndex(next) < 0) {
    next += forward ? 1 : -1;
  }
  if (next < 0) return toFile(epub.getSpineIndexForTocIndex(entry) - 1);
  if (next >= epub.getTocItemsCount()) return toFile(epub.getSpineItemsCount());
  // Laid out, and the heap had no room for its chapters' pages (Section::buildTocBoundariesFromFile): the entry the
  // reader is in is not known then, every page counting as the first one's.
  if (section && !section->hasActiveBuild() && epub.getSpineIndexForTocIndex(next) == spine &&
      !section->getPageForTocIndex(next)) {
    return std::nullopt;
  }
  return toEntry(epub, spine, section, next);
}
