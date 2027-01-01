#include "ChapterXPathForwardMapper.h"

#include <Logging.h>
#include <SaxParser/SaxParser.h>

#include <algorithm>
#include <optional>
#include <string>

#include "ChapterXPathIndexerInternal.h"
#include "ChapterXPathIndexerState.h"

namespace ChapterXPathIndexerInternal {

// Forward mapper: the XPath of the text at a visible-byte offset.
//
// Where the cursor lands in text that is a direct child of a BLOCK element (isBlockTag: p, li,
// headings, div, td, ...; not table/thead/tbody/tfoot/tr, which keep no text in crengine, see
// allowsTextChildren) the result is .../block[K]/text()[N].M: N the text node within the
// block, M the codepoint within the node. That is the shape KOReader emits itself, and the shape
// our reverse mapper resolves at its text-node-exact tier. Inline elements (em, span, a, ...) are
// named through: .../p[K]/span[1]/text()[N].M (kTextPointsInsideInlineElements). The element path
// remains only where allowsTextChildren is false (stray text in table rows) and for a formula
// (<math>), which is named and nothing inside it. The result is set only
// in onCharData, so the push never names an image: an image-led page names the first text after
// it, and a page starting at the chapter's total gets the end of the last text node (second pass
// in findXPathForVisibleOffsetInternal).
//
// N and M count crengine's DOM, not our SAX stream (koreader/crengine, crengine/src/lvtinydom.cpp
// and lvxml.cpp, read 2026-10-06). StackState::readText/closeTextRun keep one counter for both
// mappers:
//   R1 ldomElementWriter::onText: the first whitespace-only text run of a non-pre block element
//      (no child yet) is dropped at parse time; <p>\n  <em>x</em> rest</p> has one text node.
//   R2 PreProcessXmlString (non-pre): CR, LF and TAB become spaces and a run of spaces is stored
//      as ONE space (the first, even at node start; nothing is trimmed). M indexes this stored
//      text in codepoints: <p>Hello\n      world</p> stores "Hello world", w at M=6.
//   R3 ldomNode::removeStandaloneWhitespaceTextChildrenInMixedContent: in an element with block
//      children AND inline content, a whitespace-only text node is deleted unless it sits between
//      two inline-ish siblings (an inline element or a text node). Several in a row (R6, R8) share
//      their siblings.
//   R4 createXPointerV1/V2: a text()[N] that does not exist is a null XPointer, and
//      LVDocView::getBookmarkPage(null) is page 0: one node too many sends KOReader to the book's
//      first page.
//   R5 <pre> (TXTFLG_PRE, inherited by descendants): R1 and R2 do not apply; text is stored raw.
//      (Accepted gap) but for a tab, which becomes the spaces up to the next eighth column, and a
//      newline right behind <pre>, which is left out.
//   R6 LVXMLParser::Parse hands the text on at a comment, and at both ends of a CDATA section: what
//      follows is the next text node, and a whitespace-only piece is judged by R1 and R3 on its own.
//      A processing instruction (<?pagebreak n?>) is an empty inline child element besides.
//      CrossPoint PR #4897 by Uri Tauber (@Uri-Tauber) ends a text node at these as well.
//   R7 (accepted gap) crengine decides block-ness and pre from computed CSS (isBlockNode,
//      white_space >= pre-line); we decide from tag names (isBlockTag, <pre>). span{display:block},
//      div{display:inline} or white-space: pre-wrap over pretty-printed whitespace can shift N or M.
//   R8 LVXMLParser::ReadText (TEXT_SPLIT_SIZE; read 2027-01-01): a text is handed on as soon as 8192
//      characters of its source are read, cut behind the last space, CR or LF among them, or after all
//      8192 where there is none. What is left begins the next text node, whose spaces collapse on their
//      own. A reference counts with all its characters ("&#8217;" is 7) and a "\r\n" with both. So a
//      long paragraph is several text nodes, and an M that counts on past the end of the first is a
//      null XPointer as well (R4).
// Whitespace for R1-R3 is crengine's IsEmptySpace set: space, CR, LF, TAB. NBSP is a character.
//
// The fraction path (no page offset) keeps the form it had before: the element path, so the
// paragraph rather than a character in it, since its target is a byte fraction of the chapter and
// not a page's start. Only text directly in <body>, which has no element of its own to name, gets
// a text point there (1.42's rule).
namespace {

// Text points for text directly inside an inline element (span, em, a, ...), named through the
// inline elements: /p[K]/span[1]/text()[N].M. On: release 1.43 emitted these and KOReader landed
// on wrong pages, which was the text-node numbering and codepoint counting that 5b corrected to
// follow crengine's DOM. A live KOReader then resolved such a point (2026-10-06, probe
// /body/DocFragment[10]/body/p[18]/i[1]/text()[1].39 landed on the page holding its target).
// The constant stays as the one-line way back to element paths inside inline elements.
constexpr bool kTextPointsInsideInlineElements = true;

struct ForwardState : StackState {
  int spineIndex;
  size_t targetOffset;
  // The fraction path's target can equal the chapter's total (intra 1.0) and must name the text
  // that ENDS there; a page's start is a byte of text and must name the codepoint that HOLDS it.
  bool inclusive = true;
  // Which text is named to the character: in any block element (a page's start), or only directly
  // in <body> (the fraction path; see the header comment).
  bool textPointsInBlocks = false;
  std::string result;
  bool found = false;
  // The text point, until it is settled: crengine may still cut its node before that word (R8). 0: none.
  int pointNode = 0;
  uint32_t pointCodepoint = 0;
  SaxParser* saxParser = nullptr;

