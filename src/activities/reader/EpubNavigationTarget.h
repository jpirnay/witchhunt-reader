#pragma once

#include <Epub/ProgressPpb.h>
#include <Epub/Section.h>
#include <FsHelpers.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>

#include "EpubProgressRecord.h"
#include "PageElementKey.h"

struct CrossPointPosition;

// Encodes pending navigation intent — where to land once the target section is loaded.
// Replaces the scattered nextPageNumber / pendingTocIndex / pendingAnchor /
// cachedSpineIndex / cachedChapterTotalPageCount / pendingPercent* / pendingParagraph* fields.
struct EpubNavigationTarget {
  enum class Kind : uint8_t {
    Page,           // go to page n (0-based)
    LastPage,       // go to last page of section (was UINT16_MAX sentinel)
    Anchor,         // href fragment (e.g. "note1")
    TocIndex,       // TOC entry index
    Percent,        // a share of the spine item's pages
    Paragraph,      // KOReader paragraph LUT index
    ListItem,       // KOReader li-anchored LUT index
    VisibleOffset,  // KOReader content offset (Section::getPageForVisibleTextOffset)
  };
  Kind kind = Kind::Page;
  union {
    int page;                // Kind::Page
    int tocIndex;            // Kind::TocIndex
    uint32_t spineProgress;  // Kind::Percent: a ProgressPpb's billionths
    uint16_t lutIndex;       // Kind::Paragraph / Kind::ListItem
    uint32_t visibleOffset;  // Kind::VisibleOffset
  };
  std::string anchorStr;  // Kind::Anchor; empty for all others
  // Cross-font rescaling: page count of this spine at save time.
  // Non-zero for Kind::Page when loaded from progress.bin or written during reflow.
  // Also set for Kind::Paragraph / Kind::ListItem / Kind::VisibleOffset / Kind::Anchor so
  // a LUT miss still rescales the estimated fallbackPage instead of stranding at 0.
  int cachedPageCount = 0;
  int cachedSpineIdx = 0;
  // Estimated page used as a baseline before LUT/anchor lookup, and as a fallback
  // when the lookup misses. Only meaningful for Kind::Paragraph / Kind::ListItem /
  // Kind::VisibleOffset / Kind::Anchor — for Kind::Page the `page` field is the baseline.
  int fallbackPage = 0;
  // A synced record's place as a share of the chapter: takes fallbackPage's part when the lookup misses.
  std::optional<ProgressPpb> fallbackShare;
  // Kind::Page restored from a saved position (makeSavedPage): the paragraph LUT index of the saved
  // page (0 = none).
  // Used only once the chapter turns out to have been laid out anew (its page count differs from
  // cachedPageCount), in place of rescaling the page number. Otherwise the saved page stands: it
  // is exact, while the paragraph resolves to the page where that paragraph STARTS, a page early
  // whenever the reader had turned into a paragraph running over a page break.
  uint16_t restoreParagraph = 0;
  // Kind::Page restored from a saved position: where the saved page started, in visible text
  // (VisibleText.h). Unlike the page and the paragraph it means the same under any font, size or
  // margin, and every chapter has one: a Calibre book's <body><div><p> counts no paragraphs at all.
  // kNoOffset: not saved, the record is older or the position is not the reader's own.
  static constexpr uint32_t kNoOffset = UINT32_MAX;
  uint32_t restoreOffset = kNoOffset;
  // Kind::VisibleOffset, or beside restoreOffset: pages with nothing but pictures start at the offset of the text after
  // them, and the lookup answers the last page that starts there, the one with that text. This is which of the pages
  // before it is meant.
  using PicturePage = EpubProgressRecord::PicturePage;
  PicturePage picture;
  // What that page begins with, where the reader saw it: another layout can put two pictures on a page or one, and the
  // number then says another picture. Kind::VisibleOffset of a chapter laid out anew only, for no record holds it.
  PageElementKey pictureShown;
  // The pages of a build looked at for it so far, the last one's number.
  mutable int pictureLookedTo = -1;
  // Kind::Page from makeSavedPage(), or that at its text (atItsText): a number of the layout it was saved in.
  bool savedPage = false;
  // The place the book was opened at: progress.bin says it already, with more than a target can, or there is none.
  bool asOpened = false;
  // Kind::Anchor from a followed link that pushed a Back entry: where it lands is checked once
  // against the Back stack (settleFollowedLink). Any other navigation assigns a new target, which
  // clears it.
  bool followedLink = false;
  // Kind::VisibleOffset of a turn off a page laid out alone (turnOff) or of another layout (turnOffPage), whose end the
  // offset is, or for Back its start: the page to go to is near the offset's, and found by the page left
  // (LayoutPreviewPages::Pages).
  enum class Turn : uint8_t { None, Forward, Back };
  Turn turn = Turn::None;
  bool turnsFromText = false;  // it has text
  PageElementKey turnsFrom;    // its last element, Back its first
  // Forward off the last page of a chapter cut short: where that page ends in the text is not known, and the offset is
  // where it starts.
  bool turnsFromCut = false;
  // Pages to go on (back: below 0) from where the turn lands: a jump over several, whose first step it is.
  int thenPages = 0;

