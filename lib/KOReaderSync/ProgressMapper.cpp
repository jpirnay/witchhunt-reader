#include "ProgressMapper.h"

#include <Logging.h>

#include <algorithm>
#include <cctype>
#include <limits>
#include <string_view>

#include "ChapterXPathIndexer.h"

namespace {
bool resolveFromPercentage(const std::shared_ptr<Epub>& epub, const std::optional<ProgressPpb> percentage,
                           const int spineCount, int& outSpineIndex, ProgressPpb& outIntraSpineProgress) {
  if (!percentage || !epub || spineCount <= 0) {
    return false;
  }

  const size_t bookSize = epub->getBookSize();
  if (bookSize == 0) {
    return false;
  }

  const size_t targetBytes = percentage->partOf(static_cast<uint32_t>(bookSize));

  outSpineIndex = spineCount - 1;
  for (int i = 0; i < spineCount; i++) {
    const size_t cumulativeSize = epub->getCumulativeSpineItemSize(i);
    if (cumulativeSize >= targetBytes) {
      outSpineIndex = i;
      break;
    }
  }

  outIntraSpineProgress = ProgressPpb();
  const size_t prevCumSize = (outSpineIndex > 0) ? epub->getCumulativeSpineItemSize(outSpineIndex - 1) : 0;
  const size_t currentCumSize = epub->getCumulativeSpineItemSize(outSpineIndex);
  const size_t spineSize = currentCumSize - prevCumSize;
  if (spineSize > 0) {
    const size_t bytesIntoSpine = (targetBytes > prevCumSize) ? (targetBytes - prevCumSize) : 0;
    outIntraSpineProgress = ProgressPpb::of(bytesIntoSpine, spineSize);
  }

  return true;
}

// Compute intra-spine progress from KOReader's book percentage, assuming the target
// spine is known. This is the constrained version of resolveFromPercentage that
// honors an XPath-derived spine index even when the heavy XPath resolver couldn't
// run (typically because heap was too fragmented to inflate the chapter at sync time).
//
// The math is identical to the per-spine portion of resolveFromPercentage. Returns 0
// when the percentage maps to bytes before the spine's start (the position lives
// inside the spine by assumption, so clamp to 0) and 1 when it overshoots the end.
ProgressPpb intraSpineFromPercentage(const std::shared_ptr<Epub>& epub, const int spineIndex,
                                     const std::optional<ProgressPpb> percentage) {
  if (!epub || spineIndex < 0 || spineIndex >= epub->getSpineItemsCount() || !percentage) {
    return ProgressPpb();
  }
  const size_t bookSize = epub->getBookSize();
  if (bookSize == 0) {
    return ProgressPpb();
  }
  const size_t targetBytes = percentage->partOf(static_cast<uint32_t>(bookSize));
  const size_t prevCumSize = (spineIndex > 0) ? epub->getCumulativeSpineItemSize(spineIndex - 1) : 0;
  const size_t currentCumSize = epub->getCumulativeSpineItemSize(spineIndex);
  const size_t spineSize = currentCumSize - prevCumSize;
  if (spineSize == 0 || targetBytes <= prevCumSize) {
    return ProgressPpb();
  }
  return ProgressPpb::of(targetBytes - prevCumSize, spineSize);
}

// KOReader emits chapter-start XPaths as ".../body/<wrapper>.0" or just
// ".../body/text()[1].0" — there's no paragraph segment, every element is the first of its
// kind, and the character offset is 0.
// These denote "the start of the spine"; we can pin intra=0 without
// inflating the chapter. Catches the common case of starting a new chapter on
// another device, which previously round-tripped through book-percentage byte math
// and landed several pages into the chapter due to byte-vs-page-density skew.
bool isChapterStartXPath(const std::string& xpath) {
  // Reject anything with a paragraph or list-item predicate — those carry real
  // position information that can't be flattened to "start of spine".
  if (xpath.find("/p[") != std::string::npos) return false;
  if (xpath.find("/li[") != std::string::npos) return false;
  // One of a higher number has others before it: "/h2[20]/span.0" is the start of a heading, not of the chapter.
  constexpr std::string_view kFragment = "DocFragment[";
  const size_t fragment = xpath.find(kFragment);
  size_t index = xpath.find('[', fragment == std::string::npos ? 0 : fragment + kFragment.size());
  for (; index != std::string::npos; index = xpath.find('[', index + 1)) {
    if (xpath.compare(index, 3, "[1]") != 0) return false;
  }
  // The path must end with a ".0" text-point segment. The reverse mapper already
  // strips text() suffixes for matching, but here we look at the raw form: either
  // "<tag>.0" (cursor at start of element) or "text()[1].0" / similar (cursor at
  // start of the first text node) with no following character offset.
  const size_t dotPos = xpath.rfind('.');
  if (dotPos == std::string::npos || dotPos + 1 >= xpath.size()) return false;
  for (size_t i = dotPos + 1; i < xpath.size(); i++) {
    if (xpath[i] != '0') return false;
  }
  return true;
}

// The place KOReader gives after a followed link, until the page is turned: the link as crengine writes it
// (ldomDocumentFragmentWriter::convertHref in lvtinydom.cpp), "#_doc_fragment_5_ note1". The number is the spine
// item's, from 0; older versions wrote no space, and a link to a whole file has no id.
struct LinkTarget {
  int spineIndex;
  std::string_view id;
};
std::optional<LinkTarget> linkTargetOf(const std::string_view position) {
  constexpr std::string_view kPrefix = "#_doc_fragment_";
  if (position.substr(0, kPrefix.size()) != kPrefix) return std::nullopt;
  size_t at = kPrefix.size();
  int spineIndex = 0;
  const size_t digits = at;
  for (; at < position.size() && std::isdigit(static_cast<unsigned char>(position[at])); ++at) {
    if (spineIndex > std::numeric_limits<uint16_t>::max()) return std::nullopt;
    spineIndex = spineIndex * 10 + (position[at] - '0');
  }
  if (at == digits || (at < position.size() && position[at] != '_')) return std::nullopt;
  for (const char before : {'_', ' '}) {
    if (at < position.size() && position[at] == before) ++at;
  }
  return LinkTarget{spineIndex, position.substr(at)};
}

// Replace the 1-based DocFragment[N] index in an XPath with targetSpineIndex + 1 so
// ChapterXPathIndexer can probe another candidate spine with the same DOM suffix.
// Empty where the XPath names a chapter and no place in it (".../DocFragment[25]", ".../DocFragment[25]/body.0"):
// every chapter has a body, so finding one in another says nothing.
std::string rewriteDocFragmentSpine(const std::string& xpath, const int targetSpineIndex) {
  if (xpath.empty() || targetSpineIndex < 0) return {};
  static constexpr char kKey[] = "/docfragment[";
  static constexpr size_t kKeyLen = sizeof(kKey) - 1;
  std::string lower = xpath;
  for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const size_t pos = lower.find(kKey);
  if (pos == std::string::npos) return {};
  const size_t numStart = pos + kKeyLen;
  size_t numEnd = numStart;
  while (numEnd < xpath.size() && std::isdigit(static_cast<unsigned char>(xpath[numEnd]))) numEnd++;
  if (numEnd == numStart || numEnd >= xpath.size() || xpath[numEnd] != ']') return {};
  size_t place = numEnd + 1;
  for (const std::string_view body : {"/body[1]", "/body"}) {
    if (lower.compare(place, body.size(), body) != 0) continue;
    place += body.size();
    break;
  }
  if (place >= xpath.size() || xpath[place] != '/') return {};
  std::string out;
  out.reserve(xpath.size() + 4);
  out.append(xpath, 0, numStart);
  out.append(std::to_string(targetSpineIndex + 1));
  out.append(xpath, numEnd, xpath.size() - numEnd);
  return out;
}

// Page progress within a spine item. Page numbers are 0-based and totalPages is 1-based, so the
// last page is (totalPages - 1). Dividing by (totalPages - 1) maps page 0 to intra=0 and the last
// page to intra=1, which is what KOReader expects when round-tripping. Dividing by totalPages
// would peg the last page short of 100%, so a user who finished the chapter would only show ~94%
// on KOReader.
ProgressPpb intraSpineProgressOf(const int pageNumber, const int totalPages) {
  return totalPages > 1 ? ProgressPpb::of(pageNumber, totalPages - 1) : ProgressPpb();
}

// A book percentage for a log line: "45.32".
struct LoggedPercent {
  unsigned whole;
  unsigned hundredths;
};
LoggedPercent logged(const std::optional<ProgressPpb> percentage) {
  const uint32_t basisPoints = percentage ? percentage->basisPoints() : 0;
  return {static_cast<unsigned>(basisPoints / 100), static_cast<unsigned>(basisPoints % 100)};
}
}  // namespace

