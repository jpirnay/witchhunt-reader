#include "PageLinkBoxes.h"

#include <Epub/Page.h>
#include <Epub/TurnedFrame.h>
#include <GfxRenderer.h>

#include <algorithm>
#include <cstring>

#include "components/LinkMarkerMatch.h"

void visitPageLinkBoxes(const GfxRenderer& renderer, const Page& page, const std::vector<FootnoteEntry>& links,
                        const int fontId, const int marginLeft, const int contentTop, const LinkBoxVisitor visit,
                        void* ctx) {
  if (links.empty()) return;
  // The reader's frame: a vertical page draws in the turned one, and this runs while it does.
  const GfxRenderer::Orientation held = renderer.getHeldOrientation();
  const int screenW = renderer.getScreenWidth(held);
  // A vertical page's words are boxed where it draws them, in the turned frame; the targets are recorded in the
  // reader's.
  const bool vertical = page.isVertical();
  const turnedframe::Offsets origin =
      vertical ? turnedframe::contentOffsets(screenW, marginLeft, contentTop, page.verticalBlockExtent)
               : turnedframe::Offsets{marginLeft, contentTop};
  const auto addTarget = [&](const int left, const int top, const int right, const int bottom, const size_t link) {
    visit(ctx, left, top, right, bottom, link);
  };

  // The links arrive in page order, so one forward walk resolves them all: whichever word first
  // completes the text of the link we are looking for IS that link. Matching in order rather than
  // by text alone is what keeps a marker "1" from being claimed by an unrelated "1" earlier in
  // the paragraph.
  size_t nextLink = 0;
  size_t markerPos = 0;  // how much of that link's text the run in progress has accounted for
  bool runOpen = false;
  int runLeft = 0, runTop = 0, runRight = 0, runBottom = 0;

  for (const auto& element : page.elements) {
    if (nextLink >= links.size()) break;
    if (element->getTag() != TAG_PageLine) continue;
    const auto* line = static_cast<const PageLine*>(element.get());
    const auto& block = line->getBlock();
    if (!block || !block->valid()) continue;

    // The links come in reading order, so a line is walked in its reading order: a right-to-left line stores its words
    // left to right, and two markers on it would otherwise meet the queue the wrong way round (the second would block
    // the first, and every link after it).
    uint16_t order[TextBlock::kMaxOrderedWords];
    const bool ordered = block->hasLogicalOrder() && block->wordCount() <= TextBlock::kMaxOrderedWords;
    if (ordered) block->readingOrder(order);
    for (uint16_t k = 0; k < block->wordCount() && nextLink < links.size(); k++) {
      const uint16_t i = ordered ? order[k] : k;
      // A link no word can ever match -- an image marker, whose display text is empty, or text
      // that is nothing but brackets -- would otherwise sit at the head of the queue forever and
      // cost every link behind it its target. Step over it here; the footnote list off the reader
      // menu still reaches it.
      //
      // Anything else keeps its place: matching strictly in page order is what stops a marker "1"
      // being claimed by an unrelated "1" earlier in the paragraph, so a link whose text simply
      // is not on the page does still block the rest. That is the safe way to be wrong -- no
      // target beats a target on the wrong words.
      size_t markerCoreStart = 0;
      size_t markerCoreEnd = 0;
      while (nextLink < links.size() && !LinkMarkerMatch::core(links[nextLink].number, strlen(links[nextLink].number),
                                                               markerCoreStart, markerCoreEnd)) {
        nextLink++;
        markerPos = 0;
        runOpen = false;
      }
      if (nextLink >= links.size()) break;

      const char* marker = links[nextLink].number;
      const size_t markerLen = strlen(marker);
      const bool markerCut = markerLen + 1 == sizeof(FootnoteEntry::number);
      const char* text = block->wordText(i);
      const size_t textLen = block->wordTextLen(i);
      // The next word glued to this one (no space): a link's text may then continue inside it.
      const bool nextGlued = i + 1 < block->wordCount() && block->wordContinues(i + 1);

      bool matched = LinkMarkerMatch::consumeToken(marker, markerLen, markerPos, text, textLen, nextGlued, markerCut);
      if (!matched && markerPos != 0) {
        // A multi-word run that started earlier and then diverged. Drop it and give this word a
        // fresh chance at being the first token, rather than losing the link to a false start.
        markerPos = 0;
        runOpen = false;
        matched = LinkMarkerMatch::consumeToken(marker, markerLen, markerPos, text, textLen, nextGlued, markerCut);
      }
      if (!matched) continue;

      const TextBlock::WordBox contentBox =
          block->wordBox(renderer, i, fontId, line->xPos + origin.x, line->yPos + origin.y);
      if (contentBox.width <= 0 || contentBox.height <= 0) {
        markerPos = 0;
        runOpen = false;
        continue;
      }
      turnedframe::Rect box{contentBox.x, contentBox.y, contentBox.width, contentBox.height};
      if (vertical) box = turnedframe::toReader(screenW, box);
      if (runOpen) {
        runLeft = std::min(runLeft, static_cast<int>(box.x));
        runTop = std::min(runTop, static_cast<int>(box.y));
        runRight = std::max(runRight, box.x + box.width);
        runBottom = std::max(runBottom, box.y + box.height);
      } else {
        runLeft = box.x;
        runTop = box.y;
        runRight = box.x + box.width;
        runBottom = box.y + box.height;
        runOpen = true;
      }

      if (!LinkMarkerMatch::complete(marker, markerLen, markerPos)) continue;

      addTarget(runLeft, runTop, runRight, runBottom, nextLink);

      nextLink++;
      markerPos = 0;
      runOpen = false;
    }
  }

  // An image inside a link is its target too: what a reader sees of a link around an icon or a marker image. The page
  // image names its link by its href's hash; a link around an image alone has no text for the walk above to match.
  for (const auto& element : page.elements) {
    if (element->getTag() != TAG_PageImage) continue;
    const auto& image = static_cast<const PageImage&>(*element);
    if (image.linkHash() == 0) continue;
    for (size_t link = 0; link < links.size(); ++link) {
      if (linkHrefHash(links[link].href) != image.linkHash()) continue;
      const ImageBlock& block = image.getImageBlock();
      turnedframe::Rect box{image.xPos + origin.x, image.yPos + origin.y, block.getWidth(), block.getRenderedHeight()};
      if (vertical) box = turnedframe::toReader(screenW, box);
      addTarget(box.x, box.y, box.x + box.width, box.y + box.height, link);
      break;
    }
  }
}
