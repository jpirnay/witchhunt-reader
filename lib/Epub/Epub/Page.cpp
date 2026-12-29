#include "Page.h"

#include <BufferedFileIO.h>
#include <BuildArena.h>
#include <CooperativeAbort.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HeapFit.h>
#include <Logging.h>
#include <Memory.h>
#include <Serialization.h>

#include <optional>

#include "PageFrameScope.h"

// 32-bit layout: the vtable pointer, xPos and yPos; a PageLine adds its TextBlock's pointer. Where a PageLine was built
// (PageLine::objectInArena) rides in its TextBlock, so a page loaded for reading pays nothing for 9c.
static_assert(sizeof(void*) != 4 || sizeof(PageElement) == 8, "every element of a resident page has this base");
static_assert(sizeof(void*) != 4 || sizeof(PageLine) == 12, "a resident page holds ~28 PageLines");

namespace {

// Whether the decode of `image` just made ends the page's warm: refused for memory (image_scratch::heapShortCount
// moved since `shortBefore`, and the variant asked for is still missing) while the decode can wait
// (image_scratch::canWait). That is the image lane beside a section build, whose lane after the build decodes what is
// left with the whole buffer. Each image after a refusal still paid its extraction check, cache probes and a decode
// refused like the first: a page of icons on the X3 took 26 refused decodes in 3.5 s (2026-11-11), each image twice,
// once for both variants and once for the 4-level one alone. Any other pass tries every image, as before: a page
// render's memory ladder climbs between its passes, and a smaller image may fit where a larger one did not.
bool refusalEndsWarm(const ImageBlock& image, const uint32_t shortBefore, const bool monochromeOutput) {
  if (!image_scratch::canWait() || image_scratch::heapShortCount() == shortBefore) return false;
  return !(monochromeOutput ? image.hasPixelCache() : image.hasGrayVariantCache());
}

// Whether a waiting key ends the warm before the next decode (Page::warmImageCaches, stopForInput). The JPEG and GIF
// decoders ask for one as they go, the PNG decoder does not: a page of 18 small PNGs kept a page turn waiting for all
// of them, 5.2 s on the Picco (2026-12-29).
bool inputEndsWarm(const bool stopForInput) {
  if (!stopForInput || !CooperativeAbort::shouldAbortLongTask()) return false;
  CooperativeAbort::markAborted();
  return true;
}

}  // namespace

std::unique_ptr<PageLine> PageLine::make(std::unique_ptr<TextBlock> block, const int16_t xPos, const int16_t yPos,
                                         BuildArena* const arena, TextBlock::ArenaRoom* const room) {
  void* const at = block != nullptr && arena != nullptr && room != nullptr
                       ? room->placeObject(*arena, sizeof(PageLine), alignof(PageLine))
                       : nullptr;
  if (at != nullptr) {
    block->setHolderInArena();
    return std::unique_ptr<PageLine>(new (at) PageLine(std::move(block), xPos, yPos));
  }
  return makeUniqueNoThrow<PageLine>(std::move(block), xPos, yPos);
}

void PageLine::render(GfxRenderer& renderer, const int fontId, const int xOffset, const int yOffset) {
  block->render(renderer, fontId, xPos + xOffset, yPos + yOffset);
}

bool PageLine::serialize(serialization::BufferedFileWriter& out) {
  out.writePod(xPos);
  out.writePod(yPos);

  // serialize TextBlock pointed to by PageLine
  return block->serialize(out);
}

std::unique_ptr<PageLine> PageLine::deserialize(serialization::BufferedFileReader& in, BuildArena* scratch) {
  int16_t xPos;
  int16_t yPos;
  in.readPod(xPos);
  in.readPod(yPos);

  auto tb = TextBlock::deserialize(in, scratch);
  if (!tb) {
    LOG_ERR("PGE", "PageLine: TextBlock deserialize failed");
    return nullptr;
  }
  return std::unique_ptr<PageLine>(new PageLine(std::move(tb), xPos, yPos));
}

void PageImage::render(GfxRenderer& renderer, const int fontId, const int xOffset, const int yOffset) {
  (void)fontId;
  imageBlock->render(renderer, xPos + xOffset, yPos + yOffset);
}

void PageImage::renderWithForceLoad(GfxRenderer& renderer, const int xOffset, const int yOffset, const bool forceLoad,
                                    const bool monochromeOutput, const bool alsoCacheOtherVariant) {
  imageBlock->render(renderer, xPos + xOffset, yPos + yOffset, forceLoad, monochromeOutput, alsoCacheOtherVariant);
}

void PageImage::warmGrayVariant(GfxRenderer& renderer, const int xOffset, const int yOffset, const bool forceLoad) {
  imageBlock->warmGrayVariant(renderer, xPos + xOffset, yPos + yOffset, forceLoad);
}

bool PageImage::serialize(serialization::BufferedFileWriter& out) {
  out.writePod(xPos);
  out.writePod(yPos);
  // A flags byte, and the link's hash after it when it has one: a block image costs one byte.
  const uint8_t flags = static_cast<uint8_t>((inLine_ ? kInLine : 0) | (linkHash() != 0 ? kLinked : 0));
  out.writePod(flags);
  if (linkHash() != 0) out.writePod(linkHash());

  // serialize ImageBlock
  return imageBlock->serialize(out);
}

