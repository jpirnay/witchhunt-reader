#pragma once

#include <BufferedFileIO.h>
#include <BuildArena.h>
#include <ChunkedVector.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <Print.h>
#include <SaxParser/SaxParser.h>

#include <array>
#include <climits>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../BackupFont.h"
#include "../BlockFontFamilies.h"
#include "../BodySize.h"
#include "../EpubImageManifest.h"
#include "../FlowContext.h"
#include "../FontSizeLadder.h"
#include "../FootnoteEntry.h"
#include "../FootnotePreviews.h"
// Page.h, not just a forward declaration: the table layout members below hold TableRow/TableCell
// by value. Only ChapterHtmlSlimParser.cpp and Section.cpp include this header, and both already
// pull Page.h in anyway.
#include "../Page.h"
#include "../PagePreview.h"
#include "../ParsedText.h"
#include "../TableColumns.h"
#include "../TextTransform.h"
#include "../WordShapeCache.h"
#include "../blocks/ImageBlock.h"
#include "../blocks/TextBlock.h"
#include "../converters/ImageToFramebufferDecoder.h"
#include "../css/CssParser.h"
#include "../css/CssStyle.h"
#include "../css/StyleMemo.h"
#include "ChapterPageList.h"
#include "Epub/VisibleText.h"
#include "PlaceMark.h"

// Page, PageImage and PageLine all come from ../Page.h above.
class GfxRenderer;
class Epub;

#define MAX_WORD_SIZE 200

// Rough page count for a spine of `inflatedSize` XHTML bytes, used only to pre-size the
// per-page vectors that the build grows one entry at a time (Section's page-offset LUT and
// the parser's paragraph LUT). Deliberately an UNDER-estimate: the point is to remove the
// long doubling ladder from the middle of a parse, not to get the count right. Reserving
// too much would take heap the build needs; reserving a bit too little just leaves one or
// two doublings at the end, which is already the cheap case.
//
// 1 KB of XHTML per page, from device measurement (X4, 2026-08-11): a 16340-byte spine laid
// out to 19 pages (860 B/page), and a 551-byte spine to 1. An earlier 4096 guess reserved 3
// entries for that 19-page spine and left most of the ladder in place.
//
// Erring low is cheap here because MAX_RESERVED_PAGES bounds the whole downside: even a spine
// that saturates it reserves only 2 KB (Section's u32 LUT) and 4 KB (the 8-byte paragraph LUT).
// Past the reserve both tables grow in chunks of at most 1 KB (ChunkedVector), never by a
// doubling of the whole table.
//
// 512 bytes of XHTML per rendered page, not 1024: Strange Pictures' Chapter 3 is 114,201 bytes
// and lays out to 180 pages (634 B/page), so the old estimate (111 pages) had both LUTs doubling
// at page 112 -- a 1.8 KB and a 0.9 KB allocation mid-parse, on a heap that a borrowed build
// runs down to ~4 KB contiguous by then (device run 10). Overestimating costs 4 B + 8 B per
// unused entry; underestimating costs a doubling while the heap is at its lowest.
inline constexpr size_t estimatePagesForSpine(const size_t inflatedSize) {
  constexpr size_t XHTML_BYTES_PER_PAGE = 512;
  constexpr size_t MAX_RESERVED_PAGES = 512;
  const size_t pages = inflatedSize / XHTML_BYTES_PER_PAGE;
  if (pages > MAX_RESERVED_PAGES) return MAX_RESERVED_PAGES;
  return pages;
}

class BuildArena;  // lib/Memory -- see setBuildArena

#ifdef TABLE_CELL_FAULT_INJECTION
// Host tests only (firmware never defines it): how many more table cells may get their text before each one is
// refused as if the heap were out. SIZE_MAX = never refuse. Drives makeCellText's out-of-memory path.
inline size_t& tableCellTextsLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
// The same for the grid row's line lists: how many more reserves of the shared line scratch (the table's first grid
// row) and how many more exact-size `cell.lines` allocations may succeed; SIZE_MAX = never refuse.
inline size_t& cellLineScratchLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
inline size_t& cellLinesLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
// How many `cell.lines` allocations layoutTableRow made (one per cell that has lines).
inline size_t& cellLinesAllocated() {
  static size_t n = 0;
  return n;
}
// The table's three std::vector growths: how many more asks of each kind may succeed before one is refused as if the
// heap were out. SIZE_MAX = never refuse. `tableRowCellsLeft` is the `<td>` that adds a cell to the pending row,
// `layoutCellsLeft` a grid row's laid-out cell list, `packerRowsLeft` the fragment's row list.
inline size_t& tableRowCellsLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
inline size_t& layoutCellsLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
inline size_t& packerRowsLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
// ...and the allocation of the PageTableFragment a flush makes of the packed rows.
inline size_t& fragmentAllocLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
// How many pushes onto the fragment's row list found it full (so would have grown it through the throwing operator
// new, past the reserve); a table's reserve is meant to leave this at zero.
inline size_t& packerGrowthPushes() {
  static size_t n = 0;
  return n;
}
// How many asks, once a counter above reaches zero, are refused before the heap "recovers" (SIZE_MAX: all of them),
// and how many were refused in all.
inline size_t& tableGrowthRefusals() {
  static size_t n = SIZE_MAX;
  return n;
}
inline size_t& tableGrowthRefused() {
  static size_t n = 0;
  return n;
}
// One ask of a kind whose counter is `left`: true when it is refused.
inline bool tableGrowthFault(size_t& left) {
  if (left == SIZE_MAX) return false;
  if (left > 0) {
    --left;
    return false;
  }
  size_t& refusals = tableGrowthRefusals();
  if (refusals == 0) {
    left = SIZE_MAX;
    return false;
  }
  if (refusals != SIZE_MAX) --refusals;
  ++tableGrowthRefused();
  return true;
}
#endif

#ifdef PAGE_FAULT_INJECTION
// Host tests only (firmware never defines it): how many more pages the build may get before each one is refused as if
// the heap were out. SIZE_MAX = never refuse. Drives ensurePage's out-of-memory path.
inline size_t& pagesLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
// The same for the page's text block (startNewTextBlock), which one build makes once and uses again for each paragraph.
inline size_t& textBlocksLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
inline bool textBlockFault() {
  size_t& left = textBlocksLeft();
  if (left == 0) return true;
  if (left != SIZE_MAX) --left;
  return false;
}
// How many page breaks the fit tests that run before a line or a grid row is laid out (beforeLineHook, the row
// packer's) take before they skip one, as if it had found room. SIZE_MAX (the default): they never do. Drives the
// arena build's stop when the later fit test disagrees (stopOnLinesPastTheirPage).
inline size_t& earlyFitBreaksBeforeSkip() {
  static size_t left = SIZE_MAX;
  return left;
}
// For a break one of those tests is about to take: true when it is the one to skip (once; the hook then disarms).
inline bool skipEarlyFitBreak() {
  size_t& left = earlyFitBreaksBeforeSkip();
  if (left == SIZE_MAX) return false;
  if (left > 0) {
    --left;
    return false;
  }
  left = SIZE_MAX;
  return true;
}
#endif

#ifdef ELEMENT_FAULT_INJECTION
// Host tests only (firmware never defines it): how many more page elements may be added before each one is refused as
// if the heap were out. SIZE_MAX = never refuse. Drives addPageElement's out-of-memory path.
inline size_t& elementsLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
// True: the refusal is the one add that finds elementsLeft() at zero, and the heap is back after it (a heap that
// recovers); false: every add after it is refused too.
inline bool& elementRefusalRecovers() {
  static bool recovers = false;
  return recovers;
}
#endif

#ifdef STACK_FAULT_INJECTION
// Host tests only (firmware never defines it): how many more pushes onto the per-element stacks may succeed before each
// is refused as if the heap were out. SIZE_MAX = never refuse. Drives pushOrStop's out-of-memory path.
inline size_t& stackPushesLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
// The `what` of every refusal since the test cleared it, one name per stack, so a test can show each stack took one.
inline std::string& stackRefusals() {
  static std::string refused;
  return refused;
}
// Every push, counted whether it is refused or not: the walk's upper bound.
inline size_t& stackPushCount() {
  static size_t count = 0;
  return count;
}
// The `what` of every push in order, refused or not, so a test can pick the pushes that start a run of one stack.
inline std::vector<const char*>& stackPushNames() {
  static std::vector<const char*> names;
  return names;
}
#endif

#ifdef BLOCK_IMAGE_FAULT_INJECTION
// Host tests only (firmware never defines it): how many more block images may get their ImageBlock before each one is
// refused as if the heap were out. SIZE_MAX = never refuse. Drives placeImageWithBlockSpacing's out-of-memory path.
inline size_t& blockImagesLeft() {
  static size_t left = SIZE_MAX;
  return left;
}
#endif

class ChapterHtmlSlimParser final : public Print {
  std::shared_ptr<Epub> epub;
  GfxRenderer& renderer;
  // Takes each finished page. False: the consumer could not take it (no room to index it), and
  // the parse stops there -- see emitPage.
  std::function<bool(std::unique_ptr<Page>)> completePageFn;
  std::function<void(int)> progressFn;  // Progress callback (0-100)
  int depth = 0;
  int skipUntilDepth = INT_MAX;
  // Skip character data (words only; elements, images and spacing proceed) below this depth:
  // synthetic zero-height spacer <p>, and elements whose text is transparent (color /
  // -webkit-text-fill-color: transparent, alpha-zero colours). Single slot, shallowest wins.
  int skipTextUntilDepth = INT_MAX;
  // Open elements with a background picture, innermost last (see noteBackgroundImage). A block
  // that carries one often ends in a run of <br/> that only made room for the picture behind
  // the text -- Alice's rabbit-hole table ends its cell with 22 -- so inside such a scope a run
  // of line breaks is cut to two; brRunInBackground_ counts the current run.
  struct BackgroundImageScope {
    int depth;
    std::string path;
  };
  std::vector<BackgroundImageScope> backgroundImageScopes_;
  uint8_t brRunInBackground_ = 0;
  // Open elements drawn as a CSS box (borders, a background shade: CssBox), outermost first. Each puts a PageBox under
  // its content on every page it reaches. Its border and padding are inside the frame, so a box places its own
  // vertical spacing (openBox, closeBox) rather than leaving it to the empty-block merge, and its horizontal ones join
  // the insets its content is laid out in. A page break cuts the box open (sliceBoxesAtPageEnd): no bottom edge on the
  // page before, no top edge or padding on the page after. Based on crosspoint-reader PR #3891 (Justin Mitchell,
  // @itsthisjustin), its box scope; empty for a book without boxes, which then pays a vector's three words.
  struct BoxScope {
    int depth = 0;
    int16_t left = 0;   // the frame's x
    int16_t right = 0;  // the x just past it
    // Frame to content: the border, then the padding, at least kBoxMinGap on a side that is drawn.
    int16_t padTop = 0;
    int16_t padRight = 0;
    int16_t padBottom = 0;
    int16_t padLeft = 0;
    PageBox::Edge edges[4];
    bool shaded = false;
    bool floated = false;        // the book floats the element (WaitingBox)
    bool continued = false;      // an earlier page drew part of it
    int16_t spaceAbove = 0;      // the margin and the blank lines above the frame
    int16_t top = 0;             // the frame's y on the current page
    int16_t contentBottom = -1;  // the lowest content of the box on this page; -1: none yet
    uint16_t firstElement = 0;   // where its PageBox goes in the page's elements: before what it frames
  };
  // What startElement decides for an element drawn as a box, before its block style is built (planBox).
  struct BoxPlan {
    bool boxed = false;
    BoxScope scope;
    int16_t extraLeft = 0;  // what the border and the gap add to the element's own padding
    int16_t extraRight = 0;
  };
  // The box of an element the book floats, until its first word: a picture in it is placed beside the text after the
  // element, outside it, where a frame would stand around nothing. Text stays in the column and takes the frame with
  // it.
  struct WaitingBox {
    BoxPlan plan;
    // Where the page stood at the element's start tag. Anything placed since is not in the frame, so there is none.
    int16_t y = 0;
    uint16_t page = 0;
    // The block's spacing above the frame, and what the element's children have added since: that goes inside.
    int16_t marginAbove = 0;
    int16_t paddingAbove = 0;
    int16_t marginInside = 0;
    int16_t paddingInside = 0;
  };
  static constexpr size_t kMaxBoxScopes = 8;  // deeper boxes are drawn without a frame
  static constexpr int16_t kBoxMinGap = 4;    // text keeps this far from a drawn edge, whatever the padding
  std::vector<BoxScope> boxScopes_;
  std::optional<WaitingBox> waitingBox_;  // the innermost one
  // The glyphs of the last line placed on this page reach down to here: under a tight line spacing below the line's
  // advance. A box opening under it starts its frame below them. 0 on a fresh page.
  int16_t lastGlyphBottom_ = 0;
  // The page's columns in a vertical section (lineRoomFor, columnShift). 0 on a fresh page:
  int16_t columnLead_ = 0;  // the blank before the characters of the column the page begins with; 0 where it does not
  int16_t columnsEnd_ = 0;  // where the characters of its last column end
  // From one body column to the next, without ruby: the section's last. 0 before the first.
  int16_t columnPitch_ = 0;
  // The extra paragraph spacing (setting) under what was placed last, and where it ended: a box closing right there
  // keeps it out of its frame, which its top does not have either. Only what stands inside the box marks it: openBox
  // clears what the block above it left.
  // The line after a <br> takes a paragraph's back (applyBlockTopSpacing), a picture takes back one under a picture.
  enum class GapUnder : uint8_t { Paragraph, Picture, Table };
  int16_t extraGap_ = 0;
  int16_t extraGapEnd_ = -1;
  GapUnder extraGapUnder_ = GapUnder::Paragraph;
  // Whether `name`, with this style, is drawn as a box, and its plan: the pads, from the padding in `style`.
  BoxPlan planBox(const char* name, const CssStyle& cssStyle, bool floated, const BlockStyle& style) const;
  // At the end of a floated element's start tag: `style` is the element's own, without the plan's paddings.
  void holdBox(const BoxPlan& plan, const BlockStyle& style);
  // At the element's first word, ahead of it: opens the box as the start tag of an element that is not floated does.
  void openWaitingBox();
  // At a picture that comes after the text: the element's frame goes, and the picture is placed as without one.
  void dropFloatedBoxes();
  // The bar beside a <pre> under the code style: an edge on its start side and a gap to the text, under whatever the
  // book's CSS says of that side. `style` is the element's, resolved against its writing mode.
  void addCodeBar(CssStyle& style) const;
  static constexpr uint8_t kCodeBarWidth = 2;
  static constexpr int kCodeBarGap = 6;
  // The element startElement is ending opens its box: its pending top spacing is placed, the frame starts there, and
  // its border and top padding follow. The element's block (and its children's) has the box's insets already.
  void openBox(BoxScope scope);
  // The element of the innermost box has closed: its last block is laid out inside it, and its frame closes below.
  void closeBox();
  // Every open box's frame bottom is at least `bottom`: content of the box was placed down to it.
  void noteBoxContent(int bottom);
  // Puts the box's PageBox on the current page, from `top` to `bottom`, its bottom edge drawn when `closing`.
  void placeBoxSegment(const BoxScope& box, int top, int bottom, bool closing);
  // emitPage's two halves: the open boxes' frames on the page that ends, then their seats on the page that begins.
  void sliceBoxesAtPageEnd();
  void seatBoxesOnNewPage(bool atBreak = false);
  // Where the next page's content starts: 0, or under the tops of the boxes that have nothing on a page yet.
  [[nodiscard]] int nextPageTop() const;
  // The x of a picture placed as a block, `width` wide: centred on the page, or in the innermost open box.
  [[nodiscard]] int16_t blockPictureX(int width) const;
  // Emphasis that holds to an element's end whatever the CSS inside it says: a picture's alt text in italic, the line
  // of a <u>, an <s> or a link. The rest is on inlineStyleStack, where an element inside sets it back.
  int italicUntilDepth = INT_MAX;
  int underlineUntilDepth = INT_MAX;
  int strikethroughUntilDepth = INT_MAX;
  int svgDepth = 0;  // nesting counter for <svg> elements; text inside SVG is skipped (path data etc.)
  // The computed CSS white-space and text-transform of the text being read: the innermost flow entry's (FlowEntry) at
  // the current depth, set where an element opens and again where one closes (endElement).
  CssWhiteSpace whiteSpace_ = CssWhiteSpace::Unset;
  CssTextTransform textTransform_ = CssTextTransform::Unset;
  // Where text that keeps its spaces stands in its line, in code points since the line began (the block's start, or a
  // kept line feed): a tab runs to the next multiple of kTabColumns. Counted as the words are flushed.
  uint16_t lineColumn_ = 0;
  // Four, not CSS's tab-size of 8: code nests three or four levels deep, and on a 480 px column of about 48 characters
  // (10 px each) eight a level would take half the line at the third level.
  static constexpr uint16_t kTabColumns = 4;
  // The block laid out next ends at a kept line feed: the line after it is the same paragraph's, so no paragraph
  // spacing comes between them (makePages).
  bool blockEndsAtLineFeed_ = false;
  // buffer for building up words from characters, will auto break if longer than this
  // leave one char at end for null pointer
  char partWordBuffer[MAX_WORD_SIZE + 1] = {};
  int partWordBufferIndex = 0;
  // partWordBuffer holds bidi controls that count nowhere (BidiLine::isUncountedControl) and nothing else. They are
  // held for the next word, which they open: no word of their own, no visible offset (consumeText), and dropped where
  // their block ends.
  bool partWordControlsOnly_ = false;
  // partWordBuffer holds a word's text, not just controls held for one.
  bool partWordHasText() const { return partWordBufferIndex > 0 && !partWordControlsOnly_; }
  // partWordBuffer's text without the controls held before it and those put in after its last byte:
  // [partWordTextBegin_, partWordTextEnd_), valid while partWordHasText(). The parse-time reads of a word's first and
  // last character look there: a pass that needs no bidi drops the controls, and what it lays out must not depend on
  // them.
  int partWordTextBegin_ = 0;
  int partWordTextEnd_ = 0;
  // partWordTextEnd_ within the buffer, which a word cut at a split character ends short of.
  int partWordTextEnd() const {
    return partWordTextEnd_ < partWordBufferIndex ? partWordTextEnd_ : partWordBufferIndex;
  }
  // Where the last word went (flushPartWordBuffer), while nothing but tags and controls has come since: no whitespace,
  // no text, no new block. A bidi closer arriving then ends that word (closeBidiEdges), as it does when no nested end
  // tag sent the word out first. It may outlive its target (a drained cell): it is only compared with the live
  // wordTarget() and read when they are equal, and every flush into a target and every new block resets it.
  ParsedText* flushedWordTarget_ = nullptr;
  // Appends `byte`, text of the word in partWordBuffer from `offset`: the word's first such byte sets its visible
  // offset.
  void appendPartWordText(const char byte, const uint32_t offset) {
    if (!partWordHasText()) {
      partWordVisibleOffset_ = offset;
      partWordControlsOnly_ = false;
      partWordTextBegin_ = partWordBufferIndex;
    }
    partWordBuffer[partWordBufferIndex++] = byte;
    partWordTextEnd_ = partWordBufferIndex;
  }
  // `cp`, the next character of the text, under textTransform_.
  uint32_t transformed(uint32_t cp) const {
    return TextTransform::changesCase(textTransform_)
               ? TextTransform::apply(cp, textTransform_, typography_.dottedI,
                                      textTransform_ == CssTextTransform::Capitalize && atWordStart())
               : cp;
  }
  // Whether a letter coming next is its word's first: nothing before it, or a hyphen, a quote, a no-break space.
  bool atWordStart() const;
  // appendPartWordText for the whole of `cp`, a word too long for the buffer cut before it (consumeText). False when
  // the stream failed.
  bool appendPartWordCodepoint(uint32_t cp, uint32_t offset);
  // Puts the bidi control in the `length` bytes at `bytes` in partWordBuffer (consumeText). False when the stream
  // failed.
  bool keepBidiControl(const char* bytes, int length);
  // Drops controls held for a word that did not come: they end with their block. So does the open elements' bidi
  // markup (bidiEdges_), spent here. Not with a word in hand: a table cell drained under its flush goes on in fresh
  // text, where the word takes its opener (a closer whose opener went out with the drained text does nothing there,
  // UAX #9 X6a and X7).
  void dropHeldBidiControls() {
    if (partWordHasText()) return;
    for (uint8_t i = 0; i < bidiEdgeCount_; ++i) bidiEdges_[i].count = 0;
    if (!partWordControlsOnly_) return;
    partWordBufferIndex = 0;
    partWordControlsOnly_ = false;
  }
  // The open <q> elements, the innermost last, as deep as they get marks. A quotation's opening mark waits for its
  // first letter: it stands at the word, whatever elements and spaces come first, and not at all in an empty one or
  // where the book writes its own.
  struct OpenQuote {
    enum class State : uint8_t {
      Waiting,
      Marked,
      Plain,    // the book's own marks
      Resumed,  // begun on a page before this one, laid out alone (resumeAt)
    };
    int depth;
    State state;
  };
  static constexpr uint8_t kMaxQuotes = 8;
  OpenQuote openQuotes_[kMaxQuotes] = {};
  uint8_t openQuoteCount_ = 0;
  uint8_t waitingQuotes_ = 0;  // how many of them wait: always the innermost
  void openQuote();
  // Writes the marks of the waiting quotations, `next` the first letter of their text, at `offset`.
  void markQuotes(uint32_t next, uint32_t offset);
  // Ends the quotations of the element at `elementDepth` and of those inside it.
  void closeQuotes(int elementDepth);
  // The last character of the text so far where the next one follows it without a space, else 0.
  uint32_t adjacentCodepoint() const;
  // A no-break space (U+00A0 or U+202F) at `offset`, a token of its own glued to both neighbours (consumeText). False
  // when the stream failed.
  bool addNoBreakSpace(uint32_t offset);
  // A run of spaces, tabs and carriage returns the text keeps (`length` bytes at `run`, at `offset`): one token of as
  // many spaces as the run has columns, a tab running to the next tab stop (consumeText). False when the stream failed.
  bool addKeptSpaces(const char* run, int length, uint32_t offset);
  // The tokens partWordBuffer's CJK run will become: its CJK codepoints, plus one for each run of
  // non-CJK characters after the first CJK codepoint. consumeText flushes the run at
  // kCjkRunCodepoints of them.
  int partWordCjkCodepoints_ = 0;
  // The last codepoint added to partWordBuffer was CJK, so a non-CJK character after it starts a
  // run that counts toward partWordCjkCodepoints_.
  bool partWordLastWasCjk_ = false;
  // The last codepoint of the last word flushed, kept across whitespace (set by flushPartWordBuffer).
  uint32_t lastTextCodepoint_ = 0;
  // Deviation 8. The last text code point consumeText took, kept across calls and inline element edges (0 after
  // whitespace and at a block's start); and a ZWJ or ZWNJ held after a shaped-script letter until the next code point
  // says whether it is alone.
  uint32_t joinerLookBehind_ = 0;
  uint32_t heldJoiner_ = 0;         // 0, U+200C or U+200D
  bool droppingJoinerRun_ = false;  // a second joiner came: it, the held one and the rest of the run go
  // Puts the held joiner into the word buffer ahead of the text code point at `offset` (`nextLen` bytes), which sets
  // the word's offset if the joiner opens it. A word with no room for the joiner and that code point is flushed first,
  // so the two stay together. False when the stream failed.
  bool releaseHeldJoiner(uint32_t offset, int nextLen);
  // Ends the held joiner's wait at a word's end: it goes last in the word in the buffer (a buffer with no room for it
  // sends the word out first); when the word went out (that flush, or an inline end with no space since), onto its
  // last token; else it goes.
  void settleHeldJoiner();
  // Hands on, as text, a split-sequence tail that never got its rest (malformed text), at an element's edge.
  void deliverSplitTail();
  // The joiner's context ends with the text: a block's or a table cell's end, a block's start.
  void endJoinerContext() {
    settleHeldJoiner();
    joinerLookBehind_ = 0;
    droppingJoinerRun_ = false;
  }
  // The start of a UTF-8 sequence a SAX chunk ended inside (1 to 3 bytes), with the visible offset of its first byte;
  // characterData completes it from the next chunk, so a letter or joiner is never read in halves.
  char splitTail_[3] = {};
  uint8_t splitTailLen_ = 0;
  uint32_t splitTailOffset_ = 0;
  // A whitespace run with a line break in it followed unspaced CJK text or a quotation mark
  // (lastTextCodepoint_). If the next word starts with unspaced CJK, or with a quote after unspaced
  // CJK (flushPartWordBuffer decides), the run vanishes instead of becoming a space (CSS Text 3
  // segment-break rule; in CJK text the quotes are CJK punctuation): hard-wrapped Chinese and
  // Japanese sources break lines mid-sentence.
  bool cjkSegmentBreakPending_ = false;

