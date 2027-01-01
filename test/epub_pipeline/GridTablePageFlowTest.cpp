// What a table holds stays out of the page's flow while the table's rows wait in the fragment packer. A packed row is
// laid out for the page in progress -- on an arena build in that page's block of the lent region, which emitting the
// page rewinds -- and is placed only when its fragment is flushed. Several things inside a table acted on the page
// while rows waited:
//  - a TOC anchor in a later row (on its <tr> or <td>, or on a block in a cell) took its page break at the next block
//    in the cell: the page went out without the rows, its block was rewound under them, the next row was laid out over
//    their bytes, and the fragment was written, and its lines destroyed, from overwritten bytes (a TextBlock's arena
//    flags read back from them freed an arena address on the heap);
//  - an <hr> in a cell was drawn in the page's flow, which moved the page down under the packed rows: their fragment
//    no longer fitted where it had been packed, and an arena build stopped there, the chapter cut at the table;
//  - a list in a cell put its markers into the page's block, which laid each out as a line of its own there;
//  - a line feed between two rows was a blank line of the page's under `white-space: pre-line` and its like, where a
//    browser makes nothing of the white space between the parts of a table;
//  - a <p>, bare text, a picture or a second <caption> between two rows was laid out above the rows before it. Such
//  text
//    is the page's: the rows before it are placed first, and it stands between those it was written between.
// A nested table's cell is laid out as the page's paragraphs instead: in parts, and a paragraph per block in it.
// Each book is built on the heap and in a lent region of the X3's framebuffer size, at several page heights so that
// page ends fall across the table. This binary fills a rewound block (BUILD_ARENA_TRACE), so a line used or destroyed
// after its block was given back aborts it. Both builds must complete, keep every row's words, and lay out alike.
#include <Arduino.h>
#include <BuildArena.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "../book_metadata_cache/AllocationRefusal.h"
#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

constexpr size_t kLentFramebufferBytes = 52272;  // the X3's secondary framebuffer
constexpr int kViewportHeights[] = {300, 360, 420, 480, 540, 600, 700, 800};

const std::string kPicture = "<picture>";  // among a page's words, for a picture of the page's own

// One of the page's own lines, as it is set.
struct SetLine {
  std::string first;  // its first word
  int x = 0;          // where that stands
  int y = 0;
  TextScale size;
  int headingFont = 0;
};

struct PageText {
  std::vector<std::string> words;       // the page's lines' and table cells' words, in element order
  std::vector<std::string> lineStarts;  // the first word of each of the page's own lines (a table's are not)
  std::vector<SetLine> lines;           // those lines
  int lineMarkers = 0;                  // list markers on the page's own lines
  int rules = 0;                        // its PageHR elements
  int tables = 0;                       // its table fragments
  int tablesOverOthers = 0;             // of those, the ones that lie over what is placed before or after them
  bool operator==(const PageText& other) const {
    return words == other.words && lineStarts == other.lineStarts && lineMarkers == other.lineMarkers &&
           rules == other.rules && tables == other.tables;
  }
};

// A list item's marker as the parser writes it: a bullet, or the item's number and a full stop.
bool isListMarker(const std::string& word) {
  return word == "\xe2\x80\xa2" ||
         (word.size() >= 2 && word.back() == '.' && word.front() >= '0' && word.front() <= '9');
}

void collectWords(const TextBlock* block, std::vector<std::string>& out) {
  if (!block || !block->valid()) return;
  for (uint16_t w = 0; w < block->wordCount(); ++w) out.emplace_back(block->wordText(w));
}

PageText textOf(const Page& page) {
  PageText text;
  int bottom = 0;  // of what is placed so far; of a line, its top
  for (const auto& el : page.elements) {
    const bool isTable = el->getTag() == TAG_PageTable;
    if (isTable) ++text.tables;
    if (isTable && el->yPos < bottom) ++text.tablesOverOthers;
    if (!isTable && text.tables > 0 && el->yPos < bottom && el->getTag() == TAG_PageLine) ++text.tablesOverOthers;
    if (isTable) bottom = el->yPos + static_cast<const PageTableFragment&>(*el).getTotalHeight();
    switch (el->getTag()) {
      case TAG_PageLine: {
        const size_t before = text.words.size();
        const auto& block = static_cast<const PageLine&>(*el).getBlock();
        collectWords(block, text.words);
        if (text.words.size() > before) {
          text.lineStarts.push_back(text.words[before]);
          const auto style = block->getRenderStyle();
          text.lines.push_back({text.words[before], el->xPos + block->wordXpos(0), el->yPos, style.fontSizeMultiplier,
                                style.headingFontId});
        }
        for (size_t w = before; w < text.words.size(); ++w) text.lineMarkers += isListMarker(text.words[w]) ? 1 : 0;
        bottom = std::max<int>(bottom, el->yPos + 1);
        break;
      }
      case TAG_PageImage:
        text.words.push_back(kPicture);
        bottom = std::max<int>(bottom, el->yPos + static_cast<const PageImage&>(*el).getImageBlock().getHeight());
        break;
      case TAG_PageTable:
        for (const auto& row : static_cast<const PageTableFragment&>(*el).getRows()) {
          for (const auto& cell : row.cells) {
            for (const auto& line : cell.lines) collectWords(line.get(), text.words);
          }
        }
        break;
      case TAG_PageHR:
        ++text.rules;
        break;
      default:
        break;
    }
  }
  return text;
}