std::unique_ptr<PageImage> PageImage::deserialize(serialization::BufferedFileReader& in) {
  int16_t xPos;
  int16_t yPos;
  in.readPod(xPos);
  in.readPod(yPos);
  uint8_t flags = 0;
  in.readPod(flags);
  if ((flags & ~(kInLine | kLinked)) != 0) {
    LOG_ERR("PGE", "PageImage: unknown flags 0x%02X", flags);
    return nullptr;
  }
  uint32_t linkHash = 0;
  if ((flags & kLinked) != 0) in.readPod(linkHash);

  auto ib = ImageBlock::deserialize(in);
  if (!ib) {
    LOG_ERR("PGE", "PageImage: ImageBlock deserialize failed");
    return nullptr;
  }
  return std::unique_ptr<PageImage>(new PageImage(std::move(ib), xPos, yPos, (flags & kInLine) != 0, linkHash));
}

void PageHR::render(GfxRenderer& renderer, const int fontId, const int xOffset, const int yOffset) {
  (void)fontId;
  renderer.drawLine(xPos + xOffset, yPos + yOffset, xPos + xOffset + width - 1, yPos + yOffset);
}

bool PageHR::serialize(serialization::BufferedFileWriter& out) {
  out.writePod(xPos);
  out.writePod(yPos);
  out.writePod(width);
  return true;
}

std::unique_ptr<PageHR> PageHR::deserialize(serialization::BufferedFileReader& in) {
  int16_t xPos, yPos, width;
  in.readPod(xPos);
  in.readPod(yPos);
  in.readPod(width);
  return std::unique_ptr<PageHR>(new PageHR(xPos, yPos, width));
}

namespace {
// Where a cell's lines end: where the next one would stand, and how far down their letters reach, which is further
// under a tight spacing. The cell's graphic goes below both.
struct CellTextEnd {
  int nextLine;
  int letters;
  int graphic() const { return std::max(nextLine, letters); }
};

// The one walk down a cell's lines, for the layout and the drawing: `onLine(line, y)` for each, the first at `y`. A
// line takes the height it does in the text around the table: by its largest word, and with its ruby's band.
template <typename OnLine>
CellTextEnd walkCellLines(const GfxRenderer& renderer, const TableCell& cell, const int fontId,
                          const uint16_t lineHeight, const int y, OnLine&& onLine) {
  CellTextEnd end{y, y};
  for (const auto& line : cell.lines) {
    onLine(*line, end.nextLine);
    end.letters = std::max(end.letters, end.nextLine + line->textHeight(renderer, fontId));
    end.nextLine += lineHeight * line->maxSizePct() / 100 + line->annotationBand(renderer, fontId);
  }
  return end;
}

// Letters that reach below their line's height may take the padding under them, but for this much of it: at the usual
// spacings a row is no taller for them.
constexpr int kClearAboveRowLine = 2;

// One edge of a box as strips along its side: `length` long from (x, y), `side.width` deep inward. Ported from
// crosspoint-reader PR #3891 (Justin Mitchell, @itsthisjustin), its drawBorderEdge.
void drawBoxEdge(const GfxRenderer& renderer, const int x, const int y, const int length, const PageBox::Edge& side,
                 const bool horizontal) {
  const int depth = side.width;
  const auto strip = [&](const int offset, const int along, const int span, const int thickness) {
    if (horizontal) {
      renderer.fillRect(x + along, y + offset, span, thickness, true);
    } else {
      renderer.fillRect(x + offset, y + along, thickness, span, true);
    }
  };
  switch (side.style) {
    case CssBorderStyle::Double:
      // Two lines and the gap between them; under three pixels there is no gap to leave, and the line is solid.
      if (depth >= 3) {
        const int line = depth / 3;
        strip(0, 0, length, line);
        strip(depth - line, 0, length, line);
        return;
      }
      break;
    case CssBorderStyle::Dotted:
    case CssBorderStyle::Dashed: {
      const bool dotted = side.style == CssBorderStyle::Dotted;
      const int dash = dotted ? depth : std::max(3, depth * 3);
      const int gap = dotted ? std::max(2, depth) : std::max(2, depth * 2);
      for (int along = 0; along < length; along += dash + gap) strip(0, along, std::min(dash, length - along), depth);
      return;
    }
    case CssBorderStyle::Unset:
    case CssBorderStyle::None:
      return;
    case CssBorderStyle::Solid:
      break;
  }
  strip(0, 0, length, depth);
}
}  // namespace

void PageBox::render(GfxRenderer& renderer, const int fontId, const int xOffset, const int yOffset) {
  (void)fontId;
  // The black-and-white pass only. The same element list draws the anti-aliasing planes and the one-pass gray mask,
  // where a shade would mark its pixels gray and a line would clear plane bits the text set; and the font cache's scan
  // pass is no drawing at all.
  if (renderer.getRenderMode() != GfxRenderer::BW || renderer.isFontCacheScanning()) return;
  const int x = xPos + xOffset;
  const int y = yPos + yOffset;
  // One pixel in four, ink only: anything drawn here before (the glyphs of a line above that reach into the box) stays.
  if (shaded) renderer.fillRectDither(x, y, width, height, Color::LightGray, /*keepInk=*/true);
  const Edge& top = edges[CssBox::Top];
  const Edge& right = edges[CssBox::Right];
  const Edge& bottom = edges[CssBox::Bottom];
  const Edge& left = edges[CssBox::Left];
  if (top.width > 0) drawBoxEdge(renderer, x, y, width, top, /*horizontal=*/true);
  if (bottom.width > 0) drawBoxEdge(renderer, x, y + height - bottom.width, width, bottom, /*horizontal=*/true);
  if (left.width > 0) drawBoxEdge(renderer, x, y, height, left, /*horizontal=*/false);
  if (right.width > 0) drawBoxEdge(renderer, x + width - right.width, y, height, right, /*horizontal=*/false);
}

