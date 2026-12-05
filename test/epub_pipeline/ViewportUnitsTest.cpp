// Viewport units (vw, vh, vmin, vmax) through a real section build: a hundredth of the page the reader lays out, never
// a pixel. `height: 100vh` is how a publisher says "this cover fills the page"; read as 100 px it was a thumbnail.
//
// What has to hold:
//   1. An image's vh/vw/vmin/vmax height or width is that share of the page, in every orientation the page has.
//   2. The small, large and dynamic variants (svh, lvh, dvh, ...) are the plain unit: a page has no browser chrome.
//   3. A block's vertical margin in vh is the same share of the page.
//   4. In a vertical-rl section the units stay physical: vh is the reader's page height, though the layout's frame is
//      turned.
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/blocks/ImageBlock.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

struct Size {
  int width = -1;
  int height = -1;
};

struct Laid {
  std::vector<Size> images;
  std::vector<int> lineYs;  // every line's top, in page order (page 0 first)
};

struct ViewportUnits : testing::Test {
  fs::path work;
  int bookIndex = 0;

  void SetUp() override {
    work = fs::temp_directory_path() / (std::string("epub_viewport_units_") + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // small 200x500 (smaller than any page here, so only CSS can enlarge it), wide 1000x500.
  Laid build(const std::string& body, const std::string& css, const uint16_t viewportWidth,
             const uint16_t viewportHeight, const std::string& language = "en",
             const VerticalText vertical = VerticalText::Off) {
    const std::string doc =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html "
        "xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C</title>"
        "<link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n" +
        body + "\n</body></html>\n";
    const std::vector<SyntheticFile> files = {
        {"small.png", "image/png", syntheticPngHeader(200, 500)},
        {"wide.png", "image/png", syntheticPngHeader(1000, 500)},
        {"style.css", "text/css", css},
    };
    auto epub = syntheticBookFromDocument(work, bookIndex++, doc, files, language);
    epub->loadImageManifest();
    Section::BuildParams params;
    params.viewportWidth = viewportWidth;
    params.viewportHeight = viewportHeight;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;  // the units ARE publisher CSS
    params.verticalText = vertical;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    Laid laid;
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      EXPECT_NE(nullptr, page);
      if (!page) continue;
      for (const auto& el : page->elements) {
        if (el->getTag() == TAG_PageImage) {
          const ImageBlock& image = static_cast<const PageImage&>(*el).getImageBlock();
          laid.images.push_back({image.getWidth(), image.getHeight()});
        } else if (el->getTag() == TAG_PageLine) {
          laid.lineYs.push_back(el->yPos);
        }
      }
    }
    return laid;
  }

  // The one image `css` sizes, alone in its chapter.
  Size imageSize(const std::string& css, const char* src, const uint16_t viewportWidth, const uint16_t viewportHeight) {
    const Laid laid = build(std::string("<div><img class=\"x\" src=\"") + src + "\" alt=\"\"/></div>", css,
                            viewportWidth, viewportHeight);
    EXPECT_EQ(1u, laid.images.size()) << css;
    return laid.images.empty() ? Size{} : laid.images[0];
  }
};

}  // namespace

TEST_F(ViewportUnits, AHundredVhCoverFillsThePageHeight) {
  const Size portrait = imageSize("img.x { height: 100vh }", "small.png", 480, 760);
  EXPECT_EQ(760, portrait.height) << "100vh is the page's height, not 100 px";
  EXPECT_EQ(304, portrait.width) << "the width follows the picture's 2:5";
}

TEST_F(ViewportUnits, VhFollowsTheOrientation) {
  const Size landscape = imageSize("img.x { height: 100vh }", "small.png", 760, 460);
  EXPECT_EQ(460, landscape.height);
  EXPECT_EQ(184, landscape.width);
  const Size half = imageSize("img.x { height: 50vh }", "small.png", 480, 760);
  EXPECT_EQ(380, half.height);
  EXPECT_EQ(152, half.width);
}

TEST_F(ViewportUnits, VwIsAShareOfThePageWidth) {
  const Size size = imageSize("img.x { width: 50vw }", "wide.png", 480, 760);
  EXPECT_EQ(240, size.width);
  EXPECT_EQ(120, size.height);
}

TEST_F(ViewportUnits, VminAndVmaxTakeTheShorterAndTheLongerSide) {
  EXPECT_EQ(240, imageSize("img.x { height: 50vmin }", "small.png", 480, 760).height);
  EXPECT_EQ(380, imageSize("img.x { height: 50vmax }", "small.png", 480, 760).height);
  EXPECT_EQ(230, imageSize("img.x { height: 50vmin }", "small.png", 760, 460).height);
  EXPECT_EQ(380, imageSize("img.x { height: 50vmax }", "small.png", 760, 460).height);
}

TEST_F(ViewportUnits, TheSmallLargeAndDynamicUnitsAreThePlainOnes) {
  for (const char* css : {"img.x { height: 100svh }", "img.x { height: 100lvh }", "img.x { height: 100dvh }",
                          "img.x { height: 100dvmax }", "img.x { height: 100svmax }"}) {
    EXPECT_EQ(760, imageSize(css, "small.png", 480, 760).height) << css;
  }
  EXPECT_EQ(240, imageSize("img.x { width: 50dvw }", "wide.png", 480, 760).width);
}

TEST_F(ViewportUnits, AVerticalMarginInVhIsAShareOfThePageHeight) {
  // 25% of a 760 px page is 190 px: laid out exactly as the same margin written in pixels.
  const std::string body = "<p>Alpha</p><p class=\"m\">Bravo</p>";
  const Laid vh = build(body, "p.m { margin-top: 25vh }", 480, 760);
  const Laid px = build(body, "p.m { margin-top: 190px }", 480, 760);
  ASSERT_EQ(2u, px.lineYs.size());
  EXPECT_EQ(px.lineYs, vh.lineYs);
}

TEST_F(ViewportUnits, InAVerticalSectionVhIsTheReadersPageHeight) {
  // The section is set in the turned frame, whose width is the page's height; vh still measures the page as the reader
  // holds it. The image's box is in that frame too: its width runs down the reader's height.
  const Laid laid =
      build("<div><img class=\"x\" src=\"small.png\" alt=\"\"/></div>",
            "html { writing-mode: vertical-rl; } img.x { height: 50vh }", 480, 760, "ja", VerticalText::Automatic);
  ASSERT_EQ(1u, laid.images.size());
  EXPECT_EQ(380, laid.images[0].width) << "half the reader's 760 px height, not half the turned frame's 480 px";
  EXPECT_EQ(152, laid.images[0].height);
}