ProgressPpb ProgressMapper::percentageFor(const std::shared_ptr<Epub>& epub, const int spineIndex, const int pageNumber,
                                          const int totalPages) {
  return epub->calculateProgress(spineIndex, intraSpineProgressOf(pageNumber, totalPages));
}

CrossPointPosition ProgressMapper::peekRemote(const KOReaderPosition& koPos, const int spineCount) {
  CrossPointPosition result{};
  if (const auto link = linkTargetOf(koPos.xpath)) {
    if (spineCount <= 0 || link->spineIndex < spineCount) {
      result.spineIndex = link->spineIndex;
      result.hasResolvedSpineIndex = true;
      result.anchor = link->id;
    }
    return result;
  }
  int spine = -1;
  if (ChapterXPathIndexer::tryExtractSpineIndexFromXPath(koPos.xpath, spine) && spine >= 0 &&
      (spineCount <= 0 || spine < spineCount)) {
    result.spineIndex = spine;
    result.hasResolvedSpineIndex = true;
    uint16_t pIndex = 0;
    if (ChapterXPathIndexer::tryExtractParagraphIndexFromXPath(koPos.xpath, pIndex)) {
      result.paragraphIndex = pIndex;
      result.hasParagraphIndex = true;
    }
  }
  return result;
}