bool PageBox::serialize(serialization::BufferedFileWriter& out) {
  out.writePod(xPos);
  out.writePod(yPos);
  out.writePod(width);
  out.writePod(height);
  for (const Edge& edge : edges) {
    out.writePod(edge.width);
    out.writePod(static_cast<uint8_t>(edge.style));
  }
  out.writePod(shaded);
  return true;
}

std::unique_ptr<PageBox> PageBox::deserialize(serialization::BufferedFileReader& in) {
  int16_t xPos = 0;
  int16_t yPos = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  Edge edges[4];
  bool shaded = false;
  in.readPod(xPos);
  in.readPod(yPos);
  in.readPod(width);
  in.readPod(height);
  for (Edge& edge : edges) {
    uint8_t style = 0;
    in.readPod(edge.width);
    in.readPod(style);
    if (edge.width > CssBox::kMaxWidthPx || style > static_cast<uint8_t>(CssBorderStyle::Dashed)) {
      LOG_ERR("PGE", "PageBox: invalid edge (width %u, style %u)", edge.width, style);
      return nullptr;
    }
    edge.style = static_cast<CssBorderStyle>(style);
  }
  in.readPod(shaded);
  if (width == 0 || height == 0) {
    LOG_ERR("PGE", "PageBox: empty box %ux%u", width, height);
    return nullptr;
  }
  auto box = makeUniqueNoThrow<PageBox>(xPos, yPos, width, height, edges, shaded);
  if (!box) LOG_ERR("PGE", "PageBox: allocation failed");
  return box;
}

int PageTableFragment::cellContentHeight(const GfxRenderer& renderer, const TableCell& cell, const int fontId,
                                         const uint16_t lineHeight) {
  const CellTextEnd end = walkCellLines(renderer, cell, fontId, lineHeight, 0, [](const TextBlock&, int) {});
  if (!cell.images.empty()) {
    int bottom = end.graphic();
    for (const auto& image : cell.images) bottom += image->getRenderedHeight();
    return bottom;
  }
  return std::max(end.nextLine, end.letters - (TABLE_CELL_PADDING - kClearAboveRowLine));
}

std::array<int, MAX_TABLE_COLS + 1> PageTableFragment::columnEdges(const int drawX) const {
  std::array<int, MAX_TABLE_COLS + 1> colX = {};
  colX[0] = drawX;
  for (uint8_t c = 0; c < columnCount; c++) colX[c + 1] = colX[c] + columnWidths[c];
  return colX;
}

template <typename OnCell>
void PageTableFragment::walkCells(const int drawX, const int drawY, OnCell&& onCell) const {
  const std::array<int, MAX_TABLE_COLS + 1> colX = columnEdges(drawX);
  int rowY = drawY;  // the line above the row, if any
  for (const TableRow& row : rows) {
    std::array<uint8_t, MAX_TABLE_COLS> firstCol = {};
    size_t count = 0;
    for (uint8_t col = 0; count < row.cells.size() && col < columnCount; ++count) {
      firstCol[count] = col;
      const uint8_t span = row.cells[count].colSpan ? row.cells[count].colSpan : 1;
      col = static_cast<uint8_t>(col + std::min<uint8_t>(span, columnCount - col));
    }
    for (size_t k = 0; k < count; ++k) {
      const size_t c = rtl ? count - 1 - k : k;
      onCell(row.cells[c], colX[firstCol[c]] + TABLE_CELL_PADDING, rowY + rowLine() + TABLE_CELL_PADDING,
             k + 1 == count);
    }
    rowY += rowLine() + row.height;
  }
}

void PageTableFragment::visitContents(const GfxRenderer& renderer, const int fontId, const int xOffset,
                                      const int yOffset, const ContentVisitor& visitor) const {
  walkCells(xPos + xOffset, yPos + yOffset, [&](const TableCell& cell, const int x, const int y, const bool lastOfRow) {
    int imageY = walkCellLines(renderer, cell, fontId, lineHeight, y, [&](const TextBlock& line, const int lineY) {
                   visitor.line(visitor.ctx, line, x, lineY);
                 }).graphic();
    for (const auto& image : cell.images) {
      visitor.picture(visitor.ctx, *image, x, imageY);
      imageY += image->getRenderedHeight();
    }
    visitor.cellEnd(visitor.ctx, lastOfRow);
  });
}

