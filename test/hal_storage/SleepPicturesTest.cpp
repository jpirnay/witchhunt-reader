// The pictures of the Custom sleep screen, on SdFat itself: which one is next, without a list of them, and a picture
// taken as /sleep.bmp without losing the one that was there.
#define HAL_STORAGE_IMPL
#include <CardReadFault.h>
#include <HalClock.h>
#include <HalSpiBus.h>
#include <HalStorage.h>
#include <SDCardManager.h>
#include <SdFat.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

#include "SleepBmp.h"
#include "SleepPictures.h"

HalSpiBus::Lock::Lock() {}
HalSpiBus::Lock::~Lock() {}

namespace HalClock {
bool isSynced() { return false; }
time_t now() { return 0; }
}  // namespace HalClock

namespace {
// What is on the heap now, and the most there was: each block carries its size in front.
size_t heapLive = 0;
size_t heapPeak = 0;
constexpr size_t kSizeRoom = alignof(std::max_align_t);

void* take(const std::size_t size) {
  auto* const block = static_cast<char*>(std::malloc(size + kSizeRoom));
  if (block == nullptr) return nullptr;
  memcpy(block, &size, sizeof(size));
  heapLive += size;
  heapPeak = std::max(heapPeak, heapLive);
  return block + kSizeRoom;
}
void give(void* const block) {
  if (block == nullptr) return;
  std::size_t size = 0;
  memcpy(&size, static_cast<char*>(block) - kSizeRoom, sizeof(size));
  heapLive -= size;
  std::free(static_cast<char*>(block) - kSizeRoom);
}
}  // namespace

void* operator new(const std::size_t size) {
  if (void* const block = take(size)) return block;
  throw std::bad_alloc();
}
void* operator new(const std::size_t size, const std::nothrow_t&) noexcept { return take(size); }
void operator delete(void* block) noexcept { give(block); }
void operator delete(void* block, std::size_t) noexcept { give(block); }

namespace {

using SleepPictures::Order;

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
    return true;
  }
  bool writeSectors(const Sector_t sector, const uint8_t* src, const size_t count) override {
    for (size_t i = 0; i < count; ++i) memcpy(data_[sector + i].data(), src + 512 * i, 512);
    return true;
  }

 private:
  Sector_t sectors_;
  std::unordered_map<Sector_t, std::array<uint8_t, 512>> data_;
};

int bmpsLookedInto = 0;

// Stands in for the header check of a BMP: this one's says what it is.
bool startsWithBM(HalFile& file) {
  ++bmpsLookedInto;
  char magic[2] = {};
  return file.read(magic, 2) == 2 && magic[0] == 'B' && magic[1] == 'M';
}

class SleepPicturesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    CardReadFault::off();
    uint8_t buffer[512];
    FatFormatter formatter;
    ASSERT_TRUE(formatter.format(&card_, buffer, nullptr));
    ASSERT_TRUE(vol_.begin(&card_));
    SDCardManager::getInstance().vol = &vol_;
    ASSERT_TRUE(Storage.begin());
    bmpsLookedInto = 0;
  }
  void TearDown() override {
    CardReadFault::off();
    Storage.prepareForSleep();
    SDCardManager::getInstance().vol = nullptr;
  }

  void put(const std::string& path, const std::string& text = "BM") {
    const size_t slash = path.rfind('/');
    if (slash > 0) vol_.mkdir(path.substr(0, slash).c_str());
    FsFile file = vol_.open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC);
    ASSERT_EQ(file.write(text.data(), text.size()), text.size());
    ASSERT_TRUE(file.close());
  }
  std::string textOf(const char* path) {
    FsFile file = vol_.open(path, O_RDONLY);
    if (!file) return "(no file)";
    std::string text(static_cast<size_t>(file.size()), '\0');
    file.read(text.data(), text.size());
    file.close();
    return text;
  }
  static std::string next(const std::string& last) { return SleepPictures::pick(Order::ByName, last, startsWithBM); }
  static std::string any(const std::string& last) { return SleepPictures::pick(Order::Random, last, startsWithBM); }

  RamCard card_{512 * 2048};  // 512 MB
  FsVolume vol_;
};

