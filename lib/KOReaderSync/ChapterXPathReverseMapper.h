#pragma once

#include <BuildArena.h>
#include <Epub.h>

#include <memory>
#include <string>

namespace ChapterXPathIndexerInternal {

// outListItemIndex (when non-null) receives the running <li> count at the matched
// element's position whenever the target XPath's deepest element is /li[N]. Set to
// 0 if the target wasn't <li>-anchored or no match was found.
// outVisibleOffset (when non-null) receives the match's anchor as a visible-text offset in the
// chapter (VisibleText.h's rule). Set to 0 when no match was found.
// outIsTextPoint (when non-null) is true only when the match is a /text()[N].M point resolved to
// the codepoint: the one case where outVisibleOffset is a position. An element match, exact or
// not, is anchored at its first direct text or, lacking any, at its END tag.
// scratch: see PassScratch.
// outSearched (when non-null) is false when the chapter could not be read to its end.
bool findProgressForXPathInternal(const std::shared_ptr<Epub>& epub, int spineIndex, const std::string& xpath,
                                  ProgressPpb& outIntraSpineProgress, bool& outExactMatch,
                                  uint16_t* outListItemIndex = nullptr, uint32_t* outVisibleOffset = nullptr,
                                  bool* outIsTextPoint = nullptr, BuildArena* scratch = nullptr,
                                  bool* outSearched = nullptr);

}  // namespace ChapterXPathIndexerInternal
