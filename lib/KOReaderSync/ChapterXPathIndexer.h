#pragma once

#include <BuildArena.h>
#include <Epub.h>

#include <memory>
#include <string>

/**
 * Lightweight XPath/progress bridge for KOReader sync.
 *
 * Why this exists:
 * - CrossPoint stores reading position as chapter/page.
 * - KOReader sync uses XPath + percentage.
 *
 * This utility reparses exactly one spine XHTML item with Expat to translate
 * between the two formats.  It streams through the parse using O(1) memory
 * (no anchor list), so it handles arbitrarily large chapters without OOM.
 *
 * Design constraints (ESP32-C3):
 * - No persistent full-book structures.
 * - Parse-on-demand and free memory immediately.
 * - Keep fallback behavior deterministic if parsing/matching fails.
 */
class ChapterXPathIndexer {
 public:
  /**
   * Convert an intra-spine progress ratio to the nearest element-level XPath.
   *
   * @param epub Loaded EPUB instance
   * @param spineIndex Current spine item index
   * @param intraSpineProgress Position within the spine item, as a share of its text bytes
   * @return Best matching XPath for KOReader, or empty string on failure
   */
  static std::string findXPathForProgress(const std::shared_ptr<Epub>& epub, int spineIndex,
                                          ProgressPpb intraSpineProgress);

  /**
   * The XPath of the text at a visible-text offset (Section::getVisibleTextOffsetForPage), named
   * to the codepoint (/text()[N].M) in a block element or inside inline elements; stray text in
   * table rows by its element. Never an image: an offset before one names the text after it, and
   * the chapter's total names the end of its last text node. Empty on failure.
   * `scratch`, when given, is a lent region (the secondary framebuffer) the parse works in instead of the heap: the
   * parser's state, the read buffer and the inflate ring, all given back when it returns.
   */
  static std::string findXPathForVisibleOffset(const std::shared_ptr<Epub>& epub, int spineIndex,
                                               uint32_t visibleOffset, BuildArena* scratch = nullptr);

  /**
   * The share of the chapter's text that stands before a visible-text offset. Reads the chapter through to count it,
   * but not again for the chapter counted last. nullopt when it cannot be read to its end, or has no text.
   */
  static std::optional<ProgressPpb> shareOfVisibleOffset(const std::shared_ptr<Epub>& epub, int spineIndex,
                                                         uint32_t visibleOffset);

  /**
   * Resolve a KOReader XPath to an intra-spine progress ratio.
   *
   * Matching strategy:
   * 1) exact anchor path match, an element's at its start tag,
   * 2) index-insensitive path match,
   * 3) ancestor fallback.
   *
   * @param epub Loaded EPUB instance
   * @param spineIndex Spine item index to parse
   * @param xpath Incoming KOReader XPath
   * @param outIntraSpineProgress Resolved position within spine, as a share of its text bytes
   * @param outExactMatch True only for full exact path match
   * @param outListItemIndex Optional. When non-null and the target XPath's deepest element
   *                 is /li[N], receives the running <li> count at the matched element so the
   *                 caller can snap to the precise page via Section::getPageForListItemIndex().
   *                 Set to 0 if the target wasn't <li>-anchored.
   * @param outVisibleOffset Optional. When non-null, receives the match's anchor as a
   *                 visible-text offset in the chapter, the coordinate of
   *                 Section::getPageForVisibleTextOffset(). A position only when
   *                 *outIsPlace is true. Set to 0 when no match was found.
   * @param outIsPlace Optional. When non-null, true only when *outVisibleOffset is where the XPath
   *                 points: a /text()[N].M point resolved to the codepoint, or the start of the
   *                 element it names. Not for the chapter's root, nor for an element that starts
   *                 before the picture a chapter begins with: the share, 0, gives that page, the
   *                 offset the one with the text after it. Any other match is a stand-in (an
   *                 ancestor, a sibling), which can be anchored at its end.
   * @param scratch Optional. A lent region for the parse, as for findXPathForVisibleOffset.
   * @param outSearched Optional. When non-null, false when the chapter could not be read to its end (no memory, a card
   *                 error, broken markup): a false return then says nothing about the XPath
   * @return true if any match was resolved; false means caller should fallback
   */
  static bool findProgressForXPath(const std::shared_ptr<Epub>& epub, int spineIndex, const std::string& xpath,
                                   ProgressPpb& outIntraSpineProgress, bool& outExactMatch,
                                   uint16_t* outListItemIndex = nullptr, uint32_t* outVisibleOffset = nullptr,
                                   bool* outIsPlace = nullptr, BuildArena* scratch = nullptr,
                                   bool* outSearched = nullptr);

  /**
   * Parse DocFragment index from KOReader-style path segment:
   * /body/DocFragment[N]/body/...
   *
   * KOReader uses 1-based DocFragment indices; N is converted to the 0-based
   * spine index stored in outSpineIndex (i.e. outSpineIndex = N - 1).
   *
   * @param xpath KOReader XPath
   * @param outSpineIndex 0-based spine index derived from DocFragment[N]
   * @return true when DocFragment[N] exists and N is a valid integer >= 1
   *         (converted to 0-based outSpineIndex); false otherwise
   */
  static bool tryExtractSpineIndexFromXPath(const std::string& xpath, int& outSpineIndex);

  /**
   * Extract the paragraph index from a KOReader XPath.
   * Looks for the first /p[N] segment after /body/ and returns N (1-based).
   *
   * Example: "/body/DocFragment[7]/body/p[685]/text().96" → outParagraphIndex = 685
   *
   * @param xpath KOReader XPath
   * @param outParagraphIndex 1-based paragraph index
   * @return true if a /p[N] segment was found
   */
  static bool tryExtractParagraphIndexFromXPath(const std::string& xpath, uint16_t& outParagraphIndex);
};