TEST_F(SleepPicturesTest, WithoutAPictureThereIsNone) {
  EXPECT_EQ(next(""), "");
  EXPECT_EQ(any(""), "");
  put("/sleep/notes.txt");
  put("/sleep/.hidden.bmp");
  ASSERT_TRUE(vol_.mkdir("/sleep/folder.bmp"));
  EXPECT_EQ(next(""), "");
  EXPECT_EQ(any(""), "");
}

TEST_F(SleepPicturesTest, ByNameGoesThroughBothFoldersAndStartsOver) {
  for (const char* path : {"/sleep/b.bmp", "/sleep/a.PNG", "/.sleep/z.bmp", "/.sleep/c.png"}) put(path);
  std::string last;
  std::vector<std::string> shown;
  for (int i = 0; i < 6; ++i) shown.push_back(last = next(last));
  EXPECT_EQ(shown, (std::vector<std::string>{"/.sleep/c.png", "/.sleep/z.bmp", "/sleep/a.PNG", "/sleep/b.bmp",
                                             "/.sleep/c.png", "/.sleep/z.bmp"}));
}

// By its number, a picture added or removed before it changed which one was next.
TEST_F(SleepPicturesTest, ByNameGoesOnAfterAPictureThatIsGone) {
  for (const char* name : {"a", "b", "d"}) put(std::string("/sleep/") + name + ".bmp");
  EXPECT_EQ(next("/sleep/c.bmp"), "/sleep/d.bmp");
  EXPECT_EQ(next("/sleep/x.bmp"), "/sleep/a.bmp");
}

TEST_F(SleepPicturesTest, ABmpThatIsNoneIsLeftOut) {
  put("/sleep/a.bmp", "xx");
  put("/sleep/b.bmp");
  put("/sleep/c.bmp", "xx");
  EXPECT_EQ(next(""), "/sleep/b.bmp");
  EXPECT_EQ(next("/sleep/b.bmp"), "/sleep/b.bmp");
  for (int i = 0; i < 20; ++i) EXPECT_EQ(any(""), "/sleep/b.bmp");
}

TEST_F(SleepPicturesTest, RandomShowsAllAndNoneTwiceInARow) {
  for (int i = 0; i < 6; ++i) put("/sleep/" + std::to_string(i) + ".bmp");
  std::map<std::string, int> shown;
  std::string last;
  constexpr int kNights = 3000;
  for (int i = 0; i < kNights; ++i) {
    const std::string picture = any(last);
    ASSERT_NE(picture, last);
    ++shown[last = picture];
  }
  ASSERT_EQ(shown.size(), 6u);
  for (const auto& [picture, times] : shown) {
    EXPECT_GT(times, kNights / 6 * 8 / 10) << picture;
    EXPECT_LT(times, kNights / 6 * 12 / 10) << picture;
  }
}

// Which pictures are in the folder's front must not matter, nor which of the files are no pictures at all.
TEST_F(SleepPicturesTest, RandomIsEvenAmongBmpsThatAreNone) {
  for (int i = 0; i < 24; ++i) put("/sleep/" + std::to_string(i) + ".bmp", i % 6 == 0 ? "BM" : "xx");
  std::map<std::string, int> shown;
  constexpr int kNights = 4000;
  for (int i = 0; i < kNights; ++i) ++shown[any("")];
  ASSERT_EQ(shown.size(), 4u);
  for (const auto& [picture, times] : shown) {
    EXPECT_GT(times, kNights / 4 * 8 / 10) << picture;
    EXPECT_LT(times, kNights / 4 * 12 / 10) << picture;
  }
}

// A folder lists its files as they were made, not by their names.
TEST_F(SleepPicturesTest, ByNameWhateverOrderTheyWereMadeIn) {
  for (const char* name : {"d", "c", "b", "a"}) put(std::string("/sleep/") + name + ".bmp");
  std::string last;
  std::string shown;
  for (int i = 0; i < 5; ++i) shown += (last = next(last)).substr(7, 1);
  EXPECT_EQ(shown, "abcda");
}