  // <ruby>: a group is made when an <rt> closes, over the tokens the target got since the last group (see
  // startElement).
  static constexpr size_t kNoRubyGroup = SIZE_MAX;
  static constexpr size_t kSplitRegrowth = 48;       // tokens past the last split's kept line before the next split
  size_t splitKeptTokens_ = 0;                       // tokens the current block kept after its last long-block split
  static constexpr uint32_t kSplitTextBytes = 4096;  // text since the last split that brings the next one on
  uint32_t splitTextBytes_ = 0;                      // text the current block took since its last split
  // The token count past which the block splits (flushPartWordBuffer), and the word-array capacity it implies
  // (ParsedText::setSplitCapacity), applied wherever splitKeptTokens_ changes.
  size_t splitThreshold() const;
  // The same for a text that kept `keptTokens` after its last split (a paragraph cell's: layOutParagraphCell).
  static size_t splitThresholdAfter(size_t keptTokens);
  void applySplitCapacity();
  static constexpr size_t kRubyGroupSlack = 32;  // tokens the 96-token split may wait for a group
  int rubyDepth_ = -1;                           // the open <ruby>'s depth
  int rtDepth_ = -1;                             // collecting <rt> text while >= 0
  int rtcDepth_ = -1;                            // inside <rtc>: its <rt> flows inline
  size_t rubyGroupStart_ = kNoRubyGroup;
  bool rubyHasGroup_ = false;  // this <ruby> made a group: a later <rt> without a base appends to it
  std::string rubyText_;
  uint32_t rtVisibleOffset_ = 0;  // where the <rt> text starts, for the inline fallback
  // The open table cell's text, else currentTextBlock: where words go.
  ParsedText* wordTarget();
  // </rt>: the collected text becomes a group over the bases before it, or flows inline when it cannot.
  void closeRt();
  // KOReader sync content offsets (docs/contributing/koreader-synchronization.md).
  // visibleTextOffset_ counts VisibleText.h's visible bytes of the source text the SAX parser has
  // delivered: inside <body>, outside head/script/style, before any layout decision. The mappers
  // count the same stream with the same rule, so a page's recorded start means the same to both.
  uint32_t visibleTextOffset_ = 0;
  int nonVisibleTextDepth_ = 0;         // > 0 inside head, script or style
  uint32_t partWordVisibleOffset_ = 0;  // offset of the byte that opened partWordBuffer
  uint32_t currentPageVisibleOffset_ = 0;
  bool currentPageVisibleOffsetSet_ = false;
  // Pages emitted with no element (nothing but spacing), last in paragraphLutPerPage: they start
  // where the next element does, which noteElementOnPage fills in.
  uint16_t pageStartsAwaitingElement_ = 0;
  // Records the page's start from its first element; later calls on the same page are ignored.
  void noteElementOnPage(uint32_t offset);
  // The text before this is on the pages there are, the one in hand included.
  uint32_t textLaidOutTo_ = 0;
  uint32_t textOnPagesTo_ = 0;  // the same without the page in hand: what the section has
  // The page that text is on, by the rule the finished section goes by (Section::copyMarks). nullopt while it is not
  // laid out, or not known to be.
  std::optional<uint16_t> pageOfLaidOutText(uint32_t offset) const;
  // The offset an element placed now stands before. Between SAX chunks that is
  // visibleTextOffset_; inside one the counter already holds the chunk's end, so the text path
  // pins the offset of the word in hand (PinnedPlacement) while it runs code that places
  // elements. UINT32_MAX: nothing pinned.
  uint32_t pinnedPlacementOffset_ = UINT32_MAX;
  uint32_t placementOffset() const {
    return pinnedPlacementOffset_ != UINT32_MAX ? pinnedPlacementOffset_ : visibleTextOffset_;
  }
  struct PinnedPlacement {
    PinnedPlacement(ChapterHtmlSlimParser& p, const uint32_t offset) : parser(p), saved(p.pinnedPlacementOffset_) {
      p.pinnedPlacementOffset_ = offset;
    }
    ~PinnedPlacement() { parser.pinnedPlacementOffset_ = saved; }
    PinnedPlacement(const PinnedPlacement&) = delete;
    PinnedPlacement& operator=(const PinnedPlacement&) = delete;
    ChapterHtmlSlimParser& parser;
    uint32_t saved;
  };
  // The body of characterData: lays `s` out. `baseOffset` is the visible-text offset of s[0];
  // `source` says the bytes are chapter text (the running offset advances) rather than text the
  // parser made up (alt text, a footnote preview), whose words take baseOffset unchanged.
  static void consumeText(void* userData, const char* s, int len, uint32_t baseOffset, bool source);
  bool nextWordContinues = false;  // true when next flushed word attaches to previous (inline element boundary)
  // The layout pass's working memory, one for the build: every ParsedText the parser makes (the main block, each table
  // cell) is lent it, so a row of buffered cells does not carry a set each (ParsedText::LayoutScratch).
  ParsedText::LayoutScratch layoutScratch_;
  // A grid cell's lines are collected here, then moved into `cell.lines` allocated at its exact size (layoutTableRow),
  // so a cell's line list is one allocation instead of a growth by doubling. Reserved to MAX_CELL_LINES pointers
  // (64 x 4 B = 256 B on the C3) by the table's first grid row, freed at </table>; its pointers only live inside one
  // cell's layout, so it is empty between rows (a TextBlock never outlives the arena block it was laid out in).
  std::vector<std::unique_ptr<TextBlock>> cellLineScratch_;
  std::unique_ptr<ParsedText> currentTextBlock = nullptr;
  std::unique_ptr<Page> currentPage = nullptr;
  int16_t currentPageNextY = 0;
  // The margin the page ends in so far, which the next block's margin-top collapses with: the last block's
  // margin-bottom, 0 under a line, a table, a rule or a picture.
  int16_t lastBlockMarginBottom = 0;

  // CSS page-break-before / page-break-after: a break waiting for the next content. It is taken
  // once the text before it is laid out (applyPendingPageBreak), not at the tag: at a start tag
  // the previous paragraph is still in currentTextBlock, and at an end tag so is the element's own.
  bool pageBreakPending_ = false;
  // Depths of the open elements that break after themselves. Fixed size, no heap; nesting deeper
  // than this is pathological, and a deeper one only loses its own break.
  static constexpr uint8_t kMaxBreakAfterDepth = 4;
  uint8_t breakAfterCount_ = 0;
  int breakAfterDepths_[kMaxBreakAfterDepth] = {};
  // See beginCarried(). carriedTop_: the carried blocks are in and this file has shown no text, taken no break and
  // ended no page yet.
  bool carried_ = false;
  bool carriedTop_ = false;
  // See resumeAt(). resume_: while the start tags of the elements open at the page's start come in; resumedTags_ of
  // them have. resumeTop_: nothing is on the page yet.
  const PagePreview* resume_ = nullptr;
  uint8_t resumedTags_ = 0;
  bool resumeTop_ = false;
  bool resumedAtBreak_ = false;    // PagePreview::startsAtBreak
  bool resumedAtLineEnd_ = false;  // PagePreview::atLineEnd, until that <br>
  // Where a page laid out alone ends early (PagePreview::breakAt, ::shorter): the bottom its lines are fitted to, and
  // whether it ends before the line that starts at `offset`. The page after it, the build's last, is like any other.
  uint32_t previewBreakAt_ = UINT32_MAX;
  uint16_t previewCut_ = 0;
  // The page being laid out: with a line of the chapter's text and no picture in it, or a drop cap.
  bool pageStartsWithText_ = false;
  bool secondPageStartsWithText_ = false;
  bool pageStartsAtBreak_ = false;  // currentPage's flag, asked for when finalize() has dropped the page
  bool secondPageStartsAtBreak_ = false;
  // The offset of the last picture's name set after other content of its paragraph. It starts a block, but a page is
  // looked for from the start of its paragraph or from the text after the name, never from the name.
  uint32_t nameInText_ = UINT32_MAX;
  int textBottom() const;
  // Of the zones a block is laid out beside, once they are where the page has them: no line that starts too low for the
  // page is beside one. It goes over to the next page, where the float is not (emitPage), and is broken for that.
  void endFloatRowsWithThePage(BlockStyle& style, int lineHeight) const;
  // What the floats take of a line `lineHeight` high at the page's next y; `below`, when given, is raised to where the
  // last of them ends.
  int floatWidthBeside(const BlockStyle& style, int lineHeight, int* below = nullptr) const;
  // Moves the next line below the floats when more of them is beside it than it was broken for (LinePlace::floatWidth):
  // lines lower than the block's, a few words of small text, bring the ones after them up beside the float. Set there,
  // a line would run off the page. Before each of the tests whether the page has room for the line.
  void clearFloats(const BlockStyle& style, int lineHeight);
  // The room a line needs on the page, and where the page ends for it. A row of a horizontal page takes its whole
  // height down to textBottom(). The page's last column ends where its characters do: the gap to the next is blank, and
  // so is the page's first `columnLead_`, which the page gives up when it needs it (columnShift). A page of 454 px
  // held 11 columns of 27 px at 38 px, the 12th 2 px short of its gap (#1485).
  struct LineRoom {
    int height = 0;
    int bottom = 0;
  };
  LineRoom lineRoomFor(const BlockStyle& style, int lineHeight, uint8_t maxSizePct, int band, bool hasImages) const;
  // Where a column's characters begin and end across it, from the line's top.
  struct ColumnCell {
    int start = 0;
    int end = 0;
  };
  ColumnCell columnCell(const BlockStyle& style, uint8_t maxSizePct, int band) const;
  // How far left of the text area's right edge a vertical page's columns start (negative: right of it), so that what
  // body columns leave of its width is half on each side, as a column's rest is (ParsedText's em grid). The same on
  // every page of a section where the page's own content lets it.
  int columnShift() const;
  bool previewEndsBefore(uint32_t offset) const;
  // A start tag while resume_: one of the open elements', or the first of the page's own.
  void resumeElement(const char* name);
  // The open elements are in, and the page's own content begins: what they brought that belongs above the page goes.
  void settleResume();
  // Whether the block or frame about to be placed stands at a resumed page's top, where the space above it was lost to
  // the page break. Once.
  bool takeResumedTop();

  // Inline image beside paragraph text (CSS float context)
  // Fixed-size arrays — no heap allocation. Float nesting > 4 is pathological in practice.
  static constexpr int kMaxFloatDepth = 4;
  int floatDepth_ = 0;
  int floatOpenDepths_[kMaxFloatDepth] = {};  // parser depth at which each float was opened
  bool floatOpenSides_[kMaxFloatDepth] = {};  // true = right float, false = left float
  struct PendingInlineImage {
    std::string cachedPath;
    std::string epubEntryPath;  // entry path within the EPUB zip
    int16_t width = 0;
    int16_t height = 0;
    std::string alt;
    bool active = false;
    bool isRight = false;   // true when float: right
    uint32_t linkHash = 0;  // the link it is inside (imageLinkHash)
    // epubFilePath is not stored — epub->getPath() is read at ImageBlock construction time
    // to avoid a redundant heap copy of a constant string.
  };
  PendingInlineImage pendingInlineImage_;  // active=true when a float-context image is deferred
  // Those that came before it in the paragraph that is being read: each is placed on its side, above the next, once the
  // paragraph is laid out. Never more than kMaxEarlierFloats: a chapter can have any number of them.
  static constexpr size_t kMaxEarlierFloats = 4;
  std::vector<PendingInlineImage> earlierFloats_;
  PageImage* deferredPageImage_ = nullptr;  // borrowed from currentPage; its yPos needs updating