  EpubNavigationTarget() : kind(Kind::Page), page(0) {}

  static EpubNavigationTarget makePage(int n) {
    EpubNavigationTarget t;
    t.kind = Kind::Page;
    t.page = n;
    return t;
  }
  static EpubNavigationTarget makeLastPage() {
    EpubNavigationTarget t;
    t.kind = Kind::LastPage;
    t.page = 0;
    return t;
  }
  static EpubNavigationTarget makeAnchor(std::string a, int fallback = 0) {
    EpubNavigationTarget t;
    t.kind = Kind::Anchor;
    t.page = 0;
    t.anchorStr = std::move(a);
    t.fallbackPage = fallback;
    return t;
  }
  // Where the link `href` leads in its document: the place its fragment names, else the start.
  static EpubNavigationTarget makeOfLink(const std::string& href) {
    const size_t hash = href.find('#');
    if (hash == std::string::npos || hash + 1 == href.size()) return makePage(0);
    return makeAnchor(FsHelpers::placeName(href.substr(hash + 1)));  // as the chapter's ids are kept
  }
  static EpubNavigationTarget makeTocIndex(int idx) {
    EpubNavigationTarget t;
    t.kind = Kind::TocIndex;
    t.tocIndex = idx;
    return t;
  }
  static EpubNavigationTarget makePercent(const ProgressPpb sp) {
    EpubNavigationTarget t;
    t.kind = Kind::Percent;
    t.spineProgress = sp.ppb();
    return t;
  }
  // Where a synced record's place is: at its id, its text, its list item or its paragraph, else at its share of the
  // chapter, which stands whatever number of pages the chapter turns out to have.
  static EpubNavigationTarget makeSynced(const CrossPointPosition& remote);
  static EpubNavigationTarget makeParagraph(uint16_t i, int fallback = 0) {
    EpubNavigationTarget t;
    t.kind = Kind::Paragraph;
    t.lutIndex = i;
    t.fallbackPage = fallback;
    return t;
  }
  static EpubNavigationTarget makeListItem(uint16_t i, int fallback = 0) {
    EpubNavigationTarget t;
    t.kind = Kind::ListItem;
    t.lutIndex = i;
    t.fallbackPage = fallback;
    return t;
  }
  static EpubNavigationTarget makeVisibleOffset(uint32_t offset, int fallback = 0) {
    EpubNavigationTarget t;
    t.kind = Kind::VisibleOffset;
    t.visibleOffset = offset;
    t.fallbackPage = fallback;
    return t;
  }
  // A position the reader saved to come back to: progress.bin on a reopen, a link Back entry on
  // Back. The page stands while the chapter still has `pageCount` pages; only a chapter laid out
  // anew lands on `paragraph` (relaidOutRestorePage), or on the page rescaled by page count when
  // there is none. `paragraph` 0 = none, `pageCount` 0 = unknown.
  //
  // One factory for both, because they had drifted apart: the Back stack went straight to the
  // paragraph, which maps to the first page that paragraph index covers -- the page where a long
  // paragraph starts, or, where only some of a chapter's paragraphs are counted (body-child <p>s,
  // see Section::getParagraphIndexForPage), the first of a run of pages that share one index. Back
  // from a note landed pages before the one the reader had left (issue #604).
  static EpubNavigationTarget makeSavedPage(const int spineIndex, const int page, const int pageCount,
                                            const uint16_t paragraph, const uint32_t offset = kNoOffset,
                                            const PicturePage picture = {}) {
    EpubNavigationTarget t = makePage(page);
    t.savedPage = true;
    t.restoreParagraph = paragraph;
    t.restoreOffset = offset;
    t.picture = picture;
    t.cachedSpineIdx = spineIndex;
    t.cachedPageCount = pageCount;
    return t;
  }

