// The families a book asks for by name (SdCardFamilyLookups).
#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "SdCardFamilyLookups.h"

namespace {

namespace fs = std::filesystem;

struct Card {
  fs::path dir;
  std::string rootPaths[2];
  const char* roots[2] = {};
  Card() {
    dir = fs::temp_directory_path() / ("family_lookups_" + std::to_string(static_cast<long>(getpid())) + "_" +
                                       testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(dir);
    for (int r = 0; r < 2; ++r) {
      rootPaths[r] = (dir / ("root" + std::to_string(r))).string();
      fs::create_directories(rootPaths[r]);
      roots[r] = rootPaths[r].c_str();
    }
  }
  ~Card() { fs::remove_all(dir); }
  std::string folder(const int root, const std::string& family) const { return rootPaths[root] + "/" + family; }
  void add(const int root, const std::string& family, const std::string& file,
           const std::vector<uint8_t>& bytes = {1, 2, 3}) const {
    fs::create_directories(folder(root, family));
    std::ofstream out(fs::path(folder(root, family)) / file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }
};

}  // namespace

TEST(FamilyLookups, AFamilyIsReadOnceAndAMissingOneIsNotLookedForAgain) {
  const Card card;
  card.add(0, "Bitter", "Bitter_12.cpfont");
  const SdCardFontRegistry registry(card.roots, 2);
  SdCardFamilyLookups lookups(registry);
  const SdCardFontFamilyInfo* const bitter = lookups.find("Bitter");
  ASSERT_NE(nullptr, bitter);
  EXPECT_EQ(nullptr, lookups.find("Missing"));
  lookups.release();  // the next screen: both are known still
  const size_t opened = HalFile::folderOpens;
  EXPECT_EQ(bitter, lookups.find("Bitter"));
  EXPECT_EQ(nullptr, lookups.find("Missing"));
  EXPECT_EQ(opened, HalFile::folderOpens);
}