  // Line images: small images set in their line of text as a word is (takesLineImage). Each is a token of
  // currentTextBlock (ParsedText::addInlineObject) and a record here from its <img> until its line is placed
  // (addLineToPage), or, in a paragraph that holds nothing else, until the paragraph places it as a block image as
  // before (placeImageOnlyParagraph). The cache path is imageCachePathFor's, the book epub->getPath(): not kept. A
  // record is two strings and 24 B; at most a split's worth wait at once (addLineImage).
  // Where a line image sits against its text: a vertical-align keyword, or Baseline raised by a length.
  struct LineImageAlign {
    CssVerticalAlign align = CssVerticalAlign::Baseline;
    int8_t shift = 0;  // CssStyle::verticalAlignShift: 1/16 em, or percent of the line height with shiftPercent
    bool shiftPercent = false;
  };
  // An image's own margin-top and margin-bottom, in pixels: on a line of its own they collapse with those around it.
  struct ImageMargins {
    int16_t top = 0;
    int16_t bottom = 0;
  };
  struct PendingLineImage {
    uint16_t id = 0;
    int16_t width = 0;
    int16_t height = 0;
    // The size it has on a line of its own: a column makes it smaller (addLineImage).
    int16_t blockWidth = 0;
    int16_t blockHeight = 0;
    ImageMargins margins;
    LineImageAlign align;
    uint32_t visibleOffset = 0;
    uint32_t linkHash = 0;  // the internal link it is inside (linkHrefHash), 0: none
    std::string entryPath;
    std::string alt;  // capped as ImageBlock caps it
  };
  std::vector<PendingLineImage> pendingLineImages_;
  uint16_t nextImageId_ = 1;
  // The number of a picture that is placed later than it is read: in its line, its paragraph or its table's row.
  uint16_t nextImageId() { return std::exchange(nextImageId_, nextImageId_ == kNextLine - 1 ? 1 : nextImageId_ + 1); }
  // The records a long-block split triggered by line images left (the split keeps the last line): the next waits for
  // kLineImageRegrowth more, as the token split waits for kSplitRegrowth.
  size_t lineImagesKeptAtSplit_ = 0;
  static constexpr size_t kMaxPendingLineImages = 16;
  static constexpr size_t kLineImageRegrowth = 8;
  // The line images a page holds at most. Each is a page image and its block with four strings (about 570 B on the
  // 64-bit host, epub_build_inventory on test_inline_images.epub), held on the page until it is written and again
  // whenever it is loaded. A line that would take the page past it starts the next page.
  static constexpr size_t kMaxLineImagesPerPage = 16;
  size_t lineImagesOnPage_ = 0;
  // Whether a line with `images` line images must start a new page for the cap (never on a page without any yet).
  bool lineImagesFillPage(const size_t images) const {
    return images > 0 && lineImagesOnPage_ > 0 && lineImagesOnPage_ + images > kMaxLineImagesPerPage;
  }
  // An image is set in its line when it is at most this many of the paragraph's lines tall.
  static constexpr int kLineImageMaxLines = 2;
  // In a column also when it is at most this many lines high as drawn, however wide: images stay upright there, so an
  // ornament above or below a heading's text lies across the column and is far wider than the text (#1158).
  static constexpr int kColumnImageMaxLines = 4;

  // Drop cap: a left-floated span with a large font-size at the very start of a
  // paragraph (<p><span class="first-letter">A</span>ll ...). The letter is captured
  // while the span is open, then rendered as its own top-aligned PageLine with a
  // FloatZone so the paragraph's first lines wrap beside it — the same mechanism
  // used for left-floated inline images.
  // CSS initial-letter asks for one in so many lines, on such a span (float and size or not) or on the paragraph's
  // ::first-letter: the letter is then as tall as the lines it spans, whatever font-size the book gives it.
  static constexpr TextScale kDropCapMinMultiplier = TextScale::percent(195);  // spans below this render inline
  static constexpr TextScale kDropCapMaxMultiplier = TextScale::ratio(4, 1);   // ≈3 text lines tall
  static constexpr int16_t kDropCapGapPx = 6;                                  // horizontal gap between cap and text
  // The most lines an initial-letter cap spans (crosspoint-reader's MAX_INITIAL_LETTER too), and fewer where the cap
  // would take more than half the column's width.
  static constexpr uint8_t kMaxInitialLetterLines = 6;
  struct PendingDropCap {
    bool active = false;  // true while capturing the span's text
    int depth = 0;        // parser depth of the drop-cap span (pre-increment)
    // initial-letter: the lines the cap spans (2 and up; 0 for a cap sized by its font-size) and the lines it sinks,
    // fewer for a raised cap, more for a sunken one.
    uint8_t lines = 0;
    uint8_t sink = 0;
    // Captured from a ::first-letter rule: the capture ends after the first letter, and the punctuation before it.
    bool firstLetter = false;
    TextScale multiplier;  // composed font-size multiplier relative to the body font
    EpdFontFamily::Style style = EpdFontFamily::REGULAR;
    uint32_t family = 0;  // CssStyle::fontFamily of the cap, while the book has other families (fontFamilies_)
    CssTextTransform textTransform = CssTextTransform::Unset;
    char text[16] = {};  // drop caps are 1 glyph, occasionally with a leading quote
    int textLen = 0;
    uint32_t visibleOffset = 0;  // offset of the first captured byte
  };
  PendingDropCap pendingDropCap_;
  PageLine* deferredDropCapLine_ = nullptr;  // borrowed from currentPage; its yPos needs updating
  // Offset from the paragraph's first-line top to the cap PageLine's yPos, so the cap's
  // INK top (not its leading-padded ascender top) aligns with the first line's ink top.
  int16_t dropCapYAdjust_ = 0;

  // Active float occupying the current page. A floated image never crosses a page
  // boundary (attachPendingFloatImage page-breaks first if it would not fit), so the
  // float lives entirely within one page. While currentPageNextY is above
  // activeFloatBottom_, makePages() injects this zone into every text block so the
  // caption AND the following paragraphs wrap beside the image — not just the one
  // block the image was attached to. Cleared once layout passes activeFloatBottom_
  // or on a page break. activeFloatBottom_ == 0 means no active float.
  int16_t activeFloatTop_ = 0;
  int16_t activeFloatBottom_ = 0;
  int16_t activeFloatWidth_ = 0;  // image width + gap
  bool activeFloatIsRight_ = false;
  int fontId;
  // Default heading multipliers (index 0=h1, 1=h2, 2=h3) applied when a heading has no
  // explicit CSS font-size; resolveBlockFont() then snaps them to the size ladder.
  static constexpr TextScale kHeadingMultiplier[3] = {TextScale::percent(160), TextScale::percent(140),
                                                      TextScale::percent(120)};
  // Sibling-size ladder of the body font (see FontSizeLadder). resolveBlockFont() snaps a
  // block's effective font size to the nearest real font on it; empty = scale-only fallback.
  FontSizeLadder fontSizeLadder_;
  TypographyProfile typography_;
  // One non-body font per section: body regular/bold/italic plus one auxiliary regular is
  // exactly the FontDecompressor's four page slots. The first block to resolve off-body
  // claims the slot; blocks that would need a different font keep the scale fallback.
  // A native ladder (a TTF family) has no such budget: its faces are read from the glyph store.
  int32_t auxFontId_ = 0;
  // The book's other font families (see BlockFontFamilies); empty, font-family is not looked at. A block takes one
  // family: its words' when they are all in one, else the family of the element that opened it. Words are tracked
  // from the block's first (blockFamilyState_ 1: all in blockFirstFamily_, 2: in several); a block ends in
  // startNewTextBlock, which starts the next one over. Boxed, made only for a book that has some (setFontFamilies):
  // the others carry a null pointer through the build, not 488 B. Null therefore means no families, and the lookups
  // below answer as an empty set would: the body font's slot 0, no family.
  std::unique_ptr<BlockFontFamilies> fontFamilies_;
  uint8_t fontFamilySlot(const uint32_t cssFamily) const {
    return fontFamilies_ ? fontFamilies_->slotOf(cssFamily) : 0;
  }
  const BlockFontFamilies::Family* fontFamily(const uint8_t slot) const {
    return fontFamilies_ ? fontFamilies_->family(slot) : nullptr;
  }
  // Where the characters the text's fonts lack are drawn (setBackupFonts); null: nowhere.
  std::unique_ptr<BackupFont> backupFont_;
  uint32_t effectiveFontFamily_ = 0;  // CssStyle::fontFamily of the words being flushed
  uint32_t blockFirstFamily_ = 0;
  uint32_t blockOwnFamily_ = 0;
  uint8_t blockFamilyState_ = 0;
  // A word in another family than its block's has the font slot of its family (BlockFontFamilies::slotOf), whose
  // face resolveBlockFont puts at the block's size: the block's size before it was resolved, and its own slot, kept
  // for the words a block laid out in parts takes after its first part. 0: currentTextBlock is not resolved yet.
  TextScale wordFontsSize_ = TextScale::fromRaw(0);
  uint8_t blockFontSlot_ = 0;
  // EPUBs often set their running prose to a nominal CSS size such as 10pt,
  // 87%, or 0.875em. The reader's selected font size is our body size. Root
  // (html/body) sizes are normalized as inherited context; the main-text
  // baseline comes from tag-level paragraph/list rules so prose maps to 1.0
  // and headings/notes remain proportional to that prose size.
  TextScale rootFontSizeBaseline_;
  bool hasRootFontSizeBaseline_ = false;
  TextScale mainTextFontSizeBaseline_;
  bool hasMainTextFontSizeBaseline_ = false;
  TextScale lineCompression;
  // Book's style line spacing (setBookLineHeight): the compression of one em of line-height, and the least a block
  // takes. bookPerEm_ 0: off.
  TextScale bookPerEm_ = TextScale::fromRaw(0);
  TextScale bookFloor_ = TextScale::fromRaw(0);
  bool extraParagraphSpacing;
  uint8_t paragraphAlignment;
  uint16_t viewportWidth;
  uint16_t viewportHeight;
  // What vw, vh, vmin and vmax are shares of: the page as the reader holds it, so in a vertical-rl section, whose
  // frame decideFrame turns, the viewport's sides swapped back.
  CssViewport cssViewport() const {
    return vertical_ ? CssViewport{viewportHeight, viewportWidth} : CssViewport{viewportWidth, viewportHeight};
  }
  bool hyphenationEnabled;
  // When true, widen the per-word font-size dead zone (±10% snaps publisher <span font-size:0.92em>
  // body wrappers back to native size); when false, only a tight ±3% dead zone is applied.
  bool fontSizeNormalization;
  // Body size census (setSizeCensus): the running text's characters are counted here by their size, and nothing is
  // laid out. Null for a build.
  BodySize::Census* census_ = nullptr;
  // The build's sample of the book's body size (setBuildCensus): the running text it lays out is counted here as the
  // census counts it. Null when the body size is known.
  BodySize::Census* buildCensus_ = nullptr;
  // The book's body size as a factor (setBodySizePct): the sizes on the text's scale are taken relative to it
  // (normalizeFontSizeForElement). 1 when it is the reader's size, or normalization is off.
  TextScale bodyScale_;
  const CssParser* cssParser;
  EpubImageManifest* imageManifest;
  bool embeddedStyle;
  uint8_t imageRendering;
  std::string contentBase;
  std::string imageBasePath;

  // Style tracking (replaces depth-based approach)
  struct StyleStackEntry {
    int depth = 0;
    bool hasBold = false, bold = false;
    bool hasItalic = false, italic = false;
    bool hasUnderline = false, underline = false;
    bool hasStrikethrough = false, strikethrough = false;
    bool hasSup = false, sup = false;
    bool hasSub = false, sub = false;
    bool hasSmallCaps = false, smallCaps = false;
    bool hasTextEmphasis = false;  // text-emphasis-style: textEmphasis is a TextEmphasis mark, 0 for none
    uint8_t textEmphasis = 0;
    bool hasTextCombine = false;  // text-combine-upright: textCombine is a CssTextCombine, None for none
    uint8_t textCombine = 0;
    bool hasMarginLeft = false;
    int16_t marginLeftPx = 0;  // margin-left in pixels, for span-level poem indents
    // Inline font-size as a percent of the PARENT element's size (em semantics).
    // Nested entries compose multiplicatively in updateEffectiveInlineStyle(); one with
    // fontSizeFromRoot (rem, px, pt) is a percent of the BODY size instead and does not.
    bool hasFontSize = false;
    bool fontSizeFromRoot = false;
    uint8_t fontSizePct = 100;
    bool code = false;  // a <code> the code style frames (setCodeStyle)
    // font-family (CssStyle::fontFamily), kept only while the book has other families (fontFamilies_).
    bool hasFontFamily = false;
    uint32_t fontFamily = 0;
  };
  // Every element's own emphasis, blocks included, in document order: an inner element's entry
  // comes later, so it overrides the ones around it, and is popped when the element closes.
  std::vector<StyleStackEntry> inlineStyleStack;
  bool effectiveBold = false;
  bool effectiveItalic = false;
  bool effectiveUnderline = false;
  bool effectiveStrikethrough = false;
  bool effectiveSup = false;
  bool effectiveSub = false;
  bool effectiveSmallCaps = false;
  uint8_t effectiveTextEmphasis_ = 0;     // the TextEmphasis mark of the words being flushed; 0 for none
  uint8_t effectiveTextCombine_ = 0;      // their CssTextCombine; Unset (0) or None for none
  bool effectiveCode_ = false;            // whether they are inline code the code style frames
  bool codeStarts_ = false;               // the next such word is the first of its <code>
  int16_t effectiveInlineMarginLeft = 0;  // accumulated margin-left from inline span stack
  // Composed inline font-size percent (relative to the block font size) for the
  // words currently being flushed. 100 outside sized spans; clamped to the
  // ParsedText per-word range so it always fits the uint8_t word-size channel.
  uint8_t effectiveSizePct = 100;
  // effectiveSizePct starts over from a body-relative size (rem, px, pt, a keyword) other than the body's own: one the
  // book's body size is taken out of (normalizeFontSizeForElement), as an em or % size is not. For the census.
  bool effectiveSizeFromRoot_ = false;
  // The current block's font size in percent of the body's, resolved or not; 100 without a block.
  int currentBlockSizePct() const;
  // Counts the word in partWordBuffer into `census` at its size (setSizeCensus, setBuildCensus).
  void countCensusWord(BodySize::Census& census);
  // Streaming table model. A row is buffered only until its </tr>, where it is laid out, packed
  // into the pending fragment and freed. The whole table was buffered until </table> once, because
  // grid layout needs the columns before the first row can be placed -- but all it needs of the rows
  // to come is a few numbers a column, which measureTable() reads ahead for at the <table> tag
  // (TableColumns.h). The column count is not taken from there, a colspan being unknown to it:
  // widening rows flush the fragment and start a new one at the wider count; narrower rows still
  // pad, which keeps a ragged row aligned with its neighbours.
  // A picture of a table, from its <img> until it is laid out.
  struct CellPicture {
    std::string path;  // its entry in the EPUB
    std::string alt;
    ImageDimensions size = {0, 0};  // the picture's own
    uint32_t linkHash = 0;          // the internal link it is inside (linkOpenAtImage), 0: none
    uint16_t id = 0;                // nextImageId()
  };
  struct BufferedTableCell {
    std::unique_ptr<ParsedText> text;
    std::vector<CellPicture> pictures;  // in their order; a cell laid out as paragraphs holds one at a time
    bool isHeader = false;
    uint8_t colSpan = 1;
    // Opened by openStreamedCell (a nested table's cell, or a cell's rest after one): never a grid cell.
    bool streamed = false;
    // Tokens its text kept after the last part of it went out (layOutParagraphCell): the next part's threshold.
    uint16_t splitKept = 0;
    uint16_t links = 0;           // how many of pendingFootnotes are the cell's; they stand there cell by cell
    uint32_t splitTextBytes = 0;  // splitTextBytes_ for the cell
  };
  struct BufferedTableRow {
    std::vector<BufferedTableCell> cells;
    bool isHeaderRow = false;   // true when all cells in this row are <th>
    uint8_t effectiveCols = 0;  // sum of colSpan values; tracks actual column footprint
  };
  // One buffered row wrapped into grid cells, sized but not yet placed on a page.
  struct LayoutRow {
    std::vector<TableCell> cells;
    uint16_t height = 0;  // content height + 2 x TABLE_CELL_PADDING
    bool isHeaderRow = false;
    uint8_t renderCols = 0;  // grid columns this row was laid out on (the table's column count)
  };
  // Rows accumulated for the PageTableFragment currently being packed. A fragment carries a single
  // column count and must fit the viewport, so a change in either forces a flush.
  struct TableFragmentPacker {
    std::vector<TableRow> rows;
    uint16_t height = 0;
    uint8_t cols = 0;
    TableColumnWidths widths{};  // the columns', as they are drawn: from the left
    uint16_t totalWidth = 0;
    int16_t xInset = 0;  // left edge of the table box; non-zero when the <table> carries a left inset
    bool hasBorder = true;
    bool rtl = false;                          // as the table's
    uint32_t firstVisibleOffset = UINT32_MAX;  // first word of the fragment's first row with words
    uint32_t textTo = 0;                       // the text before this is in its rows, or before them
    // Empty for the next fragment, once the rows are placed or dropped.
    void reset() {
      rows.clear();
      height = 0;
      cols = 0;
      firstVisibleOffset = UINT32_MAX;
      textTo = 0;
    }
  };
  struct BufferedTable {
    // The row currently being filled. Cleared at every <tr> and freed again at </tr> once the row
    // has been laid out, so a table's resident cost is one row, not one table.
    BufferedTableRow pendingRow;
    TableFragmentPacker packer;
    // Column count for the table as a whole, widened by any row that needs more. Distinct from
    // packer.cols, which is per-fragment and resets on every flush: without this a ragged row
    // landing just after a page break would narrow the table's second half.
    uint8_t columnCount = 0;
    // The table's own box, from the <table> element's resolved CSS margins and padding. Columns
    // divide contentWidth rather than the full viewport, so an indented table stays indented
    // instead of being stretched edge to edge.
    uint16_t contentWidth = 0;
    // contentWidth divided by what the cells need, for as many columns as were measured at the <table> tag; and for
    // widthCols columns, even where that is another count. In the order of a row's cells.
    TableColumnWidths measured{};
    uint8_t measuredCols = 0;
    // The tags alone told which words are bold: there was no room to ask the book's CSS.
    bool measuredByTags = false;
    TableColumnWidths widths{};
    uint8_t widthCols = 0;
    void divideWidth(const uint8_t columns) {
      if (widthCols == columns) return;
      widths = columns == measuredCols ? measured : evenTableWidths(columns, contentWidth);
      widthCols = columns;
    }
    // The next fragment's columns, those divideWidth() was called for.
    void openFragment() {
      packer.cols = widthCols;
      packer.widths = widths;
      if (rtl) std::reverse(packer.widths.begin(), packer.widths.begin() + widthCols);
    }
    int16_t marginBottom = 0;  // the <table>'s own, for its end
    // The page its tag stood on and what that held then (tableBegun).
    int startPage = 0;
    size_t startElements = 0;
    int depth = 0;     // nesting depth; > 1 means we're inside a nested table
    int tagDepth = 0;  // the depth of the <table> element, the outermost one's
    // Bit d - 2: the table nested at depth d opened inside a cell, whose rest (its text after the
    // inner table) is a cell of its own. Past the mask, a table is taken to sit in a cell.
    uint32_t nestedInCellBits = 0;
    void noteNestedInCell(const bool inCell) {
      if (depth < 2 || depth - 2 >= 32) return;
      const uint32_t bit = 1u << (depth - 2);
      nestedInCellBits = inCell ? (nestedInCellBits | bit) : (nestedInCellBits & ~bit);
    }
    [[nodiscard]] bool nestedInCell() const {
      return depth < 2 || depth - 2 >= 32 || (nestedInCellBits & (1u << (depth - 2))) != 0;
    }
    bool hasBorder = true;  // false when border="0" on the <table> element
    // The table runs right to left (its element's direction, else the book's): its columns are laid out from the
    // right, the first cell of a row being the rightmost.
    bool rtl = false;
    // This table can never be a grid (nested table, rowspan, low heap): every cell from here on
    // is emitted as a paragraph at </td>. Latched -- degrading is one-way.
    bool degraded = false;
    // This ROW has already emitted part of itself as paragraphs, so the rest of it must follow
    // in document order rather than going back into the grid. Cleared at the next <tr>, which is
    // what makes a bad row cost one row instead of the whole table.
    bool rowDegraded = false;
    // Set when a cell pushes the row past MAX_TABLE_COLS. The cell is open and about to receive
    // text, so the degrade is deferred to </td> rather than run with a cell mid-fill.
    bool rowOverflowed = false;
    // Attributed resident bytes held by pendingRow's cells (see MAX_TABLE_ROW_BUFFER_BYTES).
    size_t pendingRowBytes = 0;
    // The table's leading header row, re-emitted at the top of every continuation fragment so a
    // table that spans a page break keeps its column labels. Held in its BUFFERED form and laid
    // out again per fragment, NOT as a laid-out LayoutRow whose TextBlocks are shared between
    // fragments. Sharing them was cheaper but it couples the header's lifetime to every page the
    // table touches, which rules out ever scoping line storage to a page (see the table scratch
    // arena). Re-layout costs one row of work per page break and keeps each fragment's lines
    // owned solely by that fragment. Bounded: one row, captured only if it opens the table, and
    // only while it is short enough to be worth the space it costs each page.
    std::unique_ptr<BufferedTableRow> repeatHeader;
    uint16_t repeatHeaderHeight = 0;    // laid-out height, measured once at capture
    bool repeatHeaderResolved = false;  // set after the table's first row; only that row qualifies
  };
  std::unique_ptr<BufferedTable> currentTable;
  BufferedTableCell* currentTableCell = nullptr;  // non-null while inside <td>/<th>
  // True while laid-out rows wait in currentTable's packer for their fragment. They were laid out for the page in
  // progress (on an arena build in its block, which emitPage() rewinds), so nothing else may go into the page's flow,
  // nor the page be emitted, before flushTableFragment has placed them (placeWaitingRows).
  bool tableRowsWait() const { return currentTable && !currentTable->packer.rows.empty(); }
  // Broken markup has text and pictures between a table's rows, in none of its cells: they are the page's, and stand
  // between those rows. placeWaitingRows() is for whatever is about to go into the page's flow: the rows before it go
  // first. layOutTextAboveRow() is for the row after it. False: the build is over.
  bool placeWaitingRows();
  bool layOutTextAboveRow();
  // Bit n: the element open at depth n is a part of a table that holds others of its parts, not text. Deeper than
  // this has bits for, none is known.
  uint64_t tableParts_ = 0;
  void noteTablePart(const char* name);
  // The text here stands straight in such an element, between two tags of the table. No book shows white space there,
  // whatever white-space says of it.
  bool betweenTableParts() const;
  // Something of the open table is placed already, or waits to be: what comes goes on in it.
  bool tableBegun() const {
    return tableRowsWait() || completedPageCount != currentTable->startPage ||
           (currentPage && currentPage->elements.size() != currentTable->startElements);
  }

