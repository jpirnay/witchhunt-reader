#pragma once
#include <HalStorage.h>
#include <HeapFit.h>

#include <algorithm>
#include <array>
#include <memory>
#include <new>  // std::destroying_delete_t
#include <string>
#include <utility>
#include <vector>

class BuildArena;  // lib/Memory -- optional storage for TextBlock bytes on deserialize, and a built line's PageLine
#ifdef BUILD_ARENA_TRACE
#include <BuildArena.h>  // the rewind fill a destroyed element checks its bytes against

#include <cstdio>
#include <cstdlib>
#endif
namespace serialization {
class BufferedFileWriter;  // lib/Serialization -- where a block writes itself
class BufferedFileReader;  // and where it reads itself back
}  // namespace serialization

#include "FootnoteEntry.h"
#include "blocks/ImageBlock.h"
#include "blocks/TextBlock.h"
#include "css/CssStyle.h"

static constexpr uint8_t MAX_TABLE_COLS = 8;
static constexpr uint16_t MAX_TABLE_ROWS = 48;
static constexpr uint8_t TABLE_CELL_PADDING = 5;
static constexpr uint16_t MIN_COL_INNER_WIDTH = 24;
// A table's column widths in pixels, padding included, from the left; what is past its column count is 0.
using TableColumnWidths = std::array<uint16_t, MAX_TABLE_COLS>;
static constexpr uint8_t MAX_CELL_LINES = 64;
// Cap on the rendered height of an in-cell graphic, so a single image never blows
// a row past the viewport (which would force the paragraph fallback and drop it).
static constexpr uint16_t MAX_CELL_IMAGE_HEIGHT = 240;
// The pictures of one cell in a grid row; a cell with more goes out as paragraphs.
static constexpr uint8_t MAX_CELL_IMAGES = 32;

enum PageElementTag : uint8_t {
  TAG_PageLine = 1,
  TAG_PageImage = 2,
  TAG_PageTable = 3,
  TAG_PageHR = 4,
  TAG_PageBox = 5,
};

// represents something that has been added to a page
class PageElement {
 public:
  int16_t xPos;
  int16_t yPos;
  explicit PageElement(const int16_t xPos, const int16_t yPos) : xPos(xPos), yPos(yPos) {}
  virtual ~PageElement() = default;
  virtual void render(GfxRenderer& renderer, int fontId, int xOffset, int yOffset) = 0;
  virtual bool serialize(serialization::BufferedFileWriter& out) = 0;
  virtual PageElementTag getTag() const = 0;  // Add type identification

  // Every delete of a page element comes here (a C++20 destroying operator delete, so std::unique_ptr<PageElement> and
  // each element type's own std::unique_ptr stay the types everywhere): it runs the element's virtual destructor, and
  // gives the memory back to the heap only when the heap made the element. A PageLine laid out in a build's page block
  // (PageLine::make) goes with that block's rewind; no other element is built in an arena. Every element type derives
  // from PageElement alone, so `element` is the address its allocation returned. Defined in the class, as TextBlock's
  // is. GCC 16 (the host tests') still reports -Wmismatched-new-delete where an element is destroyed right after its
  // nothrow new without this delete inlined: a false positive, the heap path's ::operator delete frees a nothrow new.
  // Arrange such a site so nothing refuses the element once it is made (ChapterHtmlSlimParser::placeBoxSegment).
  static void operator delete(PageElement* const element, std::destroying_delete_t) {
#ifdef BUILD_ARENA_TRACE
    // Host only: an element whose own bytes read the rewind fill was destroyed after the arena block it lives in. Asked
    // before the virtual call below, which would read the fill as a vtable pointer.
    if (buildArenaLooksRewound(element, sizeof(PageElement))) {
      std::fprintf(stderr, "PageElement destroyed after the arena block it was built in was rewound\n");
      std::abort();
    }
#endif
    const bool inArena = builtInArena(*element);
    element->~PageElement();
    if (!inArena) ::operator delete(element);
  }

