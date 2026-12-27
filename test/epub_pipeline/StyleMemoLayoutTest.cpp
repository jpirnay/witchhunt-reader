// A chapter whose every paragraph has a style of its own, as one made from a PDF has: more styles than the build
// remembers (StyleMemo), each used twice. Remembered or not, a paragraph is set in its own style; and where the heap is
// low, nothing is remembered, so that what is left goes to the text.
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>
#include <vector>

#include "ChunkedVector.h"
#include "EpdFontFamily.h"
#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/css/StyleMemo.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "esp_heap_caps.h"

namespace fs = std::filesystem;

namespace {

constexpr int kStyles = 2 * static_cast<int>(StyleMemo::kMaxEntries) + 20;

// Every table that grows by blocks (ChunkedVector) counts the blocks it takes while this stands.
struct BlockCount {
  BlockCount() { chunkedVectorAllocationsLeft() = kMany; }
  ~BlockCount() { chunkedVectorAllocationsLeft() = SIZE_MAX; }
  size_t taken() const { return kMany - chunkedVectorAllocationsLeft(); }
  static constexpr size_t kMany = size_t{1} << 30;
};

struct Word {
  std::string text;
  int x = 0;
  bool bold = false;
  bool operator==(const Word& other) const { return text == other.text && x == other.x && bold == other.bold; }
};

struct StyleMemoLayout : testing::Test {
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_stylememo_" + std::to_string(static_cast<long>(getpid())) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override {
    std::error_code ignored;
    fs::remove_all(work, ignored);
  }

  // Paragraph i of either half: its margin goes by its number, within what a narrow page leaves of one, and every third
  // one is bold.
  static std::string paragraph(const int half, const int i) {
    const std::string number = std::to_string(i);
    return "<p style=\"margin-left:" + std::to_string(i % 60) + "px;font-weight:" + (i % 3 == 0 ? "bold" : "normal") +
           ";-epub-place:" + std::string(300, 'x') + number + "\">w" + std::to_string(half) + "n" + number + "</p>\n";
  }

  std::vector<Word> words(size_t& blocks) {
    std::string body;
    for (int half = 0; half < 2; ++half) {
      for (int i = 0; i < kStyles; ++i) body += paragraph(half, i);
    }
    auto epub = syntheticBookFromDocument(
        work, books++,
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C"
        "</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n" +
            body + "</body></html>\n",
        {{"style.css", "text/css", "p { margin: 0; text-indent: 0; }\n"}});
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    std::vector<Word> out;
    {
      const BlockCount count;
      EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
      blocks = count.taken();
    }
    EXPECT_TRUE(section.loadSectionFile(params));
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const auto& el : page->elements) {
        if (el->getTag() != TAG_PageLine) continue;
        const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
        for (uint16_t w = 0; w < block.wordCount(); ++w) {
          out.push_back(
              {block.wordText(w), el->xPos + block.wordXpos(w), (block.wordStyle(w) & EpdFontFamily::BOLD) != 0});
        }
      }
    }
    return out;
  }
};

}  // namespace

TEST_F(StyleMemoLayout, EveryParagraphIsSetInItsOwnStyle) {
  size_t blocks = 0;
  const std::vector<Word> set = words(blocks);
  ASSERT_EQ(static_cast<size_t>(2 * kStyles), set.size());
  const int left = set[0].x;
  for (int i = 0; i < 2 * kStyles; ++i) {
    const int number = i % kStyles;
    EXPECT_EQ("w" + std::to_string(i / kStyles) + "n" + std::to_string(number), set[i].text);
    EXPECT_EQ(left + number % 60, set[i].x) << set[i].text;
    EXPECT_EQ(number % 3 == 0, set[i].bold) << set[i].text;
  }
}

TEST_F(StyleMemoLayout, WithLittleHeapItRemembersNoneAndSetsTheSame) {
  size_t blocks = 0;
  const std::vector<Word> set = words(blocks);
  size_t blocksLow = 0;
  std::vector<Word> setLow;
  {
    const HostFreeHeap low(17 * 1024);
    setLow = words(blocksLow);
  }
  EXPECT_TRUE(set == setLow);
  // A full memo of the paragraphs' styles, four to a block, and one of the stylesheet's.
  EXPECT_EQ(StyleMemo::kMaxEntries / 4 + 1, blocks - blocksLow);
}