  struct ListEntry {
    int depth = 0;
    int counter = 0;                          // the last item's number
    CssListStyle style = CssListStyle::Disc;  // what its items carry, unless an item's own CSS says otherwise
  };
  std::vector<ListEntry> listStack;
  // The open <li>'s marker ("•", "3.", "iv."), held back until the item has content: the item's block
  // stays empty, so a <p> opening the item merges into it and the marker leads that paragraph's
  // first line instead of a line of its own. Empty when no marker is waiting.
  char pendingListMarker_[20] = {};  // "mmmdccclxxxviii." is the longest
  void emitPendingListMarker();

  // Ancestor block widths set via an explicit CSS `width` (e.g. a
  // <div style="width:100px"> wrapper). A percentage image width resolves against the
  // innermost such width, so a width:100% image inside a narrow box stays small
  // (matches KOReader) instead of filling the viewport. depth = parser depth at push
  // (pre-increment); popped in endElement when that scope closes.
  // fixedWidth: the innermost absolute (px/em/pt) width at or above this entry, 0 if every
  // wrapper up the chain is a percentage. That is the column a block image falls back to
  // when a percentage wrapper would shrink it below its native size (see the image path).
  struct ContainerWidthEntry {
    int depth;
    int16_t width;
    int16_t fixedWidth;
  };
  std::vector<ContainerWidthEntry> containerWidthStack_;

  // Horizontal insets (margin + padding, per side) of the block-level elements currently open.
  // Every block nested inside them starts at their sum: layout has no box model, so without
  // this a wrapper's inset would reach only its FIRST child -- the empty-block merge in
  // startNewTextBlock() -- and every later sibling would jump back to the viewport edge. With a
  // hanging indent on the children (verse: div{margin-left:2em} > p{text-indent:-1em}) those
  // siblings then start left of the panel and lose their first glyph (issue #198).
  // depth = parser depth at push (pre-increment); popped in endElement when that scope closes.
  struct BlockInsetEntry {
    int depth;
    int16_t left;
    int16_t right;
  };
  // Insets nested deeper than this are dropped rather than tracked: the total is capped at 4em
  // either way, and a book that nests inset wrappers this deep is pathological, not typographic.
  static constexpr size_t kMaxBlockInsetDepth = 8;
  std::vector<BlockInsetEntry> blockInsetStack_;

  // Fold the insets of every enclosing block-level element into `style`, capping each side at
  // MAX_HORIZONTAL_INSET_EM so deep nesting cannot squeeze the text column away. Only those opened above `belowDepth`
  // (the elements around the one at that depth), when given.
  void addAncestorInsets(BlockStyle& style, int emSize, int belowDepth = INT_MAX) const;
  // The indents of an empty block, for text that comes loose in the elements open around `elementDepth`: theirs alone,
  // not those of the element whose text the block held last.
  void takeInsetsAround(BlockStyle& style, int elementDepth) const;

  // Bottom spacing (margin-bottom, padding-bottom) of the block-level elements currently open. A
  // block element's style starts only its FIRST text block -- child blocks and <br> lines follow
  // it, and through startNewTextBlock's empty-block merge a wrapper's style becomes its first
  // child's -- so spacing left on that style landed under the first child instead of after the
  // element. It is held here instead and applied at the end tag to whichever block is current.
  // depth = parser depth at push (pre-increment); popped in endElement when that scope closes.
  struct HeldBottomSpacing {
    int depth;
    int16_t marginBottom;
    int16_t paddingBottom;
  };
  // Deeper nesting keeps its spacing on the style, as before: only elements with spacing are
  // pushed, so eight levels of them open at once is already pathological.
  static constexpr size_t kMaxHeldBottomSpacingDepth = 8;
  std::vector<HeldBottomSpacing> heldBottomSpacing_;
  void holdBottomSpacing(BlockStyle& style, bool floated);
  void applyHeldBottomSpacing(const HeldBottomSpacing& held);

  int completedPageCount = 0;

  // Where the chapter's ids and its printed pages are (PlaceMark): written to a file on the card as they come, for a
  // chapter that is the whole book has one for each printed page, and an endnotes file one for each note. The file is
  // made at the first.
  //
  // A place is what is shown behind the element's start, so its mark waits for that: for text, which says where in the
  // chapter it stands, past any the book hides (a printed page's number, as a rule), or for a picture, which says on
  // which page. The page is not known when the element starts: what follows may go to the next one, and the reader
  // arrived at the page BEFORE the note. In the text's order, and written in it.
  //
  // What an id names when its block ends with nothing more of it to show.
  enum class AfterBlock : uint8_t {
    LastLine,   // the block's last line
    WhatComes,  // the next thing placed
    NewPage,  // that, on a page of its own: a contents entry's place at the end of a paragraph (placeTocAnchorInBlock)
  };
  struct WaitingMark {
    PlaceMark mark;
    uint16_t image = kNoImage;  // the picture that is to follow it (nextImageId()), or kNextLine
    AfterBlock afterBlock = AfterBlock::WhatComes;
    bool placed = false;
  };
  static constexpr uint16_t kNoImage = 0;
  static constexpr uint16_t kNextLine = UINT16_MAX;  // no picture, but the next line, which has no text of the chapter
  // As many as the pictures a paragraph holds back. Past it the first goes by the text it stands in.
  static constexpr size_t kMaxWaitingMarks = 16;
  std::vector<WaitingMark> waitingMarks_;
  void addMark(std::string label, std::string id, AfterBlock afterBlock = AfterBlock::WhatComes,
               uint16_t page = PlaceMark::kPageOfOffset);
  // Records an element's id, within the bounds of its kind (MAX_ANCHORS_PER_CHAPTER, MAX_SPAN_ANCHORS_PER_CHAPTER).
  void takeId(const char* name, const std::string& id, bool atTocAnchor);
  // Whether the block or cell in progress has text before the parse's place.
  bool textBeforeInBlock() const;
  void placeMarksAtText(const char* s, int len, uint32_t offset, bool source);
  // The marks before a picture that is placed later, in its line or its row.
  void holdMarksForImage(uint16_t image);
  // `image` is about to be placed on the page in hand: kNoImage where it is placed as it is read. A line comes with its
  // place: the cells of a row are laid out one after the other when all of them have been read.
  void placeMarksAtImage(uint16_t image, uint32_t offset = UINT32_MAX);
  // The block's lines or pictures are all placed: see AfterBlock.
  void settleMarksAfterBlock();
  // The same for a table's cell, or a paragraph of one that is laid out so. Its lines come later: its last text stands
  // for the last of them.
  void settleMarksOfCell();
  uint32_t cellTextStart_ = 0;  // where the text of that cell or paragraph starts
  void writePlacedMarks();
  void writeMark(const PlaceMark& mark);
  std::string markSpillPath_;
  FsFile markSpill_;
  std::optional<serialization::BufferedFileWriter> markWriter_;  // behind the file it writes to
  uint32_t marksWritten_ = 0;
  uint16_t pageLabelCount_ = 0;
  uint16_t idCount_ = 0;
  // Of the two bounds of takeId(): a chapter whose spans fill theirs keeps every place it had for the rest.
  uint16_t idsTaken_ = 0;
  uint16_t spanIdsTaken_ = 0;
  bool marksLost_ = false;  // the card refused one: the chapter goes without
  bool idsLost_ = false;    // there were ids among them
  void loseMarks();
  // How far lookupAnchorInActiveBuild has read the marks for the id it is asked for.
  std::string searchedId_;
  uint32_t searchedTo_ = 0;
  uint32_t marksSearched_ = 0;

  // An element that starts a chapter has opened, and the page break it takes waits for the block before it to be laid
  // out: for the next block, or the table's row.
  bool pendingTocAnchor_ = false;
  void breakAtPendingTocAnchor();
  // While one stands, the text before that element is laid out, and does not take its break.
  struct TocBreakHeld {
    explicit TocBreakHeld(ChapterHtmlSlimParser& parser)
        : parser(parser), held(std::exchange(parser.pendingTocAnchor_, false)) {}
    ~TocBreakHeld() { parser.pendingTocAnchor_ = parser.pendingTocAnchor_ || held; }
    TocBreakHeld(const TocBreakHeld&) = delete;
    TocBreakHeld& operator=(const TocBreakHeld&) = delete;
    ChapterHtmlSlimParser& parser;
    const bool held;
  };
  // What comes next is no block but text or a picture straight in the body or a section, which is the chapter's start
  // then. Text converted line by line has its chapters start so: "...<br/><a name="c3"></a>Chapter 3<br/>...". Waiting
  // for the next block, the break came after the title.
  void breakAtPendingTocAnchorHere();
  // The spine's TOC anchors, packed "id\0id\0...", owned by whoever built the parser (Section: the build arena or a
  // heap block, both outliving the parser). Empty when the spine has none.
  std::string_view tocAnchorPool;
  // False for a book whose headings share pages (Epub::tocAnchorsStartPages): the pool then only tells where they are.
  bool tocAnchorsStartPages_ = true;
  // Where each of them starts, by its place in the pool, kNoTocStart until the parse has come to it. The pool's owner
  // has it, in the pool's block.
  std::span<uint32_t> tocStarts_;
  // Calls fn(place) for each of them that is `id`, until it returns false: a part and its first chapter can name the
  // same one. Walks the pool.
  template <typename Fn>
  void forEachTocAnchorOf(std::string_view id, Fn&& fn) const;
  // True when `id` is one of them and starts a page: a chapter boundary.
  bool isTocAnchor(std::string_view id) const;
  // The page break a TOC anchor takes before its block, so that its chapter starts on a fresh page: none on a page that
  // shows nothing yet, nor while tableRowsWait().
  void breakPageBeforeTocAnchor();
  // Ends the page for a break of the book's own: what follows keeps the space above it (Page::startsAtBreak).
  void emitPageAtBreak();
  // A contents entry's place on an inline element of the block in progress, <h2><a id="c3"></a>Chapter 3</h2> being the
  // usual form of older books. The chapter starts with this block, not with the next one: that put the heading on the
  // page before, and the jump on the text under it.
  void placeTocAnchorInBlock(const std::string& id);
  // Puts the links that wait for a token up to `reached` on the current page, those of later cells excepted.
  void placeFootnotes(int reached);
  // One of them, unless it has no text and only a page before shows its picture.
  void placeFootnote(const std::pair<int, FootnoteEntry>& link);
  // The links of the block just laid out that no line took go to the current page.
  void placeLeftoverFootnotes();
  // The token a link that ends here waits for: the last one read, of the paragraph or of the table cell.
  int tokenOfLink() const;
  // At the page's end: each picture on it that is inside a link has that link among the page's, where a tap looks for
  // it. The link itself goes to the page of its last word, or of the last picture of its paragraph.
  void linkPicturesOnPage();
  bool pageShowsPictureOf(uint32_t linkHash) const;

  // External printed-page labels sourced from NCX <pageList> or EPUB 3 nav page-list.
  // Keyed by HTML id (anchor fragment). When the parser encounters an element whose id
  // matches one of these, it records the label as if the element were an inline
  // doc-pagebreak marker. Anchors already labeled this way are not re-recorded if the
  // same element also carries an inline pagebreak attribute.
  ChapterPageList pageList_;
  bool topOfFilePageLabelEmitted = false;  // pageList_.startLabel()

  // Paragraph index tracking for XPath-to-page lookup table.
  // Counts <p> sibling indices (1-based, matching XPath convention) during page building.
  // Stored per page in the section cache so that XPath p[N] can be resolved to a page
  // without reparsing, and current page can generate an XPath without reparsing.
  uint16_t xpathParagraphIndex = 0;  // current <p> sibling index (1-based)
  // Running count of <li> elements opened anywhere in the chapter (1-based, any depth).
  // Used by the section LUT so KOReader-supplied list-item XPaths can snap to the exact
  // page on download, the same way <p>-anchored XPaths use xpathParagraphIndex.
  uint16_t xpathListItemIndex = 0;
  int xpathBodyDepth = -1;  // depth of the <body> element (-1 = not yet seen)

