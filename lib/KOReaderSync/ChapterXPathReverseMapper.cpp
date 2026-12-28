#include "ChapterXPathReverseMapper.h"

#include <Logging.h>
#include <SaxParser/SaxParser.h>

#include <algorithm>
#include <cstdlib>
#include <string>

#include "ChapterXPathIndexerInternal.h"
#include "ChapterXPathIndexerState.h"

namespace ChapterXPathIndexerInternal {

namespace {

// Reverse mapper: translate KOReader XPath to intra-spine progress.
// Matching preference order is strict and deterministic:
//   exact > named element > exact-no-index > ancestor > ancestor-no-index.
// The named element is the one a /text()[N].M target is in, for when it has no such text here: KOReader may count its
// text nodes otherwise. It is no exact match: the text can be far behind the start of a long element.
// For /text()[N].M, N and M count crengine's DOM: N the text node as crengine keeps them, M the
// codepoint in the text as crengine stores it, whitespace runs collapsed (rules R1-R5 in
// ChapterXPathForwardMapper.cpp; StackState counts them for both mappers). M is converted back
// to internal visible-byte progress.

enum class MatchTier : int {
  NONE = 0,
  ANCESTOR_NO_IDX = 1,
  ANCESTOR = 2,
  EXACT_NO_IDX = 3,
  NAMED_ELEMENT = 4,
  EXACT = 5,
};

struct ReverseState : StackState {
  int spineIndex;
  std::string targetNorm;
  std::string targetNoIndex;
  std::string targetTag;  // of targetNorm's deepest element

  int targetTextNodeIndex = 0;
  int targetCharOffset = 0;

  // Running <li> count at any depth. Mirrors xpathListItemIndex in ChapterHtmlSlimParser
  // so the index captured at match time can be used as a key into the section's li LUT.
  int liCount = 0;
  // True when the deepest element of targetNorm is /li[N]. Only then is bestLiIndex
  // meaningful — for <p>-anchored targets we use the existing paragraph index path.
  bool targetEndsInLi = false;

  MatchTier bestTier = MatchTier::NONE;
  int bestDepth = -1;
  size_t bestOffset = 0;
  bool bestExact = false;
  // The best match is a /text()[N].M point matched to the codepoint. Only then is bestOffset a
  // position: an element match sits at the element's first direct text, or at its END tag when it
  // has none (<p><span>text</span></p>).
  bool bestIsTextPoint = false;
  // The text-node match was at its chunk's END. The next chunk of the same node starts at the same
  // codepoint and takes over: if it opens with the tail of a codepoint the SAX buffer's flush
  // split, only that chunk knows the visible bytes before the target.
  bool bestExactAtChunkEnd = false;
  const char* bestTierName = nullptr;
  // Snapshot of liCount at the moment the best match was captured. The reverse
  // mapper surfaces this so the runtime can call Section::getPageForListItemIndex()
  // and snap a list-item XPath to the precise page on download.
  int bestLiIndex = 0;

  ReverseState(const int spineIndex, const std::string& xpath) : spineIndex(spineIndex) {
    // Parse optional text-node suffix before normalizing for element matching.
    // KOReader emits two shapes that both land here:
    //   /text()[N].M  — explicit 1-based text-node index + codepoint offset
    //   /text().M     — implicit first text-node (N=1) + codepoint offset
    std::string raw = xpath;
    for (char& c : raw) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::string tnPat = "/text()";
    const size_t tnPos = raw.rfind(tnPat);
    if (tnPos != std::string::npos) {
      size_t cursor = tnPos + tnPat.size();
      int nodeIdx = 1;
      bool valid = true;
      if (cursor < raw.size() && raw[cursor] == '[') {
        cursor++;
        size_t numEnd = cursor;
        while (numEnd < raw.size() && std::isdigit(static_cast<unsigned char>(raw[numEnd]))) {
          numEnd++;
        }
        if (numEnd > cursor && numEnd < raw.size() && raw[numEnd] == ']') {
          nodeIdx = static_cast<int>(std::strtol(raw.substr(cursor, numEnd - cursor).c_str(), nullptr, 10));
          cursor = numEnd + 1;
        } else {
          valid = false;
        }
      }
      if (valid && nodeIdx >= 1) {
        targetTextNodeIndex = nodeIdx;
        if (cursor < raw.size() && raw[cursor] == '.') {
          cursor++;
          size_t charEnd = cursor;
          while (charEnd < raw.size() && std::isdigit(static_cast<unsigned char>(raw[charEnd]))) {
            charEnd++;
          }
          if (charEnd > cursor) {
            const long charOff = std::strtol(raw.substr(cursor, charEnd - cursor).c_str(), nullptr, 10);
            if (charOff >= 0) {
              targetCharOffset = static_cast<int>(charOff);
            }
          }
        }
      }
    }
    targetNorm = normalizeXPath(xpath);
    targetNoIndex = removeIndices(targetNorm);

    // normalizeXPath has already stripped any /text() and /text()[N].M suffix and lower-cased the tag names.
    const size_t lastSlash = targetNorm.rfind('/');
    if (lastSlash != std::string::npos) {
      targetTag = targetNorm.substr(lastSlash + 1, targetNorm.find('[', lastSlash) - lastSlash - 1);
      targetEndsInLi = targetTag == "li";
    }
  }

