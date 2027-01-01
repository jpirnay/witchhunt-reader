#include "PageLinkBoxes.h"

#include <Epub/Page.h>
#include <Epub/TurnedFrame.h>
#include <GfxRenderer.h>

#include <algorithm>
#include <cstring>

#include "../../components/LinkMarkerMatch.h"

namespace {

// The links arrive in page order, so one forward walk resolves them all: whichever word first
// completes the text of the link we are looking for IS that link. Matching in order rather than
// by text alone is what keeps a marker "1" from being claimed by an unrelated "1" earlier in
// the paragraph.
class LinkWalk {
 public:
  LinkWalk(const GfxRenderer& renderer, const Page& page, const std::vector<FootnoteEntry>& links, const int fontId,
           const LinkBoxVisitor visit, void* ctx)
      : renderer_(renderer),
        links_(links),
        fontId_(fontId),
        // The reader's frame: a vertical page draws in the turned one, and this runs while it does.
        screenW_(renderer.getScreenWidth(renderer.getHeldOrientation())),
        vertical_(page.isVertical()),
        visit_(visit),
        ctx_(ctx) {}

  int screenW() const { return screenW_; }
  bool done() const { return next_ >= links_.size(); }
  // A line of the page, drawn at (x, y): in page order.
  void line(const TextBlock& block, int x, int y);
  // A link does not go on from one table cell to the next.
  void endCell() { drop(); }
  // An image inside a link is its target too: what a reader sees of a link around an icon or a marker image. The page
  // image names its link by its href's hash; a link around an image alone has no text for the lines to match.
  void picture(const ImageBlock& block, int x, int y) const;

 private:
  void drop() {
    markerPos_ = 0;
    runOpen_ = false;
  }
  // A vertical page's words and images are boxed where it draws them, in the turned frame; a link is reported in the
  // reader's.
  turnedframe::Rect inReadersFrame(const turnedframe::Rect& box) const {
    return vertical_ ? turnedframe::toReader(screenW_, box) : box;
  }

