// The Font Weight setting as SdCardFontManager carries it out: a TrueType family loaded from the card at a step, the
// step changed under an open book, and the font IDs, which a laid-out chapter is kept under.
#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <set>
#include <string>

#include "FlashFontPartition.h"
#include "GfxRenderer.h"
#include "SdCardFontManager.h"
#include "SdCardFontRegistry.h"
#include "SimFlashArea.h"
#include "SimNorFlash.h"
#include "TtfFont.h"
#include "TtfRasterizer.h"

namespace {

constexpr uint8_t kPoints = 14;

class TtfFamilyWeightTest : public ::testing::Test {
 protected:
  void SetUp() override {
    sim_area::use(&area);
    family.name = "Source Serif";
    const std::filesystem::path dir = std::filesystem::path(TTF_FONT_DIR) / "SourceSerif4Caption";
    add(dir / "SourceSerif4Caption-Regular.ttf", 0);
    add(dir / "SourceSerif4Caption-Bold.ttf", 1);
  }
  void TearDown() override {
    manager.reset();
    FlashFontPartition::unmap();
    sim_area::use(nullptr);
  }

  void add(const std::filesystem::path& path, const uint8_t style) {
    family.files.push_back({path.string(), 0, style, static_cast<uint32_t>(std::filesystem::file_size(path))});
  }

  int load(const uint8_t weight) {
    const SdCardFontFamilyInfo* const one = &family;
    EXPECT_TRUE(manager->loadTtfFamilies(&one, 1, renderer, kPoints, {}, weight));
    return id();
  }
  int id() const { return manager->getFontId(family.name, kPoints); }
  // How wide the font the renderer has under `fontId` sets a letter.
  int advanceOf(const int fontId, const uint32_t cp) const {
    const auto found = renderer.fonts.find(fontId);
    if (found == renderer.fonts.end()) return -1;
    const auto glyph = found->second.getGlyph(cp, EpdFontFamily::REGULAR);
    return glyph ? glyph->advanceX : -1;
  }

  SimNorFlash area{4 * 1024 * 1024};
  GfxRenderer renderer;
  SdCardFontFamilyInfo family;
  std::unique_ptr<SdCardFontManager> manager = std::make_unique<SdCardFontManager>();
};

}  // namespace

TEST_F(TtfFamilyWeightTest, EachWeightHasAFontIdOfItsOwnAndWiderLetters) {
  std::set<int> ids;
  int narrower = 0;
  for (uint8_t weight = 0; weight <= ttf::kMaxWeight; ++weight) {
    const int fontId = load(weight);
    EXPECT_TRUE(ids.insert(fontId).second) << "weight " << int{weight};
    const int advance = advanceOf(fontId, 'n');
    EXPECT_GT(advance, narrower) << "weight " << int{weight};
    narrower = advance;
  }
}

TEST_F(TtfFamilyWeightTest, AWeightChangedUnderAnOpenBookIsTheOneItIsLoadedAt) {
  const int heavy = load(2);
  const int heavyAdvance = advanceOf(heavy, 'n');
  const int normal = load(0);
  const int normalAdvance = advanceOf(normal, 'n');
  const uint32_t erases = area.eraseCalls();

  ASSERT_TRUE(manager->setTtfBodySize(renderer, kPoints, 2));
  EXPECT_EQ(heavy, id());
  EXPECT_EQ(heavyAdvance, advanceOf(heavy, 'n'));
  EXPECT_EQ(0u, renderer.fonts.count(normal));

  ASSERT_TRUE(manager->setTtfBodySize(renderer, kPoints, 0));
  EXPECT_EQ(normal, id());
  EXPECT_EQ(normalAdvance, advanceOf(normal, 'n'));
  EXPECT_EQ(0u, renderer.fonts.count(heavy));
  EXPECT_EQ(erases, area.eraseCalls()) << "a step is drawn from the font that is installed";
}

TEST_F(TtfFamilyWeightTest, AFamilyPutAsideForAnImageComesBackAtItsWeight) {
  const int heavy = load(3);
  const int advance = advanceOf(heavy, 'n');
  ASSERT_TRUE(manager->suspendTtf(renderer));
  ASSERT_EQ(0u, renderer.fonts.count(heavy));
  const SdCardFontFamilyInfo* const one = &family;
  ASSERT_TRUE(manager->resumeTtf(&one, renderer));
  EXPECT_EQ(heavy, id());
  EXPECT_EQ(advance, advanceOf(heavy, 'n'));
}

TEST_F(TtfFamilyWeightTest, AFamilyOpenedAsTheStoreHasItTakesTheWeightToo) {
  const int heavy = load(1);
  manager->unloadAll(renderer);
  const SdCardFontFamilyInfo* const one = &family;
  ASSERT_TRUE(manager->openTtfFamiliesReadOnly(&one, 1, renderer, kPoints, 1));
  EXPECT_EQ(heavy, id());
}
