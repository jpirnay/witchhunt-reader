#pragma once

#include <Epub/FootnoteEntry.h>

#include <cstddef>
#include <vector>

class GfxRenderer;
class Page;

// Where a page's links stand on the screen: `visit` once for each of `links` (the page's own, Page::footnotes) that the
// walk finds, with the box of its glyphs [left, right) x [top, bottom) in the reader's frame and its index. Text is
// matched word by word in page order; a link around an image is boxed by the image. The tap targets come from it, and
// the footnote sheet asks it which half of the screen a marker stands in, on every board, where the tap targets exist
// only with touch.
using LinkBoxVisitor = void (*)(void* ctx, int left, int top, int right, int bottom, size_t link);
void visitPageLinkBoxes(const GfxRenderer& renderer, const Page& page, const std::vector<FootnoteEntry>& links,
                        int fontId, int marginLeft, int contentTop, LinkBoxVisitor visit, void* ctx);