void Page::visitTextLines(const GfxRenderer& renderer, const int fontId, const int xOffset, const int yOffset,
                          void* const ctx, const TextLineVisitor visit) const {
  using Start = PageTextLine::Start;
  struct Walk {
    void* ctx;
    TextLineVisitor visit;
    Start next;
    void line(const TextBlock& block, const int x, const int y) {
      if (!block.valid()) return;
      visit(ctx, {block, x, y, next});
      next = Start::Follows;
    }
  } walk{ctx, visit, Start::Follows};
  const PageTableFragment::ContentVisitor cells{
      &walk, [](void* w, const TextBlock& line, const int x, const int y) { static_cast<Walk*>(w)->line(line, x, y); },
      [](void*, const ImageBlock&, int, int) {},
      [](void* w, const bool lastOfRow) {
        // A cell without text leaves the row's start to the next one.
        Start& next = static_cast<Walk*>(w)->next;
        if (lastOfRow) {
          next = Start::TableRow;
        } else if (next == Start::Follows) {
          next = Start::Cell;
        }
      }};
  for (const auto& element : elements) {
    switch (element->getTag()) {
      case TAG_PageLine: {
        const auto& line = static_cast<const PageLine&>(*element);
        if (line.getBlock()) walk.line(*line.getBlock(), line.xPos + xOffset, line.yPos + yOffset);
        break;
      }
      case TAG_PageTable:
        walk.next = Start::TableRow;
        static_cast<const PageTableFragment&>(*element).visitContents(renderer, fontId, xOffset, yOffset, cells);
        walk.next = Start::Below;
        break;
      case TAG_PageImage:
      case TAG_PageHR:
      case TAG_PageBox:
        break;
    }
  }
}

void PageTableFragment::render(GfxRenderer& renderer, const int fontId, const int xOffset, const int yOffset) {
  const int drawX = xPos + xOffset;
  const int drawY = yPos + yOffset;

  if (hasBorder) {
    renderer.drawRect(drawX, drawY, totalWidth, totalHeight, true);
  }

  walkCells(drawX, drawY, [&](const TableCell& cell, const int x, const int y, bool) {
    const CellTextEnd textEnd =
        walkCellLines(renderer, cell, fontId, lineHeight, y,
                      [&](const TextBlock& line, const int lineY) { line.render(renderer, fontId, x, lineY); });
    // In-cell graphics, drawn below the cell text. Always 1-bit (BW) thumbnails:
    // the decode/cache machinery lives in ImageBlock; the BW cache is built during
    // the warm pass and simply blitted here (and again in grayscale strip passes).
    int imageY = textEnd.graphic();
    for (const auto& image : cell.images) {
      image->render(renderer, x, imageY, /*forceLoad=*/true, /*monochromeOutput=*/true);
      imageY += image->getRenderedHeight();
    }
  });
  if (!hasBorder) return;

  // The lines between. Column separators are drawn per row rather than as full-height
  // lines, because a colspan cell has no internal boundaries to draw. rowY: the line above the row.
  const std::array<int, MAX_TABLE_COLS + 1> colX = columnEdges(drawX);
  int rowY = drawY;
  for (size_t r = 0; r < rows.size(); r++) {
    const TableRow& row = rows[r];
    // The last row's separators run to the bottom border, matching the outer rect.
    const int nextRowY = rowY + rowLine() + row.height;
    const int sepBottom = (r + 1 < rows.size()) ? nextRowY - 1 : drawY + totalHeight - 1;
    uint8_t col = 0;
    for (const TableCell& cell : row.cells) {
      if (col >= columnCount) break;
      col = static_cast<uint8_t>(col + std::min<uint8_t>(cell.colSpan ? cell.colSpan : 1, columnCount - col));
      if (col < columnCount) renderer.drawLine(colX[col], rowY, colX[col], sepBottom, true);
    }
    rowY = nextRowY;
    // Draw horizontal separator between rows (skip after last row)
    if (r + 1 < rows.size()) {
      const int sepLineWidth = row.isHeaderRow ? 2 : 1;
      renderer.drawLine(drawX, rowY, drawX + totalWidth - 1, rowY, sepLineWidth, true);
    }
  }
}

void PageTableFragment::renderImagesGray8(GfxRenderer& renderer, const int fontId, const int xOffset, const int yOffset,
                                          uint8_t* canvas, const uint16_t stride, Gray8Pictures& count) const {
  if (!HalDisplay::kMayLendGray8Canvas) return;  // no canvas in this build
  walkCells(xPos + xOffset, yPos + yOffset, [&](const TableCell& cell, const int x, const int y, bool) {
    if (cell.images.empty()) return;
    int imageY = walkCellLines(renderer, cell, fontId, lineHeight, y, [](const TextBlock&, int) {}).graphic();
    for (const auto& image : cell.images) {
      count.offered++;
      if (image->renderGray8(renderer, x, imageY, canvas, stride)) count.inGray++;
      imageY += image->getRenderedHeight();
    }
  });
}

bool PageTableFragment::hasImages() const {
  for (const auto& row : rows) {
    for (const auto& cell : row.cells) {
      if (!cell.images.empty()) return true;
    }
  }
  return false;
}

bool PageTableFragment::hasUncachedImages(const bool forceLoad, const bool monochromeOutput,
                                          const bool alsoWarmGrayscale) const {
  for (const auto& row : rows) {
    for (const auto& cell : row.cells) {
      for (const auto& image : cell.images) {
        if (image->wouldShowPlaceholder(forceLoad, monochromeOutput)) continue;
        const bool cached = monochromeOutput ? image->hasPixelCache() : image->hasGrayscaleCache();
        if (!cached) return true;
        if (alsoWarmGrayscale && monochromeOutput && !image->hasGrayVariantCache()) return true;
      }
    }
  }
  return false;
}