  struct ParagraphLutEntry {
    uint32_t visibleTextOffset;  // visible bytes of source text before the page's first element
    uint16_t paragraphIndex;     // 1-based <p> index at page completion
    uint16_t listItemIndex;      // running <li> count at page completion (any depth)
  };
  // One entry per page, held for the whole parse: chunked (at most 128 entries, 1 KB, per
  // block, allocated nothrow) for the same reason as Section's page LUT -- see ChunkedVector.
  using ParagraphLut = ChunkedVector<ParagraphLutEntry, 16, 128, Page::MAX_PAGES_PER_SECTION>;
  ParagraphLut paragraphLutPerPage;  // deep LUT: one entry per page
  // Latched when a page could not be indexed (this table or the consumer's could not grow): the
  // parse stops there, and every page after it is dropped too so the tables stay in step.
  bool pageTableFull_ = false;
  // Drops the page in hand and stops the parse the way a low-heap abort does: the pages already
  // emitted are kept as a truncated section.
  void stopOnFullPageTable();
  // An arena build lays a line or a table row out in the block of the page its fit test chose (beforeLineHook, the
  // row packer), and emitPage() rewinds that block. Should a later test send the line or the packed rows to the next
  // page, they would be carried over in rewound bytes, so their caller drops them while the block is live and calls
  // this: the parse stops the way a low-heap stop does, its pages kept. Unreachable while the tests agree.
  void stopOnLinesPastTheirPage(const char* what);

  // Active parser for streaming. A member so write() can feed it and the abort paths can stop
  // it from inside a callback.
  SaxParser saxParser_;
  BuildArena* buildArena_ = nullptr;    // see setBuildArena
  SourceAhead* sourceAhead_ = nullptr;  // see setSourceAhead
  // The page under construction's block in buildArena_: every line's TextBlock bytes are
  // bump-allocated in it (ParsedText::lineArena_) and it is rewound once the page has been
  // serialised, so a page's lines cost the heap nothing. Opened by the before-line hook, which
  // is also where the page-fit test runs so the block is always the landing page's. Nested
  // above the section's feed-chunk block and below nothing that outlives the page (a mid-build
  // draw's font-slot scope opens and closes between two slices): strictly LIFO.
  BuildArena::Block pageBlock_;
  // What the open page's lines may take from pageBlock_'s arena, objects and bytes (TextBlock::ArenaRoom): handed to
  // every ParsedText laid out on the page, its keepFree lineObjectKeepFree(), its displaced cleared whenever the
  // page block opens or is rewound.
  TextBlock::ArenaRoom lineRoom_;
  // The build's cache of shaped words, in buildArena_'s free tail (WordShapeCache.h): armed in setup() after the SAX
  // state is taken, bound to each ParsedText beside its line arena, disarmed at the end of finalize(), before the
  // section releases the feed-chunk block. Unarmed (no lent arena, or no room for it), every lookup is bypassed.
  WordShapeCache wordCache_;

  // Streaming state for the Print-derived parsing API.
  size_t totalStreamSize = 0;
  size_t bytesStreamed = 0;
  int lastReportedProgress = -1;
  int progressStepPercent = 0;
  bool progressUiEnabled = true;
  bool streamFailed = false;
  // The markup has an error and no more of it is read (endAtParseError). Not streamFailed, after which nothing is laid
  // out: the text before the error is the chapter's.
  bool parseError_ = false;
  // Set when the heap gate refused an image-header read, or an image was dropped because its page element could not be
  // had (see imageHeaderDegraded(), noteImageDroppedForHeap()).
  bool imageHeaderSkippedForHeap = false;
  // Set when the heap or the card, not the book, chose a table's layout: a row demoted to paragraphs (degradeRow), a
  // grid cut in two or left without its repeated header, columns not measured or, after a card error, only by the rows
  // before it. The pages are usable. See tableRowDegraded().
  bool tableRowDegradedAny_ = false;
  // Set by any ParsedText of this parse that laid a shaped-script run out unshaped. See shapingDegraded().
  bool shapingDegradedAny_ = false;
  // Fixed-capacity limits this parse ran into that changed its output (memory audit 2026-09,
  // R4). Each is logged at ERR once per parse and the union is latched into the section status
  // byte (Section::isSimplified) -- a deterministic condition, so nothing rebuilds on it; the
  // reader can say "chapter simplified" instead of showing less than the book without a word.
  uint8_t capOverflowFlags_ = 0;
  void noteCapOverflow(uint8_t flag, const char* what);
  // Latches the one-shot font-cache release that recoverHeapForImageHeader() spends.
  bool fontCachesReleasedForImageHeader = false;
  uint32_t streamStartTimeMs = 0;

  // Footnote link tracking
  bool insideFootnoteLink = false;
  int footnoteLinkDepth = -1;
  FootnoteEntry currentFootnote = {};
  size_t currentFootnoteLinkTextLen = 0;
  // Adds a piece of the link's text to currentFootnote.number, as the page sets it (text-transform): the reader looks
  // for it among the page's words (LinkMarkerMatch). A nested tag ends a piece, so a run of spaces folds to one here,
  // whichever pieces it spans, and the ends are trimmed at the link's end: "  [ 12 ] " -> "12", "Chapter " + "II" ->
  // "Chapter II". Folding across pieces: matcha-reader commit a2948697 by Eszter Schuffert.
  // A longer text is cut to what fits, at a whole character. LinkMarkerMatch tells such a name by the room it left.
  void appendLinkText(const char* s, int len);
  void trimLinkText();
  // The link holds an image and leads to a document of the book: it is kept without text of its own (listed with the
  // footnote list's link label, STR_LINK), and the image is what a reader taps.
  bool currentFootnoteHoldsImage_ = false;
  // Whether the open link leads to a document of the book (linkLeadsToDocument), asked once a link: -1 not yet.
  int8_t currentFootnoteLeadsToDocument_ = -1;
  // A fragment of the document it is in, or a document of the spine (an XHTML file by its name, found in the spine):
  // not an image, media or any other file, which a reader has nowhere to go to.
  bool linkLeadsToDocument(const char* href) const;
  // The link an image placed now is inside (linkHrefHash), which is listed for it: 0 outside an internal link, and for
  // a link that leads to no document (a Project Gutenberg picture linked to its full-size file).
  uint32_t linkOpenAtImage();
  // Whether an image of this size may be the tap target of its link: over half the page, it would cover the page-turn
  // zones.
  bool leavesRoomToTurn(int width, int height) const;
  // The link an image of this size placed now is the tap target of, 0: none.
  uint32_t imageLinkHash(int width, int height);
  // Non-owning; the Section's BuildState keeps the lookup alive across build slices.
  // Membership in the book's preview store is the sole expansion gate: it already encodes
  // "this link points at a real note", so no epub:type/same-file checks here. The store is
  // filled for this spine before the parse starts (Section::resolveInlineFootnotePreviews).
  FootnotePreviews::Lookup* inlineFootnotePreviews = nullptr;
  std::string pendingInlineFootnotePreview;
  std::vector<std::pair<int, FootnoteEntry>> pendingFootnotes;  // <wordIndex, entry>
  // The wordIndex of a link without text that linkPicturesOnPage() has put on its picture's page.
  static constexpr int kOnPicturePage = -1;
  // What a link around a picture alone waits for in a cell: the picture, which comes after the cell's text.
  static constexpr int kLinkOfPicture = INT_MAX;
  // Of these the last so many belong to later cells of the row being set as paragraphs: no line takes them yet.
  size_t laterCellsLinks_ = 0;
  int wordsExtractedInBlock = 0;
  bool bionicReadingEnabled = false;
  bool layoutFailed = false;

  // Per-chapter caches: resolveStyle and parseInlineStyle are called for every HTML element;
  // caching by (tag|classAttr) and styleAttr avoids repeated string operations and hash lookups.
  StyleMemo cssStyleCache_;
  StyleMemo inlineStyleCache_;
  // Both are pure memos of deterministic resolves, so they are BOUNDED (rememberStyle): once a memo is
  // full, later misses are resolved and used but not inserted, which changes nothing but time. A
  // reflowable chapter has tens of unique keys and never reaches the cap. A PDF-derived chapter does
  // not: every text run carries its own left/top in style="...", so every key is unique, the hit rate
  // is 0%, and an unbounded memo grew one ~250 B node per element -- ~120 KB on a 66 KB chapter of
  // Deckhand, 70% of the build's peak, against ~29 KB of contiguous heap while reading on the C3.
  //
  // On an arena build the cap is much lower. Two full memos are 19 KB of heap held for the whole
  // chapter, and a borrowed build has ~40 KB to begin with: the Roosevelt appendix (many class
  // combinations and per-cell inline styles) went from 38 KB free after extraction to 12 KB at its
  // first table row with nothing else growing (device run 13). The memo buys little there anyway --
  // the ruleset is arena-resident and a resolve is an in-RAM hash lookup -- so eight entries keep the
  // common keys hot and bound the heap at 2.4 KB.
  static constexpr size_t kStyleMemoMaxEntriesArena = 8;
  // Keeps `style` in `memo` while there is room, and heap to spare for it.
  void rememberStyle(StyleMemo& memo, const StyleMemo::Key& key, const CssStyle& style) const;
  // parseInlineStyle(styleAttr), memoised while there is room. Returned by value: CssStyle is a
  // flat struct with no heap members, and a reference into the memo would dangle on the
  // no-insert path.
  CssStyle inlineStyleFor(const std::string& styleAttr);
  // cssParser->resolveStyle("img", classAttr) under the key "img|classAttr", memoised while
  // there is room. Requires cssParser != nullptr.
  CssStyle resolvedImgStyle(const std::string& classAttr);

  // Descendant and child selectors: which of the sheet's compounds each open element matches
  // (CssParser::compoundMask), indexed by depth, so an element is matched against its ancestors
  // without keeping their names. Fixed size, written in place: no heap per element. An element
  // deeper than the stack resolves with no ancestry, so descendant and child rules skip it. Every
  // element that opens below the CSS resolve records its slot; the SVG paths, which return
  // earlier, clear theirs so a descendant never sees a stale sibling's mask.
  static constexpr size_t kMaxCssAncestors = 32;
  uint64_t cssAncestorMasks_[kMaxCssAncestors] = {};
  // The ancestry of the element opening at `atDepth` (whose own mask it computes).
  CssParser::Ancestry cssAncestry(const std::string& tagName, const std::string& classAttr, const std::string& idAttr,
                                  int atDepth) const;
  // The style the book's CSS gives the element opening at `atDepth`, its style attribute over the sheet's rules, and
  // its slot in cssAncestorMasks_ with it. Requires cssParser != nullptr.
  CssStyle elementStyle(const std::string& name, const std::string& classAttr, const std::string& idAttr,
                        const std::string& styleAttr, int atDepth);

  // The inherited values layout reads (writing mode, direction, line-height, white-space, text-transform, text-align),
  // where an open element changes one: an element takes the innermost entry above it. Trimmed by depth at every start
  // tag, so an element closed through a skip path leaves nothing behind. A book nests a change a few levels deep; an
  // entry past the eighth is dropped.
  struct FlowEntry {
    int16_t depth = 0;
    CssWritingMode writingMode = CssWritingMode::Unset;
    CssDirection direction = CssDirection::Unset;
    TextScale lineHeightEm = TextScale::fromRaw(0);  // 0: no line-height set
    CssWhiteSpace whiteSpace = CssWhiteSpace::Unset;
    CssTextTransform textTransform = CssTextTransform::Unset;  // None is stored as Unset, which it equals
    CssTextAlign textAlign = CssTextAlign::None;               // as declared, start and end too; None: none set
  };
  static constexpr uint8_t kMaxFlowEntries = 8;
  FlowEntry flows_[kMaxFlowEntries] = {};
  uint8_t flowCount_ = 0;
  FlowEntry elementFlow_;  // the element startElement is resolving, its values computed
  bool flowLogged_ = false;
  bool flowOverflowLogged_ = false;
  // Trims the stack to the element's ancestors, pushes the element when it sets a writing mode, direction, line-height,
  // white-space or text-transform other than its parent's, and returns its computed values. `depth` is the element's
  // own (startElement increments it last).
  FlowEntry enterFlow(const CssStyle& style);
  // The values of text at the current depth: the innermost entry of an element still open. The stack is trimmed only at
  // start tags, so an element that has just closed may still be on it.
  FlowEntry openFlow() const;

  // The open elements whose bidi markup put controls in the text (design deviation 5), innermost last: what each puts
  // in at its end tag. An element nested past the eighth, or whose opener a run of held controls has no room for
  // (kMaxHeldControlBytes), inserts nothing, neither opener nor closer. Where a paragraph ends, the open ones are spent
  // (count 0): the next paragraph gets no closer whose opener it does not hold. Where a <br> or a <pre> newline starts
  // the next block within the same elements, or text follows a block that stood in them, they open its text again
  // (startNewTextBlockWithinElements). Not the text of a block in the element, which is none of its lines.
  struct BidiEdge {
    int16_t depth = 0;
    int16_t blockDepth = 0;  // of the outermost block open in the element; 0: none, the text here is its own
    uint8_t count = 0;       // closers still to go in; 0 once spent
    uint8_t openerCount = 0;
    uint16_t openers[2] = {};  // in the order they went in
    uint32_t closers[2] = {};  // in the order they go in
  };
  BidiEdge bidiEdges_[kMaxFlowEntries] = {};
  uint8_t bidiEdgeCount_ = 0;
  // A block starts at the current depth, in the open elements (BidiEdge::blockDepth). closeBidiEdges sees its end.
  void enterBlockInBidiEdges();
  // The markup of the open elements whose own text goes on here, held for its first word, outermost first. They are
  // spent before (dropHeldBidiControls). An edge whose openers the held run has no room for stays so, and every edge
  // inside it with it.
  void reopenBidiEdges();
  // startNewTextBlock for a <br> or a <pre> newline, which splits a block, not the elements open in it, and for text
  // after a block that stood in them: their markup goes on at the new block's start.
  void startNewTextBlockWithinElements(const BlockStyle& blockStyle);
  // The style of the block a kept line feed starts (a <pre>'s): the next line of the paragraph it splits. It keeps that
  // block's style but for what CSS gives a block once: its top and bottom spacing (the bottom is held for the end tag)
  // and its first-line indent. A float stays with the block it was attached to.
  BlockStyle lineFeedBlockStyle() const;
  // Puts the controls the element opening now asks for (CSS Writing Modes 3, 2.4.2: its unicode-bidi and computed
  // direction, elementFlow_) at the start of its text, and pushes the edge with their closers. An inline element takes
  // them all; one laid out as its own block (`inlineElement` false) only an override, as its other values set its
  // paragraph's direction. Nothing where its text is not laid out (an rt's, a transparent run's).
  void openBidiEdge(const CssStyle& style, bool inlineElement);
  // At the end tag of the element at `elementDepth`: its closers go in, and those of any edge left deeper.
  void closeBidiEdges(int elementDepth);
  // Puts the 3-byte control `cp` in partWordBuffer, flushing a full word first. It counts nowhere: no visible offset is
  // taken at it, and on an empty buffer it is held for the next word (partWordControlsOnly_).
  void appendBidiControl(uint32_t cp);
  // The direction a block built for `style` records: Auto for unicode-bidi: plaintext, else the element's computed one
  // (elementFlow_, so call it while startElement resolves the element).
  [[nodiscard]] CssDirection blockDirection(const CssStyle& style) const {
    return style.unicodeBidi == CssUnicodeBidi::Plaintext ? CssDirection::Auto : elementFlow_.direction;
  }
  // The inherited values the element at `elementDepth` sits in: its nearest ancestor's computed ones, which the flow
  // stack holds (an entry for every ancestor that changes one). At a start tag or after endElement's depth step,
  // `depth` is the element's own.
  [[nodiscard]] FlowEntry flowAround(const int elementDepth) const {
    for (int i = flowCount_ - 1; i >= 0; --i) {
      if (flows_[i].depth < elementDepth) return flows_[i];
    }
    return FlowEntry{};
  }
  [[nodiscard]] CssDirection directionAround(const int elementDepth) const {
    return flowAround(elementDepth).direction;
  }
  // The alignment of a block the book sets no text-align for: the reader's, Justify under the book's own.
  [[nodiscard]] CssTextAlign readerAlignment() const {
    return paragraphAlignment == static_cast<uint8_t>(CssTextAlign::None)
               ? CssTextAlign::Justify
               : static_cast<CssTextAlign>(paragraphAlignment);
  }
  // Gives `style` the text-align of `flow`, an element's computed one, where the book's stands. Under the book's own
  // alignment every value does. The reader's setting says how running text is set, so it replaces left and justify;
  // centre and the end side are the book placing something, a section break or a signature, and stay. The end side, not
  // "right": right is how Arabic and Hebrew text runs, and the setting has to reach it.
  void takeTextAlign(BlockStyle& style, const FlowEntry& flow) const {
    const CssTextAlign align = CssStyle::physicalTextAlign(flow.textAlign, flow.direction);
    if (align == CssTextAlign::None) return;
    if (paragraphAlignment != static_cast<uint8_t>(CssTextAlign::None) && align != CssTextAlign::Center &&
        align != CssTextAlign::End &&
        align != (startSideIsRight(flow.direction) ? CssTextAlign::Left : CssTextAlign::Right)) {
      return;
    }
    style.alignment = align;
    style.textAlignDefined = true;
  }
  // Aligns a grid cell's text as the element being resolved says: the cell, or the block its text starts with. Without
  // a text-align that stands it is justified. It holds for the cell in its column: layOutCellText() drops it.
  void alignCellText(ParsedText& text) const {
    BlockStyle& style = text.getBlockStyle();
    clearAlignment(style);
    takeTextAlign(style, elementFlow_);
  }
  static void clearAlignment(BlockStyle& style) {
    style.alignment = CssTextAlign::Justify;
    style.textAlignDefined = false;
  }
  // What follows the element at `elementDepth` in its parent is aligned as the parent's text is.
  void takeTextAlignAround(BlockStyle& style, const int elementDepth) const {
    style.alignment = readerAlignment();
    style.textAlignDefined = false;
    takeTextAlign(style, flowAround(elementDepth));
  }
  // A heading, or a block inside one, is no running text: whatever text-align the book gives it stands.
  [[nodiscard]] bool booksHeadingAlignmentStands(const CssStyle& cssStyle) const {
    return embeddedStyle && cssStyle.hasTextAlign();
  }
  // The direction the parser knows: right to left from dir or CSS, or (unset or auto) from the book's language. The
  // side a float:left cap, a hanging indent or a gutter calls its start.
  [[nodiscard]] bool startSideIsRight() const { return startSideIsRight(elementFlow_.direction); }
  [[nodiscard]] bool startSideIsRight(const CssDirection direction) const {
    return direction == CssDirection::Rtl || ((direction == CssDirection::Unset || direction == CssDirection::Auto) &&
                                              typography_.direction == TypographyProfile::Direction::RightToLeft);
  }

