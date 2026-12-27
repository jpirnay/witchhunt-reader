#include "StarAnchoring.h"

#include <Arduino.h>
#include <Logging.h>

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

// The text of star `index` starts at `offset`, where its page does in `section`, the layout it is counted in.
void noteOffset(BookmarkStore& store, const size_t index, const Section& section, const uint32_t offset) {
  StarAnchor anchor;
  notePicture(anchor, section, offset, store.getAll()[index].pageNumber);
  store.setOffset(index, offset, Section::formatVersion());
  store.setPicture(index, anchor.picture, anchor.pictures);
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

// Moves star `index` onto the page of `section` holding `offset`, and counts it in that layout.
void settle(BookmarkStore& store, const size_t index, const Section& section, const int spineIndex,
            const uint32_t offset) {
  const Bookmark& star = store.getAll()[index];
  const auto page = pageHolding(section, star.pageNumber, store.getAnchors()[index], offset);
  if (!page) {
    LOG_ERR("STAR", "Spine %d: no page holds offset %u", spineIndex, static_cast<unsigned>(offset));
    store.noteMappingFailed(index);
    return;
  }
  if (*page != star.pageNumber) {
    LOG_INF("STAR", "Spine %d: star on page %u moves to page %u", spineIndex, static_cast<unsigned>(star.pageNumber),
            static_cast<unsigned>(*page));
  }
  store.movePage(index, *page, section.layoutFingerprint(), section.pageCount);
}

// A bookmark from older firmware (no anchor: layout 0, no XPath) whose chapter is shown complete for the first time:
// its page is taken as counted in this layout, and its text is named from there as a new bookmark's is (parseNext()).
// A page past the chapter's end is left as it is: this layout has no such page, and one that has it takes it later.
// True when anything changed.
bool anchorOlder(BookmarkStore& store, const size_t index, const Section& section, const int spineIndex) {
  const uint16_t page = store.getAll()[index].pageNumber;
  if (page >= section.pageCount) return false;
  const auto offset = section.getVisibleTextOffsetForPage(page);
  if (!offset) {
    store.noteMappingFailed(index);
    return true;
  }
  noteOffset(store, index, section, *offset);
  store.movePage(index, page, section.layoutFingerprint(), section.pageCount);
  store.noteNameOwed(index);
  LOG_INF("STAR", "Spine %d: older bookmark on page %u anchored at offset %u", spineIndex, static_cast<unsigned>(page),
          static_cast<unsigned>(*offset));
  return true;
}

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

void oweNames(BookmarkStore& store) {
  const auto& anchors = store.getAnchors();
  for (size_t i = 0; i < anchors.size(); i++) {
    if (anchors[i].layout == StarAnchor::kNotLaidOut && anchors[i].xpath.empty()) store.noteNameOwed(i);
  }
}

bool parseOwed(const BookmarkStore& store, const Section* section, const int spineIndex) {
  const auto& stars = store.getAll();
  const auto& anchors = store.getAnchors();
  const bool settling = section != nullptr && completeLayout(*section);
  for (size_t i = 0; i < stars.size(); i++) {
    const StarAnchor& anchor = anchors[i];
    if (anchor.layout == 0 || anchor.mappingFailed) continue;
    if (anchor.xpath.empty()) {
      if (anchor.nameOwed && knownOffset(anchor)) return true;  // a new star's text to name
      continue;
    }
    if (settling && stars[i].spineIndex == spineIndex && !knownOffset(anchor) && !standsIn(anchor, *section)) {
      return true;  // counted in another layout, and only its XPath says where its text is
    }
  }
  return false;
}

StarAnchor forPage(const Section& section, const int page) {
  StarAnchor anchor;
  anchor.layout = section.layoutFingerprint();
  anchor.nameOwed = true;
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

bool settleKnown(BookmarkStore& store, const Section& section, const int spineIndex) {
  if (!completeLayout(section)) return false;
  const auto& stars = store.getAll();
  const auto& anchors = store.getAnchors();
  bool changed = false;
  for (size_t i = 0; i < stars.size(); i++) {
    const StarAnchor& anchor = anchors[i];
    if (stars[i].spineIndex != spineIndex || anchor.mappingFailed) continue;
    if (anchor.layout == 0) {
      // In a TXT, one TxtStateMigration could not move yet: its page is one of the whole book, not of this chapter.
      if (section.isOfTxt()) continue;
      if (anchor.xpath.empty() && anchorOlder(store, i, section, spineIndex)) changed = true;
      continue;
    }
    if (standsIn(anchor, section)) continue;
    if (!knownOffset(anchor)) {
      if (!anchor.xpath.empty()) continue;  // for parseNext()
      if (const auto old = offsetOfAnotherFormat(anchor)) {
        store.setOffset(i, *old, Section::formatVersion());
        store.noteNameOwed(i);  // named, it finds its text under the next format too
      } else if (anchor.layout != section.layoutFingerprint()) {
        continue;  // nothing says where its text is
      } else if (const auto offset = section.getVisibleTextOffsetForPage(stars[i].pageNumber)) {
        // Starred while this layout was still being built: by a firmware that did not ask the build for the text, or
        // on a page with nothing but spacing, whose text the build had not come to.
        noteOffset(store, i, section, *offset);
      } else {
        store.noteMappingFailed(i);
        changed = true;
        continue;
      }
    } else if (owesPictureCount(section, stars[i].pageNumber, anchor)) {
      noteOffset(store, i, section, *knownOffset(anchor));
    }
    settle(store, i, section, spineIndex, *knownOffset(anchor));
    changed = true;
  }
  return changed;
}

Work parseNext(BookmarkStore& store, const std::shared_ptr<Epub>& epub, const Section* section, const int spineIndex,
               BuildArena* const scratch) {
  const auto& stars = store.getAll();
  const auto& anchors = store.getAnchors();

  if (section != nullptr && completeLayout(*section)) {
    for (size_t i = 0; i < stars.size(); i++) {
      const StarAnchor& anchor = anchors[i];
      if (stars[i].spineIndex != spineIndex || anchor.layout == 0 || anchor.mappingFailed) continue;
      if (standsIn(anchor, *section) || knownOffset(anchor) || anchor.xpath.empty()) continue;
      bool searched = false;
      auto offset = resolveXPath(epub, spineIndex, anchor.xpath, scratch, searched);
      if (!offset) offset = offsetOfAnotherFormat(anchor);
      if (offset) {
        // Not looked for: the star goes by the old offset in this layout, and the next one asks the XPath again.
        if (searched) store.setOffset(i, *offset, Section::formatVersion());
        settle(store, i, *section, spineIndex, *offset);
      } else {
        store.noteMappingFailed(i);
      }
      return Work::Parsed;
    }
  }

  for (size_t i = 0; i < stars.size(); i++) {
    const StarAnchor& anchor = anchors[i];
    if (!anchor.nameOwed || anchor.mappingFailed || !knownOffset(anchor)) continue;
    store.noteNameTried(i);
    const unsigned long start = millis();
    std::string xpath =
        ChapterXPathIndexer::findXPathForVisibleOffset(epub, stars[i].spineIndex, anchor.offset, scratch);
    const unsigned long took = millis() - start;
    if (xpath.empty() || xpath.size() > bookmark_file::kMaxXPathBytes) {
      // Not a failed mapping: the offset still finds the text, so the star still settles by it.
      LOG_INF("STAR", "Spine %u: no XPath for offset %u (%lu ms)", static_cast<unsigned>(stars[i].spineIndex),
              static_cast<unsigned>(anchor.offset), took);
    } else {
      LOG_INF("STAR", "Spine %u: offset %u named %s (%lu ms)", static_cast<unsigned>(stars[i].spineIndex),
              static_cast<unsigned>(anchor.offset), xpath.c_str(), took);
      store.setXPath(i, std::move(xpath));
    }
    return Work::Parsed;
  }
  return Work::None;
}

Work step(BookmarkStore& store, const std::shared_ptr<Epub>& epub, const Section* section, const int spineIndex,
          BuildArena* const scratch) {
  if (section != nullptr && settleKnown(store, *section, spineIndex)) return Work::Cheap;
  return parseNext(store, epub, section, spineIndex, scratch);
}

std::optional<uint32_t> textOffset(BookmarkStore& store, const size_t index, const std::shared_ptr<Epub>& epub,
                                   BuildArena* const scratch) {
  if (index >= store.getAll().size()) return std::nullopt;
  const StarAnchor& anchor = store.getAnchors()[index];
  if (const auto known = knownOffset(anchor)) return known;
  if (anchor.mappingFailed) return std::nullopt;
  if (anchor.xpath.empty()) {
    const auto old = offsetOfAnotherFormat(anchor);
    if (old) {
      store.setOffset(index, *old, Section::formatVersion());
      store.noteNameOwed(index);  // as in settleKnown()
    }
    return old;
  }
  bool searched = false;
  auto offset = resolveXPath(epub, store.getAll()[index].spineIndex, anchor.xpath, scratch, searched);
  if (!offset) offset = offsetOfAnotherFormat(anchor);
  if (!offset) {
    store.noteMappingFailed(index);
  } else if (searched) {
    store.setOffset(index, *offset, Section::formatVersion());
  }
  return offset;
}

}  // namespace StarAnchoring