// The card fails somewhere in the folders: one of the pictures met before is shown, or none.
TEST_F(SleepPicturesTest, ACardErrorOnTheWayStillEndsInAPictureOrNone) {
  for (int i = 0; i < 60; ++i) put("/sleep/a rather long name for a picture " + std::to_string(i) + ".bmp");
  bool anyFailed = false;
  for (uint32_t at = 0; at < 30; ++at) {
    for (const Order order : {Order::ByName, Order::Random}) {
      Storage.prepareForSleep();
      vol_.end();
      ASSERT_TRUE(vol_.begin(&card_));
      ASSERT_TRUE(Storage.begin());
      CardReadFault::arm(at, 1);
      const std::string picture = SleepPictures::pick(order, "", startsWithBM);
      anyFailed |= CardReadFault::status().failed > 0;
      CardReadFault::off();
      EXPECT_TRUE(picture.empty() || vol_.exists(picture.c_str())) << picture;
    }
  }
  EXPECT_TRUE(anyFailed);
}

TEST_F(SleepPicturesTest, TheOnlyPictureIsShownAgain) {
  put("/sleep/only.bmp");
  EXPECT_EQ(any("/sleep/only.bmp"), "/sleep/only.bmp");
  EXPECT_EQ(next("/sleep/only.bmp"), "/sleep/only.bmp");
}

// Every name and every path used to be held at once: with some hundred pictures an X3 or X4 restarted each time it was
// to sleep.
TEST_F(SleepPicturesTest, HoldsNoListHoweverManyThereAre) {
  constexpr int kPictures = 600;
  for (int i = 0; i < kPictures; ++i) {
    char path[80];
    snprintf(path, sizeof(path), "/sleep/a wallpaper with a rather long name %04d.bmp", i);
    put(path);
  }
  for (const Order order : {Order::ByName, Order::Random}) {
    const std::string last = "/sleep/a wallpaper with a rather long name 0299.bmp";
    heapPeak = heapLive;
    const size_t before = heapLive;
    const std::string picture = SleepPictures::pick(order, last, startsWithBM);
    EXPECT_LT(heapPeak - before, 2048u);
    if (order == Order::ByName) EXPECT_EQ(picture, "/sleep/a wallpaper with a rather long name 0300.bmp");
    EXPECT_FALSE(picture.empty());
  }
  // A picture is opened only to be shown, not to be counted.
  EXPECT_LT(bmpsLookedInto, 60);
}

// ".<picture>.t<n>[m].rows": what a sleep keeps of a BMP it has shown. Nothing else removes one whose picture is gone.
TEST_F(SleepPicturesTest, TheRowsOfAPictureThatIsGoneGoToo) {
  put("/sleep/here.bmp");
  put("/sleep/.here.bmp.t0.rows");
  put("/sleep/.gone.bmp.t0m.rows");
  put("/sleep/.gone too.bmp.t1.rows.part");
  const auto someAreLeft = [this] {
    return vol_.exists("/sleep/.gone.bmp.t0m.rows") || vol_.exists("/sleep/.gone too.bmp.t1.rows.part");
  };
  // A sleep looks at one of the three.
  for (int night = 0; night < 200 && someAreLeft(); ++night) EXPECT_EQ(next(""), "/sleep/here.bmp");
  EXPECT_FALSE(someAreLeft());
  EXPECT_TRUE(vol_.exists("/sleep/.here.bmp.t0.rows"));
}

TEST_F(SleepPicturesTest, ManyLeftOverRowsGoOneASleep) {
  put("/sleep/here.bmp");
  put("/sleep/.here.bmp.t0.rows");
  for (int i = 0; i < 20; ++i) put("/sleep/.gone" + std::to_string(i) + ".bmp.t0.rows");
  int nights = 0;
  const auto left = [this] {
    int count = 0;
    for (int i = 0; i < 20; ++i) count += vol_.exists(("/sleep/.gone" + std::to_string(i) + ".bmp.t0.rows").c_str());
    return count;
  };
  for (; left() > 0 && nights < 2000; ++nights) {
    const int before = left();
    EXPECT_EQ(next(""), "/sleep/here.bmp");
    EXPECT_GE(left(), before - 1);
  }
  EXPECT_EQ(left(), 0);
  EXPECT_TRUE(vol_.exists("/sleep/.here.bmp.t0.rows"));
}

// --- /sleep.bmp ---------------------------------------------------------------------------------