  // The section's writing mode (spec 5.1): decided once, at the first element outside <html>'s own tag and outside
  // any <head> (normally <body>), from the mode in effect there (its own, else html's), the request and the book's
  // ppd. A vertical-rl section is laid out as a horizontal page in the turned frame (spec 5.2), so the viewport's width
  // and height swap there, before any block is laid out: lines run down the reader's height, columns across its width.
  VerticalText verticalRequest_ = VerticalText::Off;
  PageProgression pageProgression_ = PageProgression::Default;
  bool frameDecided_ = false;
  bool vertical_ = false;
  // The depth of an open <head>, by any case, until the decision: an upper-case HEAD is not skipped (SKIP_TAGS
  // matches lower case), so its TITLE and LINK reach the decision and must not take it. -1: none seen.
  int16_t headDepth_ = -1;
  void decideFrame(CssWritingMode rootMode);

  // Fold everything an inline element's CSS says of its text into its style-stack entry, over what the tag does by
  // itself: font-family, the emphasis (applyCssEmphasisToEntry), vertical-align where `readVerticalAlign`, and the
  // size.
  void applyInlineCssToEntry(StyleStackEntry& entry, const CssStyle& cssStyle, bool readVerticalAlign) const;
  // Default size for superscript/subscript text, percent of the surrounding size.
  // Sup/sub scaling flows through the ordinary per-word size channel (the SUP/SUB
  // style bits only shift the baseline at render time); an explicit CSS font-size
  // on the element overrides this default.
  static constexpr uint8_t kSupSubDefaultSizePct = 50;

  void updateEffectiveInlineStyle();
  // Fold an element's CSS font-size (multiplier relative to its parent) into an inline
  // style-stack entry.
  static void applyCssFontSizeToEntry(StyleStackEntry& entry, const CssStyle& cssStyle);
  // Apply kSupSubDefaultSizePct when the entry resolves to sup/sub. Call BEFORE
  // applyCssFontSizeToEntry so publisher CSS (e.g. `.sup { font-size: 0.7em }`) wins.
  static void applySupSubDefaultSize(StyleStackEntry& entry);
  // Fold an element's CSS vertical-align into an inline style-stack entry. `baseline`
  // explicitly cancels an inherited sup/sub rather than being ignored.
  static void applyVerticalAlignToEntry(StyleStackEntry& entry, const CssStyle& cssStyle);
  // Fold an element's CSS font-weight, font-style, text-decoration, font-variant, text-emphasis-style and
  // text-combine-upright into an inline style-stack entry. `text-decoration: none` cancels an inherited
  // underline/strike.
  static void applyCssEmphasisToEntry(StyleStackEntry& entry, const CssStyle& cssStyle);
  // Fold an element's text-emphasis-style into an entry; `none` cancels an inherited mark.
  static void applyCssTextEmphasisToEntry(StyleStackEntry& entry, const CssStyle& cssStyle);
  // Fold an element's text-combine-upright into an entry; `none` cancels an inherited one. ParsedText decides, on a
  // vertical line, whether a word that asks to combine does.
  static void applyCssTextCombineToEntry(StyleStackEntry& entry, const CssStyle& cssStyle);
  // Fold an element's font-family into an entry, while the book has other families; true when it did.
  bool applyCssFontFamilyToEntry(StyleStackEntry& entry, const CssStyle& cssStyle) const;
  // A block's (or heading's) own emphasis, pushed at its depth so the blocks nested inside it
  // inherit it and its end tag pops it. Nothing is pushed for a block that sets none.
  // `boldByItself`: the tag is bold without any CSS, as a heading's is; the element's own font-weight goes over it.
  void pushBlockStyleEntry(const CssStyle& cssStyle, bool boldByItself = false);
  // Of a table's row or cell: the weight and the slant its text is set in, for all that stands in it. Not its face or
  // its small caps, which the measuring of the columns (TableColumnReader) does not know.
  void pushCellStyleEntry(const CssStyle& cssStyle, bool boldByItself);
  // At the end tag of the element at `depth`: what it pushed ends.
  void popStyleEntry();
  // Notes the family of a word going into currentTextBlock (see fontFamilies_).
  void noteWordFamily();
  void initializeFontSizeBaseline();
  void observeFontSizeBaseline(const char* tagName, const CssStyle& cssStyle);
  CssStyle normalizeFontSizeForElement(const char* tagName, const CssStyle& cssStyle) const;
  // `block` is the ParsedText about to be laid out (null when there is none): a block whose word
  // vectors could not grow (ParsedText::wordGrowthRefused) aborts the parse here, on the same
  // partial-cache path as the heap floors, instead of laying out a truncated paragraph.
  bool ensureHeapForTextLayout(const char* phase, const ParsedText* block);
  // Whether the heap can afford the ~32 KB inflate ring a ZIP image-header read needs. Checked at
  // the call site, never latched: the heap recovers between pages, and a single dip must not
  // disable images for the rest of the chapter (that result gets baked into the section cache).
  bool heapAllowsImageHeaderRead() const;
  // Gate for the streaming header walk of a deferred image: walkBytes is what the walk will
  // allocate (EpubImageManifest::deferredWalkBytes — one contiguous inflate ring of up to 32 KB
  // plus its read chunk), so contiguous heap is the hard bar.
  // Contiguous heap a deferred image's walk may take right now (never 0: 0 would mean "no
  // limit" to the manifest). See EpubImageManifest::resolveDeferredNow.
  size_t imageWalkBudget() const;
  // Last resort before an image degrades to alt text: drop the rebuildable SD-font
  // glyph caches, which are usually what is holding the contiguous space the header
  // read needs. One shot per parse — once they are gone there is nothing left to
  // reclaim, and re-releasing per image would only thrash the re-read. Returns true
  // if caches were actually released, i.e. it is worth re-testing the gate.
  bool recoverHeapForImageHeader();
  void startNewTextBlock(const BlockStyle& blockStyle);
  // The text before this point and the text after it are not in one inline formatting context, so
  // a line break between them stays a space (cjkSegmentBreakPending_).
  void endCjkSegment() {
    cjkSegmentBreakPending_ = false;
    lastTextCodepoint_ = 0;
  }
  void clearSpentBlockHeadingStyle();
  void clearSpentFirstLineIndent();
  // The empty block a rule or a table drains and keeps hands the next paragraph what is around the element at
  // `elementDepth`, not what the spent paragraph had: the next paragraph merges into it (startNewTextBlock), and the
  // merge takes the parent's direction, alignment, size and first-line indent when the child sets none
  // (BlockStyle::getCombinedBlockStyle). The size and the indent stay while the element that set the block up is open
  // (<div>text<hr/>text</div>), and in a heading all but the direction does. The insets are those of the elements
  // around (takeInsetsAround).
  void clearSpentBlockStyle(int elementDepth);
  // Depth of the header/block element whose start tag set up the current text block, or -1 once
  // that element has closed. A <br> inside it splits the element into more blocks, which keep its
  // font size; after it has closed, what it leaves behind must not lend that size to a sibling.
  int currentBlockOwnerDepth_ = -1;
  // The line a <br> ends, for whether it is empty (the <br> branch of startElement): the current block's tokens
  // that came before it, counted as the lines count them (0 where the block began, and the count at each close that
  // ends a line, after which loose text starts a line of its own), and whether a picture was placed on it as a
  // block of its own (<p><img/><br/>Caption</p>), which leaves the text block empty.
  int lineStartTokens_ = 0;
  bool pictureOnLine_ = false;
  // The current block's tokens so far, with a word still in the buffer counted as one: read before anything is
  // flushed or laid out, since a layout that hyphenates counts a word's two halves as two tokens.
  int lineTokensSoFar() const;
  bool closeEndsLine(const char* name) const;
  void markLineStart();
  // Where a block closes, the depth of the element around it: text that comes there without a block of its own
  // (<div><p>a</p> b</div>) is a paragraph in that element. -1 once a block starts, and after a float or a block the
  // book shows in the line, which the text goes on beside.
  int looseTextOwnerDepth_ = -1;
  int inlineBlockDepth_ = INT_MAX;  // the outermost open block with display: inline
  // Before such text's first word, and a picture in its line: false where the build cannot go on.
  bool startLooseText();
  BlockStyle looseTextStyle() const;
  // The current block's own font-size is body-relative (rem/px/pt): its size then ignores the
  // sizes of the inline containers it sits in. Set where a block or heading starts, cleared when
  // it ends, as the single block-style slot did before blocks went onto the style stack.
  bool currentBlockSizeFromRoot_ = false;
  // The open heading and the alignment and size its block was given. A block opening inside it is
  // heading text and takes both (applyHeadingScope): otherwise only the first such block got them,
  // by merging into the heading's still-empty block. INT_MAX when no heading is open.
  int headingDepth_ = INT_MAX;
  // The page the open heading began on and what that held then: the same still, nothing of the heading is placed.
  int headingPage_ = 0;
  size_t headingPageElements_ = 0;
  bool headingPlacedInPart() const {
    return completedPageCount != headingPage_ || (currentPage && currentPage->elements.size() != headingPageElements_);
  }
  // Whether the block starting now may hyphenate: the reader's setting, and never inside a heading, where a title
  // split mid-word reads badly. Ported from crosspoint-reader PR #4442 by kanavnet.
  bool blockHyphenates() const { return hyphenationEnabled && headingDepth_ == INT_MAX; }
  // The outermost open <pre> under the code style: the code in it has the block's bar, and no frame.
  int preDepth_ = INT_MAX;
  // The place of the word being flushed in a run of inline code (ParsedText::addWord).
  TokenBoundary::CodeRun takeCodeRun() {
    if (!effectiveCode_ || preDepth_ != INT_MAX) return TokenBoundary::CodeRun::None;
    return std::exchange(codeStarts_, false) ? TokenBoundary::CodeRun::Start : TokenBoundary::CodeRun::Inside;
  }
  CssTextAlign headingAlignment_ = CssTextAlign::Center;
  TextScale headingFontSizeMultiplier_;
  void applyHeadingScope(BlockStyle& blockStyle, const CssStyle& cssStyle) const;
  // The <span> laid out as a block because the book styles it display:block (#388), and the
  // alignment and size of the block it interrupted: text after the span, still inside the same
  // element, resumes on a line of its own in that style. One at a time -- a display:block span
  // inside another stays inline. depth is INT_MAX when none is open.
  struct BlockSpan {
    int depth = INT_MAX;
    int interruptedOwnerDepth = -1;
    CssTextAlign alignment = CssTextAlign::Justify;
    bool textAlignDefined = false;
    bool fontResolved = false;
    TextScale fontSizeMultiplier;
    int32_t headingFontId = 0;
  };
  BlockSpan blockSpan_;
  void startBlockSpan(const CssStyle& cssStyle, BlockStyle blockStyle);
  void endBlockSpan();
  bool heapAllowsTableRowLayout() const;
  bool flushPartWordBuffer();
  bool flushPartWordGlued();
  // Lays out currentTextBlock's lines but its last, which stays for the words still to come: the long-block split that
  // keeps a paragraph's word arrays bounded. False when the layout could not run (no heap, no page).
  bool splitLongBlock();
  void makePages();
  // Puts currentTextBlock's top spacing on the current page, once per logical paragraph. Both
  // places that lay the block out call it first: makePages() and the long-block split in
  // flushPartWordBuffer(). Returns false, with layoutFailed set, when no page could be allocated.
  bool applyBlockTopSpacing();
  // Called at </tr>: lay the pending row out, pack it into the fragment, and free its cells.
  // Degrades the row to paragraphs if it cannot be a grid row. No-op for an empty row.
  void commitPendingRow();
  // Wrap one buffered row into grid cells at `columnCount` columns. Returns false when the row
  // cannot be a grid row at all -- an unsupported colspan, a cell needing more lines than the grid
  // carries, or a cell taller than the viewport -- leaving `out` unusable and the row's cell text
  // untouched, so the caller can still emit it as paragraphs. The caller chooses how far to fall
  // back; nothing is written to a page from here.
  bool layoutTableRow(BufferedTableRow& bufRow, uint8_t columnCount, LayoutRow& out);
  // From a line of a cell to the next: a row is as high as its lines at it, and the page draws them so.
  uint16_t cellLineHeight() const;
  // At a <table>'s start tag: what its columns need, from its rows read ahead. Without the memory for that the columns
  // are even, and the layout counts as one the heap chose (tableRowDegraded). With too little to ask the book's CSS for
  // a word's weight it counts as one only when the CSS sets a word of the table in bold (startElement).
  void measureTable();
  // The last few kinds of tags looked up while a table is measured: most of its tags are like the ones before them, and
  // a lookup takes half a millisecond on the X3.
  struct CellStyleMemo {
    struct Entry {
      StyleMemo::Key key{};  // no key has length 0
      CellStyles::Style style;
    };
    std::array<Entry, 8> entries{};
    uint8_t next = 0;
  };
  // What the book's CSS says of an element of a table read ahead, `level` below the element opening now.
  CellStyles::Style cellStyleBelow(const char* name, const char** atts, int level, CellStyleMemo& memo);
  // Emit the packed rows as one PageTableFragment, page-breaking first if it does not fit, and
  // reset the packer. No-op when nothing is packed.
  void flushTableFragment(TableFragmentPacker& packer);
  // What the table still holds goes out, and the table is gone: a row without its end tag, then the packed rows.
  void endTable();
  // At an error of the markup, where the XML parser stops for good: the word, the cell and the table that are open end
  // there, and finalize() lays out what came before as it does a whole chapter's end.
  void endAtParseError();
  // Emit every cell of `row` as a sequential paragraph, releasing each cell's ParsedText as it is
  // laid out. Returns false when the heap guard stopped the parse.
  bool emitRowAsParagraphs(BufferedTableRow& row);
  // Paragraph path only: emit each cell's image as a full-width block image, then drop the cells.
  void emitRowImagesAsBlocks(BufferedTableRow& row);
  void placePicturesAsBlocks(std::vector<CellPicture>& pictures);
  // Emit one buffered cell as a paragraph (plus its images, when emitImage) and free the cell's
  // ParsedText before returning. Shared by the row fallback and the degraded path so both
  // produce identical output. Returns false when the heap guard stopped the parse.
  bool emitCellAsParagraph(BufferedTableCell& cell, bool emitImage);
  // Lays a cell's text out as the page's lines, all of them or all but the last (includeLastLine), the words of those
  // leaving the text. A text's first part starts a block in the page's flow; a later one goes on in it. False when the
  // heap guard stopped the parse.
  bool layOutCellText(ParsedText& text, bool includeLastLine);
  // The open cell is laid out as the page's paragraphs, not as a grid cell: a nested table's, a cell's rest after one,
  // a degraded row's. No row waits for it, and no row budget bounds it.
  bool paragraphCellOpen() const;
  // The open paragraph cell's words go to the page: all of them where a block in the cell starts or ends (`whole`), its
  // text then empty for the next paragraph; else all but its last line's, which go on with the words to come, as a
  // long block's do (splitLongBlock), once it holds more than the split threshold. A nested table's cell could hold a
  // chapter in one text, its paragraphs run together (#832). False when the heap guard stopped the parse.
  bool layOutParagraphCell(bool whole);
  // The next word of the open cell starts a line, or a paragraph (ParsedText::breakLine), as startNewTextBlock() has it
  // for the page's text. The word before is flushed. Nothing outside a cell.
  void breakCellLine(TokenBoundary::LineStart start);
  // The paragraph of the open cell ends: it goes to the page where the cell is laid out as the page's paragraphs, and
  // the next word starts one. False when the heap guard stopped the parse.
  bool endCellParagraph();
  // The pending row's cell list and the fragment's row list grow through these: false when the heap holds no block for
  // the growth, and nothing changed.
  bool reserveRowCell(BufferedTableRow& row);
  bool reservePackerRows(TableFragmentPacker& packer, size_t extra);
  // Give up the grid for the pending ROW: flush whatever is packed so the fragment closes before
  // the paragraphs, then emit the row's buffered cells (text then images) and latch rowDegraded so
  // the rest of the row streams at </td>. The next <tr> clears it and the grid resumes.
  void degradeRow(const char* reason);
  // Give up the grid for the whole TABLE. degradeRow plus a latch, for triggers that cannot
  // recover on the next row: a nested table, a rowspan, or a heap too low to lay rows out.
  void degradeTable(const char* reason);
  // Degrade the row while a <td> is still open: lifts the open cell out, degrades, then emits the
  // words accumulated so far and hands the cell back empty so parsing continues into it. Needed
  // because degradeRow() clears the row and so can only run between cells -- which never happens
  // in a one-cell row. Returns false when the drain stopped the parse (low heap).
  bool degradeRowAtOpenCell(const char* reason);
  // Ends the outer table's open cell: at its end tag, or at a <tr> that opens inside it. False when the parse stopped.
  bool closeTableCell();
  // Called on </td> once degraded: emit and release the just-closed cell immediately.
  void streamClosedCell(BufferedTableRow& row);
  // Opens a cell of the degraded table's stream that no outer <td> opens: a nested table's cell, or the rest of the
  // cell a nested table sat in. Laid out and freed by streamClosedCell, as a degraded outer cell is. False when the
  // heap cannot hold it: the parse has stopped, and no cell is open.
  bool openStreamedCell(CssDirection direction, bool isHeader);
  // A table cell's text: no paragraph spacing, no hyphenation, the block's typography, shaping latch and writing mode.
  // Null when the heap cannot hold it; the parse then stops, as any low-heap stop does (the pages so far are kept).
  std::unique_ptr<ParsedText> makeCellText();
  // An <img> of a table: its picture goes to the open cell, below whose text it is laid out, or, between the cells of a
  // table inside a table, on the page below the text so far. One that cannot be shown leaves its name in its place.
  // `declared`: the size the tag gives it, 0 where it gives none.
  void takeTableImage(const std::string& src, const std::string& alt, ImageDimensions declared);
  // "[Image: alt]" as words of the text being taken in.
  void nameTableImage(const std::string& alt);
  // What the header of the picture at `path` says of it. NoMemory: nothing yet, for want of heap or after a card error;
  // the section is then marked for another build (noteImageDroppedForHeap).
  enum class ImageProbe : uint8_t { Sized, Unreadable, NoMemory };
  ImageProbe probeImage(const std::string& path, ImageDimensions& size);
  // The picture as an ImageBlock (lazy-extracted from the EPUB), scaled down to fit maxWidth/maxHeight. nullptr when
  // the heap refused it. The cache path is derived from the archive entry, not from parse order.
  std::unique_ptr<ImageBlock> buildImage(const CellPicture& picture, uint16_t maxWidth, uint16_t maxHeight);
  // Background pictures (CssParser::backgroundImageFor). The renderer cannot draw text over a
  // picture, so a block's background picture becomes a picture of its own, placed after the
  // block's content: noteBackgroundImage opens the scope on the element, endElement places the
  // picture when the element closes. See BackgroundImageScope.
  void noteBackgroundImage(const char* name, const std::string& classAttr, const std::string& idAttr,
                           const std::string& styleAttr);
  // `elementDepth`: the depth of the element whose picture it is.
  void placeBackgroundImage(const std::string& resolvedPath, int elementDepth);
  // Place an already-built ImageBlock as a centered, full-width block element, page-breaking if needed.
  void placeImageBlockAsBlock(std::unique_ptr<ImageBlock> image, uint16_t imageId = kNoImage);
  // An image whose page element (ImageBlock, PageImage, the page) the heap could not hold is dropped. That says no more
  // about the image than a refused header read does: the same chapter built with more headroom places it. So it takes
  // the same latch, and the section is rebuilt as for a refused header (imageHeaderDegraded()) instead of being cached
  // without the image for good.
  void noteImageDroppedForHeap() { imageHeaderSkippedForHeap = true; }
  // An image of the flow on a line of its own, centred, under the space the empty block it stands in holds (a figure's
  // or a paragraph's margins; placeSpaceAbove). A page break pending goes first, and a page that has no room for it
  // ends. False when no page or image could be had.
  // linkHash: the link the image is inside (ImageBlock::linkHash).
  bool placeImageWithBlockSpacing(const std::string& cachedImagePath, const std::string& entryPath,
                                  const std::string& alt, int displayWidth, int displayHeight, ImageMargins margins,
                                  uint32_t visibleOffset, uint32_t linkHash = 0, uint16_t imageId = kNoImage);
  // Whether an <img> of this style and display size is set in its line (PendingLineImage): at most kLineImageMaxLines
  // of the paragraph's lines tall (across them: in a vertical section the size is the content frame's, the image
  // turned), or at most kColumnImageMaxLines of them along a column; not floated or made a block by the book, and not
  // in a float, a table cell or a ruby, which keep their own paths.
  bool takesLineImage(const CssStyle& imgStyle, int displayWidth, int displayHeight) const;
  // Sets an image in currentTextBlock's text: the word in progress ends at it, glued to it as the source has it, and
  // the text after it is glued to it unless whitespace comes first. In a vertical section it is an upright character:
  // one cell of the column, as far down it as it is tall, shrunk to the column's em when it is wider. An ornament there
  // (wide and flat, or over kLineImageMaxLines wide) keeps its size, and the column is as wide as it is; at the head or
  // foot of a paragraph it gives way when that keeps the paragraph to one column (ParsedText::yieldEdgeObjects). False,
  // nothing added, when the heap holds no room for its record: the image is then placed as a block.
  bool addLineImage(const std::string& entryPath, std::string alt, int displayWidth, int displayHeight,
                    LineImageAlign align, ImageMargins margins);
  const PendingLineImage* pendingLineImage(uint16_t id) const;
  // A line's text as its images are placed against it, from the text's top: its height, its baseline (the annotation
  // band and the ascent TextBlock::render draws at), its font's ascent and the descent below the baseline.
  struct LineText {
    int height = 0;
    int baseline = 0;
    int ascent = 0;
    int descent = 0;
    // A column of a vertical section, and the column's centre line (columnAxis): an image there is an upright
    // character, centred across the column whatever its vertical-align.
    bool column = false;
    int axis = 0;
  };
  LineText lineText(const BlockStyle& bs, int height, uint8_t maxSizePct, int band) const;
  // Where an image's top goes, from its text's top, by its vertical-align: its bottom on the baseline by default; in a
  // column, centred on its axis.
  static int lineImageTop(const PendingLineImage& image, const LineText& text);
  // A line with images, as tall as its text and its images need: the text moves down by what they rise above it.
  struct LineImageBox {
    int height = 0;
    int textTop = 0;
  };
  LineImageBox lineImageBox(const LineText& text, std::span<const ParsedText::LineObject> images) const;
  // Gives the line's images the size they were laid out at: an ornament that yielded (ParsedText::yieldEdgeObjects) is
  // smaller, in proportion. Before anything reads their records; once done, doing it again changes nothing.
  void takeLaidOutSizes(std::span<const ParsedText::LineObject> images);
  // Puts a placed line's images on the page, its text's top at textTop, and drops their records.
  void placeLineImages(std::span<const ParsedText::LineObject> images, const LineText& text, int16_t xOffset,
                       int textTop);
  // A paragraph of line images and no text places them as block images, one under another, as it did before an image
  // could be set in a line: an ornament or a picture on its own keeps its centred place and its paragraph's spacing.
  // True when it did (currentTextBlock is then empty).
  bool placeImageOnlyParagraph();
  // In a vertical section an image is sized in the content frame as its turned self: native width and height swap
  // before sizing, and the block it becomes is turned (drawn upright in the reader's frame).
  void turnIfVertical(ImageDimensions& dims) const;
  void turnIfVertical(ImageBlock* image) const;
  // Why a page ends where it does.
  enum class PageEnd : uint8_t {
    Full,           // what comes next does not fit, or is kept with lines that do not
    BooksBreak,     // the book starts a page here (emitPageAtBreak)
    ChapterEnd,     // nothing comes next
    PictureGoesOn,  // a picture taller than the page is cut here and goes on
    PreviewEnd,     // a preview's page ends where the chapter's own does (previewEndsBefore)
  };
  // Emit currentPage to the consumer while keeping paragraphLutPerPage and completedPageCount
  // in lockstep. Every page break MUST go through this helper; open-coded completePageFn
  // calls risk desynchronising paragraphLutPerPage and failing the size check in Section.cpp.
  void emitPage(PageEnd end);
  // Whether `height` more belongs on the next page, this one ending at `bottom`. Where nothing but space is on the page
  // yet (a margin, blank lines, the tops of boxes) it does not: the space gives way, as at every page break, and the
  // page is used from its top. Ended there it was an empty page; what was placed all the same lay past the edge, never
  // seen. What is taller than the page is cut by its edge on any page.
  bool needsNextPage(int height, int bottom);
  // The page has room for `height` more, the next one if this has not. `under` is the block whose space above comes
  // between: what is placed before that space is and moves down with the block's first line (a floated picture, a drop
  // cap) needs the room below it. False: no page could be had.
  [[nodiscard]] bool makeRoomFor(int height, BlockStyle* under = nullptr);
  // What a block's margin-top and padding-top add to the page, below the block above it.
  [[nodiscard]] int spaceAbove(const BlockStyle& style) const;
  // Puts the space on the page that belongs above what is no text (a table, a rule, a picture): what the empty block
  // holds of the elements around it, those closed before it and blank lines, and `ownMargin`, its own margin-top, which
  // collapses with theirs. The block keeps none of it. Called after a pending page break and before the room is asked
  // for, so that the space is lost at a page's end as a paragraph's is. False when no page could be had.
  [[nodiscard]] bool placeSpaceAbove(int ownMargin = 0);
  // And what is below a block, a table or a picture.
  void placeSpaceBelow(const BlockStyle& style);
  // The reader's extra paragraph spacing, below the book's own space: half a line of `lineHeight`, or of the body's.
  void placeExtraGap(GapUnder under, int lineHeight);
  void placeExtraGap(GapUnder under);
  // Two pictures the book sets with nothing between them stay together: one picture may be cut into strips. Whether
  // there was such a gap right above.
  bool takeBackGapUnderPicture();
  // Moves the place of what comes next down the page. A book's CSS can name any space: the sum stays an int16_t.
  void goDown(int by);
  // The page the next element goes on: the current one, else a new one at y 0. False when the heap holds no Page: the
  // build then stops as any build the heap refuses stops (streamFailed, layoutFailed, the parser stopped), the pages
  // so far kept and the section marked truncated, and the caller places nothing. A bare `new Page()` aborted the
  // firmware there (-fno-exceptions), mid-build, and the next open of the chapter rebuilt into the same abort.
  [[nodiscard]] bool ensurePage();
  // An <hr> that draws nothing (CssStyle::hidesRule) still has its box: the room its height, padding and margins take
  // (`rule` holds the last three in pixels), a scene break that is a blank. Its margins collapse with the blocks'
  // around it, and with nothing between them its own two collapse into one. False when the build has stopped (no page).
  [[nodiscard]] bool placeUndrawnRuleSpace(const CssStyle& cssStyle, const BlockStyle& rule, int emSize);
  // The heap refused `bytes` for `what`, which the build cannot go on without: stop it as every such refusal does
  // (streamFailed, layoutFailed, the parser stopped). The pages so far are kept, the section marked truncated.
  void stopForHeap(const char* what, size_t bytes);
  // Put an element on the current page, asking the heap for the table's growth first. False when it refuses (the build
  // has stopped through stopForHeap, the element is gone) or when there is no page: the caller places nothing more.
  // A borrowed pointer to the element (deferredPageImage_, deferredDropCapLine_) must be cleared on false.
  [[nodiscard]] bool addPageElement(std::unique_ptr<PageElement> element);
  // Push onto one of the per-element stacks, asking the heap for its growth first. False when it refuses: the build has
  // stopped through stopForHeap (streamFailed latches, so startElement and endElementBody return at once and no pop
  // follows), the entry is gone, and the caller returns as it does when flushPartWordBuffer() refuses.
  template <typename V, typename T>
  [[nodiscard]] bool pushOrStop(V& v, T&& x, const char* what) {
    bool room = heapReserveFor(v, 1);
#ifdef STACK_FAULT_INJECTION
    ++stackPushCount();
    stackPushNames().push_back(what);
    if (stackPushesLeft() == 0) {
      room = false;
    } else if (stackPushesLeft() != SIZE_MAX) {
      --stackPushesLeft();
    }
    if (!room) {
      stackRefusals() += what;
      stackRefusals() += ';';
    }
#endif
    if (!room) {
      stopForHeap(what, 2 * v.capacity() * sizeof(typename V::value_type));
      return false;
    }
    v.push_back(std::forward<T>(x));
    return true;
  }
  // Take a pending page break (pageBreakPending_): emit the page if anything is on it. Called
  // where the content before the break has been laid out and the next is about to be placed.
  void applyPendingPageBreak();
  // Attach the pending inline float image to `bs` and place it on the current page, below the ones before it.
  // Clears pendingInlineImage_ on return.  No-op if pendingInlineImage_ is not active.
  void attachPendingFloatImage(BlockStyle& bs);
  // Before what does not stand beside a floated picture (a table, a picture of its own line, the chapter's end): places
  // the one still waiting for text, and goes on below those that stand.
  void moveBelowFloats();
  // Before another float takes the place of the one that waits (pendingInlineImage_).
  void letGoOfWaitingFloat();
  // Puts a floated picture on the page at its side, on the next one if it does not fit below what is there;
  // `besideText`: it goes down to the first line of `bs`'s block, below that block's space above. The page's element,
  // or nullptr when it was refused.
  PageImage* placeFloatImage(const PendingInlineImage& image, BlockStyle& bs, bool besideText);
  // Begin drop-cap capture when a left-floated large-font inline element, or one with an initial-letter, opens at the
  // start of an empty paragraph. Returns true when capture started (the element must
  // then not push an inline style entry).
  bool tryStartDropCapCapture(const CssStyle& cssStyle);
  // Where a drop cap may start: at the start of an empty paragraph, horizontal and left to right, with no float, table
  // or census in the way.
  bool dropCapPositionAllows() const;
  // Whether a style asks for a drop cap: an initial-letter of two lines or more, or a left float at a cap's size.
  static bool dropCapStyleAsks(const CssStyle& cssStyle);
  // Starts capturing the cap `cssStyle` describes; `firstLetter`: a ::first-letter's, which takes one letter.
  void startDropCap(const CssStyle& cssStyle, bool firstLetter);
  // A block element opening: its ::first-letter style, when that asks for a drop cap, waits for the block's first text
  // (firstLetterDepth_).
  void armFirstLetter(const char* name, const std::string& classAttr, const std::string& idAttr);
  // The element whose ::first-letter style (firstLetterStyle_) waits for its first text; -1 when none waits.
  int firstLetterDepth_ = -1;
  // Boxed, made by the first ::first-letter that asks for a drop cap and reused after it: a book without one carries a
  // null pointer through its builds, not a 132 B CssStyle in the parser. Set whenever firstLetterDepth_ >= 0.
  std::unique_ptr<CssStyle> firstLetterStyle_;
  // Place the captured drop cap: one-word PageLine on the current page plus a FloatZone
  // on the paragraph's block style. Falls back to an inline word when the cap is unusable.
  void finalizePendingDropCap();
  // XML callbacks
  static void startElement(void* userData, const char* name, const char** atts);
  static void characterData(void* userData, const char* s, int len);
  static void defaultHandlerExpand(void* userData, const char* s, int len);
  static void endElement(void* userData, const char* name);
  static void endElementBody(ChapterHtmlSlimParser* self, const char* name);
  std::string abbreviateInlineFootnote(const char* text) const;