  // The place progress.bin names.
  static EpubNavigationTarget makeFromRecord(const EpubProgressRecord& record);

  // This Kind::VisibleOffset is the turn off the page at `place`, laid out alone in `shown`. Text next to that page is
  // found by its offset alone; for what is no text the page is read for turnsFrom. Not for a turn back from a page that
  // starts with a picture at offset 0: that one is the chapter's first.
  void turnOff(Section& shown, const PagePreview& place, bool startsWithPicture, bool forward);
  // The turn off the current page of `shown`, a laid-out chapter, into another layout of it: a makeVisibleOffset() made
  // here. Passes nothing over; where it cannot tell, some of the page is there again. nullopt for a turn out of the
  // chapter, or where the card does not say where the page is in the text. Reads up to two pages.
  [[nodiscard]] static std::optional<EpubNavigationTarget> turnOffPage(Section& shown, int spineIndex, bool forward);
  // This is such a turn within the chapter `spineIndex`, whose other layout is still to be loaded.
  [[nodiscard]] bool turnsWithin(const int spineIndex) const {
    return kind == Kind::VisibleOffset && cachedSpineIdx == spineIndex;
  }
  // Whether this target's page is in `section`, a loaded chapter that may be cut short: what lies past the cut is on
  // none of its pages, and its last one answers for that.
  [[nodiscard]] bool isIn(const Section& section, int spineIndex) const;
  // Whether the page of `section` on screen, which starts with a picture or a rule, starts with the first one after the
  // text before it. The search for its place goes by that text alone (PagePreviewFinder::Starts::Other), and would come
  // to an earlier picture's page. Reads the page before it; false where that fails.
  [[nodiscard]] static bool isFirstAfterText(Section& section);
  // Kind::VisibleOffset: its page in `section`, laid out or being laid out; nullopt until the build has come past it.
  // -1 for a turn back out of the chapter. A turn reads up to six pages for it: asked once, not in a pass that
  // repeats. For a picture it reads the pages around the one placeIn() answers, each once a build.
  std::optional<int> pageIn(Section& section) const;

  // Resolves the target into section.currentPage. Must be called on the render task
  // after the section has been loaded (pageCount is known).
  void resolveInto(Section& section, int spineIndex) const;
  // The page a saved position lands on when `section` has been laid out anew since it was saved: the saved page itself
  // while it still starts on the saved text, else from restoreOffset, else from restoreParagraph. nullopt when neither
  // says anything. The offset also sees through a new layout that happens to have the same page count.
  std::optional<int> relaidOutRestorePage(const Section& section, int spineIndex) const;
  // For a chapter about to be laid out again while `section` still holds the layout the saved page is of: takes the
  // text the page starts on, where the save had none (the one at each page turn: progress.bin of a book that was not
  // left in the ordinary way). True when it did; the caller then writes it to progress.bin too, or a restart once the
  // new layout is in place would scale the page number.
  bool pinToText(const Section& section, int spineIndex);
  // A saved position with an offset, as a target that waits for the text rather than the page number: the one a build
  // of its chapter needs, since it draws a Page target as soon as a page of that number exists, and that number
  // belongs to the old layout. The page stays as the fallback.
  [[nodiscard]] bool awaitsItsText() const { return kind == Kind::Page && restoreOffset != kNoOffset; }
  [[nodiscard]] EpubNavigationTarget atItsText() const {
    EpubNavigationTarget t = makeVisibleOffset(restoreOffset, page);
    t.savedPage = true;
    t.cachedSpineIdx = cachedSpineIdx;
    t.cachedPageCount = cachedPageCount;
    t.picture = picture;
    t.asOpened = asOpened;
    return t;
  }
  // Kind::Page whose number may be of another layout than the one being built: a saved place, or the page of a finished
  // layout that is made again. Such a number past the chapter's end says nothing of the next chapter: resolveInto()
  // places it once the page count is known. Any other number was counted in the build itself, or is the chapter's
  // start.
  [[nodiscard]] bool ofAnotherLayout() const { return kind == Kind::Page && (savedPage || cachedPageCount > 0); }
  // While the chapter is being laid out, with `builtPages` so far: whether a press of Next or Back turns the page. Only
  // from a page the reader has seen, or the chapter's start: a place not reached yet has a number of another layout, or
  // none, and a turn counted from that number drops what the place was saved with.
  [[nodiscard]] bool turnsDuringBuild(const int builtPages) const {
    return kind == Kind::Page && !awaitsItsText() && (!ofAnotherLayout() || page <= 0 || page < builtPages);
  }