KOReaderPosition ProgressMapper::toKOReader(const std::shared_ptr<Epub>& epub, const CrossPointPosition& pos) {
  KOReaderPosition result;

  // Of a chapter cut short the last page is not the end: by its pages, which only a chapter whose text cannot be
  // counted goes by, it stays short of it.
  ProgressPpb intraSpineProgress = pos.pagesEndEarly ? ProgressPpb::of(pos.pageNumber, pos.totalPages)
                                                     : intraSpineProgressOf(pos.pageNumber, pos.totalPages);

  // The page's content offset names the text to the character; the byte fraction is the fallback
  // for a position without one (the finished-book sentinel, a chapter not laid out yet).
  if (pos.hasVisibleTextOffset) {
    result.xpath = ChapterXPathIndexer::findXPathForVisibleOffset(epub, pos.spineIndex, pos.visibleTextOffset);
    // A text in a chapter that has no page count yet (synced right after a jump into it), or fewer pages than it needs:
    // the share is the text's own, for the price of another pass over the chapter. By the pages it would be the
    // chapter's start, or its end, and another device compares by the percentage.
    if ((pos.totalPages <= 0 || pos.pagesEndEarly) && !result.xpath.empty()) {
      if (const auto share = ChapterXPathIndexer::shareOfVisibleOffset(epub, pos.spineIndex, pos.visibleTextOffset)) {
        intraSpineProgress = *share;
      }
    }
  }
  const ProgressPpb percentage = epub->calculateProgress(pos.spineIndex, intraSpineProgress);
  result.percentage = percentage;
  if (result.xpath.empty()) {
    result.xpath = ChapterXPathIndexer::findXPathForProgress(epub, pos.spineIndex, intraSpineProgress);
  }
  if (result.xpath.empty()) {
    result.xpath = generateXPath(pos.spineIndex);
  }

  // Get chapter info for logging
  const int tocIndex = epub->getTocIndexForSpineIndex(pos.spineIndex);
  const std::string chapterName = (tocIndex >= 0) ? epub->getTocItem(tocIndex).title : "unknown";

  const LoggedPercent shown = logged(percentage);
  LOG_DBG("ProgressMapper", "CrossPoint -> KOReader: chapter='%s', page=%d/%d off=%u/%d -> %u.%02u%% at %s",
          chapterName.c_str(), pos.pageNumber, pos.totalPages, pos.visibleTextOffset, pos.hasVisibleTextOffset,
          shown.whole, shown.hundredths, result.xpath.c_str());

  return result;
}