bool PageTableFragment::warmCellImages(GfxRenderer& renderer, const bool forceLoad, const bool monochromeOutput,
                                       const bool alsoWarmGrayscale, const bool stopForInput) const {
  for (const auto& row : rows) {
    for (const auto& cell : row.cells) {
      for (const auto& image : cell.images) {
        if (image->wouldShowPlaceholder(forceLoad, monochromeOutput)) continue;
        const bool cached = monochromeOutput ? image->hasPixelCache() : image->hasGrayscaleCache();
        // The decode is the heap-hungry work; do it now (caller has freed the secondary buffer).
        // The cache is position-independent, so warm at the origin — the framebuffer write is
        // discarded by the caller's clearScreen().
        if (!cached) {
          if (inputEndsWarm(stopForInput)) return false;
          const uint32_t shortBefore = image_scratch::heapShortCount();
          image->render(renderer, 0, 0, forceLoad, monochromeOutput);
          if (CooperativeAbort::wasAborted()) return false;  // see Page::warmImageCaches
          if (refusalEndsWarm(*image, shortBefore, monochromeOutput)) return false;
        }
        if (alsoWarmGrayscale && monochromeOutput && !image->hasGrayVariantCache()) {
          if (inputEndsWarm(stopForInput)) return false;
          const uint32_t shortBefore = image_scratch::heapShortCount();
          image->warmGrayVariant(renderer, 0, 0, forceLoad);
          if (CooperativeAbort::wasAborted()) return false;
          if (refusalEndsWarm(*image, shortBefore, /*monochromeOutput=*/false)) return false;
        }
      }
    }
  }
  return true;
}

bool PageTableFragment::serialize(serialization::BufferedFileWriter& out) {
  out.writePod(xPos);
  out.writePod(yPos);
  out.writePod(columnCount);
  out.writePod(totalWidth);
  out.writePod(totalHeight);
  out.writePod(lineHeight);
  out.writePod(static_cast<uint8_t>((hasBorder ? kBorder : 0) | (rtl ? kRtl : 0)));
  for (uint8_t c = 0; c < columnCount; c++) out.writePod(columnWidths[c]);
  const uint16_t rowCount = static_cast<uint16_t>(rows.size());
  out.writePod(rowCount);
  for (const auto& row : rows) {
    out.writePod(row.height);
    out.writePod(row.isHeaderRow);
    const uint8_t cellCount = static_cast<uint8_t>(row.cells.size());
    out.writePod(cellCount);
    for (const auto& cell : row.cells) {
      out.writePod(cell.isHeader);
      out.writePod(cell.colSpan);
      const uint8_t lineCount = static_cast<uint8_t>(cell.lines.size());
      out.writePod(lineCount);
      for (const auto& line : cell.lines) {
        if (!line->serialize(out)) return false;
      }
      const uint8_t imageCount = static_cast<uint8_t>(cell.images.size());  // MAX_CELL_IMAGES at most
      out.writePod(imageCount);
      for (const auto& image : cell.images) {
        out.writePod(image->linkHash());
        if (!image->serialize(out)) return false;
      }
    }
  }
  return true;
}