  // Kind::VisibleOffset: its page in `section`, finished or being laid out, from the numbers alone: a picture's can be
  // off where the pages hold more of them, or fewer. nullopt until a build has come to it.
  [[nodiscard]] std::optional<int> placeIn(const Section& section) const;

  // Where a target of Kind::VisibleOffset landed: the place in the text for as long as that page is not turned.
  struct TextPlace {
    uint32_t offset = 0;
    PicturePage picture;
    PageElementKey pictureShown = {};
  };
  // `picture` for the page of `section` that starts at `offset`.
  static PicturePage picturePageOf(const Section& section, uint32_t offset, int page);
  // How many pages past the expected one a picture is looked for, beside as many as came before it.
  static constexpr int kPicturePagesOn = 8;
  // pageIn() of a picture: the page that has pictureShown, near `estimate` (placeIn). nullopt while a build may still
  // come to it.
  [[nodiscard]] std::optional<int> pageOfPicture(Section& section, int estimate) const;
  // This target once the chapter in `shown`, finished or still being laid out, is given up for another layout of it
  // (an orientation, a font, a status bar of another height): the place the reader is at. `landed` is what they landed
  // on and have not turned from, `pageStart` where the page shown starts in the text; each if known. In a chapter that
  // could not be laid out the reader is at no place of it, and is still going where this target says.
  [[nodiscard]] EpubNavigationTarget acrossRelayout(Section& shown, int spineIndex,
                                                    const std::optional<TextPlace>& landed,
                                                    std::optional<uint32_t> pageStart) const;

  // This target once the build of `given` is given up, under way or at its end, and the chapter is laid out again with
  // more memory. Lines can break elsewhere in the second layout, so a page counted in the first stands for its text, as
  // in acrossRelayout(). Any other target was not reached in the first build, and is looked for in the second.
  [[nodiscard]] EpubNavigationTarget acrossRebuild(Section& given, int spineIndex,
                                                   const std::optional<TextPlace>& landed,
                                                   std::optional<uint32_t> pageStart) const;
  // What both make of the page of `shown` the reader is on. A build that failed has that page still, and none counted.
  [[nodiscard]] EpubNavigationTarget atPageOf(Section& shown, int spineIndex, const std::optional<TextPlace>& landed,
                                              std::optional<uint32_t> pageStart) const;

  // The text a target waits for while its chapter is being laid out, with the page that text was on last: what
  // progress.bin says of a book left meanwhile. The page is of the layout given up, and the next open would go by its
  // number in the new one. nullopt for any other target, one that still awaitsItsText() included: it came from such a
  // record. `pageCount` 0 = unknown. A turn forward names the character before what it waits for, which is no text:
  // that one's page is never past it, as the offset's own can be.
  struct AwaitedText {
    uint32_t offset = 0;
    int page = 0;
    int pageCount = 0;
  };
  [[nodiscard]] std::optional<AwaitedText> awaitedText(const int spineIndex) const {
    if (kind != Kind::VisibleOffset) return std::nullopt;
    const uint32_t offset = turn == Turn::Forward && visibleOffset > 0 ? visibleOffset - 1 : visibleOffset;
    return AwaitedText{offset, fallbackPage, cachedSpineIdx == spineIndex ? cachedPageCount : 0};
  }