CrossPointPosition ProgressMapper::toCrossPoint(const std::shared_ptr<Epub>& epub, const KOReaderPosition& koPos,
                                                int currentSpineIndex, int totalPagesInCurrentSpine) {
  CrossPointPosition result;
  result.spineIndex = 0;
  result.pageNumber = 0;
  result.totalPages = 0;

  if (!epub || epub->getSpineItemsCount() <= 0) {
    return result;
  }

  const int spineCount = epub->getSpineItemsCount();

  std::optional<ProgressPpb> resolvedIntraSpineProgress;
  bool xpathExactMatch = false;
  bool usedXPathMapping = false;
  bool usedPercentageReconcile = false;

  // Mapping source used for the final log line; updated as we narrow down the path
  // actually taken (xpath / xpath+percentage / xpath-spine+percentage / percentage).
  const char* mappingSource = "percentage";

  // A link names a chapter and an id: the reader finds the id's page as it does for a link of its own (makeSynced), and
  // the chapter need not be read here.
  const auto link = linkTargetOf(koPos.xpath);
  const bool haveLink = link && link->spineIndex < spineCount;

  int xpathSpineIndex = -1;
  const bool haveXPathSpine = !haveLink &&
                              ChapterXPathIndexer::tryExtractSpineIndexFromXPath(koPos.xpath, xpathSpineIndex) &&
                              xpathSpineIndex >= 0 && xpathSpineIndex < spineCount;
  bool xpathSearched = false;
  if (haveLink) {
    result.spineIndex = link->spineIndex;
    result.hasResolvedSpineIndex = true;
    result.anchor = link->id;
    // Where the id is not found, KOReader's percentage is that of the page the link led to.
    resolvedIntraSpineProgress =
        link->id.empty() ? ProgressPpb() : intraSpineFromPercentage(epub, link->spineIndex, koPos.percentage);
    mappingSource = "link";
  } else if (haveXPathSpine) {
    ProgressPpb intraFromXPath;
    uint16_t liIndexFromXPath = 0;
    uint32_t offsetFromXPath = 0;
    bool placeFromXPath = false;
    if (ChapterXPathIndexer::findProgressForXPath(epub, xpathSpineIndex, koPos.xpath, intraFromXPath, xpathExactMatch,
                                                  &liIndexFromXPath, &offsetFromXPath, &placeFromXPath, nullptr,
                                                  &xpathSearched)) {
      result.spineIndex = xpathSpineIndex;
      result.hasResolvedSpineIndex = true;
      resolvedIntraSpineProgress = intraFromXPath;
      usedXPathMapping = true;
      if (liIndexFromXPath > 0) {
        result.listItemIndex = liIndexFromXPath;
        result.hasListItemIndex = true;
      }
      // A text point matched to the codepoint is a position, and so is the start of the element the
      // XPath names. An ancestor or index-insensitive match is a stand-in whose offset (a wrapper's
      // end, a sibling's start) must not be mistaken for one. Those keep the paragraph/li LUT, then
      // the percentage.
      if (placeFromXPath) {
        result.visibleTextOffset = offsetFromXPath;
        result.hasVisibleTextOffset = true;
      }

      // An inexact match (an ancestor, or a sibling with another index) is only a stand-in for
      // the element KOReader named, and a text-less ancestor is matched at its END tag. When
      // such a position disagrees materially with KOReader's percentage but points to the same
      // spine, use percentage-derived intra-spine progress as a safer tie-breaker.
      // An exact match is never overridden: KOReader's percentage is rendered pages, ours is
      // XHTML bytes, and a gap over 1% between them is normal. Overriding an exact chapter-start
      // match pushed the reader a dozen pages into the chapter (#268).
      if (!xpathExactMatch && koPos.percentage) {
        const ProgressPpb mappedPercentage = epub->calculateProgress(result.spineIndex, intraFromXPath);
        const uint32_t delta = distance(mappedPercentage, *koPos.percentage);

        constexpr uint32_t kReconcileThreshold = ProgressPpb::kWhole / 100;  // 1% absolute book progress
        if (delta > kReconcileThreshold) {
          int percentageSpineIndex = -1;
          ProgressPpb percentageIntraSpine;
          if (resolveFromPercentage(epub, koPos.percentage, spineCount, percentageSpineIndex, percentageIntraSpine) &&
              percentageSpineIndex == result.spineIndex) {
            LOG_DBG("ProgressMapper",
                    "Reconciling XPath position with percentage (ppb): spine=%d xpath=%lu pct=%lu delta=%lu -> %lu",
                    result.spineIndex, static_cast<unsigned long>(intraFromXPath.ppb()),
                    static_cast<unsigned long>(koPos.percentage->ppb()), static_cast<unsigned long>(delta),
                    static_cast<unsigned long>(percentageIntraSpine.ppb()));
            resolvedIntraSpineProgress = percentageIntraSpine;
            usedPercentageReconcile = true;
          }
        }
      }
      mappingSource = usedPercentageReconcile ? "xpath+percentage" : "xpath";
    }

    // When the XPath spine was parsed cleanly without an exact match (or matched nothing at all)
    // and KOReader's percentage points to a different spine, DocFragment[N] may be shifted by a
    // synthetic cover/TOC or non-linear spine item. Probe the percentage spine with the same DOM
    // suffix: an exact match there confirms the shift and yields the exact text point.
    if (xpathSearched && !xpathExactMatch && koPos.percentage) {
      int percentageSpineIndex = -1;
      ProgressPpb percentageIntraSpine;
      if (resolveFromPercentage(epub, koPos.percentage, spineCount, percentageSpineIndex, percentageIntraSpine) &&
          percentageSpineIndex != xpathSpineIndex) {
        const std::string rewritten = rewriteDocFragmentSpine(koPos.xpath, percentageSpineIndex);
        ProgressPpb pctXPathIntra;
        bool pctExact = false;
        uint16_t pctLi = 0;
        uint32_t pctOffset = 0;
        bool pctPlace = false;
        if (!rewritten.empty() &&
            ChapterXPathIndexer::findProgressForXPath(epub, percentageSpineIndex, rewritten, pctXPathIntra, pctExact,
                                                      &pctLi, &pctOffset, &pctPlace) &&
            pctExact) {
          LOG_INF("ProgressMapper", "DocFragment spine %d did not match; exact XPath found in percentage spine %d",
                  xpathSpineIndex, percentageSpineIndex);
          result.spineIndex = percentageSpineIndex;
          result.hasResolvedSpineIndex = true;
          resolvedIntraSpineProgress = pctXPathIntra;
          usedXPathMapping = true;
          xpathExactMatch = true;
          result.listItemIndex = pctLi;
          result.hasListItemIndex = pctLi > 0;
          result.visibleTextOffset = pctPlace ? pctOffset : 0;
          result.hasVisibleTextOffset = pctPlace;
          mappingSource = "pct-spine+xpath";
        } else if (!usedXPathMapping && !rewritten.empty() && !isChapterStartXPath(koPos.xpath)) {
          LOG_INF("ProgressMapper", "DocFragment spine %d had no XPath match; falling back to percentage spine %d",
                  xpathSpineIndex, percentageSpineIndex);
          result.spineIndex = percentageSpineIndex;
          result.hasResolvedSpineIndex = false;
          resolvedIntraSpineProgress = percentageIntraSpine;
          usedXPathMapping = true;
          mappingSource = "percentage-fallback";
        }
      }
    }

    // Extract paragraph index from XPath for direct page lookup via section cache.
    // Done regardless of whether the heavy XPath resolver succeeded — the paragraph
    // LUT lookup later (in EpubNavigationTarget::resolveInto) snaps
    // to the precise page, so even without intra resolution we get an exact landing.
    // Skip when percentage-fallback moved to a different spine without an exact XPath match.
    if (!usedXPathMapping || result.spineIndex == xpathSpineIndex || xpathExactMatch) {
      uint16_t pIndex = 0;
      if (ChapterXPathIndexer::tryExtractParagraphIndexFromXPath(koPos.xpath, pIndex)) {
        result.paragraphIndex = pIndex;
        result.hasParagraphIndex = true;
      }
    }
  }

  if (!usedXPathMapping && !haveLink) {
    // Heavy XPath resolution failed (typically because heap was too fragmented to
    // inflate the spine at sync time). Salvage as much as we can:
    //   1) Trust the spine index extracted from the XPath itself — it's purely
    //      string-derived and always correct when present. Using it preserves
    //      cross-chapter syncs even when chapter content can't be re-parsed.
    //   2) For chapter-start XPaths (ending in ".0" with no paragraph predicate),
    //      pin intra=0. KOReader's percentage carries small per-DOM rounding that
    //      would otherwise leak into a spurious intra > 0 via byte-fraction math.
    //   3) Otherwise compute intra-spine from KOReader's percentage relative to
    //      the XPath-derived spine. Falls back to global percentage spine selection
    //      only when no XPath spine is available.
    if (haveXPathSpine) {
      result.spineIndex = xpathSpineIndex;
      result.hasResolvedSpineIndex = true;
      if (isChapterStartXPath(koPos.xpath)) {
        resolvedIntraSpineProgress = ProgressPpb();
        mappingSource = "xpath-spine+chapter-start";
        LOG_DBG("ProgressMapper", "Chapter-start XPath '%s' on spine=%d, pinning intra=0", koPos.xpath.c_str(),
                xpathSpineIndex);
      } else {
        resolvedIntraSpineProgress = intraSpineFromPercentage(epub, xpathSpineIndex, koPos.percentage);
        mappingSource = "xpath-spine+percentage";
        LOG_DBG("ProgressMapper", "XPath resolve unavailable for spine=%d; intra from pct=%lu -> %lu ppb",
                xpathSpineIndex, static_cast<unsigned long>(koPos.percentage ? koPos.percentage->ppb() : 0),
                static_cast<unsigned long>(resolvedIntraSpineProgress->ppb()));
      }
    } else {
      int percentageSpineIndex = -1;
      ProgressPpb percentageIntraSpine;
      if (!resolveFromPercentage(epub, koPos.percentage, spineCount, percentageSpineIndex, percentageIntraSpine)) {
        return result;
      }
      result.spineIndex = percentageSpineIndex;
      resolvedIntraSpineProgress = percentageIntraSpine;
      // Out-of-range DocFragment[N] (e.g. KOReader inserted a synthetic cover/TOC so the last
      // chapter exceeds spineCount): probe percentageSpineIndex with the DOM suffix for exact
      // text-point landing while keeping hasResolvedSpineIndex false (spine came from percentage).
      const std::string rewritten = rewriteDocFragmentSpine(koPos.xpath, percentageSpineIndex);
      if (!rewritten.empty()) {
        ProgressPpb pctXPathIntra;
        bool pctExact = false;
        uint16_t pctLi = 0;
        uint32_t pctOffset = 0;
        bool pctPlace = false;
        if (ChapterXPathIndexer::findProgressForXPath(epub, percentageSpineIndex, rewritten, pctXPathIntra, pctExact,
                                                      &pctLi, &pctOffset, &pctPlace) &&
            pctExact) {
          resolvedIntraSpineProgress = pctXPathIntra;
          if (pctLi > 0) {
            result.listItemIndex = pctLi;
            result.hasListItemIndex = true;
          }
          if (pctPlace) {
            result.visibleTextOffset = pctOffset;
            result.hasVisibleTextOffset = true;
          }
          uint16_t pIndex = 0;
          if (ChapterXPathIndexer::tryExtractParagraphIndexFromXPath(koPos.xpath, pIndex)) {
            result.paragraphIndex = pIndex;
            result.hasParagraphIndex = true;
          }
          mappingSource = "pct-spine+xpath";
        }
      }
    }
  }

  result.spineShare = resolvedIntraSpineProgress;

  // Estimate page number within the selected spine item
  if (result.spineIndex < epub->getSpineItemsCount()) {
    const size_t prevCumSize = (result.spineIndex > 0) ? epub->getCumulativeSpineItemSize(result.spineIndex - 1) : 0;
    const size_t currentCumSize = epub->getCumulativeSpineItemSize(result.spineIndex);
    const size_t spineSize = currentCumSize - prevCumSize;

    int estimatedTotalPages = 0;

    // If we are in the same spine, use the known total pages
    if (result.spineIndex == currentSpineIndex && totalPagesInCurrentSpine > 0) {
      estimatedTotalPages = totalPagesInCurrentSpine;
    }
    // Otherwise try to estimate based on density from current spine
    else if (currentSpineIndex >= 0 && currentSpineIndex < epub->getSpineItemsCount() && totalPagesInCurrentSpine > 0) {
      const size_t prevCurrCumSize =
          (currentSpineIndex > 0) ? epub->getCumulativeSpineItemSize(currentSpineIndex - 1) : 0;
      const size_t currCumSize = epub->getCumulativeSpineItemSize(currentSpineIndex);
      const size_t currSpineSize = currCumSize - prevCurrCumSize;

      if (currSpineSize > 0) {
        estimatedTotalPages =
            static_cast<int>(static_cast<uint64_t>(totalPagesInCurrentSpine) * spineSize / currSpineSize);
        if (estimatedTotalPages < 1) estimatedTotalPages = 1;
      }
    }

    result.totalPages = estimatedTotalPages;

    if (estimatedTotalPages > 0 && resolvedIntraSpineProgress) {
      // Symmetric inverse of the toKOReader formula: intra=1.0 should land on the
      // last page (totalPages - 1), intra=0 on page 0. Round-to-nearest avoids
      // truncating mid-page progress down to the previous page.
      if (estimatedTotalPages > 1) {
        result.pageNumber =
            static_cast<int>(resolvedIntraSpineProgress->roundedPartOf(static_cast<uint32_t>(estimatedTotalPages - 1)));
      } else {
        result.pageNumber = 0;
      }
      result.pageNumber = std::max(0, std::min(result.pageNumber, estimatedTotalPages - 1));
    } else if (spineSize > 0 && estimatedTotalPages > 0) {
      result.pageNumber = 0;
    }
  }

  LOG_DBG("ProgressMapper",
          "Resolved KOReader position: spine=%d intra=%ld ppb hasPIdx=%s pIdx=%u hasLiIdx=%s liIdx=%u",
          result.spineIndex, resolvedIntraSpineProgress ? static_cast<long>(resolvedIntraSpineProgress->ppb()) : -1L,
          result.hasParagraphIndex ? "yes" : "no", result.paragraphIndex, result.hasListItemIndex ? "yes" : "no",
          result.listItemIndex);

  // INF, not DBG: release builds log at INF, and a sync that lands on the wrong page is
  // undiagnosable from a user's log without the mapping source.
  const LoggedPercent remote = logged(koPos.percentage);
  LOG_INF("ProgressMapper", "KOReader -> CrossPoint: %u.%02u%% at %s -> spine=%d, page=%d/%d off=%u/%d (%s, exact=%s)",
          remote.whole, remote.hundredths, koPos.xpath.c_str(), result.spineIndex, result.pageNumber, result.totalPages,
          result.visibleTextOffset, result.hasVisibleTextOffset, mappingSource, xpathExactMatch ? "yes" : "no");

  return result;
}

std::string ProgressMapper::generateXPath(int spineIndex) {
  // Fallback path when element-level XPath extraction is unavailable.
  // KOReader uses 1-based XPath predicates; spineIndex is 0-based internally.
  return "/body/DocFragment[" + std::to_string(spineIndex + 1) + "]/body";
}
