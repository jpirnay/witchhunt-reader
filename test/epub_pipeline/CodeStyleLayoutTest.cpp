// The layout's style for code (Section::BuildParams::codeStyle): off for every book, on where the reader asks for it.
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

class CodeStyleLayout : public testing::Test {
 protected:
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_code_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // A book of one chapter: `body`, under the stylesheet `css`.
  std::shared_ptr<Epub> book(const std::string& body, const std::string& css = "", const std::string& language = "en") {
    const std::string doc =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C"
        "</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>" +
        body + "</body></html>\n";
    return syntheticBookFromDocument(work, books++, doc, {{"style.css", "text/css", css}}, language);
  }

  static Section::BuildParams params(const bool codeStyle) {
    Section::BuildParams p;
    p.viewportWidth = 400;
    p.viewportHeight = 600;
    p.lineCompression = TextScale();
    p.embeddedStyle = true;
    p.codeStyle = codeStyle;
    return p;
  }

  // The chapter's section files, by name.
  std::vector<fs::path> sectionFiles() const {
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(work / "cache")) {
      const std::string name = entry.path().filename().string();
      if (name.rfind("0_", 0) == 0 && entry.path().extension() == ".bin") files.push_back(entry.path());
    }
    return files;
  }
};

}  // namespace

// ---- The section cache ----

TEST_F(CodeStyleLayout, IsAVariantOfItsOwn) {
  EXPECT_NE(Section::layoutFingerprintFor(params(true)), Section::layoutFingerprintFor(params(false)));

  const auto epub = book("<p>text</p>");
  GfxRenderer renderer;
  Section plain(epub, 0, renderer);
  ASSERT_TRUE(plain.createSectionFile(params(false), {}, /*skipEviction=*/true));
  Section styled(epub, 0, renderer);
  EXPECT_FALSE(styled.loadSectionFile(params(true))) << "the layout without the style is not the one with it";
  ASSERT_TRUE(styled.createSectionFile(params(true), {}, /*skipEviction=*/true));
  EXPECT_TRUE(styled.loadSectionFile(params(true)));
  EXPECT_EQ(2u, sectionFiles().size());
}

// The header records it as well: a file under another variant's name is refused, as for the other layout inputs.
TEST_F(CodeStyleLayout, TheHeaderRecordsIt) {
  const auto epub = book("<p>text</p>");
  GfxRenderer renderer;
  Section plain(epub, 0, renderer);
  ASSERT_TRUE(plain.createSectionFile(params(false), {}, /*skipEviction=*/true));
  ASSERT_EQ(1u, sectionFiles().size());
  const fs::path plainFile = sectionFiles().front();
  const fs::path kept = work / "plain.bin";
  fs::copy_file(plainFile, kept);

  Section styled(epub, 0, renderer);
  ASSERT_TRUE(styled.createSectionFile(params(true), {}, /*skipEviction=*/true));
  fs::path styledFile;
  for (const fs::path& file : sectionFiles()) {
    if (file != plainFile) styledFile = file;
  }
  ASSERT_FALSE(styledFile.empty());
  EXPECT_EQ(fs::file_size(plainFile), fs::file_size(styledFile)) << "the text has no code: the same page";

  fs::copy_file(kept, styledFile, fs::copy_options::overwrite_existing);
  Section wrong(epub, 0, renderer);
  EXPECT_FALSE(wrong.loadSectionFile(params(true)));
}
