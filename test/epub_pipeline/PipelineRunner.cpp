#include "PipelineRunner.h"

#include <GfxRenderer.h>

#include <chrono>
#include <iomanip>
#include <memory>
#include <regex>

#include "BuildArena.h"
#include "Epub.h"
#include "Epub/BodySize.h"
#include "Epub/FootnotePreviews.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/TableColumns.h"
#include "FixtureShapingFace.h"
#include "HeapTrack.h"

namespace pipeline_harness {
namespace {

// The installed shaping face (ShapingFaceScope); the seam hands it out for every font and style, at 20 px per em.
std::unique_ptr<FixtureShapingFace> installedFace;
ShapingFace* installedFaceSource(int, EpdFontFamily::Style, uint32_t* ppem26_6, bool* /*refused*/) {
  *ppem26_6 = 1280;
  return installedFace.get();
}

// Image paths live under the (run-specific) cache dir; strip that prefix so
// dumps compare across runs and machines. The per-book cache subdir is named
// epub_<hash-of-absolute-path>, which differs by checkout location (e.g. a dev's
// /home/... vs CI's /home/runner/work/...), so canonicalize that hash too —
// otherwise image-bearing goldens are machine-specific and fail in CI.
std::string normalizePath(const std::string& path, const std::string& cacheDir) {
  std::string p = (path.rfind(cacheDir, 0) == 0) ? "<cache>" + path.substr(cacheDir.size()) : path;
  return std::regex_replace(p, std::regex("epub_[0-9]+"), "epub_<hash>");
}

// A shaped word's glyph form: ` WG n=<count>`, then ` g=<glyph>:<advance>` per record (its advance in 12.4 pixels)
// and `:<dx>,<dy>` after a record with an offset.
void dumpGlyphForm(std::ostream& out, const GlyphRun& run, const char* indent) {
  out << indent << " WG n=" << run.count;
  forEachGlyph(run, 0, false, [&out](const GlyphRecord& record, int) {
    out << " g=" << record.glyph << ":" << record.advance;
    if (record.dx != 0 || record.dy != 0) {
      out << ":" << static_cast<int>(record.dx) << "," << static_cast<int>(record.dy);
    }
  });
  out << "\n";
}

// One `W` record per word, at `indent`. Kept to a single shape so the word-stream extraction used
// to verify "no content was dropped" (`\bW x=\S+ s=\S+ z=\S+ t=(.*)`) sees table cells and ordinary
// paragraphs alike. A word in a font of its own (TextBlock::WordFont) is followed by a `WF` record, a word with a
// display form (what a right-to-left line draws for it) by a `WD` record, and a shaped word by a `WG` record (its glyph
// form); none matches the pattern.
void dumpWords(std::ostream& out, const TextBlock& block, const char* indent) {
  for (uint16_t w = 0; w < block.wordCount(); ++w) {
    out << indent << "W x=" << block.wordXpos(w) << " s=" << static_cast<int>(block.wordStyle(w))
        << " z=" << static_cast<int>(block.wordSizePct(w)) << " t=" << block.wordText(w) << "\n";
    if (const TextBlock::WordFont* font = block.wordFont(w)) {
      out << indent << " WF fid=" << font->fontId << " mult=" << std::fixed << std::setprecision(3)
          << scaleValue(font->scale) << "\n";
    }
    if (block.hasDisplayForm(w)) out << indent << " WD t=" << block.wordDrawText(w) << "\n";
    if (block.hasGlyphForm(w)) dumpGlyphForm(out, block.glyphForm(w), indent);
  }
}

// The line's logical order, each word's place in reading order, after its words and annotations, at `indent`; a line
// read in stored order prints nothing.
void dumpLogicalOrder(std::ostream& out, const TextBlock& block, const char* indent) {
  if (!block.hasLogicalOrder()) return;
  out << indent << "O order=";
  for (uint16_t w = 0; w < block.wordCount(); ++w) {
    out << (w == 0 ? "" : ",") << static_cast<int>(block.logicalPosition(w));
  }
  out << "\n";
}

// One `R` record per ruby group, one `E` record per emphasis run, one `C` record per combined word and one `F` record
// per framed run of code of the line, after its `W` records, at `indent`; a line without annotations prints nothing.
// None matches the word-stream pattern, so the "no content dropped" check ignores them.
void dumpAnnotations(std::ostream& out, const TextBlock& block, const char* indent) {
  for (uint16_t a = 0; a < block.annotationCount(); ++a) {
    const TextBlock::Annotation annotation = block.annotation(a);
    if (annotation.kind == TextBlock::AnnotationKind::Ruby) {
      out << indent << "R first=" << annotation.firstWord << " count=" << annotation.wordCount << " x=" << annotation.x
          << " w=" << annotation.width << " t=" << annotation.text << "\n";
    } else if (annotation.kind == TextBlock::AnnotationKind::Emphasis) {
      out << indent << "E first=" << annotation.firstWord << " count=" << annotation.wordCount
          << " m=" << static_cast<int>(annotation.mark) << "\n";
    } else if (annotation.kind == TextBlock::AnnotationKind::Combine) {
      out << indent << "C first=" << annotation.firstWord << " count=" << annotation.wordCount << "\n";
    } else if (annotation.kind == TextBlock::AnnotationKind::Frame) {
      out << indent << "F first=" << annotation.firstWord << " count=" << annotation.wordCount << " x=" << annotation.x
          << " w=" << annotation.width << "\n";
    }
  }
}

void dumpTextLine(std::ostream& out, const PageLine& line) {
  const auto& block = *line.getBlock();
  const auto& bs = block.getRenderStyle();
  out << "  LINE y=" << line.yPos << " x=" << line.xPos << " align=" << static_cast<int>(bs.alignment)
      << " mult=" << std::fixed << std::setprecision(3)
      << static_cast<double>(bs.fontSizeMultiplier.raw()) / TextScale::kOne << " hfid=" << bs.headingFontId
      << " words=" << block.wordCount() << "\n";
  dumpWords(out, block, "   ");
  dumpAnnotations(out, block, "   ");
  dumpLogicalOrder(out, block, "   ");
}

// Table fragments used to dump as a single `TABLE y= x= h=` line, so every golden was blind to the
// text inside a grid — the reason a cell truncation went unnoticed across the whole corpus. Walk
// rows, cells and lines so cell content is covered by the same golden and word-stream checks as
// body text.
void dumpTableFragment(std::ostream& out, const PageTableFragment& tbl, const std::string& cacheDir) {
  out << "  TABLE y=" << tbl.yPos << " x=" << tbl.xPos << " w=" << tbl.getTotalWidth() << " h=" << tbl.getTotalHeight()
      << " cols=" << static_cast<int>(tbl.getColumnCount()) << " border=" << (tbl.getHasBorder() ? 1 : 0)
      << " rows=" << tbl.getRows().size();
  // Named where they are not the even division.
  const TableColumnWidths& widths = tbl.getColumnWidths();
  if (widths != evenTableWidths(tbl.getColumnCount(), tbl.getTotalWidth())) {
    for (uint8_t c = 0; c < tbl.getColumnCount(); ++c) out << (c == 0 ? " widths=" : ",") << widths[c];
  }
  out << "\n";
  for (const auto& row : tbl.getRows()) {
    out << "   ROW h=" << row.height << " hdr=" << (row.isHeaderRow ? 1 : 0) << " cells=" << row.cells.size() << "\n";
    for (size_t c = 0; c < row.cells.size(); ++c) {
      const auto& cell = row.cells[c];
      out << "    CELL " << c << " hdr=" << (cell.isHeader ? 1 : 0) << " span=" << static_cast<int>(cell.colSpan)
          << " lines=" << cell.lines.size() << "\n";
      for (const auto& line : cell.lines) {
        out << "     LN words=" << line->wordCount() << "\n";
        dumpWords(out, *line, "      ");
        dumpAnnotations(out, *line, "      ");
        dumpLogicalOrder(out, *line, "      ");
      }
      for (const auto& image : cell.images) {
        out << "     CELLIMG w=" << image->getWidth() << " h=" << image->getRenderedHeight()
            << " src=" << normalizePath(image->getImagePath(), cacheDir) << (image->isTurned() ? " turned=1" : "")
            << "\n";
      }
    }
  }
}

void dumpPage(std::ostream& out, const Page& page, const uint16_t pageIndex, const std::string& cacheDir) {
  out << " PAGE " << pageIndex << " elements=" << page.elements.size() << " footnotes=" << page.footnotes.size();
  if (page.isVertical()) out << " turned=" << page.verticalBlockExtent;
  out << "\n";
  for (const auto& el : page.elements) {
    switch (el->getTag()) {
      case TAG_PageLine:
        dumpTextLine(out, static_cast<const PageLine&>(*el));
        break;
      case TAG_PageImage: {
        const auto& img = static_cast<const PageImage&>(*el);
        const auto& ib = img.getImageBlock();
        out << "  IMG y=" << img.yPos << " x=" << img.xPos << " w=" << ib.getWidth() << " h=" << ib.getRenderedHeight()
            << " src=" << normalizePath(ib.getImagePath(), cacheDir) << (ib.isTurned() ? " turned=1" : "")
            << (img.isInLine() ? " inline=1" : "") << (img.linkHash() != 0 ? " linked=1" : "") << "\n";
        break;
      }
      case TAG_PageTable:
        dumpTableFragment(out, static_cast<const PageTableFragment&>(*el), cacheDir);
        break;
      case TAG_PageHR:
        out << "  HR y=" << el->yPos << " x=" << el->xPos << "\n";
        break;
      case TAG_PageBox: {
        const auto& box = static_cast<const PageBox&>(*el);
        out << "  BOX y=" << box.yPos << " x=" << box.xPos << " w=" << box.getWidth() << " h=" << box.getHeight()
            << " edges=";
        for (const CssBox::Side side : {CssBox::Top, CssBox::Right, CssBox::Bottom, CssBox::Left}) {
          const PageBox::Edge& edge = box.getEdge(side);
          out << (side == CssBox::Top ? "" : ",") << static_cast<int>(edge.width) << "/"
              << static_cast<int>(edge.style);
        }
        out << " shaded=" << (box.isShaded() ? 1 : 0) << "\n";
        break;
      }
    }
  }
  for (const auto& fn : page.footnotes) {
    out << "  FN n=" << fn.number << " href=" << fn.href << "\n";
  }
}

Section::BuildParams buildParams(const Profile& profile, uint8_t bodySizePct, BookFormat format);

// The size of the book's running text as the reader comes to it, taken into account as it does
// (EpubReaderActivity::makeSectionBuildParams): with font-size normalization and the book's style on. While it is not
// known, every build counts its running text, and the first with BodySize::kDecideChars of it decides
// (EpubReaderActivity::adoptBuiltBodySize). The spines are built at 100 % in reading order until one does, in the
// region lent to the builds when there is one, as the reader lends the framebuffer there; the caller then builds them
// all at the size found, as the reader lays out again the chapters it built before. 100 when no spine has the text to
// decide.
uint8_t bodySizeFor(const std::shared_ptr<Epub>& epub, const Profile& profile, GfxRenderer& renderer,
                    BuildArena* lent) {
  if (!profile.fontSizeNormalization || !profile.embeddedStyle) return 100;
  const std::string& cachePath = epub->getCachePath();
  if (const uint8_t known = BodySize::read(cachePath); known != 0) return known;
  Section::BuildParams p = buildParams(profile, 100, epub->format());
  p.measureBodySize = true;
  for (int i = 0; i < epub->getSpineItemsCount(); ++i) {
    Section section(epub, i, renderer);
    if (lent) {
      lent->reset();
      section.setExternalBuildScratch(lent);
    }
    if (!section.createSectionFile(p, {}, /*skipEviction=*/true)) continue;
    if (const uint8_t pct = section.bodySizeSample().pct; pct != 0) {
      BodySize::record(cachePath, pct);
      return pct;
    }
  }
  return 100;
}

// The section-cache variant `profile` names, for a book whose running text is at `bodySizePct`.
Section::BuildParams buildParams(const Profile& profile, const uint8_t bodySizePct, const BookFormat format) {
  Section::BuildParams p;
  p.fontId = profile.fontId;
  p.lineCompression = profile.lineCompression;
  p.bookLineHeightFloor = profile.bookLineHeightFloor;
  p.lineHeightEmPx = profile.lineHeightEmPx;
  p.extraParagraphSpacing = profile.extraParagraphSpacing;
  p.paragraphIndent = profile.paragraphIndent;
  p.textSpacing = profile.textSpacing;
  p.paragraphAlignment = profile.paragraphAlignment;
  p.viewportWidth = profile.viewportWidth;
  p.viewportHeight = profile.viewportHeight;
  p.hyphenationEnabled = profile.hyphenationEnabled;
  p.widowOrphanControl = profile.widowOrphanControl;
  p.pageFill = profile.pageFill;
  p.fontSizeNormalization = profile.fontSizeNormalization;
  p.embeddedStyle = profile.embeddedStyle;
  p.bodySizePct = bodySizePct;
  p.bionicReadingEnabled = profile.bionicReadingEnabled;
  p.inlineFootnotePreviews = profile.inlineFootnotePreviews;
  p.imageRendering = profile.imageRendering;
  p.fontFamilies = profile.fontFamilies;
  p.verticalText = profile.verticalText;
  p.codeStyle = format == BookFormat::Markdown;  // as in the reader
  return p;
}

}  // namespace

namespace {
BuildBracketFn g_buildBracket;
}  // namespace

void setBuildBracket(BuildBracketFn fn) { g_buildBracket = std::move(fn); }

ShapingFaceScope::ShapingFaceScope(const char* file) {
  if (file == nullptr) return;
  installedFace = std::make_unique<FixtureShapingFace>(readFont(SHAPING_FONT_DIR, file));
  GfxRenderer::shapingFaceSource = installedFaceSource;
}

ShapingFaceScope::~ShapingFaceScope() {
  GfxRenderer::shapingFaceSource = nullptr;
  installedFace.reset();
}

bool runAndDump(const std::string& epubPath, const std::string& cacheDir, const Profile& profile, std::ostream& out,
                const SpineStatFn& spineStat, const ArenaStatFn& arenaStat, const PageStatFn& pageStat) {
  const ShapingFaceScope shapingFace(profile.shapingFontFile);
  GfxRenderer renderer;
  std::unique_ptr<BuildArena> lentArena;
  if (profile.lentArenaBytes > 0) {
    lentArena = std::make_unique<BuildArena>(profile.lentArenaBytes);
    if (!lentArena->valid()) {
      out << "ERROR lent arena allocation failed\n";
      return false;
    }
  }

  auto epub = std::make_shared<Epub>(epubPath, cacheDir);
  // The reader opens a book with the region it lends to the build when it has one (ReaderActivity::loadEpub): the
  // spine table, the zip lookup, the CSS cache compile, the TOC pass and the book.bin build take their scratch from
  // it (Epub::loadScratch_). Without it the arena column measured those on the heap, which the device does not do.
  // content.opf's SAX state stays on the heap, as on the device. Heap mode passes none, as the reader does with
  // nothing lent.
  if (!epub->load(true, false, lentArena.get())) {
    out << "ERROR load failed\n";
    return false;
  }
  epub->loadImageManifest();
  // No up-front gather any more: each section build resolves the notes its own spine references,
  // between the extract and the layout parse. The dump therefore exercises the real ordering.

  out << "BOOK title=" << epub->getTitle() << " lang=" << epub->getLanguage() << " spine=" << epub->getSpineItemsCount()
      << " toc=" << epub->getTocItemsCount() << " reliableToc=" << (epub->hasReliableToc() ? 1 : 0);
  // Only when the spine declares it, so a book that does not say keeps the BOOK line it always had.
  if (epub->pageProgression() == PageProgression::Rtl) out << " ppd=rtl";
  if (epub->pageProgression() == PageProgression::Ltr) out << " ppd=ltr";
  out << "\n";

  const uint8_t bodySizePct = bodySizeFor(epub, profile, renderer, lentArena.get());
  if (lentArena) {
    // A fresh region for the builds, freed first so the heap never holds two: the builds that measured the body size
    // are not the dump's, and their high water must not stand in the first spine's arena figure.
    lentArena.reset();
    lentArena = std::make_unique<BuildArena>(profile.lentArenaBytes);
    if (!lentArena->valid()) {
      out << "ERROR lent arena allocation failed\n";
      return false;
    }
  }
  for (int i = 0; i < epub->getSpineItemsCount(); ++i) {
    const auto spineStart = std::chrono::steady_clock::now();
    Section section(epub, i, renderer);
    if (lentArena) {
      lentArena->reset();
      section.setExternalBuildScratch(lentArena.get());
    }
    const Section::BuildParams p = buildParams(profile, bodySizePct, epub->format());
    if (g_buildBracket) g_buildBracket(i, true, lentArena.get());
    const bool built = section.createSectionFile(p, {}, /*skipEviction=*/true);
    if (g_buildBracket) g_buildBracket(i, false, lentArena.get());
    if (!built) {
      out << "SPINE " << i << " ERROR build failed\n";
      return false;
    }
    if (lentArena && arenaStat) arenaStat(i, lentArena->highWater(), lentArena->capacity());
    // The deferred image-header walk, as the reader runs it at the end of a Background-C build:
    // ring storage from the lent region when there is one (its build state is gone now), else
    // the heap. Until this the harness never ran the walk, so the census had no figure for it
    // (memory audit 2026-09, F7/R5). A no-op when the build resolved every header inline.
    if (lentArena) lentArena->reset();
    epub->persistImageManifest(lentArena.get());
    if (!section.loadSectionFile(p)) {
      out << "SPINE " << i << " ERROR load failed\n";
      return false;
    }
    out << "SPINE " << i << " href=" << epub->getSpineItem(i).href << " pages=" << section.pageCount
        << " truncated=" << (section.isTruncatedCache() ? 1 : 0)
        << " cssFallback=" << (section.isEmbeddedStyleFallback() ? 1 : 0);
    // Only for a section set vertical-rl, so every horizontal one keeps the SPINE line it always had.
    if (section.isVertical()) out << " vertical=1";
    out << "\n";
    // The read-back below is harness scaffolding: it deserializes every page purely to print it,
    // which the firmware never does. Left in the profile it dominates the allocation census (and
    // did, on the first run of this instrumentation), so the build is what gets counted.
    heapTrackPause();
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) {
        heapTrackResume();
        out << " PAGE " << p << " ERROR load failed\n";
        return false;
      }
      dumpPage(out, *page, p, cacheDir);
      if (pageStat) pageStat(i, p, *page);
    }
    heapTrackResume();
    if (spineStat) {
      const auto us =
          std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - spineStart);
      spineStat(i, section.pageCount, us.count());
      // Bench mode only (spineStat is set only by the CLI). The peak is monotonic, so the spine
      // on which this number steps is the spine that set the book's high-water mark.
      std::fprintf(stderr, "BENCHMARK spine_%d peak_so_far=%zu\n", i, heapTrackPeakSoFar());
    }
  }
  return true;
}