 private:
  // Whether `element` was built in a build arena: only a PageLine that says so (PageLine::objectInArena). A virtual
  // call, where a flag in this base would grow every element of a resident page by 4 B on the C3 (8 to 12). Defined
  // below PageLine, which it reads.
  static bool builtInArena(const PageElement& element);
};

// a line from a block element
class PageLine final : public PageElement {
  // Const: the line's TextBlock is held for the PageLine's whole life. Where the PageLine was built rides in this
  // block (objectInArena), and PageElement's operator delete reads it there, so a line released, reset or moved out
  // would send an arena PageLine to the heap.
  const std::unique_ptr<TextBlock> block;

 public:
  PageLine(std::unique_ptr<TextBlock> block, const int16_t xPos, const int16_t yPos)
      : PageElement(xPos, yPos), block(std::move(block)) {}
  // A laid-out line's PageLine, where its TextBlock's object goes (memory-and-parsing 9c): in `arena` as `room` lets
  // an object of the page in (TextBlock::ArenaRoom::placeObject, counted in its `displaced`), else on the heap
  // (new (std::nothrow), as before). A PageLine built in the arena lives in the caller's block of it, the page's, and
  // must be destroyed before that block is rewound, as its TextBlock must. Null when the heap refuses it; `block`
  // then goes with the refusal.
  static std::unique_ptr<PageLine> make(std::unique_ptr<TextBlock> block, int16_t xPos, int16_t yPos, BuildArena* arena,
                                        TextBlock::ArenaRoom* room);
  // Whether make() built this line in a build arena. Kept in its TextBlock's pad byte (TextBlock::holderInArena), so a
  // PageLine stays 12 B on the C3; make() puts one in an arena only when it has a TextBlock to keep the bit.
  bool objectInArena() const { return block != nullptr && block->holderInArena(); }
  const TextBlock* getBlock() const { return block.get(); }
  void render(GfxRenderer& renderer, int fontId, int xOffset, int yOffset) override;
  bool serialize(serialization::BufferedFileWriter& out) override;
  PageElementTag getTag() const override { return TAG_PageLine; }
  static std::unique_ptr<PageLine> deserialize(serialization::BufferedFileReader& in, BuildArena* scratch = nullptr);
};

inline bool PageElement::builtInArena(const PageElement& element) {
  return element.getTag() == TAG_PageLine && static_cast<const PageLine&>(element).objectInArena();
}

// New PageImage class
class PageImage final : public PageElement {
  std::unique_ptr<ImageBlock> imageBlock;
  // Set in a line of text (an inline image), not a block of its own.
  bool inLine_ = false;
  // The serialized flags byte.
  static constexpr uint8_t kInLine = 0x01;
  static constexpr uint8_t kLinked = 0x02;

 public:
  // linkHash: the link it is inside, where the block does not have it yet.
  PageImage(std::unique_ptr<ImageBlock> block, const int16_t xPos, const int16_t yPos, const bool inLine = false,
            const uint32_t linkHash = 0)
      : PageElement(xPos, yPos), imageBlock(std::move(block)), inLine_(inLine) {
    if (linkHash != 0) imageBlock->setLinkHash(linkHash);
  }
  bool isInLine() const { return inLine_; }
  uint32_t linkHash() const { return imageBlock->linkHash(); }
  void render(GfxRenderer& renderer, int fontId, int xOffset, int yOffset) override;
  void renderWithForceLoad(GfxRenderer& renderer, int xOffset, int yOffset, bool forceLoad,
                           bool monochromeOutput = true, bool alsoCacheOtherVariant = false);
  // The image's gray variant (ImageBlock::GrayVariant), decoded and cached where render() draws it.
  void warmGrayVariant(GfxRenderer& renderer, int xOffset, int yOffset, bool forceLoad);
  bool serialize(serialization::BufferedFileWriter& out) override;
  PageElementTag getTag() const override { return TAG_PageImage; }
  static std::unique_ptr<PageImage> deserialize(serialization::BufferedFileReader& in);
  const ImageBlock& getImageBlock() const { return *imageBlock; }
};

class PageHR final : public PageElement {
  int16_t width;