std::unique_ptr<PageTableFragment> PageTableFragment::deserialize(serialization::BufferedFileReader& in,
                                                                  BuildArena* scratch) {
  int16_t xPos, yPos;
  in.readPod(xPos);
  in.readPod(yPos);

  uint8_t columnCount;
  uint16_t totalWidth, totalHeight, lineHeight;
  in.readPod(columnCount);
  in.readPod(totalWidth);
  in.readPod(totalHeight);
  in.readPod(lineHeight);

  if (columnCount == 0 || columnCount > MAX_TABLE_COLS) {
    LOG_ERR("PGE", "TableFragment: invalid columnCount %u", columnCount);
    return nullptr;
  }

  uint8_t flags = 0;
  in.readPod(flags);
  if ((flags & ~(kBorder | kRtl)) != 0) {
    LOG_ERR("PGE", "TableFragment: unknown flags 0x%02X", flags);
    return nullptr;
  }

  TableColumnWidths columnWidths{};
  uint32_t widthSum = 0;
  for (uint8_t c = 0; c < columnCount; c++) {
    in.readPod(columnWidths[c]);
    widthSum += columnWidths[c];
  }
  if (widthSum != totalWidth) {
    LOG_ERR("PGE", "TableFragment: columns of %u px in a table of %u", static_cast<unsigned>(widthSum), totalWidth);
    return nullptr;
  }

  uint16_t rowCount;
  in.readPod(rowCount);
  if (rowCount > MAX_TABLE_ROWS) {
    LOG_ERR("PGE", "TableFragment: invalid rowCount %u", rowCount);
    return nullptr;
  }

  std::vector<TableRow> rows;
  rows.reserve(rowCount);
  for (uint16_t r = 0; r < rowCount; r++) {
    TableRow row;
    in.readPod(row.height);
    in.readPod(row.isHeaderRow);
    uint8_t cellCount;
    in.readPod(cellCount);
    if (cellCount > MAX_TABLE_COLS) {
      LOG_ERR("PGE", "TableFragment: invalid cellCount %u in row %u", cellCount, r);
      return nullptr;
    }
    row.cells.reserve(cellCount);
    for (uint8_t c = 0; c < cellCount; c++) {
      TableCell cell;
      in.readPod(cell.isHeader);
      in.readPod(cell.colSpan);
      if (cell.colSpan == 0 || cell.colSpan > columnCount) {
        LOG_ERR("PGE", "TableFragment: invalid colSpan %u at row %u cell %u", cell.colSpan, r, c);
        return nullptr;
      }
      uint8_t lineCount;
      in.readPod(lineCount);
      if (lineCount > MAX_CELL_LINES) {
        LOG_ERR("PGE", "TableFragment: invalid lineCount %u at row %u cell %u", lineCount, r, c);
        return nullptr;
      }
      cell.lines.reserve(lineCount);
      for (uint8_t l = 0; l < lineCount; l++) {
        auto tb = TextBlock::deserialize(in, scratch);
        if (!tb) {
          LOG_ERR("PGE", "TableFragment: TextBlock deserialize failed at row %u cell %u line %u", r, c, l);
          return nullptr;
        }
        cell.lines.push_back(std::move(tb));
      }
      uint8_t imageCount = 0;
      in.readPod(imageCount);
      if (imageCount > MAX_CELL_IMAGES) {
        LOG_ERR("PGE", "TableFragment: invalid imageCount %u at row %u cell %u", imageCount, r, c);
        return nullptr;
      }
      if (imageCount > 0 && !heapReserveFor(cell.images, imageCount)) {
        LOG_ERR("PGE", "TableFragment: no heap for %u images at row %u cell %u", imageCount, r, c);
        return nullptr;
      }
      for (uint8_t i = 0; i < imageCount; i++) {
        uint32_t linkHash = 0;
        in.readPod(linkHash);
        auto image = ImageBlock::deserialize(in);
        if (!image) {
          LOG_ERR("PGE", "TableFragment: ImageBlock deserialize failed at row %u cell %u", r, c);
          return nullptr;
        }
        image->setLinkHash(linkHash);
        cell.images.push_back(std::move(image));
      }
      row.cells.push_back(std::move(cell));
    }
    rows.push_back(std::move(row));
  }

  return std::unique_ptr<PageTableFragment>(new PageTableFragment(columnCount, columnWidths, totalWidth, totalHeight,
                                                                  lineHeight, std::move(rows), xPos, yPos,
                                                                  (flags & kBorder) != 0, (flags & kRtl) != 0));
}

void Page::render(GfxRenderer& renderer, const int fontId, const int xOffsetIn, const int yOffsetIn,
                  const bool forceLoadLargeImages, const bool monochromeOutput) const {
  int xOffset = xOffsetIn;
  int yOffset = yOffsetIn;
  const PageFrameScope scope(renderer, *this, xOffset, yOffset);
  for (auto& element : elements) {
    if (element->getTag() == TAG_PageImage) {
      static_cast<PageImage&>(*element).renderWithForceLoad(renderer, xOffset, yOffset, forceLoadLargeImages,
                                                            monochromeOutput);
    } else {
      element->render(renderer, fontId, xOffset, yOffset);
    }
  }
}

void Page::renderImagesFromGrayscaleCache(GfxRenderer& renderer, const int xOffsetIn, const int yOffsetIn) const {
  int xOffset = xOffsetIn;
  int yOffset = yOffsetIn;
  const PageFrameScope scope(renderer, *this, xOffset, yOffset);
  for (const auto& element : elements) {
    if (element->getTag() != TAG_PageImage) continue;
    const auto& pi = static_cast<const PageImage&>(*element);
    const auto& ib = pi.getImageBlock();
    ib.renderGrayscaleFromCache(renderer, pi.xPos + xOffset, pi.yPos + yOffset);
  }
}

Gray8Pictures Page::renderImagesGray8(GfxRenderer& renderer, const int fontId, const int xOffsetIn, const int yOffsetIn,
                                      uint8_t* canvas, const uint16_t stride) const {
  int xOffset = xOffsetIn;
  int yOffset = yOffsetIn;
  const PageFrameScope scope(renderer, *this, xOffset, yOffset);
  Gray8Pictures count;
  for (const auto& element : elements) {
    if (element->getTag() == TAG_PageTable) {
      static_cast<const PageTableFragment&>(*element).renderImagesGray8(renderer, fontId, xOffset, yOffset, canvas,
                                                                        stride, count);
      continue;
    }
    if (element->getTag() != TAG_PageImage) continue;
    const auto& pi = static_cast<const PageImage&>(*element);
    count.offered++;
    if (pi.getImageBlock().renderGray8(renderer, pi.xPos + xOffset, pi.yPos + yOffset, canvas, stride)) {
      count.inGray++;
    }
  }
  return count;
}