bool forEachPage(const std::string& epubPath, const std::string& cacheDir, const Profile& profile,
                 const std::function<void(int spine, const Section&, const Page&, GfxRenderer&)>& visit) {
  // Heap-only builds: refused rather than ignored, so no caller believes it ran a lent-arena build.
  if (profile.lentArenaBytes != 0) {
    std::fprintf(stderr, "forEachPage: lentArenaBytes is not supported (heap-only builds)\n");
    return false;
  }
  const ShapingFaceScope shapingFace(profile.shapingFontFile);
  GfxRenderer renderer;
  auto epub = std::make_shared<Epub>(epubPath, cacheDir);
  if (!epub->load(true)) return false;
  epub->loadImageManifest();
  const Section::BuildParams p = buildParams(profile, bodySizeFor(epub, profile, renderer, nullptr), epub->format());
  for (int i = 0; i < epub->getSpineItemsCount(); ++i) {
    Section section(epub, i, renderer);
    if (!section.createSectionFile(p, {}, /*skipEviction=*/true)) return false;
    epub->persistImageManifest(nullptr);
    if (!section.loadSectionFile(p)) return false;
    for (uint16_t n = 0; n < section.pageCount; ++n) {
      section.currentPage = n;
      const auto page = section.loadPageFromSectionFile();
      if (!page) return false;
      visit(i, section, *page, renderer);
    }
  }
  return true;
}

}  // namespace pipeline_harness