 public:
  PageHR(const int16_t xPos, const int16_t yPos, const int16_t width) : PageElement(xPos, yPos), width(width) {}
  void render(GfxRenderer& renderer, int fontId, int xOffset, int yOffset) override;
  bool serialize(serialization::BufferedFileWriter& out) override;
  PageElementTag getTag() const override { return TAG_PageHR; }
  static std::unique_ptr<PageHR> deserialize(serialization::BufferedFileReader& in);
};

// What a page's pictures came to on the gray canvas (Page::renderImagesGray8).
struct Gray8Pictures {
  uint16_t offered = 0;  // pictures on the page, in-cell graphics included
  uint16_t inGray = 0;   // of those, the ones whose gray is on the canvas; the rest keep what the B/W pass drew
};

// The border and background of a block's slice on this page, as CSS draws them (CssBox): the parser's box scope places
// one before the content it frames, so the shade goes under it. A box a page break cuts is left open there: no bottom
// edge before the break, no top edge after it. Drawn in the black-and-white pass only.
// Ported from crosspoint-reader PR #3891 (Justin Mitchell, @itsthisjustin), its PageBorderBox.
class PageBox final : public PageElement {
 public:
  struct Edge {
    uint8_t width = 0;  // pixels; 0 draws nothing
    CssBorderStyle style = CssBorderStyle::None;
  };
  // Edges top, right, bottom, left.
  PageBox(const int16_t xPos, const int16_t yPos, const uint16_t width, const uint16_t height, const Edge (&edges)[4],
          const bool shaded)
      : PageElement(xPos, yPos),
        width(width),
        height(height),
        edges{edges[0], edges[1], edges[2], edges[3]},
        shaded(shaded) {}
  void render(GfxRenderer& renderer, int fontId, int xOffset, int yOffset) override;
  bool serialize(serialization::BufferedFileWriter& out) override;
  PageElementTag getTag() const override { return TAG_PageBox; }
  static std::unique_ptr<PageBox> deserialize(serialization::BufferedFileReader& in);
  uint16_t getWidth() const { return width; }
  uint16_t getHeight() const { return height; }
  void setHeight(const uint16_t newHeight) { height = newHeight; }
  const Edge& getEdge(const CssBox::Side side) const { return edges[side]; }
  bool isShaded() const { return shaded; }

 private:
  uint16_t width;
  uint16_t height;
  Edge edges[4];
  bool shaded;
};

struct TableCell {
  std::vector<std::unique_ptr<TextBlock>> lines;
  std::vector<std::unique_ptr<ImageBlock>> images;  // in-cell graphics, drawn below any cell text, one under the other
  bool isHeader = false;
  // Number of grid columns this cell occupies. A row's spans always sum to the fragment's
  // columnCount (layout pads short rows), so the renderer can walk cells and accumulate.
  uint8_t colSpan = 1;
};

struct TableRow {
  std::vector<TableCell> cells;
  uint16_t height = 0;       // pixel height including 2×CELL_PADDING, without the line above it
  bool isHeaderRow = false;  // drives 2px separator below this row
};

class PageTableFragment final : public PageElement {
  uint8_t columnCount = 0;
  TableColumnWidths columnWidths{};  // add up to totalWidth
  uint16_t totalWidth = 0;
  uint16_t totalHeight = 0;
  uint16_t lineHeight = 0;  // from a cell's line to the next at the text's own size, as the rows' heights count it
  std::vector<TableRow> rows;

  // Each column's left edge, and the table's right edge last, for the table drawn at drawX.
  std::array<int, MAX_TABLE_COLS + 1> columnEdges(int drawX) const;
  // The one walk over the cells, for the drawing and for what asks where they stand: `onCell(cell, x, y, lastOfRow)`
  // for each in the order they are read, with the place of its first line in the table drawn at (drawX, drawY).
  template <typename OnCell>
  void walkCells(int drawX, int drawY, OnCell&& onCell) const;
  // In a bordered table each row stands under a line of its own, the first under the box's.
  int rowLine() const { return hasBorder ? 1 : 0; }
  bool hasBorder = true;
  bool rtl = false;  // each row's cells stand here from left to right, and are read from the right
  // The serialized flags byte.
  static constexpr uint8_t kBorder = 0x01;
  static constexpr uint8_t kRtl = 0x02;