void Page::warmImageCaches(GfxRenderer& renderer, const int xOffsetIn, const int yOffsetIn,
                           const bool forceLoadLargeImages, const bool monochromeOutput, const bool alsoWarmGrayscale,
                           const bool redecodeCoarse, const bool stopForInput) const {
  int xOffset = xOffsetIn;
  int yOffset = yOffsetIn;
  const PageFrameScope scope(renderer, *this, xOffset, yOffset);
  // Only do the costly decode pass when there's at least one image that would
  // actually require a PNG/JPG decoder allocation. Cached and placeholder paths
  // do not need the contiguous heap headroom, so skipping the iteration entirely
  // saves the no-op overhead on text-only pages (the common case).
  //
  // A decode that bails for pending input (CooperativeAbort) ends the whole warm: every later
  // decode here would bail the same way, one after the other, while the input waits -- the
  // grayscale companion of an aborted image added ~130 ms to the page turn on the X3. The latch
  // is cleared first so a stale abort from an earlier task cannot end this one, and left set on
  // the way out for the caller to read.
  CooperativeAbort::clearAborted();
  for (auto& element : elements) {
    if (CooperativeAbort::wasAborted()) return;
    if (element->getTag() == TAG_PageTable) {
      if (!static_cast<const PageTableFragment&>(*element).warmCellImages(
              renderer, forceLoadLargeImages, monochromeOutput, alsoWarmGrayscale, stopForInput)) {
        return;
      }
      continue;
    }
    if (element->getTag() != TAG_PageImage) continue;
    const auto& ib = static_cast<const PageImage&>(*element).getImageBlock();
    if (ib.wouldShowPlaceholder(forceLoadLargeImages, monochromeOutput)) continue;
    // A cache stamped coarse is out of the way of the decodes below, and back on every way out unless they replace it.
    std::optional<ImageBlock::CoarseRedecodeScope> coarse;
    if (redecodeCoarse) coarse.emplace(ib, monochromeOutput, alsoWarmGrayscale && monochromeOutput);
    // Check whether the appropriate cache already exists
    const bool alreadyCached = monochromeOutput ? ib.hasPixelCache() : ib.hasGrayscaleCache();
    // Both variants missing and both wanted: ask the decoder for them in a single inflate
    // instead of paying two. Requires BOTH to be absent — if the BW cache is already on disk
    // the merged pass would redo work that is already done, so the plain second pass below is
    // the cheaper route.
    // Only the Bayer variant is a companion of the 1-bit one: the 8-bit gray cache has a decode of its own.
    const bool mergeVariants = alsoWarmGrayscale && monochromeOutput && !alreadyCached &&
                               ImageBlock::grayVariant() == ImageBlock::GrayVariant::Bayer && !ib.hasGrayscaleCache();
    if (!alreadyCached) {
      if (inputEndsWarm(stopForInput)) return;
      const uint32_t shortBefore = image_scratch::heapShortCount();
      static_cast<PageImage&>(*element).renderWithForceLoad(renderer, xOffset, yOffset, forceLoadLargeImages,
                                                            monochromeOutput, mergeVariants);
      if (CooperativeAbort::wasAborted()) return;
      if (refusalEndsWarm(ib, shortBefore, monochromeOutput)) return;
    }
    // Second decode for the other variant when AA needs the grayscale planes on top of
    // the BW frame. Skipped when monochromeOutput is already false — that pass wrote the
    // grayscale cache itself — and skipped when the merged pass above already produced it.
    // Left in place as the fallback that keeps this correct for every decoder and every
    // failure: the companion is best-effort (JPEG and GIF ignore it, and its cache file can
    // fail to open on its own), so the re-check is what makes it safe to ask for.
    if (alsoWarmGrayscale && monochromeOutput && !ib.hasGrayVariantCache()) {
      if (inputEndsWarm(stopForInput)) return;
      const uint32_t shortBefore = image_scratch::heapShortCount();
      static_cast<PageImage&>(*element).warmGrayVariant(renderer, xOffset, yOffset, forceLoadLargeImages);
      if (refusalEndsWarm(ib, shortBefore, /*monochromeOutput=*/false)) return;
    }
  }
}

bool Page::hasPlaceholderImages(const bool forceLoadLargeImages, const bool monochromeOutput) const {
  for (const auto& el : elements) {
    if (el->getTag() == TAG_PageImage) {
      if (static_cast<const PageImage&>(*el).getImageBlock().wouldShowPlaceholder(forceLoadLargeImages,
                                                                                  monochromeOutput)) {
        return true;
      }
    }
  }
  return false;
}

bool Page::allImagesArePlaceholders(const bool forceLoadLargeImages, const bool monochromeOutput) const {
  bool anyImage = false;
  for (const auto& el : elements) {
    if (el->getTag() == TAG_PageImage) {
      anyImage = true;
      if (!static_cast<const PageImage&>(*el).getImageBlock().wouldShowPlaceholder(forceLoadLargeImages,
                                                                                   monochromeOutput)) {
        return false;
      }
    }
  }
  return anyImage;
}

bool Page::renderTextOnly(GfxRenderer& renderer, const int fontId, const int xOffsetIn, const int yOffsetIn,
                          const bool abortable) const {
  int xOffset = xOffsetIn;
  int yOffset = yOffsetIn;
  const PageFrameScope scope(renderer, *this, xOffset, yOffset);
  for (auto& element : elements) {
    // Scan every non-image element so prewarm covers text from table fragments
    // and other composite text containers, not only plain PageLine entries.
    if (element->getTag() == TAG_PageImage) {
      continue;
    }
    // Per-element granularity: a page is tens of elements, so the smallest uninterruptible
    // unit becomes one line instead of a whole plane (~440 ms measured on both devices).
    // Deliberately no markAborted() here — the grayscale pass reports its own outcome through
    // GrayscaleTimings::aborted, and setting the shared latch would be read by the image
    // decoders' retry logic, which this has nothing to do with.
    if (abortable && CooperativeAbort::shouldAbortLongTask()) {
      return false;
    }
    element->render(renderer, fontId, xOffset, yOffset);
  }
  return true;
}