  ForwardState(const int spineIndex, const size_t targetOffset) : spineIndex(spineIndex), targetOffset(targetOffset) {}

  void onStartElement(const char* rawName) {
    settlePoint();
    pushElement(rawName);
  }
  void onEndElement() {
    settlePoint();
    popElement();
  }

  void onBreak(const bool instruction) {
    settlePoint();
    breakText(instruction);
  }

  void onCharData(const char* s, const int len) {
    readText(*this, s, len);
    // No cut comes before a blank that is read.
    if (pointNode > 0 && text.storedToBlank > pointCodepoint) settlePoint();
  }

  // StackState::readText() calls these three.
  void onTextNode(int) {}

  void onCodepoint(const uint32_t visible) {
    if (found || visible == 0) return;
    const size_t behind = totalTextBytes + visible;
    if (inclusive ? behind < targetOffset : behind <= targetOffset) return;
    found = true;
    // The tree inside a formula is crengine's own (mathml.cpp: <mfenced> becomes brackets around a new row), and not
    // that of the chapter: the formula is as near as a path can say.
    if (const size_t formula = formulaDepth(); formula > 0) {
      result = xpathOfDepth(spineIndex, formula);
      if (saxParser) saxParser->stop();
      return;
    }
    result = currentXPath(spineIndex);
    const std::string& parent = stack.back().tag;
    const bool named = textPointsInBlocks ? kTextPointsInsideInlineElements || isBlockTag(parent) : parent == "body";
    if (named && allowsTextChildren(parent)) {
      pointNode = stack.back().textNodeCount;
      pointCodepoint = text.stored + (behind == targetOffset ? 1 : 0);
    } else if (saxParser) {
      saxParser->stop();
    }
  }

  void onTextCut() {
    if (pointNode == 0) return;
    // The very end of the node is a place in it, where nothing is left for the next.
    const uint32_t cut = text.storedToBlank;
    if (pointCodepoint > cut || (pointCodepoint == cut && text.stored > cut)) {
      pointNode++;
      pointCodepoint -= cut;
    }
    settlePoint();
  }

