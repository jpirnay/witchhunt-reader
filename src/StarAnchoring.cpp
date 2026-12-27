#include "StarAnchoring.h"

#include <Arduino.h>
#include <FailedSaves.h>
#include <Logging.h>

#include <algorithm>
#include <string>
#include <utility>

#include "ChapterXPathIndexer.h"
#include "activities/reader/EpubNavigationTarget.h"

namespace StarAnchoring {

namespace {

// The pull's reverse mapping, as far as a star needs it: the offset of the text the XPath names. Our own push names
// text to the codepoint (/text()[N].M); only stray text in a table row is named by its element, which an exact match
// anchors at that text. Anything else is a stand-in (an ancestor, a sibling) and lands nowhere a page starts.
// `searched` is false when the chapter could not be read for it: another time it may resolve.
std::optional<uint32_t> resolveXPath(const std::shared_ptr<Epub>& epub, const int spineIndex, const std::string& xpath,
                                     BuildArena* const scratch, bool& searched) {
  ProgressPpb intra;
  bool exact = false;
  uint32_t offset = 0;
  bool textPoint = false;
  const unsigned long start = millis();
  const bool found = ChapterXPathIndexer::findProgressForXPath(epub, spineIndex, xpath, intra, exact, nullptr, &offset,
                                                               &textPoint, scratch, &searched);
  const unsigned long took = millis() - start;
  if (!found || (!textPoint && !exact)) {
    LOG_INF("STAR", "Spine %d: %s %s (%lu ms)", spineIndex, xpath.c_str(),
            searched ? "did not resolve" : "could not be looked for", took);
    return std::nullopt;
  }
  LOG_INF("STAR", "Spine %d: %s -> offset %u (%lu ms)", spineIndex, xpath.c_str(), static_cast<unsigned>(offset), took);
  return offset;
}

// The offset the star has from another section format, when it has no better: the count may have changed since, and
// still it is nearer to the text than a page number of another layout. Its XPath, where it has one, comes first.
std::optional<uint32_t> offsetOfAnotherFormat(const StarAnchor& anchor) {
  if (anchor.offset == StarAnchor::kNoOffset || anchor.offsetFormat == Section::formatVersion()) return std::nullopt;
  return anchor.offset;
}

// The page `offset` is on, by the rule for a saved place (EpubNavigationTarget::placeIn()): the page with that text, or
// the star's one of the pictures before it; for a star that does not say which, its own page while that starts there.
std::optional<uint16_t> pageHolding(const Section& section, const uint16_t page, const StarAnchor& anchor,
                                    const uint32_t offset) {
  EpubNavigationTarget target = EpubNavigationTarget::makeVisibleOffset(offset, page);
  target.savedPage = true;
  target.picture = pictureOf(anchor);
  const auto found = target.placeIn(section);
  return found ? std::optional<uint16_t>(static_cast<uint16_t>(*found)) : std::nullopt;
}

// Which page of pictures `page`, which starts at `offset`, is, if any: for a star counted in `section`.
void notePicture(StarAnchor& anchor, const Section& section, const uint32_t offset, const uint16_t page) {
  const auto picture = EpubNavigationTarget::picturePageOf(section, offset, page);
  // Not known, after a failed read: not said, and the star keeps its own page while that still starts there.
  if (picture.number == EpubNavigationTarget::PicturePage::kUnknown) return;
  anchor.picture = picture.number < 0 ? StarAnchor::kOnText : static_cast<uint16_t>(picture.number);
  anchor.pictures = static_cast<uint16_t>(picture.of);
}

void setOffset(StarAnchor& anchor, const uint32_t offset) {
  anchor.offset = offset;
  anchor.offsetFormat = Section::formatVersion();
}

// The star's text starts at `offset`, where its page does in `section`, the layout it is counted in.
void noteOffset(StarAnchor& anchor, const Section& section, const uint32_t offset, const uint16_t page) {
  setOffset(anchor, offset);
  notePicture(anchor, section, offset, page);
}

// Whether `section` can say how many pages of pictures there are with the star's: it was set on `page` in the same
// layout, which had not come past them (still being built, or cut off among them), and that page still starts at its
// text.
bool owesPictureCount(const Section& section, const uint16_t page, const StarAnchor& anchor) {
  return anchor.picture != StarAnchor::kOnText && anchor.pictures == 0 &&
         anchor.layout == section.layoutFingerprint() && section.getVisibleTextOffsetForPage(page) == anchor.offset;
}

// A section whose page numbers are final: loaded, or built to the end.
bool completeLayout(const Section& section) { return !section.hasActiveBuild() && section.layoutFingerprint() != 0; }

// The star's page number is one of `section`'s: counted in its layout, which lays the chapter out in as many pages.
bool standsIn(const StarAnchor& anchor, const Section& section) {
  return anchor.layout == section.layoutFingerprint() && anchor.pageCount == section.pageCount;
}

void countIn(StarAnchor& anchor, const Section& section) {
  anchor.layout = section.layoutFingerprint();
  anchor.pageCount = section.pageCount;
}

// Moves the star onto the page of `section` holding `offset`, and counts it in that layout. False, and nothing done,
// when there is none.
bool settle(Bookmark& star, StarAnchor& anchor, const Section& section, const uint32_t offset) {
  const auto page = pageHolding(section, star.pageNumber, anchor, offset);
  if (!page) {
    LOG_ERR("STAR", "Spine %u: no page holds offset %u", static_cast<unsigned>(star.spineIndex),
            static_cast<unsigned>(offset));
    return false;
  }
  if (*page != star.pageNumber) {
    LOG_INF("STAR", "Spine %u: star on page %u moves to page %u", static_cast<unsigned>(star.spineIndex),
            static_cast<unsigned>(star.pageNumber), static_cast<unsigned>(*page));
  }
  star.pageNumber = *page;
  countIn(anchor, section);
  return true;
}

// A bookmark from older firmware (no anchor: layout 0, no XPath) whose chapter is shown complete for the first time:
// its page is taken as counted in this layout, and its text is named from there as a new bookmark's is (parse()).
// A page past the chapter's end is left as it is: this layout has no such page, and one that has it takes it later.
bool isOlder(const Bookmark& star, const StarAnchor& anchor, const Section& section) {
  // In a TXT, one TxtStateMigration could not move yet: its page is one of the whole book, not of this chapter.
  return anchor.layout == 0 && anchor.xpath.empty() && star.pageNumber < section.pageCount && !section.isOfTxt();
}

bool anchorOlder(const Bookmark& star, StarAnchor& anchor, const Section& section) {
  const auto offset = section.getVisibleTextOffsetForPage(star.pageNumber);
  if (!offset) return false;
  noteOffset(anchor, section, *offset, star.pageNumber);
  countIn(anchor, section);
  LOG_INF("STAR", "Spine %u: older bookmark on page %u anchored at offset %u", static_cast<unsigned>(star.spineIndex),
          static_cast<unsigned>(star.pageNumber), static_cast<unsigned>(*offset));
  return true;
}

// Whether settleStar() may have something to do for a star of `section`'s chapter: without a look at the section's
// tables.
bool mayBeSettled(const Bookmark& star, const StarAnchor& anchor, const Section& section) {
  if (anchor.layout == 0) return isOlder(star, anchor, section);
  if (standsIn(anchor, section)) return false;
  if (knownOffset(anchor)) return true;
  // With an XPath it is for parse(); without one, and counted in another layout, nothing may say where its text is.
  return anchor.xpath.empty() && (offsetOfAnotherFormat(anchor) || anchor.layout == section.layoutFingerprint());
}

// Such a star, as settleKnown() has it: what is known of it is brought to `section`. `isNameOwed`: from here on its
// text is to be named. False, and nothing changed, when no page has its text.
bool settleStar(Bookmark& star, StarAnchor& anchor, const Section& section, bool& isNameOwed) {
  if (anchor.layout == 0) {
    isNameOwed = anchorOlder(star, anchor, section);
    return isNameOwed;
  }
  StarAnchor settled = anchor;
  if (const auto old = offsetOfAnotherFormat(anchor)) {
    setOffset(settled, *old);
    isNameOwed = true;  // named, it finds its text under the next format too
  } else if (const auto known = knownOffset(anchor)) {
    if (owesPictureCount(section, star.pageNumber, anchor)) noteOffset(settled, section, *known, star.pageNumber);
  } else if (const auto offset = section.getVisibleTextOffsetForPage(star.pageNumber)) {
    // Starred while this layout was still being built: by a firmware that did not ask the build for the text, or on a
    // page with nothing but spacing, whose text the build had not come to.
    noteOffset(settled, section, *offset, star.pageNumber);
  } else {
    return false;
  }
  if (!settle(star, settled, section, settled.offset)) return false;
  anchor = std::move(settled);
  return true;
}

// BookmarkStore::change() for what no screen asked for, and so none says that the card refused it.
bool changeStars(BookmarkStore& store, const BookmarkStore::OnEdit edit) {
  const auto written = store.change(edit);
  if (written == BookmarkStore::Written::No) FailedSaves::note();
  return written == BookmarkStore::Written::Yes;
}

// `edit(bookmark, anchor)` on the star with that number: false when there is nothing to change.
template <typename Edit>
bool changeStar(BookmarkStore& store, const size_t index, Edit&& edit) {
  return changeStars(store, [&](const size_t i, Bookmark& star, StarAnchor& anchor) {
    return i == index && edit(star, anchor) ? BookmarkStore::Edit::Changed : BookmarkStore::Edit::None;
  });
}

// How long settleSome() looks stars up before it leaves the rest for the next call: a few milliseconds each on the X3.
// Writing the file comes on top, longer the more bookmarks the book has.
constexpr unsigned long kSettleMs = 500;

}  // namespace

std::optional<uint32_t> knownOffset(const StarAnchor& anchor) {
  if (anchor.offset == StarAnchor::kNoOffset || anchor.offsetFormat != Section::formatVersion()) return std::nullopt;
  return anchor.offset;
}

EpubProgressRecord::PicturePage pictureOf(const StarAnchor& anchor) {
  using PicturePage = EpubProgressRecord::PicturePage;
  if (!bookmark_file::saysPicture(anchor)) return {PicturePage::kUnknown, 0};
  if (anchor.picture == StarAnchor::kOnText) return {PicturePage::kNone, 0};
  return {anchor.picture, anchor.pictures};
}

std::optional<Owed> owed(const BookmarkStore& store, const Section* const section, const int spineIndex) {
  const bool settling = section != nullptr && completeLayout(*section);
  if (!settling && store.namesOwedFrom() >= store.count()) return std::nullopt;
  std::optional<Owed> found;
  store.forEach([&](const size_t index, const Bookmark& star, const StarAnchor& anchor) {
    if (anchor.layout == 0) return true;
    if (anchor.xpath.empty()) {
      if (!found && index >= store.namesOwedFrom() && knownOffset(anchor)) found = Owed{{index, star, anchor}, true};
      return settling || !found;
    }
    // Counted in another layout, and only its XPath says where its text is.
    if (!settling || star.spineIndex != spineIndex || knownOffset(anchor) || standsIn(anchor, *section) ||
        anchor.isLost(Section::formatVersion())) {
      return true;
    }
    found = Owed{{index, star, anchor}, false};
    return false;
  });
  return found;
}

StarAnchor forPage(const Section& section, const int page) {
  StarAnchor anchor;
  anchor.layout = section.layoutFingerprint();
  if (page < 0) return anchor;
  const auto number = static_cast<uint16_t>(page);
  // While the build runs the number of pages is not known, and its file has no offset table yet: the build says where
  // its pages start. It need not come to its end in this layout, whose page numbers nobody knows then.
  const bool building = section.hasActiveBuild();
  if (!building) anchor.pageCount = section.pageCount;
  if (const auto offset =
          building ? section.activeBuildVisibleOffsetForPage(number) : section.getVisibleTextOffsetForPage(number)) {
    anchor.offset = *offset;
    anchor.offsetFormat = Section::formatVersion();
    notePicture(anchor, section, *offset, number);
  }
  return anchor;
}

Settled settleSome(BookmarkStore& store, const Section& section, const int spineIndex, size_t& from) {
  if (!completeLayout(section)) return Settled::None;
  const unsigned long start = millis();
  const auto isTimeUp = [start] { return millis() - start > kSettleMs; };
  const auto isDue = [&](const Bookmark& star, const StarAnchor& anchor) {
    return star.spineIndex == spineIndex && mayBeSettled(star, anchor, section);
  };
  // The first one that can be settled, before a file is written: at most shows of a chapter none is due, and one whose
  // text no page has stays due. A chapter that was cut short can have hundreds of those.
  std::optional<BookmarkStore::Star> first;
  bool isNameOwed = false;
  bool isCut = false;
  store.forEach([&](const size_t index, const Bookmark& star, const StarAnchor& anchor) {
    if (index < from || !isDue(star, anchor)) return true;
    isNameOwed = false;
    first = BookmarkStore::Star{index, star, anchor};
    if (settleStar(first->bookmark, first->anchor, section, isNameOwed)) return false;
    first.reset();
    from = index + 1;
    isCut = isTimeUp();
    return !isCut;
  });
  if (!first) return isCut ? Settled::LookOn : Settled::None;
  const size_t firstSettled = first->index;
  size_t firstOwed = isNameOwed ? firstSettled : SIZE_MAX;
  size_t lookedTo = firstSettled + 1;
  if (!changeStars(store, [&](const size_t index, Bookmark& star, StarAnchor& anchor) {
        if (index < firstSettled) return BookmarkStore::Edit::None;
        if (index == firstSettled) {
          star = std::move(first->bookmark);
          anchor = std::move(first->anchor);
          return BookmarkStore::Edit::Changed;
        }
        if (!isDue(star, anchor) || isTimeUp()) return BookmarkStore::Edit::None;
        lookedTo = index + 1;
        bool isItsNameOwed = false;
        if (!settleStar(star, anchor, section, isItsNameOwed)) return BookmarkStore::Edit::None;
        if (isItsNameOwed) firstOwed = std::min(firstOwed, index);
        return BookmarkStore::Edit::Changed;
      })) {
    return Settled::None;
  }
  from = lookedTo;
  if (firstOwed != SIZE_MAX) store.oweNamesFrom(firstOwed);
  return Settled::Some;
}

bool settleKnown(BookmarkStore& store, const Section& section, const int spineIndex) {
  size_t from = 0;
  Settled settled;
  do {
    settled = settleSome(store, section, spineIndex, from);
  } while (settled == Settled::LookOn);
  return settled == Settled::Some;
}

void oweNames(BookmarkStore& store, const Epub& epub) {
  if (epub.txtBook() != nullptr) store.oweNamesFrom(0);
}

bool parse(BookmarkStore& store, const Owed& owed, const std::shared_ptr<Epub>& epub, const Section* const section,
           BuildArena* const scratch) {
  const auto& [index, star, anchor] = owed.star;
  if (owed.isName) {
    // Once, whatever comes of it.
    store.namesTriedTo(index + 1);
    const unsigned long start = millis();
    std::string xpath = ChapterXPathIndexer::findXPathForVisibleOffset(epub, star.spineIndex, anchor.offset, scratch);
    const unsigned long took = millis() - start;
    if (xpath.empty() || xpath.size() > bookmark_file::kMaxXPathBytes) {
      // Not a failed mapping: the offset still finds the text, so the star still settles by it.
      LOG_INF("STAR", "Spine %u: no XPath for offset %u (%lu ms)", static_cast<unsigned>(star.spineIndex),
              static_cast<unsigned>(anchor.offset), took);
      return true;
    }
    LOG_INF("STAR", "Spine %u: offset %u named %s (%lu ms)", static_cast<unsigned>(star.spineIndex),
            static_cast<unsigned>(anchor.offset), xpath.c_str(), took);
    return changeStar(store, index, [&xpath](Bookmark&, StarAnchor& its) {
      its.xpath = std::move(xpath);
      return true;
    });
  }

  bool searched = false;
  auto offset = resolveXPath(epub, star.spineIndex, anchor.xpath, scratch, searched);
  if (!offset) offset = offsetOfAnotherFormat(anchor);
  if (!offset && !searched) return false;
  return changeStar(store, index, [&](Bookmark& its, StarAnchor& itsAnchor) {
    // Not looked for: the star goes by the old offset in this layout, and the next one asks the XPath again.
    if (searched) setOffset(itsAnchor, offset.value_or(StarAnchor::kNoOffset));
    const bool isSettled = offset && settle(its, itsAnchor, *section, *offset);
    // With no page for it the offset is worth keeping all the same: it is not owed a parse any more.
    return searched || isSettled;
  });
}

Work step(BookmarkStore& store, const std::shared_ptr<Epub>& epub, const Section* section, const int spineIndex,
          BuildArena* const scratch) {
  if (section != nullptr && settleKnown(store, *section, spineIndex)) return Work::Cheap;
  const auto next = owed(store, section, spineIndex);
  if (!next) return Work::None;
  return parse(store, *next, epub, section, scratch) ? Work::Parsed : Work::Refused;
}

std::optional<uint32_t> textOffset(BookmarkStore& store, const BookmarkStore::Star& star,
                                   const std::shared_ptr<Epub>& epub, BuildArena* const scratch) {
  const StarAnchor& anchor = star.anchor;
  if (const auto known = knownOffset(anchor)) return known;
  if (anchor.isLost(Section::formatVersion())) return std::nullopt;
  auto offset = offsetOfAnotherFormat(anchor);
  if (anchor.xpath.empty()) {
    if (offset && changeStar(store, star.index, [&](Bookmark&, StarAnchor& its) {
          setOffset(its, *offset);
          return true;
        })) {
      store.oweNamesFrom(star.index);  // as in settleStar()
    }
    return offset;
  }
  bool searched = false;
  if (const auto found = resolveXPath(epub, star.bookmark.spineIndex, anchor.xpath, scratch, searched)) offset = found;
  if (searched) {
    changeStar(store, star.index, [&](Bookmark&, StarAnchor& its) {
      setOffset(its, offset.value_or(StarAnchor::kNoOffset));
      return true;
    });
  }
  return offset;
}

}  // namespace StarAnchoring