struct Built {
  bool complete = false;  // built, loaded back, and not truncated
  std::vector<PageText> pages;
  std::map<std::string, int> anchorPage;  // the anchor map's page for each id asked about; -1: not in the map

  // The page `word` is on; -1 when it is on none. Fails the test when it is on more than one, or twice on one.
  int pageOf(const std::string& word) const {
    int found = -1;
    int seen = 0;
    for (size_t pg = 0; pg < pages.size(); ++pg) {
      for (const auto& w : pages[pg].words) {
        if (w != word) continue;
        ++seen;
        found = static_cast<int>(pg);
      }
    }
    EXPECT_LE(seen, 1) << word << " is laid out " << seen << " times";
    return found;
  }

  int rules() const {
    int n = 0;
    for (const auto& page : pages) n += page.rules;
    return n;
  }

  // How often `word` is laid out, in lines and cells.
  int count(const std::string& word) const {
    int n = 0;
    for (const auto& page : pages) n += static_cast<int>(std::count(page.words.begin(), page.words.end(), word));
    return n;
  }

  // Those of `wanted` in the order they are laid out in.
  std::vector<std::string> inOrder(const std::vector<std::string>& wanted) const {
    const std::set<std::string> among(wanted.begin(), wanted.end());
    std::vector<std::string> out;
    for (const auto& page : pages) {
      std::copy_if(page.words.begin(), page.words.end(), std::back_inserter(out),
                   [&among](const std::string& word) { return among.count(word) != 0; });
    }
    return out;
  }

  int tablesOverOthers() const {
    int n = 0;
    for (const auto& page : pages) n += page.tablesOverOthers;
    return n;
  }

  int lineMarkers() const {
    int n = 0;
    for (const auto& page : pages) n += page.lineMarkers;
    return n;
  }

  // Whether `word` is the first word of one of the pages' own lines.
  bool startsALine(const std::string& word) const {
    for (const auto& page : pages) {
      if (std::find(page.lineStarts.begin(), page.lineStarts.end(), word) != page.lineStarts.end()) return true;
    }
    return false;
  }
};

fs::path freshWorkDir(const std::string& tag) {
  const fs::path dir =
      fs::temp_directory_path() / ("grid_table_page_flow_" + std::to_string(static_cast<long>(getpid()))) / tag;
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  return dir;
}

// An NCX naming the chapter and, inside it, each of `ids`: those are the chapter's TOC anchors.
std::string ncxFor(const std::vector<std::string>& ids) {
  std::string points =
      "<navPoint id=\"n0\"><navLabel><text>Chapter</text></navLabel><content src=\"chapter.xhtml\"/></navPoint>\n";
  for (size_t i = 0; i < ids.size(); ++i) {
    points += "<navPoint id=\"n" + std::to_string(i + 1) + "\"><navLabel><text>" + ids[i] +
              "</text></navLabel><content src=\"chapter.xhtml#" + ids[i] + "\"/></navPoint>\n";
  }
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" "
         "version=\"2005-1\">\n<navMap>\n" +
         points + "</navMap>\n</ncx>\n";
}

// The marker word a row's cell starts with: R07a for row 7's first cell, R07b for its second.
std::string mark(const int row, const char cell) {
  char buf[8];
  snprintf(buf, sizeof(buf), "R%02d%c", row, cell);
  return buf;
}

// Builds the book's one chapter at `viewportHeight`, on the heap or in a lent region, into a cache of its own, and
// reads every page back. A page that does not load is recorded as the single word "<unreadable>".
Built buildAndRead(const std::string& bookPath, const fs::path& cacheDir, const int viewportHeight, const bool inArena,
                   const std::vector<std::string>& anchors, const bool embeddedStyle = false) {
  Built out;
  fs::create_directories(cacheDir);
  auto epub = std::make_shared<Epub>(bookPath, cacheDir.string());
  EXPECT_TRUE(epub->load(true));
  epub->setupCacheDir();

  GfxRenderer renderer;
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.viewportWidth = 480;
  p.viewportHeight = static_cast<uint16_t>(viewportHeight);
  p.fontSizeNormalization = false;
  p.embeddedStyle = embeddedStyle;

  Section section(epub, 0, renderer);
  std::vector<uint8_t> lent(kLentFramebufferBytes);
  BuildArena arena(lent.data(), lent.size());
  if (inArena) section.setExternalBuildScratch(&arena);
  const bool built = section.createSectionFile(p, {}, /*skipEviction=*/true);
  section.setExternalBuildScratch(nullptr);
  EXPECT_TRUE(built);
  if (!built || !section.loadSectionFile(p)) return out;
  out.complete = !section.isTruncatedCache();
  for (int pg = 0; pg < section.pageCount; ++pg) {
    section.currentPage = pg;
    const auto page = section.loadPageFromSectionFile();
    out.pages.push_back(page ? textOf(*page) : PageText{{"<unreadable>"}});
  }
  for (const auto& id : anchors) {
    const auto page = section.getPageForAnchor(id);
    out.anchorPage[id] = page ? static_cast<int>(*page) : -1;
  }
  return out;
}

// The book built both ways at one page height: both complete, page for page alike, and every marker laid out once.
struct HeapAndArena {
  Built heap;
  Built arena;
};