  void onStartElement(const char* rawName) {
    pushElement(rawName);
    // Increment after pushElement so stack.back().tag is already lowercased and
    // matches the parser-side counter, which also fires on startElement.
    if (!stack.empty() && stack.back().tag == "li") {
      liCount++;
    }
    noteNamedElement();
  }

  // Noted at its start tag and not at its first text: that may all be in child elements, and then the element is not
  // looked at again before its end tag.
  void noteNamedElement() {
    if (targetTextNodeIndex <= 0 || bestTier >= MatchTier::NAMED_ELEMENT || stack.empty() ||
        stack.back().tag != targetTag) {
      return;
    }
    const std::string xpath = normalizeXPath(currentXPath(spineIndex));
    if (xpath == targetNorm) tryUpdate(MatchTier::NAMED_ELEMENT, pathDepth(xpath), "named-element", false);
  }

  void onEndElement() {
    // Empty/textless elements can still be a valid anchor location.
    if (!stack.empty() && !stack.back().hasText) {
      checkMatch();
    }
    popElement();
  }

  void onCharData(const char* text, const int len) {
    if (shouldSkipText(len) || stack.empty()) {
      return;
    }
    const TextRun run = onTextChunk(text, len);  // every chunk, before any early return
    const size_t visible = countVisibleBytes(text, len);

    if (targetTextNodeIndex > 0 && run.counts) {
      const std::string xpath = normalizeXPath(currentXPath(spineIndex));
      if (xpath == targetNorm) {
        stack.back().hasText = true;
        const size_t charOff = static_cast<size_t>(targetCharOffset);
        const bool continuesEndMatch = bestExactAtChunkEnd && charOff == run.codepointsBefore;
        if (run.nodeIndex == targetTextNodeIndex && (bestTier < MatchTier::EXACT || continuesEndMatch)) {
          bool carry = run.spaceBefore;
          const size_t codepoints = collapsedCodepoints(text, len, preDepth == 0, carry);
          if (charOff >= run.codepointsBefore && charOff <= run.codepointsBefore + codepoints) {
            bestExactAtChunkEnd = charOff == run.codepointsBefore + codepoints;
            const size_t pos =
                totalTextBytes + visibleBytesBeforeCollapsedCodepoint(text, len, charOff - run.codepointsBefore,
                                                                      preDepth == 0, run.spaceBefore);
            bestTier = MatchTier::EXACT;
            bestDepth = pathDepth(xpath);
            bestOffset = pos;
            bestExact = true;
            bestIsTextPoint = true;
            bestTierName = "text-node-exact";
            bestLiIndex = liCount;
          }
        }
        totalTextBytes += visible;
        return;
      }
    }

    if (visible == 0) {
      return;
    }
    if (!stack.empty() && !stack.back().hasText) {
      stack.back().hasText = true;
      checkMatch();
    }

    totalTextBytes += visible;
  }

  void checkMatch() {
    const std::string xpath = normalizeXPath(currentXPath(spineIndex));
    const int depth = pathDepth(xpath);

    if (xpath == targetNorm) {
      // The element of a /text()[N].M target is noted at its start (noteNamedElement()).
      if (targetTextNodeIndex <= 0) tryUpdate(MatchTier::EXACT, depth, "exact", true);
      return;
    }
    if (isAncestorPath(xpath, targetNorm)) {
      tryUpdate(MatchTier::ANCESTOR, depth, "ancestor", false);
      return;
    }

    const std::string xpathNoIdx = removeIndices(xpath);
    if (xpathNoIdx == targetNoIndex) {
      tryUpdate(MatchTier::EXACT_NO_IDX, depth, "index-insensitive", false);
    } else if (isAncestorPath(xpathNoIdx, targetNoIndex)) {
      tryUpdate(MatchTier::ANCESTOR_NO_IDX, depth, "index-insensitive-ancestor", false);
    }
  }

