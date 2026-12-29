// CoverThumbLoader (src/activities/home/CoverThumbLoader.cpp): which steps it takes for a book's thumbnails, and that
// they end. The steps themselves (stubs/) are played by a card on which each test says what a step finds.

#include <CooperativeAbort.h>
#include <gtest/gtest.h>

#include <set>
#include <string>

#include "activities/home/CoverThumbLoader.h"
#include "components/UITheme.h"

namespace {

enum class Cover {
  Good,      // a JPEG: converted as soon as it is extracted
  Png,       // converted by the PNG session only
  Unusable,  // extracted without an error, and still no step takes it
};

struct Card {
  Cover cover = Cover::Good;
  bool extracted = false;
  bool pressDuringConversion = false;  // the next conversion gives way to a button press
  bool tapWaits = false;               // a conversion looks for one as the decoders do; the screen takes it after
  int extractions = 0;
  int conversions = 0;  // of the cover, once extracted
  std::set<std::string> thumbs;
} card;

ThumbResult convert(const std::string& path) {
  if (!card.extracted) return ThumbResult::TransientFail;
  ++card.conversions;
  if (card.pressDuringConversion) {
    card.pressDuringConversion = false;
    CooperativeAbort::markAborted();
    return ThumbResult::TransientFail;
  }
  if (CooperativeAbort::shouldAbortLongTask()) {
    card.tapWaits = false;
    CooperativeAbort::markAborted();
    return ThumbResult::TransientFail;
  }
  if (card.cover != Cover::Good) return ThumbResult::TransientFail;
  card.thumbs.insert(path);
  return ThumbResult::Ok;
}

}  // namespace

CoverThumbSession::Status CoverThumbSession::continueSteps(uint16_t) { return Status::Error; }

PngDecodeSession::Status PngDecodeSession::continueRows(uint32_t) {
  card.thumbs.insert("/b.epub/100x150");
  return Status::Done;
}

ReaderActivity::CoverExtractSession::Status ReaderActivity::CoverExtractSession::continueStep(size_t) {
  card.extracted = true;
  return Status::Done;
}

bool ReaderActivity::isCoverThumbComplete(const std::string& path, int, int) { return card.thumbs.count(path) != 0; }
bool ReaderActivity::writeCoverPlaceholderBmp(const std::string& path) { return card.thumbs.insert(path).second; }

ThumbResult ReaderActivity::ensureCoverThumb(const std::string& book, const int height, BuildArena*) {
  return convert(UITheme::getCoverThumbPath(book, height));
}
ThumbResult ReaderActivity::ensureCoverThumb(const std::string& book, const int width, const int height, BuildArena*,
                                             bool) {
  return convert(UITheme::getCoverThumbPath(book, width, height));
}
ThumbResult ReaderActivity::ensureCoverThumbs(const std::string& book, const std::pair<int, int>* sizes,
                                              const int count, BuildArena*, std::unique_ptr<CoverThumbSession>*) {
  ThumbResult result = ThumbResult::TransientFail;
  for (int i = 0; i < count; ++i) {
    result = convert(UITheme::getCoverThumbPath(book, sizes[i].first, sizes[i].second));
    if (result != ThumbResult::Ok) break;
  }
  return result;
}

std::unique_ptr<PngDecodeSession> ReaderActivity::beginPngThumbSession(const std::string&, int, PngThumbFiles&,
                                                                       BuildArena*) {
  return nullptr;
}
std::unique_ptr<PngDecodeSession> ReaderActivity::beginPngThumbSession(const std::string&, int, int, PngThumbFiles&,
                                                                       BuildArena*, bool) {
  return card.extracted && card.cover == Cover::Png ? std::make_unique<PngDecodeSession>() : nullptr;
}
// The reader starts one for as long as it does not take the cover it finds on the card.
std::unique_ptr<ReaderActivity::CoverExtractSession> ReaderActivity::beginCoverExtractSession(const std::string&,
                                                                                              BuildArena*) {
  if (card.extracted && card.cover != Cover::Unusable) return nullptr;
  ++card.extractions;
  return std::make_unique<CoverExtractSession>();
}

