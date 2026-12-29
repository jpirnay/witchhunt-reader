// The image lane prepares the pictures of the pages around the one on screen, a page at a time under the render lock. A
// key pressed meanwhile waited for all of a page's pictures: the PNG decoder has no point where it stops, and between
// two pictures nobody asked for a waiting key (Picco, 2026-12-29: 18 small PNGs, a page turn 5.2 s after its press).
// The lane now stops before the next decode; a page being drawn still prepares every picture, for it is drawn from
// them.
#include <BuildArena.h>
#include <CooperativeAbort.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <functional>
#include <string>

#include "Epub/Page.h"
#include "Epub/blocks/ImageBlock.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"

namespace fs = std::filesystem;

namespace {

// PNGs alone, in both books. The second one's chapter 5 has one in a table cell, then a block image.
const char* kInlineBook = CORPUS_DIR "/test_inline_images.epub";
const char* kTableBook = CORPUS_DIR "/test_extensionless_images.epub";

int gLooksBeforeKey = 0;

// A key pressed after the warm has looked for one `gLooksBeforeKey` times.
bool keyWaiting() { return gLooksBeforeKey-- <= 0; }

struct KeyAfter {
  explicit KeyAfter(const int looks) {
    gLooksBeforeKey = looks;
    CooperativeAbort::setLongTaskAbortPredicate(keyWaiting);
  }
  ~KeyAfter() {
    CooperativeAbort::setLongTaskAbortPredicate(nullptr);
    CooperativeAbort::clearAborted();
  }
};

struct Pictures {
  int onPage = 0;
  int prepared = 0;  // in black and white
};

Pictures picturesOf(const Page& page) {
  Pictures p;
  for (const auto& element : page.elements) {
    if (element->getTag() != TAG_PageImage) continue;
    ++p.onPage;
    if (static_cast<const PageImage&>(*element).getImageBlock().hasPixelCache()) ++p.prepared;
  }
  return p;
}

const PageTableFragment* tableWithPicture(const Page& page) {
  for (const auto& element : page.elements) {
    if (element->getTag() != TAG_PageTable) continue;
    const auto& table = static_cast<const PageTableFragment&>(*element);
    if (table.hasImages()) return &table;
  }
  return nullptr;
}

struct WarmStopsForInputFixture : testing::Test {
  fs::path work;

  void SetUp() override {
    work = fs::temp_directory_path() / (std::string("warm_stops_for_input_") + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // Runs `check` on the first page of `book` that `wanted` takes.
  bool onFirstPage(const char* book, const std::function<bool(const Page&)>& wanted,
                   const std::function<void(const Page&, GfxRenderer&)>& check) const {
    bool found = false;
    const bool built = pipeline_harness::forEachPage(book, (work / "cache").string(), pipeline_harness::Profile{},
                                                     [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
                                                       if (found || !wanted(page)) return;
                                                       found = true;
                                                       check(page, renderer);
                                                     });
    return built && found;
  }
};

void warm(const Page& page, GfxRenderer& renderer, const bool stopForInput) {
  page.warmImageCaches(renderer, 0, 0, /*forceLoadLargeImages=*/true, /*monochromeOutput=*/true,
                       /*alsoWarmGrayscale=*/true, /*redecodeCoarse=*/false, stopForInput);
}

bool severalPictures(const Page& page) { return picturesOf(page).onPage >= 3; }
bool pictureInTable(const Page& page) { return tableWithPicture(page) != nullptr; }

TEST_F(WarmStopsForInputFixture, TheLaneStopsBetweenTwoPicturesAndDoesTheRestLater) {
  ASSERT_TRUE(onFirstPage(kInlineBook, severalPictures, [](const Page& page, GfxRenderer& renderer) {
    ASSERT_EQ(0, picturesOf(page).prepared);
    {
      const KeyAfter key(1);
      warm(page, renderer, /*stopForInput=*/true);
      EXPECT_TRUE(CooperativeAbort::wasAborted()) << "the lane tries the page again, it did not fail";
    }
    const Pictures after = picturesOf(page);
    EXPECT_GE(after.prepared, 1) << "the picture begun is kept";
    EXPECT_LT(after.prepared, after.onPage) << "the key waits for no other";

    warm(page, renderer, /*stopForInput=*/true);
    EXPECT_FALSE(CooperativeAbort::wasAborted());
    EXPECT_FALSE(page.hasUncachedImages(true, true, true)) << "the next quiet moment has them all";
  }));
}

TEST_F(WarmStopsForInputFixture, APictureInATableCellIsNotBegunEither) {
  ASSERT_TRUE(onFirstPage(kTableBook, pictureInTable, [](const Page& page, GfxRenderer& renderer) {
    {
      const KeyAfter key(0);
      warm(page, renderer, /*stopForInput=*/true);
      EXPECT_TRUE(CooperativeAbort::wasAborted());
    }
    EXPECT_TRUE(tableWithPicture(page)->hasUncachedImages(true, true, false));
    EXPECT_EQ(0, picturesOf(page).prepared) << "nor the block image after the table";

    warm(page, renderer, /*stopForInput=*/true);
    EXPECT_FALSE(page.hasUncachedImages(true, true, true));
  }));
}

// Its pictures would otherwise be decoded while it is drawn, on the heap and without the lent buffer.
TEST_F(WarmStopsForInputFixture, APageBeingDrawnPreparesAllItsPictures) {
  ASSERT_TRUE(onFirstPage(kInlineBook, severalPictures, [](const Page& page, GfxRenderer& renderer) {
    const KeyAfter key(0);
    warm(page, renderer, /*stopForInput=*/false);
    EXPECT_FALSE(CooperativeAbort::wasAborted());
    EXPECT_FALSE(page.hasUncachedImages(true, true, true));
  }));
}

}  // namespace