  void tryUpdate(const MatchTier tier, const int depth, const char* tierName, const bool isExact) {
    if (tier > bestTier || (tier == bestTier && depth > bestDepth)) {
      bestTier = tier;
      bestDepth = depth;
      bestOffset = totalTextBytes;
      bestExact = isExact;
      bestIsTextPoint = false;
      bestTierName = tierName;
      bestLiIndex = liCount;
    }
  }
};

}  // namespace

bool findProgressForXPathInternal(const std::shared_ptr<Epub>& epub, const int spineIndex, const std::string& xpath,
                                  ProgressPpb& outIntraSpineProgress, bool& outExactMatch, uint16_t* outListItemIndex,
                                  uint32_t* outVisibleOffset, bool* outIsTextPoint, BuildArena* const scratch,
                                  bool* outSearched) {
  outIntraSpineProgress = ProgressPpb();
  outExactMatch = false;
  if (outListItemIndex) {
    *outListItemIndex = 0;
  }
  if (outVisibleOffset) {
    *outVisibleOffset = 0;
  }
  if (outIsTextPoint) {
    *outIsTextPoint = false;
  }
  if (outSearched) {
    *outSearched = false;
  }

  if (xpath.empty()) {
    return false;
  }

  ReverseState state(spineIndex, xpath);
  const PassScratch pass(scratch);
  SaxParser saxParser;
  pass.placeState(saxParser);
  if (!saxParser.init(&state, parserStartCb<ReverseState>, parserEndCb<ReverseState>, parserCharCb<ReverseState>,
                      parserDefaultCb<ReverseState>, /*htmlVoidTagRepair=*/true, SaxParser::Profile::Lean)) {
    return false;
  }

  const bool parseOk = streamSpine(epub, spineIndex, saxParser, pass.arena());

  if (!parseOk) {
    LOG_ERR("KOX", "XPath parse failed for spine=%d at line %d: %s", spineIndex, saxParser.errorLine(),
            saxParser.errorString());
  }
  if (outSearched) *outSearched = parseOk;

  if (!parseOk || state.bestTier == MatchTier::NONE) {
    LOG_DBG("KOX", "Reverse: spine=%d no match for '%s'", spineIndex, xpath.c_str());
    return false;
  }

  outExactMatch = state.bestExact;
  if (outVisibleOffset) {
    *outVisibleOffset = static_cast<uint32_t>(state.bestOffset);
  }
  if (outIsTextPoint) {
    *outIsTextPoint = state.bestIsTextPoint;
  }
  outIntraSpineProgress = ProgressPpb::of(state.bestOffset, state.totalTextBytes);  // 0 for a chapter without text

  // Only surface the li index when the target was actually <li>-anchored AND we
  // captured a count > 0. NO_IDX fallback tiers can match the wrong <li> sibling,
  // so restrict to tiers that imply we were inside the target element itself.
  if (outListItemIndex && state.targetEndsInLi && state.bestLiIndex > 0 &&
      (state.bestTier == MatchTier::EXACT || state.bestTier == MatchTier::NAMED_ELEMENT ||
       state.bestTier == MatchTier::ANCESTOR) &&
      state.bestLiIndex <= UINT16_MAX) {
    *outListItemIndex = static_cast<uint16_t>(state.bestLiIndex);
  }

  if (state.targetTextNodeIndex > 0) {
    LOG_DBG("KOX", "Reverse: spine=%d %s match textNode=%d char=%d offset=%zu/%zu -> progress=%lu ppb li=%d for '%s'",
            spineIndex, state.bestTierName, state.targetTextNodeIndex, state.targetCharOffset, state.bestOffset,
            state.totalTextBytes, static_cast<unsigned long>(outIntraSpineProgress.ppb()), state.bestLiIndex,
            xpath.c_str());
  } else {
    LOG_DBG("KOX", "Reverse: spine=%d %s match offset=%zu/%zu -> progress=%lu ppb li=%d for '%s'", spineIndex,
            state.bestTierName, state.bestOffset, state.totalTextBytes,
            static_cast<unsigned long>(outIntraSpineProgress.ppb()), state.bestLiIndex, xpath.c_str());
  }
  return true;
}

}  // namespace ChapterXPathIndexerInternal
