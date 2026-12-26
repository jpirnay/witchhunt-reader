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
    epub_.reset();
    std::error_code ignored;
    fs::remove_all(work_, ignored);
  }

  bool build() { return Section(epub_, 0, renderer_).createSectionFile(pages(), {}, /*skipEviction=*/true); }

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
};

TEST_F(SectionTables, AFileTheCardDidNotTakeWholeIsNotKept) {
  ASSERT_TRUE(build());
  const std::vector<std::string> whole = files();
  ASSERT_EQ(whole.size(), 1u);
  const long size = static_cast<long>(whole[0].size());
  // Past the end of the build's other files, the largest of which is its copy of the chapter: only the section file
  // meets the offsets above this one. They reach over all four tables into the pages.
  const long others = static_cast<long>(chapter().size()) + 1024;
  ASSERT_LT(others, size * 2 / 3);

  for (long room = size - 1; room > others; room -= 29) {
    SCOPED_TRACE("room for " + std::to_string(room) + " of " + std::to_string(size) + " bytes");
    HalFile::failWritesFrom = room;
    EXPECT_FALSE(build());
    HalFile::failWritesFrom = -1;
    EXPECT_TRUE(files().empty());
    if (HasFailure()) return;  // one offset tells it
  }

  // The card takes writes again: the same file as at first.
  ASSERT_TRUE(build());
  EXPECT_EQ(files(), whole);
}

}  // namespace
