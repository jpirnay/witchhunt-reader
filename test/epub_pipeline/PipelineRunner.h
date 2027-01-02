#pragma once
// Drives the REAL EPUB compilation pipeline (Epub load/index, CSS compile,
// footnote gather, per-spine Section build) on the host and emits a canonical
// text dump of the resulting layout: per page, every element's position, every
// word's text/x-position/style. Two runs over the same book with the same
// profile must produce byte-identical dumps (determinism), and any layout
// refactor must keep the dump unchanged (golden equivalence).
#include <TextScale.h>

#include <cstdint>
#include <functional>
#include <ostream>
#include <string>

#include "Epub/FlowContext.h"
#include "Epub/ParagraphIndent.h"
#include "Epub/TextSpacing.h"

class BuildArena;
class GfxRenderer;
class Page;
class Section;
struct BlockFontFamilies;

namespace pipeline_harness {

// A text scale as a number, for a test to print or compare with a tolerance (TextScale rounds up onto a grid of 2^-20).
inline float scaleValue(const TextScale scale) { return static_cast<float>(scale.raw()) / TextScale::kOne; }

// A named render-settings profile — the section-cache variant under test.
struct Profile {
  const char* name = "default";
  int fontId = 1;
  TextScale lineCompression;
  // Book's style line spacing (Section::BuildParams); off by default.
  TextScale bookLineHeightFloor = TextScale::fromRaw(0);
  uint16_t lineHeightEmPx = 0;
  bool extraParagraphSpacing = false;
  // The reader's Paragraph Indent (Section::BuildParams): Book's Style, which the goldens were laid out with.
  uint8_t paragraphIndent = static_cast<uint8_t>(ParagraphIndent::FromBook);
  TextSpacing textSpacing;  // the reader's Word Spacing and Character Spacing
  uint8_t paragraphAlignment = 0;
  uint16_t viewportWidth = 460;
  uint16_t viewportHeight = 760;
  bool hyphenationEnabled = false;
  bool widowOrphanControl = true;
  bool pageFill = false;
  bool fontSizeNormalization = true;
  bool embeddedStyle = true;
  bool bionicReadingEnabled = false;
  bool inlineFootnotePreviews = true;
  uint8_t imageRendering = 0;
  // The book's other font families (Publisher Fonts' Accents and All Text); nullptr for none.
  const BlockFontFamilies* fontFamilies = nullptr;
  // The reader's vertical-text request (Section::BuildParams); Off, as for every book whose language is never set
  // vertically, so the default goldens stay horizontal.
  VerticalText verticalText = VerticalText::Off;
  // When non-zero, every section build is lent a heap-backed BuildArena of this many bytes, the
  // way the reader lends the borrowed secondary framebuffer to a background build. The heap
  // census then shows what such a build keeps on the heap; the arena's own use is reported per
  // spine (ARENA lines) when `arenaStat` is set.
  size_t lentArenaBytes = 0;
  // A font file of test/fixtures/fonts: when set, the run installs a FixtureShapingFace over it as the face of every
  // font and style (ppem 1280) in the stub's seam, and removes it after. Null: no font shapes.
  const char* shapingFontFile = nullptr;
};

// For its lifetime, a Profile's shapingFontFile is the face of every font in the stub renderer's seam (nothing for a
// null file). The runs below make one from their profile; a test that builds a Section itself makes its own. One at a
// time: the face is a static.
class ShapingFaceScope {
 public:
  explicit ShapingFaceScope(const char* file);
  ~ShapingFaceScope();
  ShapingFaceScope(const ShapingFaceScope&) = delete;
  ShapingFaceScope& operator=(const ShapingFaceScope&) = delete;
};

using ArenaStatFn = std::function<void(int spineIndex, size_t highWater, size_t capacity)>;

// Called around each spine's section build (createSectionFile only, not the harness read-back):
// begin=true right before it, false right after. `lentArena` is the region lent to the build, or
// nullptr in heap-only mode. The epub_build_inventory tool opens its measurement window here.
using BuildBracketFn = std::function<void(int spineIndex, bool begin, ::BuildArena* lentArena)>;
void setBuildBracket(BuildBracketFn fn);

// Called after each spine item's build+dump with its wall-clock cost.
// pages/elapsedUs cover the section build AND the page-by-page dump read-back.
using SpineStatFn = std::function<void(int spineIndex, uint16_t pages, int64_t elapsedUs)>;

// Called with each page the dump reads back, after it is dumped, outside the heap census.
using PageStatFn = std::function<void(int spineIndex, uint16_t pageIndex, const Page& page)>;

// Compile `epubPath` into `cacheDir` under `profile` and stream the canonical
// dump to `out`. Returns false on any pipeline failure (already-logged).
// `cacheDir` should be empty/fresh for a cold run. A second call over the same
// cacheDir still rebuilds every section, but from the book-level caches the first
// left behind (book.bin, CSS index, image manifest, banked XHTML, footnote store).
bool runAndDump(const std::string& epubPath, const std::string& cacheDir, const Profile& profile, std::ostream& out,
                const SpineStatFn& spineStat = {}, const ArenaStatFn& arenaStat = {}, const PageStatFn& pageStat = {});

// Compile `epubPath` into `cacheDir` under `profile`, as runAndDump does, and hand every page of every spine, loaded
// back from its section file, to `visit` with the renderer the build measured with. Heap-only builds: a profile with
// `lentArenaBytes` set is refused. Returns false then and on any pipeline failure.
bool forEachPage(const std::string& epubPath, const std::string& cacheDir, const Profile& profile,
                 const std::function<void(int spine, const Section&, const Page&, GfxRenderer&)>& visit);

}  // namespace pipeline_harness