  const GfxRenderer& renderer_;
  const std::vector<FootnoteEntry>& links_;
  const int fontId_;
  const int screenW_;
  const bool vertical_;
  const LinkBoxVisitor visit_;
  void* const ctx_;
  size_t next_ = 0;
  size_t markerPos_ = 0;  // how much of that link's text the run in progress has accounted for
  bool runOpen_ = false;
  int runLeft_ = 0, runTop_ = 0, runRight_ = 0, runBottom_ = 0;
};

void LinkWalk::line(const TextBlock& block, const int x, const int y) {
  if (!block.valid()) return;
  // The links come in reading order, so a line is walked in its reading order: a right-to-left line stores its words
  // left to right, and two markers on it would otherwise meet the queue the wrong way round (the second would block
  // the first, and every link after it).
  uint16_t order[TextBlock::kMaxOrderedWords];
  const bool ordered = block.hasLogicalOrder() && block.wordCount() <= TextBlock::kMaxOrderedWords;
  if (ordered) block.readingOrder(order);
  for (uint16_t k = 0; k < block.wordCount() && !done(); k++) {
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
    while (!done() &&
           !LinkMarkerMatch::core(links_[next_].number, strlen(links_[next_].number), markerCoreStart, markerCoreEnd)) {
      next_++;
      drop();
    }
    if (done()) break;

    const char* marker = links_[next_].number;
    const size_t markerLen = strlen(marker);
    const size_t markerRoom = sizeof(FootnoteEntry::number) - 1 - markerLen;
    const char* text = block.wordText(i);
    const size_t textLen = block.wordTextLen(i);
    // The next word glued to this one (no space): a link's text may then continue inside it.
    const bool nextGlued = i + 1 < block.wordCount() && block.wordContinues(i + 1);
    // Or go on in the next line, where the layout split it.
    using LinkMarkerMatch::LineEnd;
    const LineEnd lineEnd = k + 1 < block.wordCount() ? LineEnd::No : k > 0 ? LineEnd::Yes : LineEnd::Alone;

    bool matched =
        LinkMarkerMatch::consumeToken(marker, markerLen, markerPos_, text, textLen, nextGlued, markerRoom, lineEnd);
    if (!matched && markerPos_ != 0) {
      // A multi-word run that started earlier and then diverged. Drop it and give this word a
      // fresh chance at being the first token, rather than losing the link to a false start.
      drop();
      matched =
          LinkMarkerMatch::consumeToken(marker, markerLen, markerPos_, text, textLen, nextGlued, markerRoom, lineEnd);
    }
    if (!matched) continue;

    const TextBlock::WordBox word = block.wordBox(renderer_, i, fontId_, x, y);
    if (word.width <= 0 || word.height <= 0) {
      drop();
      continue;
    }
    const turnedframe::Rect box = inReadersFrame({word.x, word.y, word.width, word.height});
    if (runOpen_) {
      runLeft_ = std::min(runLeft_, box.x);
      runTop_ = std::min(runTop_, box.y);
      runRight_ = std::max(runRight_, box.x + box.width);
      runBottom_ = std::max(runBottom_, box.y + box.height);
    } else {
      runLeft_ = box.x;
      runTop_ = box.y;
      runRight_ = box.x + box.width;
      runBottom_ = box.y + box.height;
      runOpen_ = true;
    }

    if (!LinkMarkerMatch::complete(marker, markerLen, markerPos_)) continue;

    visit_(ctx_, runLeft_, runTop_, runRight_, runBottom_, next_);

    next_++;
    drop();
  }
}

void LinkWalk::picture(const ImageBlock& block, const int x, const int y) const {
  if (block.linkHash() == 0) return;
  for (size_t link = 0; link < links_.size(); ++link) {
    if (linkHrefHash(links_[link].href) != block.linkHash()) continue;
    const turnedframe::Rect box = inReadersFrame({x, y, block.getWidth(), block.getRenderedHeight()});
    visit_(ctx_, box.x, box.y, box.x + box.width, box.y + box.height, link);
    return;
  }
}

}  // namespace

void visitPageLinkBoxes(const GfxRenderer& renderer, const Page& page, const std::vector<FootnoteEntry>& links,
                        const int fontId, const int marginLeft, const int contentTop, const LinkBoxVisitor visit,
                        void* ctx) {
  if (links.empty()) return;
  LinkWalk walk(renderer, page, links, fontId, visit, ctx);
  const turnedframe::Offsets origin =
      page.isVertical() ? turnedframe::contentOffsets(walk.screenW(), marginLeft, contentTop, page.verticalBlockExtent)
                        : turnedframe::Offsets{marginLeft, contentTop};

  constexpr PageTableFragment::ContentVisitor kCells{
      nullptr,
      [](void* w, const TextBlock& line, const int x, const int y) { static_cast<LinkWalk*>(w)->line(line, x, y); },
      [](void* w, const ImageBlock& picture, const int x, const int y) {
        static_cast<const LinkWalk*>(w)->picture(picture, x, y);
      },
      [](void* w, bool) { static_cast<LinkWalk*>(w)->endCell(); }};

  for (const auto& element : page.elements) {
    switch (element->getTag()) {
      case TAG_PageLine: {
        const auto& line = static_cast<const PageLine&>(*element);
        if (line.getBlock()) walk.line(*line.getBlock(), line.xPos + origin.x, line.yPos + origin.y);
        break;
      }
      case TAG_PageImage: {
        const auto& image = static_cast<const PageImage&>(*element);
        walk.picture(image.getImageBlock(), image.xPos + origin.x, image.yPos + origin.y);
        break;
      }
      case TAG_PageTable: {
        PageTableFragment::ContentVisitor cells = kCells;
        cells.ctx = &walk;
        static_cast<const PageTableFragment&>(*element).visitContents(renderer, fontId, origin.x, origin.y, cells);
        break;
      }
      case TAG_PageHR:
      case TAG_PageBox:
        break;
    }
  }
}