HeapAndArena buildBothWays(const fs::path& work, const std::string& bookPath, const int viewportHeight,
                           const std::vector<std::string>& anchors, const std::vector<std::string>& markers,
                           const bool embeddedStyle = false) {
  const std::string tag = std::to_string(viewportHeight);
  HeapAndArena both;
  both.heap = buildAndRead(bookPath, work / ("heap_" + tag), viewportHeight, /*inArena=*/false, anchors, embeddedStyle);
  both.arena =
      buildAndRead(bookPath, work / ("arena_" + tag), viewportHeight, /*inArena=*/true, anchors, embeddedStyle);
  EXPECT_TRUE(both.heap.complete) << "heap build truncated";
  EXPECT_TRUE(both.arena.complete) << "arena build truncated: the chapter is cut at the table";
  EXPECT_GT(both.heap.pages.size(), 1u) << "the fixture must span pages";
  EXPECT_EQ(both.heap.pages.size(), both.arena.pages.size());
  for (size_t pg = 0; pg < both.heap.pages.size() && pg < both.arena.pages.size(); ++pg) {
    EXPECT_EQ(both.heap.pages[pg], both.arena.pages[pg]) << "page " << pg;
  }
  for (const auto& m : markers) {
    EXPECT_GE(both.heap.pageOf(m), 0) << m << " missing from the heap build";
    EXPECT_GE(both.arena.pageOf(m), 0) << m << " missing from the arena build";
  }
  return both;
}

}  // namespace

// A comment that never ends, in a table that spans pages: the chapter ends there, and its pages are those of the same
// table with nothing after it.
TEST(GridTablePageFlow, ATableTheMarkupBreaksOffInKeepsItsRows) {
  const fs::path work = freshWorkDir("broken_markup");
  std::string rows = "<table><tr><th>Head</th><th>Other</th></tr>";
  for (int r = 0; r < 40; ++r) rows += "<tr><td>" + mark(r, 'a') + "</td><td>" + mark(r, 'b') + "</td></tr>";
  const auto bookOf = [&](const int book, const std::string& body) {
    return syntheticBook(work, book, body)->getPath();
  };
  const std::string whole = bookOf(0, rows + "</table>");
  const std::string broken = bookOf(1, rows + "<!-- </table><p>lost</p>");
  const int height = *std::begin(kViewportHeights);
  for (const bool inArena : {false, true}) {
    const std::string tag = inArena ? "arena" : "heap";
    const Built expected = buildAndRead(whole, work / ("whole_" + tag), height, inArena, {});
    const Built built = buildAndRead(broken, work / ("broken_" + tag), height, inArena, {});
    EXPECT_TRUE(expected.complete) << tag;
    EXPECT_FALSE(built.complete) << tag << ": the chapter is cut off and must say so";
    EXPECT_GT(expected.pages.size(), 1u) << "the fixture must span pages";
    EXPECT_EQ(expected.pages, built.pages) << tag;
  }
  std::error_code ec;  // Windows keeps a just-closed file busy for a moment; a leftover temp dir is harmless
  fs::remove_all(work, ec);
}

// TOC anchors in later rows of a table that spans pages, reaching the parser each way a row can carry one: the <tr>'s
// id with a <p> in a cell, a <td>'s id with a <p> in it, a <p>'s own id, a heading's id, and the <tr>'s id with a <br>
// in a cell. None breaks the page under the rows packed above it; each names the page its row is laid out on.
TEST(GridTablePageFlow, ATocAnchorInALaterRowNamesItsRowsPageAndLeavesThePackedRowsWhole) {
  const fs::path work = freshWorkDir("toc_later_rows");
  const std::vector<std::string> anchors = {"toc-tr", "toc-td", "toc-p", "toc-h", "toc-br"};
  // The row each anchor is in.
  const std::map<std::string, int> anchorRow = {
      {"toc-tr", 2}, {"toc-td", 9}, {"toc-p", 17}, {"toc-h", 26}, {"toc-br", 33}};

  std::string body = "<p>INTRO comes before the table, with words enough to take a line or two of its page.</p><table>";
  std::vector<std::string> markers = {"INTRO", "OUTRO"};
  for (int r = 0; r < 40; ++r) {
    const std::string a = mark(r, 'a');
    const std::string b = mark(r, 'b');
    markers.push_back(a);
    markers.push_back(b);
    const std::string words = " with words enough to wrap in a cell";
    switch (r) {
      case 2:
        body += "<tr id=\"toc-tr\"><td><p>" + a + words + "</p></td><td>" + b + words + "</td></tr>";
        break;
      case 9:
        body += "<tr><td id=\"toc-td\"><p>" + a + words + "</p></td><td>" + b + words + "</td></tr>";
        break;
      case 17:
        body += "<tr><td><p id=\"toc-p\">" + a + words + "</p></td><td>" + b + words + "</td></tr>";
        break;
      case 26:
        body += "<tr><td><h3 id=\"toc-h\">" + a + "</h3>" + words + "</td><td>" + b + words + "</td></tr>";
        break;
      case 33:
        body += "<tr id=\"toc-br\"><td>" + a + " first<br/>R33c second</td><td>" + b + words + "</td></tr>";
        markers.push_back("R33c");
        break;
      default:
        body += "<tr><td>" + a + words + "</td><td>" + b + words + "</td></tr>";
        break;
    }
  }
  body += "</table><p>OUTRO follows the table.</p>";

  std::string bookPath;
  {
    const auto epub = syntheticBook(work, 0, body, {{"toc.ncx", "application/x-dtbncx+xml", ncxFor(anchors)}});
    ASSERT_TRUE(epub);
    bookPath = epub->getPath();
  }

  for (const int viewportHeight : kViewportHeights) {
    SCOPED_TRACE("viewport " + std::to_string(viewportHeight));
    const HeapAndArena both = buildBothWays(work, bookPath, viewportHeight, anchors, markers);
    // Nothing breaks the page before the table: the intro and its first row share one.
    EXPECT_EQ(both.heap.pageOf("INTRO"), both.heap.pageOf(mark(0, 'a')));
    for (const Built* built : {&both.heap, &both.arena}) {
      for (const auto& [id, row] : anchorRow) {
        EXPECT_EQ(built->anchorPage.at(id), built->pageOf(mark(row, 'a')))
            << (built == &both.heap ? "heap" : "arena") << ": " << id << " names another page than its row";
      }
    }
  }
  std::error_code ec;  // Windows keeps a just-closed file busy for a moment; a leftover temp dir is harmless
  fs::remove_all(work, ec);
}

