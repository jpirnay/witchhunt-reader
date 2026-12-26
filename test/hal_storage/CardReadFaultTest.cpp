// CMD:CARDFAULT's part below the file system (lib/hal/CardReadFault.h): reads of the card fail where it says, seen by a
// folder lookup, an open and a read of a file's data alike, on FAT and on exFAT; and the form kept over a restart
// acts once, from the first read after the mount.
#define HAL_STORAGE_IMPL
#include <CardReadFault.h>
#include <HalClock.h>
#include <HalSpiBus.h>
#include <HalStorage.h>
#include <SDCardManager.h>
#include <SdFat.h>
#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <string>
#include <unordered_map>

HalSpiBus::Lock::Lock() {}
HalSpiBus::Lock::~Lock() {}

namespace HalClock {
bool isSynced() { return false; }
time_t now() { return 0; }
}  // namespace HalClock

namespace {

// Keeps only the sectors that are not all zero.
class RamCard final : public FsBlockDeviceInterface {
 public:
  explicit RamCard(const Sector_t sectors) : sectors_(sectors) {}
  bool isBusy() override { return false; }
  bool syncDevice() override { return true; }
  Sector_t sectorCount() override { return sectors_; }
  bool readSector(const Sector_t sector, uint8_t* dst) override { return readSectors(sector, dst, 1); }
  bool writeSector(const Sector_t sector, const uint8_t* src) override { return writeSectors(sector, src, 1); }
  bool readSectors(const Sector_t sector, uint8_t* dst, const size_t count) override {
    for (size_t i = 0; i < count; ++i) {
      const auto it = data_.find(sector + i);
      if (it == data_.end()) {
        memset(dst + 512 * i, 0, 512);
      } else {
        memcpy(dst + 512 * i, it->second.data(), 512);
      }
    }
    ++readCalls;
    return true;
  }
  bool writeSectors(const Sector_t sector, const uint8_t* src, const size_t count) override {
    for (size_t i = 0; i < count; ++i) memcpy(data_[sector + i].data(), src + 512 * i, 512);
    return true;
  }
  uint32_t readCalls = 0;

 private:
  Sector_t sectors_;
  std::unordered_map<Sector_t, std::array<uint8_t, 512>> data_;
};

enum class CardFormat : uint8_t { Fat, ExFat };

class CardReadFaultTest : public ::testing::TestWithParam<CardFormat> {
 protected:
  void SetUp() override {
    CardReadFault::off();
    uint8_t buffer[512];
    if (GetParam() == CardFormat::Fat) {
      FatFormatter formatter;
      ASSERT_TRUE(formatter.format(&card_, buffer, nullptr));
    } else {
      ExFatFormatter formatter;
      ASSERT_TRUE(formatter.format(&card_, buffer, nullptr));
    }
    ASSERT_TRUE(vol_.begin(&card_));
    SDCardManager::getInstance().vol = &vol_;
    ASSERT_TRUE(Storage.begin());
    ASSERT_TRUE(vol_.mkdir("/saved"));
    FsFile file = vol_.open("/saved/settings.json", O_RDWR | O_CREAT | O_TRUNC);
    const std::string text(5000, 'x');
    ASSERT_EQ(file.write(text.data(), text.size()), text.size());
    ASSERT_TRUE(file.close());
    restart();
  }
  void TearDown() override {
    CardReadFault::off();
    Storage.prepareForSleep();
    SDCardManager::getInstance().vol = nullptr;
  }

  // As a restart does: what was armed is lost with the RAM, the volume's caches are empty, and the HAL begins anew.
  void restart() {
    Storage.prepareForSleep();
    vol_.end();
    CardReadFault::arm(0, 0);
    ASSERT_TRUE(vol_.begin(&card_));
    ASSERT_TRUE(Storage.begin());
  }

  static bool opens() {
    HalFile file;
    return Storage.openFileForRead("TEST", "/saved/settings.json", file);
  }