 public:
  PageTableFragment(uint8_t colCount, const TableColumnWidths& columnWidths, uint16_t totalWidth, uint16_t totalHeight,
                    uint16_t lineHeight, std::vector<TableRow> rows, int16_t xPos, int16_t yPos, bool hasBorder = true,
                    bool rtl = false)
      : PageElement(xPos, yPos),
        columnCount(colCount),
        columnWidths(columnWidths),
        totalWidth(totalWidth),
        totalHeight(totalHeight),
        lineHeight(lineHeight),
        rows(std::move(rows)),
        hasBorder(hasBorder),
        rtl(rtl) {}

  void render(GfxRenderer& renderer, int fontId, int xOffset, int yOffset) override;
  // The height a cell's lines and its graphics take between its paddings, as render() places them: what its row's
  // height is made of. `lineHeight` as above.
  static int cellContentHeight(const GfxRenderer& renderer, const TableCell& cell, int fontId, uint16_t lineHeight);
  bool serialize(serialization::BufferedFileWriter& out) override;
  static std::unique_ptr<PageTableFragment> deserialize(serialization::BufferedFileReader& in,
                                                        BuildArena* scratch = nullptr);
  PageElementTag getTag() const override { return TAG_PageTable; }
  uint16_t getTotalHeight() const { return totalHeight; }
  uint16_t getTotalWidth() const { return totalWidth; }
  uint8_t getColumnCount() const { return columnCount; }
  const TableColumnWidths& getColumnWidths() const { return columnWidths; }
  bool getHasBorder() const { return hasBorder; }
  // Read-only view of the laid-out cells. Exists for the pipeline dump: without it no golden can
  // see table text, which is how a cell-truncation bug once survived a full corpus of goldens.
  const std::vector<TableRow>& getRows() const { return rows; }

  // What the cells hold, where render() draws it for the same offsets: cell by cell as they are read, the lines of each
  // and then its pictures, and cellEnd after them.
  struct ContentVisitor {
    void* ctx;
    void (*line)(void* ctx, const TextBlock& line, int x, int y);
    void (*picture)(void* ctx, const ImageBlock& picture, int x, int y);
    void (*cellEnd)(void* ctx, bool lastOfRow);
  };
  void visitContents(const GfxRenderer& renderer, int fontId, int xOffset, int yOffset,
                     const ContentVisitor& visitor) const;

  // In-cell graphics participate in the Page-level image passes below.
  bool hasImages() const;
  bool hasUncachedImages(bool forceLoad, bool monochromeOutput, bool alsoWarmGrayscale = false) const;
  // Decode any missing cell-image pixel caches. Position is irrelevant to the cache
  // (it is position-independent); images are warmed at the origin and the framebuffer
  // garbage is discarded by the caller's clearScreen(), mirroring the Page warm pass.
  // False when the page's warm ends here: a decode stopped for input or not begun for it (stopForInput), or one refused
  // for memory beside a section build (see Page::warmImageCaches).
  bool warmCellImages(GfxRenderer& renderer, bool forceLoad, bool monochromeOutput, bool alsoWarmGrayscale,
                      bool stopForInput) const;
  // Page::renderImagesGray8 for the in-cell graphics, each where render() draws it.
  void renderImagesGray8(GfxRenderer& renderer, int fontId, int xOffset, int yOffset, uint8_t* canvas, uint16_t stride,
                         Gray8Pictures& count) const;
};

// A line of a page's text, where the page draws it (Page::forEachTextLine).
struct PageTextLine {
  // Whether the text before the line can run on into it: a word split at the line's end, or a phrase.
  enum class Start : uint8_t {
    Follows,   // it may; the page does not tell a paragraph's next line from the first line of another
    TableRow,  // no: the first line of a table's row
    Cell,      // no: the first line of a cell further on in the row, which stands beside the one before
    Below,     // no: the first line under a table
  };
  const TextBlock& block;
  int x;
  int y;
  Start start;
};

