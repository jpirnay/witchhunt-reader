// What a sheet over the reader's page covers of it (PageLineCover.h): its own rows, grown over a line of text an edge
// would cut. Laid over every row of a page whose lines are of three heights, a heading's, the text's and small print's.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "src/activities/reader/PageLineCover.h"

namespace fs = std::filesystem;

namespace {

constexpr int kFont = 1;
constexpr int kPageY = 17;

struct Line {
  int top;
  int bottom;
};

// Where each line's words are drawn, by the boxes the dictionary selects them by.
std::vector<Line> linesOf(const Page& page, const GfxRenderer& renderer) {
  std::vector<Line> lines;
  for (const auto& element : page.elements) {
    if (element->getTag() != TAG_PageLine) continue;
    const TextBlock& text = *static_cast<const PageLine&>(*element).getBlock();
    Line line{kPageY + element->yPos, 0};
    for (uint16_t i = 0; i < text.wordCount(); ++i) {
      const auto box = text.wordBox(renderer, i, kFont, 0, line.top);
      line.bottom = std::max(line.bottom, box.y + box.height);
    }
    lines.push_back(line);
  }
  return lines;
}

// The first page of a book with this body, in `work`.
std::unique_ptr<Page> firstPageOf(const fs::path& work, const std::string& body, GfxRenderer& renderer) {
  fs::remove_all(work);
  fs::create_directories(work);
  const auto epub = syntheticBook(work, 0, body);
  Section::BuildParams p;
  p.fontId = kFont;
  p.lineCompression = TextScale();
  p.viewportWidth = 400;
  p.viewportHeight = 700;
  p.embeddedStyle = true;
  Section section(epub, 0, renderer);
  if (!section.createSectionFile(p, {}, /*skipEviction=*/true) || !section.loadSectionFile(p)) return nullptr;
  return section.loadPageFromSectionFile();
}

// A sheet laid over every row of the page is grown over the lines its edges would cut, and over nothing else.
void expectNoLineCut(const Page& page, const GfxRenderer& renderer, const std::vector<Line>& lines) {
  constexpr int kSheet = 60;
  for (int top = 0; top + kSheet < 700; ++top) {
    SCOPED_TRACE(top);
    const int bottom = top + kSheet;
    const PageLineCover cover = PageLineCover::of(page, renderer, kFont, kPageY, top, bottom);
    int wantTop = top;
    int wantBottom = bottom;
    for (const Line& line : lines) {
      if (line.top < top && line.bottom > top) wantTop = std::min(wantTop, line.top);
      if (line.top < bottom && line.bottom > bottom) wantBottom = std::max(wantBottom, line.bottom);
    }
    EXPECT_EQ(cover.top, wantTop);
    EXPECT_EQ(cover.bottom, wantBottom);
  }
}

fs::path workFolder() { return fs::temp_directory_path() / ("page_line_cover_" + std::to_string(getpid())); }

}  // namespace

TEST(PageLineCover, CutsNoLineWhateverItsHeight) {
  const fs::path work = workFolder();
  GfxRenderer renderer;
  const auto page = firstPageOf(work,
                                "<p>Some running text before the heading, for a line or two of it.</p>"
                                "<h1 style=\"font-size: 2em\">Chapter V</h1>"
                                "<p>And the text after it.</p><p style=\"font-size: 0.6em\">Small print.</p>",
                                renderer);
  ASSERT_TRUE(page);

  const std::vector<Line> lines = linesOf(*page, renderer);
  ASSERT_GE(lines.size(), 4u);
  const auto height = [](const Line& line) { return line.bottom - line.top; };
  const auto [least, most] =
      std::minmax_element(lines.begin(), lines.end(), [&](auto& a, auto& b) { return height(a) < height(b); });
  ASSERT_LT(height(*least), renderer.getLineHeight(kFont));
  ASSERT_GT(height(*most), renderer.getLineHeight(kFont));

  expectNoLineCut(*page, renderer, lines);
  fs::remove_all(work);
}

// The lines in a table's cells as well, where the page draws them.
TEST(PageLineCover, CutsNoLineOfATable) {
  const fs::path work = workFolder();
  GfxRenderer renderer;
  std::string body = "<p>Before it.</p><table>";
  for (int row = 0; row < 5; ++row) body += "<tr><td>One line</td><td>Two<br/>of them</td></tr>";
  const auto page = firstPageOf(work, body + "</table>", renderer);
  ASSERT_TRUE(page);

  std::vector<GfxRenderer::TextDraw> draws;
  renderer.textDraws = &draws;
  page->render(renderer, kFont, 0, kPageY);
  renderer.textDraws = nullptr;
  std::vector<Line> lines;
  for (const auto& draw : draws) lines.push_back({draw.y, draw.y + renderer.getLineHeight(kFont)});
  ASSERT_GT(lines.size(), 25u);
  expectNoLineCut(*page, renderer, lines);
  fs::remove_all(work);
}