 public:
  explicit ChapterHtmlSlimParser(std::shared_ptr<Epub> epub, GfxRenderer& renderer, const int fontId,
                                 const TextScale lineCompression, const bool extraParagraphSpacing,
                                 const uint8_t paragraphAlignment, const uint16_t viewportWidth,
                                 const uint16_t viewportHeight, const bool hyphenationEnabled,
                                 const bool fontSizeNormalization, const bool bionicReadingEnabled,
                                 const std::function<bool(std::unique_ptr<Page>)>& completePageFn,
                                 const bool embeddedStyle, const std::string& contentBase,
                                 const std::string& imageBasePath, const uint8_t imageRendering = 0,
                                 std::string_view tocAnchorPool = {},
                                 const std::function<void(int)>& progressFn = nullptr,
                                 const CssParser* cssParser = nullptr, EpubImageManifest* imageManifest = nullptr)

      : epub(epub),
        renderer(renderer),
        completePageFn(completePageFn),
        progressFn(progressFn),
        fontId(fontId),
        lineCompression(lineCompression),
        extraParagraphSpacing(extraParagraphSpacing),
        paragraphAlignment(paragraphAlignment),
        viewportWidth(viewportWidth),
        viewportHeight(viewportHeight),
        hyphenationEnabled(hyphenationEnabled),
        fontSizeNormalization(fontSizeNormalization),
        cssParser(cssParser),
        imageManifest(imageManifest),
        embeddedStyle(embeddedStyle),
        imageRendering(imageRendering),
        contentBase(contentBase),
        imageBasePath(imageBasePath),
        tocAnchorPool(tocAnchorPool),
        bionicReadingEnabled(bionicReadingEnabled) {}

  ~ChapterHtmlSlimParser() override;

  // Streaming parse lifecycle. Caller flow:
  //   parser.setup(totalInflatedSize);
  //   epub->readItemContentsToStream(href, parser, ...);
  //   parser.finalize();
  // Returns false from setup() when the heap has no room for the SAX parser or the first
  // text block; check streamSucceeded() after finalize() to detect a parse error mid-stream.
  bool setup(size_t totalInflatedSize);
  bool finalize();
  [[nodiscard]] bool streamSucceeded() const { return !streamFailed && !parseError_; }
  // The parse stopped where another build need not: the heap refused it something, the card did not read on, or what an
  // arena build keeps in its block was in the way, which a build on the heap does not have. False for the stops that
  // come at the same place every time, and they are the ones named here: an error in the markup (parseError_) and the
  // page limit. Any other counts as one that may pass, or a chapter that can be had whole stays cut for good.
  [[nodiscard]] bool anotherBuildCanGoOn() const {
    return streamFailed && (capOverflowFlags_ & kCapPagesPerSection) == 0;
  }
  // True when at least one image was dropped to alt text because the heap gate refused its
  // header read, or dropped because the heap could not hold its page element — a transient
  // condition, unlike an unreadable or unsupported image. The pages are usable but incomplete,
  // and the caller must not keep them: see the latch site in startElement's image branch and
  // noteImageDroppedForHeap().
  [[nodiscard]] bool imageHeaderDegraded() const { return imageHeaderSkippedForHeap; }
  // True when for want of memory at least one table row was emitted as paragraphs instead of a grid, or a table was
  // cut in two, went on without its repeated header or has columns that were not measured, or when a card error left
  // columns measured by a part of their rows. Latched into
  // the section status byte so the reader can rebuild the chapter once when memory allows, instead of keeping the
  // demoted layout for good (memory audit 2026-09, F3/R3).
  [[nodiscard]] bool tableRowDegraded() const { return tableRowDegradedAny_; }
  // True when a shaped-script run was laid out unshaped (no memory for it, or the font could not shape it).
  // Latched into the section status byte; the reader rebuilds once, as for tableRowDegraded().
  [[nodiscard]] bool shapingDegraded() const { return shapingDegradedAny_; }
  // The word cache's counters, and the tail it was armed with (0: never armed), for the build's log line.
  [[nodiscard]] const WordShapeCache::Stats& wordCacheStats() const { return wordCache_.stats(); }
  [[nodiscard]] size_t wordCacheBytes() const { return wordCache_.bytes(); }
  enum CapOverflow : uint8_t {
    kCapFootnotesPerPage = 1u << 0,   // Page::MAX_FOOTNOTES_PER_PAGE, or no heap to grow them: links dropped
    kCapAnchorsPerChapter = 1u << 1,  // MAX_ANCHORS_PER_CHAPTER: ids dropped
    kCapPageElements = 1u << 2,       // Page::MAX_ELEMENTS: a page's tail elements not written
    kCapPageLabels = 1u << 3,         // 65535 printed-page labels, or a card that refused one: labels dropped
    kCapFootnoteHref = 1u << 4,       // FOOTNOTE_HREF_LEN: a link too long to navigate, kept as text
    kCapSaxDepth = 1u << 5,           // SaxParser kMaxDepth: nesting flattened past 64
    kCapPagesPerSection = 1u << 6,    // Page::MAX_PAGES_PER_SECTION: parse stopped (truncated cache)
  };
  // Union of the CapOverflow bits this parse hit; 0 when every structure fit.
  [[nodiscard]] uint8_t capOverflowFlags() const { return capOverflowFlags_; }
  void setInlineFootnotePreviews(FootnotePreviews::Lookup* lookup) { inlineFootnotePreviews = lookup; }