// Before the table's first row nothing is packed: a TOC anchor there still opens its chapter on a fresh page, the
// table starting it.
TEST(GridTablePageFlow, ATocAnchorOnTheFirstRowStillStartsTheTableOnAFreshPage) {
  const fs::path work = freshWorkDir("toc_first_row");
  const std::vector<std::string> anchors = {"toc-first"};
  const std::string body =
      "<p>INTRO comes before the table.</p><table>"
      "<tr id=\"toc-first\"><td><p>F00a opens the chapter</p></td><td>F00b beside it</td></tr>"
      "<tr><td>F01a the second row</td><td>F01b beside it</td></tr>"
      "</table><p>OUTRO follows the table.</p>";
  std::string bookPath;
  {
    const auto epub = syntheticBook(work, 0, body, {{"toc.ncx", "application/x-dtbncx+xml", ncxFor(anchors)}});
    ASSERT_TRUE(epub);
    bookPath = epub->getPath();
  }
  const HeapAndArena both =
      buildBothWays(work, bookPath, 800, anchors, {"INTRO", "F00a", "F00b", "F01a", "F01b", "OUTRO"});
  for (const Built* built : {&both.heap, &both.arena}) {
    EXPECT_EQ(built->pageOf("INTRO") + 1, built->pageOf("F00a"));
    EXPECT_EQ(built->anchorPage.at("toc-first"), built->pageOf("F00a"));
    EXPECT_EQ(built->pageOf("F00a"), built->pageOf("F01a"));
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

// An <hr> in a cell of every row of a table that spans pages: it ends the word before it and draws nothing, so the
// page's flow stays where the packed rows were laid out for it. The rules before and after the table are drawn.
TEST(GridTablePageFlow, AnHrInACellEndsItsWordAndLeavesThePageFlowAlone) {
  const fs::path work = freshWorkDir("hr_in_cell");
  std::string body = "<p>INTRO comes before the table.</p><hr/><table>";
  std::vector<std::string> markers = {"INTRO", "OUTRO"};
  for (int r = 0; r < 40; ++r) {
    const std::string a = mark(r, 'a');
    const std::string b = mark(r, 'b');
    const std::string c = mark(r, 'c');
    markers.insert(markers.end(), {a, b, c});
    body += "<tr><td>" + a + " above the rule<hr/>" + c + " below it</td><td>" + b + " beside it</td></tr>";
  }
  body += "</table><hr/><p>OUTRO follows the table.</p>";
  std::string bookPath;
  {
    const auto epub = syntheticBook(work, 0, body);
    ASSERT_TRUE(epub);
    bookPath = epub->getPath();
  }
  for (const int viewportHeight : kViewportHeights) {
    SCOPED_TRACE("viewport " + std::to_string(viewportHeight));
    const HeapAndArena both = buildBothWays(work, bookPath, viewportHeight, {}, markers);
    EXPECT_EQ(both.heap.rules(), 2) << "only the rules outside the table are drawn";
    EXPECT_EQ(both.arena.rules(), 2);
    // A row's cells stay together: the word after the rule is in its row's fragment.
    for (int r = 0; r < 40; ++r) EXPECT_EQ(both.heap.pageOf(mark(r, 'a')), both.heap.pageOf(mark(r, 'c'))) << r;
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

// A list in a cell of every row of a table that spans pages: an item's marker is the cell's text, ahead of the item's
// first word. It went into the page's block instead, and the next item laid it out as a line of its own in the page's
// flow, under the rows packed for that page: on an arena build the rows then no longer fitted where they were packed
// (or the page was emitted from under them), and the build stopped there, the chapter cut at the table.
TEST(GridTablePageFlow, AListInACellKeepsItsMarkersInTheCell) {
  const fs::path work = freshWorkDir("list_in_cell");
  std::string body = "<p>INTRO comes before the table.</p><table>";
  std::vector<std::string> markers = {"INTRO", "OUTRO"};
  constexpr int kRows = 40;
  for (int r = 0; r < kRows; ++r) {
    const std::string a = mark(r, 'a');
    const std::string b = mark(r, 'b');
    const std::string c = mark(r, 'c');
    markers.insert(markers.end(), {a, b, c});
    body += "<tr><td><ul><li>" + a + " the first item</li><li>" + c + " the second item</li></ul></td><td><ol><li>" +
            b + " numbered</li></ol></td></tr>";
  }
  body += "</table><p>OUTRO follows the table.</p>";
  std::string bookPath;
  {
    const auto epub = syntheticBook(work, 0, body);
    ASSERT_TRUE(epub);
    bookPath = epub->getPath();
  }
  for (const int viewportHeight : kViewportHeights) {
    SCOPED_TRACE("viewport " + std::to_string(viewportHeight));
    const HeapAndArena both = buildBothWays(work, bookPath, viewportHeight, {}, markers);
    for (const Built* built : {&both.heap, &both.arena}) {
      EXPECT_EQ(built->lineMarkers(), 0) << "a marker on a line of the page's own";
      EXPECT_EQ(built->count("\xe2\x80\xa2"), 2 * kRows) << "each bullet once, in its cell";
      EXPECT_EQ(built->count("1."), kRows);
    }
    // A row's cells stay together, its markers in them.
    for (int r = 0; r < kRows; ++r) {
      EXPECT_EQ(both.heap.pageOf(mark(r, 'a')), both.heap.pageOf(mark(r, 'c'))) << r;
      EXPECT_EQ(both.heap.pageOf(mark(r, 'a')), both.heap.pageOf(mark(r, 'b'))) << r;
    }
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

namespace {

// A layout table that nests the chapter: an outer table whose one cell holds an inner table whose one cell holds
// `inner`. A nested table's cells are never a grid: each is laid out as the page's paragraphs.
std::string nestedChapter(const std::string& inner) {
  return "<p>INTRO comes before the table.</p><table><tr><td><table><tr><td>" + inner +
         "</td></tr></table></td></tr></table><p>OUTRO follows the table.</p>";
}

// `count` words of running text, a marker word (mark(i, 'w')) opening every tenth.
std::string runningText(const int count) {
  std::string out;
  for (int i = 0; i < count; ++i) out += (i % 10 == 0 ? mark(i / 10, 'w') : std::string("word")) + " ";
  return out;
}

// The heap a heap build of the book's chapter peaks at over what was live when it started.
size_t heapBuildPeak(const std::string& bookPath, const fs::path& cacheDir) {
  fs::create_directories(cacheDir);
  auto epub = std::make_shared<Epub>(bookPath, cacheDir.string());
  EXPECT_TRUE(epub->load(true));
  epub->setupCacheDir();
  GfxRenderer renderer;
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.viewportWidth = 480;
  p.viewportHeight = 800;
  p.fontSizeNormalization = false;
  p.embeddedStyle = false;
  Section section(epub, 0, renderer);
  resetHeapPeak();
  const size_t before = heapLiveBytes();
  EXPECT_TRUE(section.createSectionFile(p, {}, /*skipEviction=*/true));
  const size_t peak = heapPeakBytes();
  return peak > before ? peak - before : 0;
}

}  // namespace

// A nested cell that holds a chapter's running text goes out in parts as a long paragraph does (the main block's split
// threshold, its last line kept for the words to come): it never holds the chapter's words at once. It used to build
// up in one cell text until </td>, until the C3's heap refused it the next word growth and the build stopped there,
// everything after the table lost.
TEST(GridTablePageFlow, ANestedCellHoldingAChapterIsLaidOutInParts) {
  const fs::path work = freshWorkDir("nested_running_text");
  constexpr int kShortWords = 600;
  constexpr int kLongWords = 6000;
  std::string shortBook;
  std::string longBook;
  {
    const auto epub = syntheticBook(work, 0, nestedChapter(runningText(kShortWords)));
    ASSERT_TRUE(epub);
    shortBook = epub->getPath();
  }
  {
    const auto epub = syntheticBook(work, 1, nestedChapter(runningText(kLongWords)));
    ASSERT_TRUE(epub);
    longBook = epub->getPath();
  }
  const size_t shortPeak = heapBuildPeak(shortBook, work / "peak_short");
  const size_t longPeak = heapBuildPeak(longBook, work / "peak_long");
  // Ten times the words: in one cell text, ~40 B a token on the host before the layout's own tables.
  EXPECT_LT(longPeak, shortPeak + 32 * 1024) << "short " << shortPeak << " B, long " << longPeak << " B";

  std::vector<std::string> markers = {"INTRO", "OUTRO"};
  for (int i = 0; i < kLongWords / 10; ++i) markers.push_back(mark(i, 'w'));
  for (const int viewportHeight : {360, 800}) {
    SCOPED_TRACE("viewport " + std::to_string(viewportHeight));
    const HeapAndArena both = buildBothWays(work, longBook, viewportHeight, {}, markers);
    for (const Built* built : {&both.heap, &both.arena}) {
      EXPECT_EQ(built->count("word"), kLongWords - kLongWords / 10) << "every word, once";
    }
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

// The paragraphs of a nested cell stay paragraphs: each starts a line of its own, as it would outside the table. They
// were one paragraph, run together, the cell's text having no block break in it.
TEST(GridTablePageFlow, ANestedCellsParagraphsEachStartALine) {
  const fs::path work = freshWorkDir("nested_paragraphs");
  constexpr int kParagraphs = 30;
  std::string inner;
  std::vector<std::string> markers = {"INTRO", "OUTRO"};
  for (int i = 0; i < kParagraphs; ++i) {
    const std::string m = mark(i, 'p');
    markers.push_back(m);
    // Short ones end mid-line, where the next one's first word ran on.
    inner += (i % 2 == 0 ? "<p>" + m + " is short.</p>"
                         : "<div><p>" + m +
                               " is a paragraph with words enough to take a few lines of the page.</p>"
                               "</div>");
  }
  std::string bookPath;
  {
    const auto epub = syntheticBook(work, 0, nestedChapter(inner));
    ASSERT_TRUE(epub);
    bookPath = epub->getPath();
  }
  for (const int viewportHeight : kViewportHeights) {
    SCOPED_TRACE("viewport " + std::to_string(viewportHeight));
    const HeapAndArena both = buildBothWays(work, bookPath, viewportHeight, {}, markers);
    for (const Built* built : {&both.heap, &both.arena}) {
      for (int i = 0; i < kParagraphs; ++i) EXPECT_TRUE(built->startsALine(mark(i, 'p'))) << mark(i, 'p');
    }
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

namespace {

// A table of 40 rows over several pages, `gap` between its tags wherever no cell is open.
std::string tableWithGaps(const std::string& gap) {
  std::string out = "<table>" + gap + "<caption>CAPTION</caption>" + gap + "<tbody>" + gap;
  for (int r = 0; r < 40; ++r) {
    out += "<tr>" + gap + "<td>" + mark(r, 'a') + "</td>" + gap + "<td>" + mark(r, 'b') + "</td>" + gap + "</tr>" + gap;
  }
  return out + "</tbody>" + gap + "</table>";
}

std::vector<std::string> marksOfRows() {
  std::vector<std::string> out;
  for (int r = 0; r < 40; ++r) out.insert(out.end(), {mark(r, 'a'), mark(r, 'b')});
  return out;
}

}  // namespace

// Between the tags of a table there is no text, and a browser makes nothing of the white space there whatever the
// book's white-space keeps. Each line feed was a blank line of the page's: above the rows on a heap build, and on an
// arena build the end of the chapter as soon as the rows no longer fitted under them. The same table in a cell of
// another had its blank lines between its rows. A no-break space there shows nothing either.
TEST(GridTablePageFlow, WhiteSpaceBetweenTheRowsMakesNothingWhateverTheBookKeeps) {
  const fs::path work = freshWorkDir("white_space_between_rows");
  int books = 0;
  const auto book = [&](const std::string& style, const std::string& before, const std::string& gap,
                        const std::string& after) {
    const std::string body =
        "<div style=\"" + style + "\"><p>INTRO</p>" + before + tableWithGaps(gap) + after + "<p>OUTRO</p></div>";
    return syntheticBook(work, books++, body)->getPath();
  };
  const struct {
    const char* style;
    const char* gap;
  } kept[] = {{"white-space: pre-line", "\n  "},
              {"white-space: pre-wrap", "\n  "},
              {"white-space: break-spaces", "\n\n"},
              {"white-space: pre", "\n\t"},
              {"white-space: normal", "&#160;"}};
  std::vector<std::string> markers = marksOfRows();
  markers.insert(markers.end(), {"INTRO", "CAPTION", "OUTRO"});
  for (const bool nested : {false, true}) {
    const std::string before = nested ? "<table><tr><td>" : "";
    const std::string after = nested ? "</td></tr></table>" : "";
    for (const auto& [style, gap] : kept) {
      const std::string plain = book(style, before, "", after);
      const std::string spaced = book(style, before, gap, after);
      for (const int viewportHeight : kViewportHeights) {
        SCOPED_TRACE(std::string(nested ? "nested, " : "") + style + ", viewport " + std::to_string(viewportHeight));
        const HeapAndArena both = buildBothWays(work, spaced, viewportHeight, {}, markers, /*embeddedStyle=*/true);
        const Built expected = buildAndRead(plain, work / ("plain_" + std::to_string(viewportHeight)), viewportHeight,
                                            /*inArena=*/false, {}, /*embeddedStyle=*/true);
        EXPECT_EQ(expected.pages, both.heap.pages);
      }
    }
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

// What a caption or a paragraph between two rows holds is text, and keeps its line feeds.
TEST(GridTablePageFlow, ACaptionKeepsItsLineFeeds) {
  const fs::path work = freshWorkDir("caption_line_feeds");
  const std::string bookPath =
      syntheticBook(
          work, 0,
          "<div style=\"white-space: pre-line\"><table>\n<caption>CAPa\nCAPb</caption>\n<tr>\n<td>CELLa\nCELLb"
          "</td></tr>\n<p>PARa\nPARb</p>\n<tr><td>CELLc</td></tr></table></div>")
          ->getPath();
  for (const bool inArena : {false, true}) {
    const Built built = buildAndRead(bookPath, work / (inArena ? "arena" : "heap"), 800, inArena, {}, true);
    EXPECT_TRUE(built.complete);
    ASSERT_EQ(1u, built.pages.size());
    EXPECT_EQ((std::vector<std::string>{"CAPa", "CAPb", "CELLa", "CELLb", "PARa", "PARb", "CELLc"}),
              built.pages[0].words);
    EXPECT_EQ((std::vector<std::string>{"CAPa", "CAPb", "PARa", "PARb"}), built.pages[0].lineStarts);
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

// What stands between two rows and in no cell is broken markup, and is still read: between the rows it was written
// between. It was laid out above the rows packed before it, or, with no tag of its own, below all of the table; and
// where the rows then had no room left on their page, an arena build ended the chapter there.
TEST(GridTablePageFlow, WhatStandsBetweenTwoRowsIsReadBetweenThem) {
  const fs::path work = freshWorkDir("between_rows");
  const std::vector<SyntheticFile> files = {{"pic.png", "image/png", syntheticPngHeader(200, 90)}};
  std::string manyWords;
  for (int i = 0; i < 150; ++i) manyWords += " words";
  const std::string picture = "<img src=\"pic.png\" alt=\"\"/>";
  const std::string floated = "<img src=\"pic.png\" alt=\"\" style=\"float: left; width: 200px\"/>";
  struct Between {
    const char* name;
    std::string before;  // the marker word
    std::string after;
    bool hasPicture = false;
  };
  const Between kinds[] = {{"paragraph", "<p>", " stands between the rows</p>"},
                           {"two paragraphs", "<div><p>", " is the first</p><p>and this the second</p></div>"},
                           {"bare text", "", " has no tag"},
                           {"bare text and a line break", "", " has no tag<br/>"},
                           {"line breaks around it", "<br/>", " has no tag<br/><br/>"},
                           {"caption", "<caption>", " is not the first</caption>"},
                           {"heading", "<h2>", "</h2>"},
                           {"long paragraph", "<p>", manyWords + "</p>"},
                           {"long bare text", "", manyWords},
                           {"list", "<ul><li>", " an item</li></ul>"},
                           {"picture", "<p>", "</p>" + picture, true},
                           {"picture in a paragraph", "<p>", "</p><p>" + picture + "</p>", true},
                           {"picture beside text", "", floated, true}};
  int books = 0;
  for (const Between& kind : kinds) {
    std::string body = "<p>INTRO</p><table>";
    std::vector<std::string> expected = {"INTRO"};
    const auto between = [&](const std::string& marker) {
      body += kind.before + marker + kind.after;
      expected.push_back(marker);
      if (kind.hasPicture) expected.push_back(kPicture);
    };
    between("FIRST");
    for (int r = 0; r < 40; ++r) {
      body += "<tr><td>" + mark(r, 'a') + "</td><td>" + mark(r, 'b') + "</td></tr>";
      expected.insert(expected.end(), {mark(r, 'a'), mark(r, 'b')});
      if (r % 7 == 5) between(mark(r, 'x'));
    }
    between("LAST");
    body += "</table><p>OUTRO</p>";
    expected.push_back("OUTRO");
    std::vector<std::string> markers;
    std::copy_if(expected.begin(), expected.end(), std::back_inserter(markers),
                 [](const std::string& word) { return word != kPicture; });
    const std::string bookPath = syntheticBook(work, books++, body, files)->getPath();
    for (const int viewportHeight : kViewportHeights) {
      SCOPED_TRACE(std::string(kind.name) + ", viewport " + std::to_string(viewportHeight));
      const HeapAndArena both = buildBothWays(work, bookPath, viewportHeight, {}, markers, /*embeddedStyle=*/true);
      for (const Built* built : {&both.heap, &both.arena}) {
        EXPECT_EQ(expected, built->inOrder(expected)) << (built == &both.heap ? "heap" : "arena");
        EXPECT_EQ(0, built->tablesOverOthers()) << (built == &both.heap ? "heap" : "arena");
      }
    }
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

// The page heights at which an arena build found less than a line of room under the waiting rows for what stood between
// two of them. It stopped there: the chapter was cut at the table, or, where not even its first page was done, laid out
// again without the book's styles, or not at all.
TEST(GridTablePageFlow, NoHeightOfThePageCutsTheChapterBetweenTwoRows) {
  const fs::path work = freshWorkDir("heights");
  const auto table = [](const std::string& before, const std::string& between, const int every) {
    std::string out = "<p>INTRO</p>" + before + "<table>";
    for (int r = 0; r < 40; ++r) {
      out += (every == 0 ? between : "") + "<tr><td>" + mark(r, 'a') + "</td><td>" + mark(r, 'b') + "</td></tr>";
      if (every == 0 || r % every != every - 1) continue;
      std::string text = between;
      out += text.replace(text.find('#'), 1, mark(r, 'x'));
    }
    return out + "</table>" + (before.empty() ? "" : "</div>") + "<p>OUTRO</p>";
  };
  const struct {
    const char* name;
    std::string body;
    std::vector<int> heights;
  } shapes[] = {
      // Valid markup, and the most likely of these in a book.
      {"line feeds the book keeps", table("<div style=\"white-space: pre\">", "\n", 0), {320, 332, 342, 344, 350, 354}},
      {"a paragraph after every row", table("", "<p>#</p>", 1), {332, 344, 354}},
      {"a paragraph after every fifth row", table("", "<p>#</p>", 5), {376, 378}},
      {"a caption after every fifth row", table("", "<caption>#</caption>", 5), {306, 316, 328, 340, 350, 362}},
  };
  int books = 0;
  for (const auto& shape : shapes) {
    std::vector<std::string> expected = {"INTRO"};
    for (int r = 0; r < 40; ++r) {
      expected.insert(expected.end(), {mark(r, 'a'), mark(r, 'b')});
      if (shape.body.find(mark(r, 'x')) != std::string::npos) expected.push_back(mark(r, 'x'));
    }
    expected.push_back("OUTRO");
    const std::string bookPath = syntheticBook(work, books++, shape.body)->getPath();
    for (const int viewportHeight : shape.heights) {
      SCOPED_TRACE(std::string(shape.name) + ", viewport " + std::to_string(viewportHeight));
      const HeapAndArena both = buildBothWays(work, bookPath, viewportHeight, {}, expected, /*embeddedStyle=*/true);
      EXPECT_EQ(expected, both.heap.inOrder(expected));
      EXPECT_EQ(expected, both.arena.inOrder(expected));
    }
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

// In a row and in none of its cells, it is read above the row, which is placed as a whole.
TEST(GridTablePageFlow, WhatStandsBetweenTwoCellsIsReadAboveTheirRow) {
  const fs::path work = freshWorkDir("between_cells");
  std::string body = "<p>INTRO</p><table>";
  std::vector<std::string> expected = {"INTRO"};
  for (int r = 0; r < 40; ++r) {
    const std::string x = mark(r, 'x');
    const std::string a = mark(r, 'a');
    const std::string b = mark(r, 'b');
    const std::string text[] = {x + " bare", "<p>" + x + " in a paragraph</p>", x + " bare<br/>"};
    const bool has = r % 5 == 3;
    body += "<tr><td>" + a + "</td>" + (has ? text[r / 5 % 3] : "") + "<td>" + b + "</td></tr>";
    if (has) expected.push_back(x);
    expected.insert(expected.end(), {a, b});
  }
  body += "</table><p>OUTRO</p>";
  expected.push_back("OUTRO");
  const std::string bookPath = syntheticBook(work, 0, body)->getPath();
  for (const int viewportHeight : kViewportHeights) {
    SCOPED_TRACE("viewport " + std::to_string(viewportHeight));
    const HeapAndArena both = buildBothWays(work, bookPath, viewportHeight, {}, expected);
    EXPECT_EQ(expected, both.heap.inOrder(expected));
    EXPECT_EQ(expected, both.arena.inOrder(expected));
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

// Text between two rows lends what comes after them nothing of its style: neither the paragraph after the row, nor the
// row where it is set as paragraphs, whose lines would stand as far apart as a heading's.
TEST(GridTablePageFlow, WhatFollowsTextBetweenTheRowsTakesNothingOfItsStyle) {
  const fs::path work = freshWorkDir("style_after");
  const auto row = [](const std::string& word, const int cells) {
    // The first cell's text takes several lines where the row is no grid's.
    std::string out = "<tr><td>" + word;
    for (int i = 0; i < 40; ++i) out += " words";
    out += "</td>";
    for (int i = 1; i < cells; ++i) out += "<td>c</td>";
    return out + "</tr>";
  };
  const std::string grid = row("GRID", 2);
  const auto wide = [&row](const std::string& word) { return row(word, MAX_TABLE_COLS + 1); };
  const std::string centred = "<p style=\"text-align: center; text-indent: 3em\">MID</p>";
  const std::string bookPath = syntheticBook(work, 0,
                                             "<p>PLAIN</p><table>" + grid + wide("WIDEa") + grid +            //
                                                 "<h2>HEADa</h2>" + grid + "<p>AFTERa</p>" + grid +           //
                                                 "<h2>HEADb</h2>" + wide("WIDEb") + "<p>AFTERb</p>" + grid +  //
                                                 centred + grid + "<p>AFTERc</p>" + grid +                    //
                                                 centred + grid + "AFTERd" + grid + "</table><p>AFTERe</p>")
                                   ->getPath();
  for (const bool inArena : {false, true}) {
    SCOPED_TRACE(inArena ? "arena" : "heap");
    const Built built = buildAndRead(bookPath, work / (inArena ? "arena" : "heap"), 4000, inArena, {}, true);
    EXPECT_TRUE(built.complete);
    ASSERT_EQ(1u, built.pages.size());
    const std::vector<SetLine>& lines = built.pages[0].lines;
    const auto at = [&lines](const std::string& word) {
      const auto line = std::find_if(lines.begin(), lines.end(), [&](const SetLine& l) { return l.first == word; });
      EXPECT_NE(lines.end(), line) << word;
      return static_cast<size_t>(line - lines.begin());
    };
    const size_t plain = at("PLAIN");
    ASSERT_LT(plain, lines.size());
    for (const char* word : {"AFTERa", "AFTERb", "AFTERc", "AFTERd", "AFTERe"}) {
      const size_t after = at(word);
      ASSERT_LT(after, lines.size());
      EXPECT_TRUE(lines[plain].size == lines[after].size) << word;
      EXPECT_EQ(lines[plain].headingFont, lines[after].headingFont) << word;
      EXPECT_EQ(lines[plain].x, lines[after].x) << word;
    }
    const size_t alone = at("WIDEa");
    const size_t underHeading = at("WIDEb");
    ASSERT_LT(alone + 2, lines.size());
    ASSERT_LT(underHeading + 2, lines.size());
    ASSERT_EQ("words", lines[alone + 2].first);
    ASSERT_EQ("words", lines[underHeading + 2].first);
    for (size_t line = 1; line <= 2; ++line) {
      EXPECT_EQ(lines[alone + line].y - lines[alone].y, lines[underHeading + line].y - lines[underHeading].y);
    }
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}