class Page {
 public:
  // the list of block index and line numbers on this page
  std::vector<std::unique_ptr<PageElement>> elements;
  // What the parser reserves for a fresh page: a text page holds ~28 lines plus the odd image
  // or rule. Left to grow by doubling, `elements` cost eight allocations per page on the host
  // census (memory audit 2026-09, R2); a denser page still grows past this normally.
  static constexpr size_t TYPICAL_ELEMENTS = 32;
  std::vector<FootnoteEntry> footnotes;
  // A page of a vertical-rl section: how far from the text area's left edge its first line starts, the reader's
  // viewport width less what centres the columns in it (ChapterHtmlSlimParser::columnShift; more than the width where
  // the first column's blank goes into the margin). 0 on a horizontal page. Such a page draws in the turned frame
  // (spec 5.2).
  uint16_t verticalBlockExtent = 0;
  bool isVertical() const { return verticalBlockExtent != 0; }
  // The book ended the page before it: a page break of its CSS, or a chapter of the contents list that starts here. The
  // space above the first block then stands, which is lost where the page before was full. Laid out alone, the page
  // cannot tell by itself (PagePreview::startsAtBreak).
  bool startsAtBreak = false;
  // Footnote links kept per page. 16 -> 64 (memory audit 2026-09, R4): an endnotes page can
  // carry a link per line, and the 17th used to be dropped without a word. A FootnoteEntry is
  // 128 B, so a full page costs 8 KB on load -- only pages that have that many links pay it.
  // The parser reports a refusal (addFootnote returns false) as a cap overflow, which ends up
  // in the section's status byte.
  static constexpr uint16_t MAX_FOOTNOTES_PER_PAGE = 64;
  // Load-side sanity bound on the element count, and now the build-side bound too: a page is
  // laid out by height, so a real page never comes near it (~28 lines, plus images and rules).
  // Page::serialize clamps to it and Section::onPageComplete reports the overflow, so a page
  // can no longer be built that cannot be loaded (audit §4.2).
  static constexpr uint16_t MAX_ELEMENTS = 1024;
  // Load-side sanity bound on a section's page count (Section::loadSectionFile), applied at
  // build time too: ChapterHtmlSlimParser stops the parse at this many pages with the truncated
  // status, so a monster spine is cached once instead of rebuilt on every open (audit §4.2).
  static constexpr uint16_t MAX_PAGES_PER_SECTION = 10000;

  // False when the page already holds MAX_FOOTNOTES_PER_PAGE entries, or the heap has no block to grow the list to
  // (8 KB at 64): the link is dropped, not the build aborted.
  bool addFootnote(const char* number, const char* href) {
    if (footnotes.size() >= MAX_FOOTNOTES_PER_PAGE || !heapReserveFor(footnotes, 1)) return false;
    FootnoteEntry entry;
    strncpy(entry.number, number, sizeof(entry.number) - 1);
    entry.number[sizeof(entry.number) - 1] = '\0';
    strncpy(entry.href, href, sizeof(entry.href) - 1);
    entry.href[sizeof(entry.href) - 1] = '\0';
    footnotes.push_back(entry);
    return true;
  }

