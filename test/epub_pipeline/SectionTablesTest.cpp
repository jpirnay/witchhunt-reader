// Behind its pages a section file holds four tables: where each page starts, the page of each id, the printed page
// numbers, and where each page stands in the chapter's text. A card that takes the pages and then no more (full, or a
// write that failed) used to leave a file without them that said it was whole.
#include <Arduino.h>
#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

Section::BuildParams pages() {
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.viewportWidth = 480;
  p.viewportHeight = 96;
  p.fontSizeNormalization = false;
  p.embeddedStyle = false;
  return p;
}

// Many short words: on a page a word takes several times its bytes, which makes the section file much larger than the
// copy of the chapter that the build also writes.
std::string chapter() {
  std::string out;
  for (int i = 0; i < 60; ++i) {
    const std::string n = std::to_string(i);
    out += "<p id=\"p" + n + "\"><span epub:type=\"pagebreak\" id=\"b" + n + "\" title=\"" + n + "\"/>";
    for (int k = 0; k < 20; ++k) out += std::string(" ") + static_cast<char>('a' + (i + k) % 26);
    out += "</p>\n";
  }
  return out;
}

class SectionTables : public ::testing::Test {
 protected:
  void SetUp() override {
    work_ = fs::temp_directory_path() / ("section_tables_" + std::to_string(static_cast<long>(getpid())));
    fs::remove_all(work_);
    fs::create_directories(work_);
    epub_ = syntheticBook(work_, 0, chapter());
  }
  void TearDown() override {
    HalFile::failWritesFrom = -1;
    section_.reset();
    epub_.reset();
    std::error_code ignored;
    fs::remove_all(work_, ignored);
  }

  // The chapter in a section of its own, which stays in section_ however the build ends.
  bool build() {
    section_.emplace(epub_, 0, renderer_);
    return section_->createSectionFile(pages(), {}, /*skipEviction=*/true);
  }

  // What the reader has of a build the card refused: no page, and the reason. With a page count it would look for a
  // page of the removed file, and lay the chapter out again for each way it has to get at one.
  static void expectRefused(const Section& section) {
    EXPECT_EQ(section.pageCount, 0);
    EXPECT_TRUE(section.cardRefused());
  }

  // The build's file of ids, which it is done with however it ends.
  int idFiles() const {
    int count = 0;
    for (const auto& entry : fs::recursive_directory_iterator(work_)) {
      if (entry.path().filename().string().rfind("anchors_", 0) == 0) ++count;
    }
    return count;
  }

  // The bytes of the chapter's section files, which are named 0_<layout>.bin.
  std::vector<std::string> files() const {
    std::vector<std::string> out;
    for (const auto& entry : fs::recursive_directory_iterator(work_)) {
      const std::string name = entry.path().filename().string();
      if (!entry.is_regular_file() || name.rfind("0_", 0) != 0 || entry.path().extension() != ".bin") continue;
      std::ifstream in(entry.path(), std::ios::binary);
      out.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    return out;
  }

  fs::path work_;
  std::shared_ptr<Epub> epub_;
  GfxRenderer renderer_;
  std::optional<Section> section_;
};

TEST_F(SectionTables, AFileTheCardDidNotTakeWholeIsNotKept) {
  ASSERT_TRUE(build());
  EXPECT_FALSE(section_->cardRefused());
  const std::vector<std::string> whole = files();
  ASSERT_EQ(whole.size(), 1u);
  const long size = static_cast<long>(whole[0].size());
  // Past the end of the build's other files, the largest of which is its copy of the chapter: only the section file
  // meets the offsets above this one. They reach over all four tables into the pages.
  const long others = static_cast<long>(chapter().size()) + 1024;
  ASSERT_LT(others, size * 2 / 3);
  fs::remove_all(
      Epub::spineCacheRoot(epub_->getCachePath()));  // a good file there is would stay (CutChapterRebuildTest)

  for (long room = size - 1; room > others; room -= 29) {
    SCOPED_TRACE("room for " + std::to_string(room) + " of " + std::to_string(size) + " bytes");
    HalFile::failWritesFrom = room;
    EXPECT_FALSE(build());
    HalFile::failWritesFrom = -1;
    EXPECT_TRUE(files().empty());
    expectRefused(*section_);
    EXPECT_EQ(idFiles(), 0);
    if (HasFailure()) return;  // one offset tells it
  }

  // The card takes writes again: the same file as at first.
  ASSERT_TRUE(build());
  EXPECT_EQ(files(), whole);
  EXPECT_FALSE(section_->cardRefused());
}

// A full card takes nothing from the first byte on, or stops in the build's copy of the chapter's text. A chapter with
// nothing in it ends without a page as well, and the reader has to say which of the two it was.
TEST_F(SectionTables, ACardThatTakesNothingIsToldFromAnEmptyChapter) {
  for (const long room : {0L, 700L}) {
    SCOPED_TRACE("room for " + std::to_string(room) + " bytes");
    HalFile::failWritesFrom = room;
    EXPECT_FALSE(build());
    HalFile::failWritesFrom = -1;
    expectRefused(*section_);
    EXPECT_TRUE(files().empty());
  }
  // The same section builds as soon as the card takes writes again.
  EXPECT_TRUE(section_->createSectionFile(pages(), {}, /*skipEviction=*/true));
  EXPECT_GT(section_->pageCount, 0);
  EXPECT_FALSE(section_->cardRefused());

  section_.reset();
  epub_ = syntheticBook(work_, 2, "");
  build();
  EXPECT_EQ(section_->pageCount, 0);
  EXPECT_FALSE(section_->cardRefused());
}

// The ids go to a file of their own while the chapter is laid out. When the card refuses a part of it and takes writes
// again before the end, only that file is short: the chapter used to be kept with no ids at all, and every link into it
// led to its first page.
TEST_F(SectionTables, AChapterWhoseIdsWereRefusedIsNotKept) {
  // All ids on the first page, which goes to the card after them: up to then only their file grows.
  std::string body = "<p>";
  for (int i = 0; i < 100; ++i) {
    body += "<a id=\"" + std::string(200, 'x') + std::to_string(i) + "\"/>w ";
  }
  body += "</p>\n";
  for (int i = 0; i < 400; ++i) body += "<p>The text after them.</p>\n";
  const auto epub = syntheticBook(work_, 1, body);
  auto params = pages();
  params.viewportHeight = 800;

  const host_clock::Ticking tick(1);
  Section section(epub, 0, renderer_);
  Section::BuildStep step = Section::BuildStep::More;
  int steps = 0;
  bool refused = false;
  while (step == Section::BuildStep::More && steps < 10000) {
    step = section.stepSectionBuild(params, /*budgetMs=*/1, {}, /*skipEviction=*/true);
    ++steps;
    const int percent = section.activeBuildPercent();
    // 100 ids are about two thirds of the chapter.
    const bool cut = section.hasActiveBuild() && percent > 10 && percent < 40;
    refused = refused || cut;
    HalFile::failWritesFrom = cut ? 1024 : -1;
  }
  ASSERT_TRUE(refused) << "the build was not cut into enough steps: " << steps;
  EXPECT_EQ(step, Section::BuildStep::Failed);
  EXPECT_TRUE(files().empty());
  expectRefused(section);
  EXPECT_EQ(idFiles(), 0);

  Section again(epub, 0, renderer_);
  ASSERT_TRUE(again.createSectionFile(params, {}, /*skipEviction=*/true));
  EXPECT_EQ(again.getPageForAnchor(std::string(200, 'x') + "99"), std::optional<uint16_t>(0));
}

}  // namespace