  RamCard card_{512 * 2048};  // 512 MB
  FsVolume vol_;
};

TEST_P(CardReadFaultTest, NothingFailsUntilAsked) {
  EXPECT_TRUE(opens());
  const auto status = CardReadFault::status();
  EXPECT_GT(status.reads, 0u);
  EXPECT_EQ(status.failed, 0u);
  EXPECT_FALSE(status.kept);
}

TEST_P(CardReadFaultTest, EachReadOfTheCardIsCountedFromTheMount) {
  restart();
  EXPECT_EQ(CardReadFault::status().reads, 0u);
  card_.readCalls = 0;
  EXPECT_TRUE(opens());
  EXPECT_EQ(CardReadFault::status().reads, card_.readCalls);
}

TEST_P(CardReadFaultTest, ALookupAndAnOpenMeetTheError) {
  CardReadFault::arm(0, CardReadFault::kUntilOff);
  EXPECT_FALSE(opens());
  EXPECT_FALSE(Storage.exists("/saved/settings.json"));
  EXPECT_GE(CardReadFault::status().failed, 2u);

  CardReadFault::off();
  EXPECT_TRUE(opens());
}

TEST_P(CardReadFaultTest, AReadOfAnOpenFilesDataMeetsTheError) {
  HalFile file;
  ASSERT_TRUE(Storage.openFileForRead("TEST", "/saved/settings.json", file));
  std::array<char, 5000> text{};
  CardReadFault::arm(0, CardReadFault::kUntilOff);
  EXPECT_LT(file.read(text.data(), text.size()), static_cast<int>(text.size()));

  CardReadFault::off();
  ASSERT_TRUE(file.seek(0));
  EXPECT_EQ(file.read(text.data(), text.size()), static_cast<int>(text.size()));
  EXPECT_EQ(text.back(), 'x');
  file.close();
}

// openNextFile() ends a listing the card failed in as it ends a whole one; listingCut() tells them apart. The folder
// spans several clusters, so reads of it come at the start, in the middle and at the end.
TEST_P(CardReadFaultTest, AListingAReadFailsInIsKnownForCut) {
  constexpr int kFiles = 700;
  ASSERT_TRUE(vol_.mkdir("/many"));
  for (int i = 0; i < kFiles; ++i) {
    char path[48];
    snprintf(path, sizeof(path), "/many/a book with a long name %04d.epub", i);
    FsFile file = vol_.open(path, O_RDWR | O_CREAT);
    ASSERT_TRUE(file.close());
  }
  const auto list = [](int32_t skip, int32_t fail, int& listed, bool& cut) {
    HalFile folder = Storage.open("/many");
    ASSERT_TRUE(folder);
    if (fail != 0) CardReadFault::arm(skip, fail);
    listed = 0;
    for (HalFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) ++listed;
    cut = folder.listingCut();
  };
  int listed = 0;
  bool cut = true;
  restart();
  list(0, 0, listed, cut);
  EXPECT_EQ(listed, kFiles);
  EXPECT_FALSE(cut);
  const auto reads = static_cast<int32_t>(CardReadFault::status().reads);

  int cuts = 0;
  for (int32_t skip = 0; skip < reads; skip += 7) {
    restart();
    list(skip, 1, listed, cut);
    if (CardReadFault::status().failed == 0) break;  // past the listing's last read
    EXPECT_EQ(cut, listed < kFiles) << "after " << skip << " reads, " << listed << " files";
    cuts += cut ? 1 : 0;
  }
  EXPECT_GT(cuts, 2);
}

// Every read of an open in turn, as a test on the device goes through them.
TEST_P(CardReadFaultTest, TheReadsLetThroughDecideWhichOneFails) {
  restart();
  ASSERT_TRUE(opens());
  const auto needed = static_cast<int32_t>(CardReadFault::status().reads);
  ASSERT_GT(needed, 0);
  for (int32_t skip = 0; skip < needed; ++skip) {
    restart();
    CardReadFault::arm(skip, 1);
    EXPECT_FALSE(opens()) << skip;
    const auto status = CardReadFault::status();
    EXPECT_EQ(status.failed, 1u) << skip;
    EXPECT_EQ(status.skip, 0) << skip;
    EXPECT_EQ(status.fail, 0) << skip;
    EXPECT_TRUE(opens()) << skip << ": only one read was to fail";
  }
  restart();
  CardReadFault::arm(needed, 1);
  EXPECT_TRUE(opens());
  EXPECT_EQ(CardReadFault::status().failed, 0u);
  EXPECT_EQ(CardReadFault::status().fail, 1);
}

TEST_P(CardReadFaultTest, TheKeptFormWaitsForTheRestartAndActsFromItsFirstRead) {
  CardReadFault::keepForRestart(0, 1);
  EXPECT_TRUE(CardReadFault::status().kept);
  EXPECT_TRUE(opens());

  restart();
  EXPECT_FALSE(CardReadFault::status().kept) << "used up before it acts: a start that crashes must not meet it again";
  EXPECT_FALSE(opens());
  EXPECT_EQ(CardReadFault::status().failed, 1u);
}

TEST_P(CardReadFaultTest, TheKeptFormActsInOneStartOnly) {
  CardReadFault::keepForRestart(0, CardReadFault::kUntilOff);
  restart();
  EXPECT_FALSE(opens());
  restart();
  EXPECT_TRUE(opens());
}

TEST_P(CardReadFaultTest, AMountWithoutARestartKeepsWhatIsArmed) {
  CardReadFault::arm(0, CardReadFault::kUntilOff);
  ASSERT_TRUE(Storage.begin());
  EXPECT_FALSE(opens());
}

TEST_P(CardReadFaultTest, OffTakesTheKeptFormBackToo) {
  CardReadFault::keepForRestart(0, CardReadFault::kUntilOff);
  CardReadFault::off();
  restart();
  EXPECT_TRUE(opens());
}

INSTANTIATE_TEST_SUITE_P(Cards, CardReadFaultTest, ::testing::Values(CardFormat::Fat, CardFormat::ExFat),
                         [](const auto& info) { return info.param == CardFormat::Fat ? "Fat" : "ExFat"; });

}  // namespace