  // monochromeOutput=true: 1-bit Atkinson BW cache (AA off); false: 4-level Bayer cache (AA on)
  void render(GfxRenderer& renderer, int fontId, int xOffset, int yOffset, bool forceLoadLargeImages = true,
              bool monochromeOutput = true) const;
  // Renders every non-image element. With abortable=true the element loop polls
  // CooperativeAbort::shouldAbortLongTask() and stops early, returning false; otherwise it
  // always runs to completion and returns true.
  //
  // Only the anti-aliasing plane renders may pass true. The prewarm SCAN passes must never
  // abort: they exist so the following replay finds every glyph bitmap resident, and a partial
  // scan leaves the replay dereferencing a metadata-only entry (null bitmap base). Nor may the
  // pre-render pass abort — a half-drawn look-ahead page still gets marked ready and would be
  // flushed to the panel by the next buffer-display turn.
  bool renderTextOnly(GfxRenderer& renderer, int fontId, int xOffset, int yOffset, bool abortable = false) const;
  // Replay the 4-level grayscale image cache into the current renderer mode (GRAYSCALE_LSB / MSB).
  // Called by AA grayscale passes after renderTextOnly() so images get proper gray tones.
  // No-op for images without a grayscale cache (they degrade gracefully to BW-only).
  void renderImagesFromGrayscaleCache(GfxRenderer& renderer, int xOffset, int yOffset) const;
  // On a panel that keeps a deeper gray buffer of its own: each picture of the page, in-cell graphics included, as its
  // 8-bit samples into that buffer (`canvas`, `stride` bytes a row) where render() draws it
  // (ImageBlock::renderGray8). Run after render(), whose B/W pass is what a picture without its gray keeps.
  Gray8Pictures renderImagesGray8(GfxRenderer& renderer, int fontId, int xOffset, int yOffset, uint8_t* canvas,
                                  uint16_t stride) const;
  // Decode any missing .pxc pixel caches for images on this page. Called before the
  // BW render so the large (~60 KB contiguous) PNG decoder allocation runs while heap
  // contig is at its peak — before font prewarm and BW backup chunks fragment it.
  // Writes pixels to the framebuffer as a side effect (decoder requirement); callers
  // must clearScreen() afterward if the framebuffer needs to be clean.
  // monochromeOutput selects which cache variant to warm (BW or grayscale).
  // alsoWarmGrayscale additionally warms the 4-level Bayer cache that the AA grayscale
  // planes replay on top of the BW frame. Both variants are needed with AA on: the BW
  // plane draws 1-bit Atkinson, the gray planes lift levels 1/2 back to real greys.
  // redecodeCoarse: a .pxc stamped coarse counts as missing, and stays unless a decode replaces it
  // (ImageBlock::CoarseRedecodeScope).
  // Beside a section build (image_scratch::canWait) the first image refused for memory ends the warm: the images after
  // it wait with it for the lane after the build.
  // stopForInput: a waiting key ends the warm before the next decode, with CooperativeAbort::markAborted() as where a
  // decoder stops midway. For the image lane, which comes back for the rest. Not for a page being drawn: the draw
  // decodes what it finds missing, on the heap.
  void warmImageCaches(GfxRenderer& renderer, int xOffset, int yOffset, bool forceLoadLargeImages,
                       bool monochromeOutput = true, bool alsoWarmGrayscale = false, bool redecodeCoarse = false,
                       bool stopForInput = false) const;
  bool hasPlaceholderImages(bool forceLoadLargeImages, bool monochromeOutput) const;
  bool allImagesArePlaceholders(bool forceLoadLargeImages, bool monochromeOutput) const;
  bool serialize(serialization::BufferedFileWriter& out) const;
  // `scratch`: every TextBlock on the page takes its bytes from it when given (see
  // TextBlock::deserialize); the page must then die before the caller's arena block does.
  static std::unique_ptr<Page> deserialize(serialization::BufferedFileReader& in, BuildArena* scratch = nullptr);

  // Check if page contains any images (used to force full refresh)
  bool hasImages() const {
    return std::any_of(elements.begin(), elements.end(), [](const std::unique_ptr<PageElement>& el) {
      if (el->getTag() == TAG_PageImage) return true;
      return el->getTag() == TAG_PageTable && static_cast<const PageTableFragment&>(*el).hasImages();
    });
  }
  // The ones renderImagesFromGrayscaleCache() draws. One in a table's cell has no gray there: its table draws it in
  // black and white.
  bool hasImagesOutsideTables() const {
    return std::any_of(elements.begin(), elements.end(),
                       [](const std::unique_ptr<PageElement>& el) { return el->getTag() == TAG_PageImage; });
  }