TEST_F(SleepPicturesTest, ABmpIsTakenAsTheSleepPicture) {
  put("/sleep.bmp", "BM old");
  put("/pictures/new.bmp", "BM new");
  EXPECT_TRUE(SleepBmp::setFrom("/pictures/new.bmp"));
  EXPECT_EQ(textOf("/sleep.bmp"), "BM new");
  EXPECT_EQ(textOf("/pictures/new.bmp"), "BM new");
  EXPECT_FALSE(vol_.exists(SleepBmp::kTempPath));
}

// SdFat finds /Sleep.BMP as /sleep.bmp: a copy of it onto itself, where a read that fails leaves nothing.
TEST_F(SleepPicturesTest, TheSleepPictureItselfStaysHoweverItIsSpelled) {
  const std::string picture = "BM" + std::string(9000, 'p');
  put("/Sleep.BMP", picture);
  EXPECT_TRUE(SleepBmp::setFrom("/Sleep.BMP"));
  EXPECT_EQ(textOf("/sleep.bmp"), picture);
  EXPECT_TRUE(SleepBmp::setFrom("/sleep.bmp"));
  EXPECT_EQ(textOf("/sleep.bmp"), picture);

  const std::string large = "BM" + std::string(200000, 'p');
  put("/Sleep.BMP", large);
  CardReadFault::arm(20, CardReadFault::kUntilOff);
  EXPECT_FALSE(SleepBmp::setFrom("/Sleep.BMP"));
  CardReadFault::off();
  EXPECT_EQ(textOf("/sleep.bmp").size(), large.size());
}

TEST_F(SleepPicturesTest, ACopyThatFailsKeepsTheOldPicture) {
  put("/sleep.bmp", "BM old");
  put("/pictures/new.bmp", "BM" + std::string(200000, 'n'));
  CardReadFault::arm(20, CardReadFault::kUntilOff);
  EXPECT_FALSE(SleepBmp::setFrom("/pictures/new.bmp"));
  EXPECT_GT(CardReadFault::status().failed, 0u);
  CardReadFault::off();
  EXPECT_EQ(textOf("/sleep.bmp"), "BM old");
  EXPECT_FALSE(SleepBmp::setFrom("/pictures/none.bmp"));
  EXPECT_EQ(textOf("/sleep.bmp"), "BM old");
}

// The power gone between the two renames: the old picture is the only one, under another name.
TEST_F(SleepPicturesTest, APictureLeftAsideByAPowerCutComesBack) {
  put(SleepBmp::kAsidePath, "BM old");
  EXPECT_TRUE(SleepBmp::recover());
  EXPECT_EQ(textOf("/sleep.bmp"), "BM old");
  EXPECT_FALSE(vol_.exists(SleepBmp::kAsidePath));
  EXPECT_FALSE(SleepBmp::recover());

  // Gone after both: the new one is in place, and the old one is only in the way.
  put(SleepBmp::kAsidePath, "BM older");
  EXPECT_FALSE(SleepBmp::recover());
  EXPECT_EQ(textOf("/sleep.bmp"), "BM old");
  EXPECT_FALSE(vol_.exists(SleepBmp::kAsidePath));

  // The next picture taken, with no sleep in between.
  ASSERT_TRUE(vol_.remove("/sleep.bmp"));
  put(SleepBmp::kAsidePath, "BM old");
  EXPECT_FALSE(SleepBmp::replaceFromTemp());  // there is no new picture
  EXPECT_EQ(textOf("/sleep.bmp"), "BM old");
  put(SleepBmp::kTempPath, "BM new");
  EXPECT_TRUE(SleepBmp::replaceFromTemp());
  EXPECT_EQ(textOf("/sleep.bmp"), "BM new");
  EXPECT_FALSE(vol_.exists(SleepBmp::kAsidePath));
}

// A file of the user's, whatever it is.
TEST_F(SleepPicturesTest, ABackupOfTheUsersStays) {
  put("/sleep.bmp", "BM old");
  put("/sleep.bmp.bak", "BM the user's");
  put("/pictures/new.bmp", "BM new");
  EXPECT_TRUE(SleepBmp::setFrom("/pictures/new.bmp"));
  EXPECT_EQ(textOf("/sleep.bmp"), "BM new");
  EXPECT_EQ(textOf("/sleep.bmp.bak"), "BM the user's");
}

}  // namespace