namespace {

constexpr std::pair<int, int> kSizes[2] = {{100, 150}, {60, 90}};
constexpr int kNeverEnds = 1000;

class CoverThumbLoaderTest : public ::testing::Test {
 protected:
  void SetUp() override {
    card = Card{};
    CooperativeAbort::clearAborted();
  }

  // The steps until the book is through, as a screen takes them.
  CoverThumbLoader::Step run() {
    loader.begin("/b.epub", nullptr);
    auto step = CoverThumbLoader::Step::Working;
    for (steps = 0; step == CoverThumbLoader::Step::Working && steps < kNeverEnds; ++steps) step = loader.step();
    return step;
  }

  CoverThumbLoader loader;
  int steps = 0;
};

// A JPEG without its end mark was extracted, not taken, and extracted again, for as long as Home or the Covers view
// stood open: no other book got its cover, and the reader never rested.
TEST_F(CoverThumbLoaderTest, ACoverNoStepTakesIsExtractedOnce) {
  card.cover = Cover::Unusable;
  for (const int count : {1, 2}) {
    SCOPED_TRACE(count);
    card.extracted = false;
    card.extractions = 0;
    loader.configure(kSizes, count, /*crop=*/true);
    EXPECT_EQ(run(), CoverThumbLoader::Step::Failed);
    EXPECT_LT(steps, kNeverEnds);
    EXPECT_EQ(card.extractions, 1);
    EXPECT_TRUE(card.thumbs.empty()) << "a cover that is there is no missing one";
  }
  // The screen may come back to the book later.
  EXPECT_EQ(run(), CoverThumbLoader::Step::Failed);
  EXPECT_EQ(card.extractions, 2);
}

TEST_F(CoverThumbLoaderTest, ACoverIsConvertedOnceItIsExtracted) {
  loader.configure(kSizes, 2, /*crop=*/true);
  EXPECT_EQ(run(), CoverThumbLoader::Step::Done);
  EXPECT_EQ(card.extractions, 1);
  EXPECT_EQ(card.thumbs.size(), 2u);
}

// A press in the middle of the conversion is no failure of the cover: the conversion runs again, the extraction does
// not.
TEST_F(CoverThumbLoaderTest, APressAfterTheExtractionRunsTheConversionAgain) {
  card.pressDuringConversion = true;
  loader.configure(kSizes, 1, /*crop=*/false);
  EXPECT_EQ(run(), CoverThumbLoader::Step::Done);
  EXPECT_EQ(card.extractions, 1);
  EXPECT_EQ(card.conversions, 2);
}

// A tap waited for the end of the cover in hand.
TEST_F(CoverThumbLoaderTest, ATapStopsTheConversionAndItRunsAgain) {
  CooperativeAbort::setTapAbortPredicate([] { return card.tapWaits; });
  card.tapWaits = true;
  loader.configure(kSizes, 1, /*crop=*/false);
  EXPECT_EQ(run(), CoverThumbLoader::Step::Done);
  EXPECT_EQ(card.conversions, 2);
  EXPECT_FALSE(CooperativeAbort::shouldAbortLongTask());
  card.tapWaits = true;
  EXPECT_FALSE(CooperativeAbort::shouldAbortLongTask()) << "after the step a tap stops nothing";
  CooperativeAbort::setTapAbortPredicate(nullptr);
}

TEST_F(CoverThumbLoaderTest, AnExtractedPngGoesToItsOwnSession) {
  card.cover = Cover::Png;
  loader.configure(kSizes, 1, /*crop=*/true);
  EXPECT_EQ(run(), CoverThumbLoader::Step::Done);
  EXPECT_EQ(card.extractions, 1);
}

}  // namespace