  // Returns true if any image on this page would require a decoder allocation —
  // i.e. is not a placeholder AND does not already have a pixel cache on disk.
  // Used to decide whether to release the secondary frame buffer before warm.
  // alsoWarmGrayscale mirrors warmImageCaches(): a missing .bayer.pxc is decode work too,
  // so it must count here or the secondary buffer stays allocated through that decode.
  bool hasUncachedImages(bool forceLoadLargeImages, bool monochromeOutput, bool alsoWarmGrayscale = false) const {
    return std::any_of(elements.begin(), elements.end(), [&](const std::unique_ptr<PageElement>& el) {
      if (el->getTag() == TAG_PageTable)
        return static_cast<const PageTableFragment&>(*el).hasUncachedImages(forceLoadLargeImages, monochromeOutput,
                                                                            alsoWarmGrayscale);
      if (el->getTag() != TAG_PageImage) return false;
      const auto& ib = static_cast<const PageImage&>(*el).getImageBlock();
      if (ib.wouldShowPlaceholder(forceLoadLargeImages, monochromeOutput)) return false;
      if (!(monochromeOutput ? ib.hasPixelCache() : ib.hasGrayscaleCache())) return true;
      return alsoWarmGrayscale && monochromeOutput && !ib.hasGrayVariantCache();
    });
  }

  // True when the page has elements and every one is an image of its own: an image set in a line of text is that
  // line's, and a page that ends on such a line is not a picture page.
  bool isImageOnly() const {
    return !elements.empty() &&
           std::all_of(elements.begin(), elements.end(), [](const std::unique_ptr<PageElement>& element) {
             return element && element->getTag() == TAG_PageImage &&
                    !static_cast<const PageImage&>(*element).isInLine();
           });
  }

  // How far down an image-only page's images move to sit centred in `extent`; 0 when the page has other elements, no
  // image, or an image as tall as the extent.
  int imageOnlyCentringOffset(const int extent) const {
    int16_t imgX, imgY, imgW, imgH;
    if (!isImageOnly() || !getImageBoundingBox(imgX, imgY, imgW, imgH) || imgH >= extent) return 0;
    return std::max(0, (extent - imgH) / 2 - imgY);
  }

  // Every line of the page's text in the order it is read, those in the cells of its tables too, where render() draws
  // them for the same offsets (a vertical page's in the turned frame): onLine(const PageTextLine&). What looks for the
  // page's words asks here: a walk over the elements passes the tables by.
  template <typename OnLine>
  void forEachTextLine(const GfxRenderer& renderer, const int fontId, const int xOffset, const int yOffset,
                       OnLine onLine) const {
    visitTextLines(renderer, fontId, xOffset, yOffset, &onLine,
                   [](void* ctx, const PageTextLine& line) { (*static_cast<OnLine*>(ctx))(line); });
  }
  using TextLineVisitor = void (*)(void* ctx, const PageTextLine& line);
  void visitTextLines(const GfxRenderer& renderer, int fontId, int xOffset, int yOffset, void* ctx,
                      TextLineVisitor visit) const;

  // Get bounding box of all images on the page (union of image rects)
  // Returns false if no images. Coordinates are relative to page origin.
  bool getImageBoundingBox(int16_t& outX, int16_t& outY, int16_t& outW, int16_t& outH) const {
    bool found = false;
    int16_t minX = INT16_MAX, minY = INT16_MAX, maxX = INT16_MIN, maxY = INT16_MIN;
    for (const auto& el : elements) {
      if (el->getTag() == TAG_PageImage) {
        const auto& img = static_cast<const PageImage&>(*el);
        int16_t x = img.xPos;
        int16_t y = img.yPos;
        int16_t right = x + img.getImageBlock().getWidth();
        int16_t bottom = y + img.getImageBlock().getRenderedHeight();
        minX = std::min(minX, x);
        minY = std::min(minY, y);
        maxX = std::max(maxX, right);
        maxY = std::max(maxY, bottom);
        found = true;
      }
    }
    if (found) {
      outX = minX;
      outY = minY;
      outW = maxX - minX;
      outH = maxY - minY;
    }
    return found;
  }
};