  // Whether the reader is on a page of `section`. Not in a chapter that is still being laid out, nor in one without a
  // page, because no build of it came to anything or because it is empty: its currentPage is 0 then, wherever the
  // reader was going, and this target says where (placeToSave).
  [[nodiscard]] static bool isLaidOut(const Section* section);
  // What progress.bin says of a book left while its chapter is not laid out: this target as a place that a later open
  // finds. `building` is the chapter if its build has begun. nullopt for the place the book was opened at, which the
  // record has already.
  struct PlaceToSave {
    int page = 0;
    int pageCount = 0;  // 0 = unknown; EpubProgressRecord::kShareParts = `page` is a share
    std::optional<uint16_t> paragraph = std::nullopt;
    std::optional<TextPlace> text = std::nullopt;
  };
  [[nodiscard]] std::optional<PlaceToSave> placeToSave(int spineIndex, const Section* building) const;
  // The percent of the book to save with `place`, this target's: where the share of the chapter a synced record names
  // falls, or the page's own, or else where the chapter begins. Never 100, the finished book's mark.
  [[nodiscard]] uint8_t percentToSave(const Epub& epub, int spineIndex, const PlaceToSave& place) const;

  // Where the page this target stands for starts in the text, saved or awaited: what a sync sends while no layout of
  // the chapter has that page. nullopt when no text is known.
  [[nodiscard]] std::optional<uint32_t> textKept(const int spineIndex) const {
    if (const auto awaited = awaitedText(spineIndex)) return awaited->offset;
    return awaitsItsText() && cachedSpineIdx == spineIndex ? std::optional<uint32_t>(restoreOffset) : std::nullopt;
  }

  // Where the reader is in a chapter, for a sync.
  struct SyncPlace {
    int page = 0;
    int pageCount = 0;  // 0 = the page is of no layout: its share of the chapter is the text's
    // Where the page starts in the chapter's text, if no finished layout has the page.
    std::optional<uint32_t> text = std::nullopt;
    // The chapter was cut short: its text goes on after those pages (CrossPointPosition::pagesEndEarly).
    bool pagesEndEarly = false;

    // `page` of `pageCount`, starting at `text`. The first page of a layout can start further on in another one: page 0
    // would claim all the text before it, and in a chapter of one page there is no other. Its share is the text's then.
    static SyncPlace of(const int page, const int pageCount, const std::optional<uint32_t> text) {
      if (page <= 0 && text.value_or(0) > 0) return {1, 0, text};
      return {page, pageCount, text};
    }
  };
  // The place this target keeps while the chapter is laid out: the page and the count of the layout before, and the
  // text. A jump to a text (a bookmark, a search hit) has the text alone, one to a share of the chapter or to its last
  // page that share, as in the record. nullopt for a target that says none of these.
  [[nodiscard]] std::optional<SyncPlace> placeKept(const int spineIndex) const {
    const std::optional<uint32_t> text = textKept(spineIndex);
    constexpr int kParts = EpubProgressRecord::kShareParts;
    if (kind == Kind::LastPage) return SyncPlace{kParts - 1, kParts};
    const std::optional<ProgressPpb> share = kind == Kind::Percent ? ProgressPpb(spineProgress) : fallbackShare;
    if (share && !text && kind != Kind::Page) {
      return SyncPlace{static_cast<int>(share->partOf(kParts)), kParts};
    }
    const bool counted = cachedPageCount > 0 && cachedSpineIdx == spineIndex;
    if (!counted && !text) return std::nullopt;
    return SyncPlace::of(kind == Kind::Page ? page : fallbackPage, counted ? cachedPageCount : 0, text);
  }
  // Whether the page this target names is there, with `builtPages` of the chapter laid out (0 before that begins): the
  // chapter's start always is. Not for a link's or a contents entry's place, which is a page only once the build has
  // come to it: until then the section is on page 0, or on the page jumped from.
  [[nodiscard]] bool isOnBuiltPage(const int builtPages) const {
    return kind == Kind::Page && (page <= 0 || page < builtPages);
  }
};