  // Print interface — fed by Epub::readItemContentsToStream.
  size_t write(uint8_t) override;
  size_t write(const uint8_t* buffer, size_t size) override;

  ParsedText::LineProcessResult addLineToPage(std::unique_ptr<TextBlock> line, bool lineEndsWithHyphenatedWord,
                                              bool suppressHyphenationRetry, uint32_t lineVisibleOffset,
                                              uint32_t lineNextOffset, uint32_t lineTextEnd, uint32_t lineTokenCount);
  // Mid-build lookup of an anchor this parse has already recorded: the marks' buffered tail is
  // flushed and the file scanned through a read handle. False while the anchor has not been
  // reached, or its text is not laid out yet -- the caller asks again after the next slice. The page
  // may be the one in hand, which is not finished. This is what lets a
  // chapter-list jump (a TOC entry with a fragment) or a link into an unbuilt spine show its page as soon as it exists,
  // instead of waiting for the whole build (device run 14: 7.6 s behind the popup for a heading page that existed after
  // 50 ms).
  bool lookupAnchorInActiveBuild(const std::string& id, uint16_t& page);
  // Whether the chapter will have `page`: it is laid out, or something stands on it. One that has only begun goes when
  // nothing follows, though an id can be recorded there by then (addMark).
  [[nodiscard]] bool hasPage(const int page) const {
    return page < completedPageCount || (currentPage && !currentPage->elements.empty());
  }
  // Before the parse: where it keeps the start of each TOC anchor, one for each in the pool, all kNoTocStart: the place
  // in the chapter's text (PlaceMark::offset), or the page behind kTocStartIsPage.
  static constexpr uint32_t kNoTocStart = UINT32_MAX;
  static constexpr uint32_t kTocStartIsPage = 0x80000000u;
  void setTocStarts(const std::span<uint32_t> starts) { tocStarts_ = starts; }
  // The last of the spine's TOC anchors to start on `page` or before it, by its place among them (the TOC's order).
  // nullopt when none of those recorded so far does.
  std::optional<uint16_t> lastTocAnchorUpTo(uint16_t page) const;
  // Before the parse: whether a TOC anchor starts a page (the default), or is an anchor like any other.
  void setTocAnchorsStartPages(const bool startPages) { tocAnchorsStartPages_ = startPages; }
  // The ids recorded. This is the count the section cache's anchor map is written with.
  uint16_t getAnchorCount() const { return idCount_; }
  // After finalize(): where the text begins that was read and is on no page, the layout having stopped before it.
  // UINT32_MAX when all of it is on one.
  uint32_t textMissingFrom() const { return streamFailed || layoutFailed ? textOnPagesTo_ : UINT32_MAX; }
  uint16_t pageLabelCount() const { return pageLabelCount_; }
  // The card refused a part of the marks: both counts are 0. Whether there were ids among them.
  bool anchorsLost() const { return idsLost_; }
  // Where the marks go while the chapter is laid out, before setup(). The file is there only where hasMarkSpill(), and
  // whole after the parse. Without a path none are recorded.
  //
  // They are read once at the end, in the text's order, so nothing needs them in memory. Held there, the ids alone were
  // the largest allocation of a build that grew with the chapter: an ordinary endnotes document of 549 took 28.7 KB for
  // the whole parse, by way of a 43 KB block while the vector doubled.
  void setMarkSpillPath(std::string path) { markSpillPath_ = std::move(path); }
  bool hasMarkSpill() const { return marksWritten_ > 0 || marksLost_; }
  // The build's arena, when the caller has one worth the space (the borrowed secondary
  // framebuffer): setup() places the SAX parser's ~10 KB state in it instead of the heap. A
  // background build runs with ~46 KB of heap, and this state plus the build's other
  // long-lived buffers left ~16 KB for layout, which fragmented to a low-heap abort mid-chapter
  // (X3 2026-09-25, page 67 of 180).
  //
  // Taken in setup(), i.e. at the start of phase (b), and not here at wiring time: wiring
  // happens before extraction, and 10 KB taken then leaves the region too small for the
  // inflate ring plus its grow buffer on a big chapter, which pushes a 33 KB ring onto the
  // heap (host census: arena high-water 45,872 -> 28,576 with the ring evicted). The state is
  // a plain allocation inside the feed-chunk block's scope, so the section must release that
  // block only after finalize() -- Section::runBuildParse does, and its BuildState tears the
  // parser down before the block (memory audit 2026-09, F2a).
  void setBuildArena(BuildArena* arena) { buildArena_ = arena; }
  // The bytes write() gets, for a table's columns (measureTable); it must outlive the parse. Without it they are even.
  void setSourceAhead(SourceAhead* source) { sourceAhead_ = source; }
  // The section is about to yield this slice of an incremental build: a mid-build page draw
  // may run before the next feed. See ParsedText::releaseLayoutScratch.
  void onSliceYield() {
    if (currentTextBlock) currentTextBlock->releaseLayoutScratch();
    if (!layoutScratch_.inUse) layoutScratch_.release();  // grown by a table cell with no main block to release it
    // The line images' records, once a paragraph has placed them all: a book with none never grew them.
    if (pendingLineImages_.empty()) std::vector<PendingLineImage>().swap(pendingLineImages_);
  }
  // The page `offset` falls on, once a later page starts past it: until then a page still to come may hold it.
  bool lookupVisibleOffsetInActiveBuild(uint32_t offset, uint16_t& page) const;
  // The other way round: where `page` starts. False for a page not laid out yet, or still without its first element.
  bool lookupPageStartInActiveBuild(uint16_t page, uint32_t& offset) const;
  const ParagraphLut& getParagraphLutPerPage() const { return paragraphLutPerPage; }

  // The printed pages of this chapter that the book's page list names, for the caller to open.
  ChapterPageList& pageList() { return pageList_; }

  // Supplies the body font's sibling-size ladder (see FontSizeLadder). Blocks whose
  // effective font size differs from the body resolve to the nearest real font on it.
  void setFontSizeLadder(const FontSizeLadder& ladder) { fontSizeLadder_ = ladder; }
  // Supplies the book's other font families (see BlockFontFamilies); none by default.
  void setFontFamilies(const BlockFontFamilies& families);
  // Supplies the fonts that draw the characters the text's own fonts lack (see BackupFont); none by default. After
  // setFontFamilies(), whose families' words they serve too, and before setup().
  void setBackupFonts(const BackupFontSet& backups);
  // Census mode (BodySize::detect), set before setup(): the parse styles the chapter as a build does and counts its
  // running text into `census` by the size each word would be set at (block size times word size, see
  // countCensusWord), and lays nothing out: no line, no page, no image, no table. A block keeps its first word only,
  // so it is empty or not as in a build, which is what the next block's style depends on (startNewTextBlock's merge).
  void setSizeCensus(BodySize::Census* census) { census_ = census; }
  // For a build, set before setup(): the running text it lays out is also counted into `census`, by the rules of the
  // census above (countCensusWord), for the book's body size while it is not known (BodySize, Section::bodySizeSample).
  void setBuildCensus(BodySize::Census* census) { buildCensus_ = census; }
  // A carried document (HeadingCarry): the body of a spine file that holds only its chapter's heading, fed between this
  // file's <body> start tag and its first content (Section). Its blocks are laid out as this file's, at the top of its
  // first page, and count nothing of this file's source: no visible text (the page LUT's offsets stay this file's own,
  // which KOReader's positions are counted in), no paragraph or list item (the XPath indices), no anchor (a link to
  // one names the other file), no word of the build's body-size sample. Its printed-page labels are kept. Its page
  // breaks are not taken, nor the first one this file asks for before any text of its own: the converter's cut.
  void beginCarried() { carried_ = true; }
  void endCarried();
  // A page of the chapter laid out again without the pages before it (PagePreview), set after setup(): what is fed is
  // the document up to its <body>, the start tags of the elements open at the page's start, and the text from there.
  // The elements are open as they are on the page itself: a paragraph among them goes on, without its indent, its
  // space above or a drop cap; an item without its marker; a frame without its top edge; an ordered list counts on.
  // Offsets are the chapter's. `preview` must outlive the parse.
  void resumeAt(const PagePreview& preview);
  // How the first page ends (PagePreview::end, ::endsAtText, ::hasText). True once something is on the second.
  bool secondPageStart(PagePreview& preview) const;
  // Nothing after the pages laid out so far is wanted: the feed ends here, and finalize() completes the parse.
  void endAfterPages();
  // The size of the book's running text in percent of the reader's (BodySize::read), set before setup(). With
  // font-size normalization on, the book's sizes are taken relative to it, so that text reads at the reader's size;
  // off, or 100, nothing changes. Only the book's own CSS has sizes to take it out of.
  void setBodySizePct(uint8_t pct);
  // The book's typography (TypographyProfile.h), handed to every block the parser lays out; Latin rules by default.
  void setTypography(const TypographyProfile& typography) { typography_ = typography; }
  // The reader's vertical-text request for the book and its page progression, from which the section decides its
  // writing mode at <body> (decideFrame). Off, horizontal, by default. Set before the parse.
  void setVerticalText(const VerticalText request, const PageProgression ppd) {
    verticalRequest_ = request;
    pageProgression_ = ppd;
  }
  // True once the section has been decided vertical-rl: its pages are laid out in the turned frame.
  bool isVertical() const { return vertical_; }
  // Book's style line spacing: a block's CSS line-height sets its pitch, a multiple of `emPx`, never below `floor`
  // (a compression on the font's line height). Off by default, and with a floor of 0.
  void setBookLineHeight(TextScale floor, uint16_t emPx);
  // Widow and orphan control (keepTogetherBreak), on by default. Off, a page fills before a paragraph's lines go
  // over; a heading still keeps with its text. A vertical section ignores it and always fills.
  void setWidowOrphanControl(const bool on) { widowOrphanControl_ = on; }
  // Page Fill (fillPage), off by default. A vertical section ignores it.
  void setPageFill(const bool on) { pageFill_ = on; }
  // Sets code apart, by tag and whether or not the book's style is on: a bar beside a <pre>, in text that keeps its
  // spaces the rows of a wrapped line hung in (ParsedText::setCodeHang), and a frame around the words of a <code>
  // outside a <pre> (TextBlock::AnnotationKind::Frame; not down a column). Off by default.
  void setCodeStyle(const bool on) { codeStyle_ = on; }
  // The reader's Paragraph Indent, a stored ParagraphIndent (ParagraphIndent.h): Book's Style by default. Every page
  // paragraph takes it; a table cell's text keeps Book's Style.
  void setParagraphIndent(const uint8_t indent) { paragraphIndent_ = indent; }
  // The reader's Word Spacing and Character Spacing, for every text of the chapter: none by default.
  void setTextSpacing(const TextSpacing& spacing) { textSpacing_ = spacing; }

 private:
  // Snap a completed block's effective font size (block multiplier, after uniform per-word
  // folding) to the size ladder: sets headingFontId to the chosen real font and reduces
  // fontSizeMultiplier to the residual. Applies the one-aux-font-per-section budget and is
  // idempotent via bs.fontResolved. Must run before the block's first layout so measured
  // widths, line heights and rendering all use the same (fontId, scale) pair. A block in one
  // of the book's other families (fontFamilies_) takes that family's face at its size instead,
  // outside the budget: the body font scaled would not be its family. Its words in other families get their faces
  // at the block's size in their font slots (resolveWordFont).
  void resolveBlockFont(BlockStyle& bs);
  // The face text in `family` (nullptr: the body's) is set in at `size`, a multiple of the body size: fontId 0 is the
  // body font, with the size left over as the residual. What resolveBlockFont does for a block, and for each family of
  // its words.
  FontSizeLadder::Resolved resolveFamilyFont(const BlockFontFamilies::Family* family, TextScale size);
  // Puts the face of font slot `slot` at the block's size into currentTextBlock (see wordFontsSize_).
  void resolveWordFont(uint8_t slot);
  // Puts the backup font at the size of `text`'s block into its slot, when words of `text` are in it. Before every
  // layout pass: the block's style is final then, inherited and folded sizes included.
  void resolveBackupFont(ParsedText& text) const;
  // Effective fontId for a block: its heading font when set, else the body fontId.
  int effectiveFontId(const BlockStyle& bs) const { return bs.headingFontId != 0 ? bs.headingFontId : fontId; }
  // Line height for a block, honoring the taller heading font (residual multiplier on top)
  // or the body-font scale path. Centralizes the layout-time sizing. Defined in the .cpp
  // because it dereferences GfxRenderer, which is only forward-declared here.
  int effectiveLineHeight(const BlockStyle& bs) const;
  // See pageBlock_. wireTextBlock hands currentTextBlock the arena and the hook;
  // wireParagraphLines does the same for any text laid out as a paragraph of the page.
  void wireTextBlock();
  void wireParagraphLines(ParsedText& text);
  // What the reader's settings and the section give any text, and what they give only text set as paragraphs of the
  // page: a grid's cell is narrow and is not hyphenated. A setting that text takes is handed over here, in one of the
  // two, and never where a block or a cell is made: table text went without hyphenation because it was.
  void setUpText(ParsedText& text);
  void setUpPageText(ParsedText& text) const;
  // The table cell's text whose lines are being placed on the page (layOutCellText), else null.
  const ParsedText* cellBeingPlaced_ = nullptr;
  // The text whose lines are being placed: it knows where a line sits in its paragraph. Its style is always the
  // current block's.
  const ParsedText* textBeingPlaced() const { return cellBeingPlaced_ ? cellBeingPlaced_ : currentTextBlock.get(); }
  // What the line arena must still have free after a line's TextBlock object for the object to go there beside its
  // bytes, and, once an object of the page is there, after the line bytes too (memory-and-parsing 9b,
  // TextBlock::ArenaRoom): the image walk's largest stage (EpubImageManifest::kWalkArenaReserve) whenever the build has
  // an image manifest and a C3-sized region, else nothing. The one place the rule lives.
  size_t lineObjectKeepFree() const;
  // lineRoom_ with its keepFree set from lineObjectKeepFree(), for a ParsedText laid out on the page.
  TextBlock::ArenaRoom* lineRoom();
  void beforeLineHook(uint8_t maxSizePct, bool annotated);
  // Widow/orphan control and keep-with-next (CSS defaults: orphans 2, widows 2), decided before
  // each line of textBeingPlaced() is placed: true when the page should end before a line that
  // still fits. A placed line is never moved, so the decision looks ahead instead. `nextLine`
  // asks the same for the line after the one about to be placed.
  bool keepTogetherBreak(int lineHeight, bool nextLine = false) const;
  // The same for a paragraph that is laid out in parts (ParsedText::setHoldsLineBack): true when the part's last line
  // would take the last room on the page. The line after it, kept for the next part, is then alone on the next page if
  // the paragraph ends with it.
  bool holdsLineBack(size_t keptTokens) const;
  const std::function<bool(size_t)> holdsLineBackHook_ = [this](const size_t kept) { return holdsLineBack(kept); };
  // The reader's "Avoid Widows & Orphans" (setWidowOrphanControl). Off, only headings end a page early. A vertical
  // section ignores it.
  bool widowOrphanControl_ = true;
  // Page Fill (setPageFill). Where a full page's lines end above the text area's foot, the space left goes between
  // them, so that pages end at the same height. No line changes its page or its place along the line.
  //
  // Space goes only above a line of the page's text that follows another one with nothing between (TextBlock::
  // setStretchAbove, set as the line is placed): a picture, a rule, a table, a frame, and a float or drop cap with the
  // lines beside it, each move as one piece with the line above. All such gaps grow alike, by at most an eighth of a
  // body line each; a page that would need more is left as it is, as are those that end for another reason (PageEnd).
  // The idea is CrossInk's "Auto-fit Line Spacing" (Julia Nguyen, @uxjulia, c1e08114).
  void fillPage();
  bool pageFill_ = false;
  bool lineIsLast_ = false;  // what was placed last on the page is a line of its text
  int16_t linesEnd_ = 0;     // where the lowest of them ends, by its advance, or a drop cap beside them
  // The foot of the page's content: of `linesEnd`, its lines', and of everything else on it.
  int contentEnd(int linesEnd) const;
  bool codeStyle_ = false;  // see setCodeStyle
  // See setParagraphIndent.
  uint8_t paragraphIndent_ = static_cast<uint8_t>(ParagraphIndent::FromBook);
  TextSpacing textSpacing_;  // see setTextSpacing
  static constexpr int kOrphans = 2;
  static constexpr int kWidows = 2;
  static constexpr int kKeepWithNextLines = 2;  // body lines a heading keeps room for below it
  // Lines of the paragraph being laid out already on the current page.
  uint16_t paragraphLinesOnPage_ = 0;
  void ensurePageBlock();
  void releasePageBlock();
  // Destroys everything that holds lines laid out in the page block -- the open page and a table's packed rows -- on
  // the paths that end a parse early (finalize(), the destructor). They must go before releasePageBlock() rewinds the
  // block: the lines' bytes live there.
  void dropLaidOutLines();
};