bool Page::serialize(serialization::BufferedFileWriter& out) const {
  // Clamped to what deserialize() accepts; the overflow is reported by Section::onPageComplete.
  const uint16_t count = static_cast<uint16_t>(std::min<size_t>(elements.size(), MAX_ELEMENTS));
  out.writePod(count);
  out.writePod(verticalBlockExtent);
  out.writePod(static_cast<uint8_t>(startsAtBreak));

  for (uint16_t i = 0; i < count; ++i) {
    const auto& el = elements[i];
    // Use getTag() method to determine type
    out.writePod(static_cast<uint8_t>(el->getTag()));

    if (!el->serialize(out)) {
      return false;
    }
  }

  // Serialize footnotes (clamp to MAX_FOOTNOTES_PER_PAGE to match addFootnote/deserialize limits)
  const uint16_t fnCount = std::min<uint16_t>(footnotes.size(), MAX_FOOTNOTES_PER_PAGE);
  out.writePod(fnCount);
  for (uint16_t i = 0; i < fnCount; i++) {
    const auto& fn = footnotes[i];
    if (!out.write(fn.number, sizeof(fn.number)) || !out.write(fn.href, sizeof(fn.href))) {
      LOG_ERR("PGE", "Failed to write footnote");
      return false;
    }
  }

  return true;
}

std::unique_ptr<Page> Page::deserialize(serialization::BufferedFileReader& in, BuildArena* scratch) {
  auto page = std::unique_ptr<Page>(new Page());

  uint16_t count = 0;
  if (!in.read(&count, sizeof(count))) {
    LOG_ERR("PGE", "Deserialization failed: missing element count");
    return nullptr;
  }

  // Guard a corrupt cache header from reserving an absurd number of elements. A real page is
  // bounded by screen-height/min-line-height plus images/tables — well under this cap, and
  // serialize() clamps to the same constant.
  if (count > MAX_ELEMENTS) {
    LOG_ERR("PGE", "Deserialization failed: element count %u exceeds maximum", count);
    return nullptr;
  }

  if (!in.read(&page->verticalBlockExtent, sizeof(page->verticalBlockExtent))) {
    LOG_ERR("PGE", "Deserialization failed: missing block extent");
    return nullptr;
  }
  uint8_t startsAtBreak = 0;
  if (!in.read(&startsAtBreak, sizeof(startsAtBreak))) {
    LOG_ERR("PGE", "Deserialization failed: missing page start");
    return nullptr;
  }
  page->startsAtBreak = startsAtBreak != 0;

  page->elements.reserve(count);
  for (uint16_t i = 0; i < count; i++) {
    uint8_t tag;
    in.readPod(tag);

    if (tag == TAG_PageLine) {
      auto pl = PageLine::deserialize(in, scratch);
      if (!pl) return nullptr;
      page->elements.push_back(std::move(pl));
    } else if (tag == TAG_PageImage) {
      auto pi = PageImage::deserialize(in);
      if (!pi) return nullptr;
      page->elements.push_back(std::move(pi));
    } else if (tag == TAG_PageTable) {
      auto pt = PageTableFragment::deserialize(in, scratch);
      if (!pt) return nullptr;
      page->elements.push_back(std::move(pt));
    } else if (tag == TAG_PageHR) {
      auto hr = PageHR::deserialize(in);
      if (!hr) return nullptr;
      page->elements.push_back(std::move(hr));
    } else if (tag == TAG_PageBox) {
      auto box = PageBox::deserialize(in);
      if (!box) return nullptr;
      page->elements.push_back(std::move(box));
    } else {
      LOG_ERR("PGE", "Deserialization failed: Unknown tag %u", tag);
      return nullptr;
    }
  }

  // Deserialize footnotes
  uint16_t fnCount;
  in.readPod(fnCount);
  if (fnCount > MAX_FOOTNOTES_PER_PAGE) {
    LOG_ERR("PGE", "Invalid footnote count %u", fnCount);
    return nullptr;
  }
  // Every link on the page is an entry, not only notes: a contents or index page reaches the cap,
  // 64 x 128 B = 8 KB in one block, on every load of it (draw, pre-render, image lane). Without
  // the block the page still draws, only its links are not tappable -- better than the abort a
  // failed resize is on the device.
  if (fnCount > 0 && !heapHasBlockFor(fnCount * sizeof(FootnoteEntry))) {
    LOG_ERR("PGE", "No %u-byte block for %u footnotes; page loads without them",
            static_cast<unsigned>(fnCount * sizeof(FootnoteEntry)), fnCount);
    return page;  // the footnotes are the last thing in the record, nothing after them to skip to
  }
  page->footnotes.resize(fnCount);
  for (uint16_t i = 0; i < fnCount; i++) {
    auto& entry = page->footnotes[i];
    if (!in.read(entry.number, sizeof(entry.number)) || !in.read(entry.href, sizeof(entry.href))) {
      LOG_ERR("PGE", "Failed to read footnote %u", i);
      return nullptr;
    }
    entry.number[sizeof(entry.number) - 1] = '\0';
    entry.href[sizeof(entry.href) - 1] = '\0';
  }

  return page;
}