  // The point's text node is known to hold it. Also to be called once the chapter is read: nothing follows its text.
  void settlePoint() {
    if (pointNode == 0) return;
    result += "/text()[" + std::to_string(pointNode) + "]." + std::to_string(pointCodepoint);
    pointNode = 0;
    if (saxParser) saxParser->stop();
  }
};

// The chapter counted last, for the next sync from the same one. A table of all of them kept about 150 bytes a chapter
// until another book was synced.
struct CountedChapter {
  std::string cachePath;
  int spineIndex = -1;
  size_t textBytes = 0;
};
CountedChapter lastCounted;

std::optional<size_t> getTotalTextBytesCached(const std::shared_ptr<Epub>& epub, const int spineIndex) {
  const bool known = epub && spineIndex >= 0 && spineIndex < epub->getSpineItemsCount();
  if (known && lastCounted.spineIndex == spineIndex && lastCounted.cachePath == epub->getCachePath()) {
    return lastCounted.textBytes;
  }

  // A failed read is not kept: it may be transient (heap, SD), and the next call should retry.
  const auto totalTextBytes = countTotalTextBytes(epub, spineIndex);
  if (known && totalTextBytes) lastCounted = {epub->getCachePath(), spineIndex, *totalTextBytes};
  return totalTextBytes;
}

}  // namespace

std::optional<ProgressPpb> shareOfVisibleOffsetInternal(const std::shared_ptr<Epub>& epub, const int spineIndex,
                                                        const uint32_t visibleOffset) {
  const auto counted = getTotalTextBytesCached(epub, spineIndex);
  if (!counted || *counted == 0) return std::nullopt;
  return ProgressPpb::of(visibleOffset, static_cast<int64_t>(*counted));
}

std::string findXPathForProgressInternal(const std::shared_ptr<Epub>& epub, const int spineIndex,
                                         const ProgressPpb intraSpineProgress) {
  const auto counted = getTotalTextBytesCached(epub, spineIndex);
  if (!counted) {
    return "";
  }
  const size_t totalTextBytes = *counted;
  if (totalTextBytes == 0) {
    const std::string base = "/body/DocFragment[" + std::to_string(spineIndex + 1) + "]/body";
    LOG_DBG("KOX", "Forward: spine=%d no text, returning base xpath", spineIndex);
    return base;
  }

  const size_t targetOffset = intraSpineProgress.partOf(static_cast<uint32_t>(totalTextBytes));

  ForwardState state(spineIndex, targetOffset);
  state.inclusive = true;
  SaxParser saxParser;
  if (!saxParser.init(&state, parserStartCb<ForwardState>, parserEndCb<ForwardState>, parserCharCb<ForwardState>,
                      parserDefaultCb<ForwardState>, /*htmlVoidTagRepair=*/true, SaxParser::Profile::Lean)) {
    return "";
  }

  state.saxParser = &saxParser;
  saxParser.reportSource(parserReferenceCb<ForwardState>, parserBreakCb<ForwardState>);
  streamSpine(epub, spineIndex, saxParser);
  state.settlePoint();

  if (state.result.empty()) {
    state.result = "/body/DocFragment[" + std::to_string(spineIndex + 1) + "]/body";
  }

  LOG_DBG("KOX", "Forward: spine=%d progress=%lu ppb target=%zu/%zu -> %s", spineIndex,
          static_cast<unsigned long>(intraSpineProgress.ppb()), targetOffset, totalTextBytes, state.result.c_str());
  return state.result;
}

namespace {

// One streamed pass of the offset path. `inclusive` names the text that ENDS at the target
// instead of the one that contains it. `atChapterEnd` reports a pass that found nothing because
// the target is the chapter's own total: the parse completed and counted exactly that many bytes.
std::string visibleOffsetPass(const std::shared_ptr<Epub>& epub, const int spineIndex, const uint32_t visibleOffset,
                              const bool inclusive, bool& atChapterEnd, BuildArena* const scratch) {
  atChapterEnd = false;
  ForwardState state(spineIndex, visibleOffset);
  state.inclusive = inclusive;
  state.textPointsInBlocks = true;
  const PassScratch pass(scratch);
  SaxParser saxParser;
  pass.placeState(saxParser);
  if (!saxParser.init(&state, parserStartCb<ForwardState>, parserEndCb<ForwardState>, parserCharCb<ForwardState>,
                      parserDefaultCb<ForwardState>, /*htmlVoidTagRepair=*/true, SaxParser::Profile::Lean)) {
    return "";
  }
  state.saxParser = &saxParser;
  saxParser.reportSource(parserReferenceCb<ForwardState>, parserBreakCb<ForwardState>);
  const bool completed = streamSpine(epub, spineIndex, saxParser, pass.arena());
  state.settlePoint();
  atChapterEnd = completed && state.result.empty() && state.totalTextBytes == visibleOffset;
  return state.result;
}

}  // namespace

std::string findXPathForVisibleOffsetInternal(const std::shared_ptr<Epub>& epub, const int spineIndex,
                                              const uint32_t visibleOffset, BuildArena* const scratch) {
  bool atChapterEnd = false;
  std::string result = visibleOffsetPass(epub, spineIndex, visibleOffset, /*inclusive=*/false, atChapterEnd, scratch);
  // A page that starts at the chapter's total (a last page holding only an image or spacing) has no
  // text at or after its start, and the fraction fallback would land early. Name the end of the
  // last text node instead: the inclusive pass picks the codepoint that ends there and names the
  // place behind it. The passes run one after the other, never together.
  if (result.empty() && atChapterEnd && visibleOffset > 0) {
    bool unused = false;
    result = visibleOffsetPass(epub, spineIndex, visibleOffset, /*inclusive=*/true, unused, scratch);
  }
  LOG_DBG("KOX", "Forward: spine=%d offset=%u -> %s", spineIndex, visibleOffset,
          result.empty() ? "(not found)" : result.c_str());
  return result;
}

}  // namespace ChapterXPathIndexerInternal
