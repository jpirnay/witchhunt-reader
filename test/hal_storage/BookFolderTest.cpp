// A book's cache folder on SdFat itself: the reader's own files in it (position, bookmarks, settings) are there after a
// clear whose listing the card cut short, and after a power cut at any write while an older folder of a protected book
// is enciphered.
#define HAL_STORAGE_IMPL
#include <BookCache.h>
#include <CacheAtRest.h>
#include <CardReadFault.h>
#include <DeviceSecret.h>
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
#include <utility>
#include <vector>

HalSpiBus::Lock::Lock() {}
HalSpiBus::Lock::~Lock() {}

namespace HalClock {
bool isSynced() { return false; }
time_t now() { return 0; }
}  // namespace HalClock

// What BookCache.cpp and CacheAtRest.cpp take from the rest of the firmware.
namespace HalSystem {
void feedWatchdog() {}
}  // namespace HalSystem
bool deviceSecret(uint8_t (&out)[32]) {
  memset(out, 0x5A, sizeof(out));
  return true;
}
namespace book_protection {
void closeBook(const std::string&) {}
}  // namespace book_protection

namespace {

// Keeps only the sectors that are not all zero. After cutAfter() more writes the power is gone: nothing more is kept.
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
    for (size_t i = 0; i < count; ++i) {
      if (left_ == 0) return true;
      --left_;
      ++writes_;
      memcpy(data_[sector + i].data(), src + 512 * i, 512);
    }
    return true;
  }
  void cutAfter(const size_t writes) { left_ = writes; }
  void powerBack() { left_ = SIZE_MAX; }
  size_t writes() const { return writes_; }

  using Sectors = std::unordered_map<Sector_t, std::array<uint8_t, 512>>;
  Sectors sectors() const { return data_; }
  void put(Sectors sectors) { data_ = std::move(sectors); }

 private:
  Sector_t sectors_;
  Sectors data_;
  size_t left_ = SIZE_MAX;
  size_t writes_ = 0;
};

constexpr char kFolder[] = "/.crosspoint/epub_7";
constexpr char kBook[] = "/book.epub";

// The reader's own files, one of them longer than a cluster is likely to be read in one go, and the manifest.
const std::vector<std::pair<std::string, std::string>> kState = {
    {"progress.bin", "where the reader was"},
    {"bookmarks.bin", std::string(9000, 'b') + "the last bookmark"},
    {"overrides.bin", "the settings of this book"},
    {"linkstack.bin", "the way back"},
    {"bookmarks.bin.old", "bookmarks a cut save set aside"},
};

enum class CardFormat : uint8_t { Fat, ExFat };

class BookFolderTest : public ::testing::TestWithParam<CardFormat> {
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
    Storage.setCacheKeySource(book_protection::cacheFolderKey);
    ASSERT_TRUE(vol_.mkdir(kFolder, true));
  }
  void TearDown() override {
    CardReadFault::off();
    Storage.setCacheKeySource(nullptr);
    Storage.prepareForSleep();
    SDCardManager::getInstance().vol = nullptr;
  }

  // As a restart does: the volume's caches are empty, and the HAL begins anew and knows no folder.
  void restart() {
    CardReadFault::off();
    Storage.prepareForSleep();
    vol_.end();
    card_.powerBack();
    ASSERT_TRUE(vol_.begin(&card_));
    ASSERT_TRUE(Storage.begin());
    Storage.setCacheKeySource(book_protection::cacheFolderKey);
  }

  // Straight to the card, in the clear, as a firmware from before the cipher left it.
  void put(const std::string& name, const std::string& text) {
    const std::string path = std::string(kFolder) + "/" + name;
    vol_.mkdir(path.substr(0, path.rfind('/')).c_str(), true);
    FsFile file = vol_.open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC);
    ASSERT_EQ(file.write(text.data(), text.size()), text.size()) << name;
    ASSERT_TRUE(file.close());
  }
  void fillAsAnOlderFirmwareDid() {
    for (const auto& [name, text] : kState) put(name, text);
    put("protect.bin", "the manifest");
    put("book.bin", "Call me Ishmael");
    put("thumb_400.bmp", "BM");
    for (int i = 0; i < 6; ++i) put("spines/0/html_" + std::to_string(i) + ".bin", "Call me Ishmael. Some years ago");
  }
  // Leaves `spare` clusters free on the card.
  void fillCardBut(const int32_t spare) {
    FsFile file = vol_.open("/the user's.bin", O_RDWR | O_CREAT | O_EXCL);
    ASSERT_TRUE(file.preAllocate(static_cast<uint64_t>(vol_.freeClusterCount() - spare) * vol_.bytesPerCluster()));
    ASSERT_TRUE(file.close());
    ASSERT_EQ(vol_.freeClusterCount(), spare);
  }
  // Through Storage, as the reader reads it.
  static std::string read(const std::string& name) {
    HalFile file = Storage.open((std::string(kFolder) + "/" + name).c_str());
    if (!file) return "(no file)";
    std::string text(static_cast<size_t>(file.size()), '\0');
    const int got = file.read(text.data(), text.size());
    text.resize(got > 0 ? static_cast<size_t>(got) : 0);
    return text;
  }
  // Every file on the card under `folder` that starts in the clear.
  void inTheClear(const std::string& folder, std::vector<std::string>& out) {
    FsFile dir = vol_.open(folder.c_str(), O_RDONLY);
    char name[64];
    for (FsFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      entry.getName(name, sizeof(name));
      const std::string path = folder + "/" + name;
      if (entry.isDirectory()) {
        entry.close();
        inTheClear(path, out);
        continue;
      }
      char magic[4] = {};
      const bool empty = entry.size() == 0;
      entry.read(magic, sizeof(magic));
      entry.close();
      if (!empty && memcmp(magic, "WCC1", 4) != 0 && memcmp(magic, "WCF1", 4) != 0) out.push_back(path);
    }
  }
  void expectEncipheredWithItsState(const std::string& when) {
    EXPECT_TRUE(Storage.cacheFolderEnciphered(kFolder)) << when;
    for (const auto& [name, text] : kState) {
      EXPECT_TRUE(read(name) == text) << name << " is lost, " << when;
    }
    std::vector<std::string> clear;
    inTheClear(kFolder, clear);
    EXPECT_TRUE(clear.empty()) << clear.front() << " is in the clear, " << when;
    EXPECT_FALSE(vol_.exists("/.crosspoint/epub_7/book.bin")) << when;
  }

  RamCard card_{512 * 2048};  // 512 MB
  FsVolume vol_;
};

TEST_P(BookFolderTest, AnOlderFolderIsEncipheredWithTheReadersFiles) {
  fillAsAnOlderFirmwareDid();
  ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder));
  expectEncipheredWithItsState("without a cut");
  EXPECT_EQ(read("protect.bin"), "the manifest");
}

// The device is a battery reader: it can lose power, or be reset, between any two writes to its card. The next open
// finishes what was begun, and nothing the reader made is lost at any of them.
TEST_P(BookFolderTest, APowerCutAtAnyWriteLosesNothingOfTheReaders) {
  fillAsAnOlderFirmwareDid();
  restart();
  const RamCard::Sectors before = card_.sectors();
  const size_t start = card_.writes();
  ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder));
  restart();
  const size_t writes = card_.writes() - start;
  ASSERT_GT(writes, 20u);

  for (size_t cut = 0; cut <= writes && !HasFailure(); ++cut) {
    const std::string when = "the power gone after write " + std::to_string(cut) + " of " + std::to_string(writes);
    Storage.prepareForSleep();
    vol_.end();
    card_.put(before);
    restart();
    card_.cutAfter(cut);
    book_protection::encipherCache(kBook, kFolder);
    restart();
    // Another screen may look at the book's position first: Home shows how far it was read.
    read("progress.bin");
    ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder)) << when;
    restart();
    expectEncipheredWithItsState(when);
  }
}

// On a card with no room for the copies, or for some of them only, the book's derived files give theirs. The book was
// refused at every open until the user made room.
TEST_P(BookFolderTest, AFullCardMakesRoomForTheCopies) {
  fillAsAnOlderFirmwareDid();
  restart();
  const RamCard::Sectors before = card_.sectors();
  for (int32_t spare = 0; spare <= 12 && !HasFailure(); ++spare) {
    const std::string when = std::to_string(spare) + " clusters free";
    Storage.prepareForSleep();
    vol_.end();
    card_.put(before);
    restart();
    fillCardBut(spare);
    EXPECT_TRUE(book_protection::encipherCache(kBook, kFolder)) << when;
    restart();
    expectEncipheredWithItsState(when);
  }
}

// Nor is it refused when the reader made nothing in it yet.
TEST_P(BookFolderTest, AFullCardTakesAFolderWithNothingOfTheReaders) {
  put("protect.bin", "the manifest");
  put("book.bin", "Call me Ishmael");
  fillCardBut(0);
  EXPECT_TRUE(book_protection::encipherCache(kBook, kFolder));
  EXPECT_TRUE(Storage.cacheFolderEnciphered(kFolder));
}

TEST_P(BookFolderTest, APowerCutOnAFullCardLosesNothingOfTheReaders) {
  fillAsAnOlderFirmwareDid();
  fillCardBut(2);  // room for the first copy
  restart();
  const RamCard::Sectors before = card_.sectors();
  const size_t start = card_.writes();
  ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder));
  restart();
  const size_t writes = card_.writes() - start;
  for (size_t cut = 0; cut <= writes && !HasFailure(); ++cut) {
    const std::string when = "the power gone after write " + std::to_string(cut) + " of " + std::to_string(writes);
    Storage.prepareForSleep();
    vol_.end();
    card_.put(before);
    restart();
    card_.cutAfter(cut);
    book_protection::encipherCache(kBook, kFolder);
    restart();
    ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder)) << when;
    restart();
    expectEncipheredWithItsState(when);
  }
}

// A read the card fails once: the folder stays as it was, for the next open to do.
TEST_P(BookFolderTest, AReadThatFailsLosesNothingOfTheReaders) {
  fillAsAnOlderFirmwareDid();
  restart();
  const RamCard::Sectors before = card_.sectors();
  ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder));
  const uint32_t reads = CardReadFault::status().reads;
  ASSERT_GT(reads, 10u);
  for (uint32_t at = 0; at < reads && !HasFailure(); ++at) {
    const std::string when = "read " + std::to_string(at) + " of " + std::to_string(reads) + " failed";
    Storage.prepareForSleep();
    vol_.end();
    card_.put(before);
    restart();
    CardReadFault::arm(at, 1);
    book_protection::encipherCache(kBook, kFolder);
    restart();
    ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder)) << when;
    expectEncipheredWithItsState(when);
  }
}

// Any later open of the book, with a read the card fails once. A marker that cannot be read says nothing of the files
// under it: taken for another reader's, it cost them all.
TEST_P(BookFolderTest, AReadThatFailsAtALaterOpenLosesNothingOfTheReaders) {
  fillAsAnOlderFirmwareDid();
  ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder));
  restart();
  const RamCard::Sectors before = card_.sectors();
  const uint32_t from = CardReadFault::status().reads;
  ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder));
  const uint32_t reads = CardReadFault::status().reads - from;
  ASSERT_GT(reads, 0u);
  bool anyRefused = false;
  for (const uint32_t inARow : {1u, 2u, 3u}) {
    for (uint32_t at = 0; at < reads && !HasFailure(); ++at) {
      const std::string when = std::to_string(inARow) + " reads failed from " + std::to_string(at) + " on";
      Storage.prepareForSleep();
      vol_.end();
      card_.put(before);
      restart();
      CardReadFault::arm(at, inARow);
      anyRefused |= !book_protection::encipherCache(kBook, kFolder);
      restart();
      ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder)) << when;
      expectEncipheredWithItsState(when);
    }
  }
  EXPECT_TRUE(anyRefused);
}

// Nor does a marker whose key cannot be had for the moment.
TEST_P(BookFolderTest, AKeyThatCannotBeHadLosesNothingOfTheReaders) {
  fillAsAnOlderFirmwareDid();
  ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder));
  restart();
  Storage.setCacheKeySource(nullptr);
  EXPECT_FALSE(book_protection::encipherCache(kBook, kFolder));
  restart();
  ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder));
  expectEncipheredWithItsState("after an open without a key");
}

// A marker a power cut left empty: nothing was under it yet, and the folder is made anew rather than refused for good.
TEST_P(BookFolderTest, AnEmptyMarkerIsMadeAnew) {
  put("cipher.bin", "");
  ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder));
  EXPECT_TRUE(Storage.cacheFolderEnciphered(kFolder));
}

// A folder another reader enciphered: nothing in it can be read here, and it is made anew.
TEST_P(BookFolderTest, AFolderOfAnotherReaderKeepsNothing) {
  put("cipher.bin", "not a marker at all");
  put("progress.bin", "noise");
  put("book.bin", "noise");
  ASSERT_TRUE(book_protection::encipherCache(kBook, kFolder));
  EXPECT_TRUE(Storage.cacheFolderEnciphered(kFolder));
  EXPECT_EQ(read("progress.bin"), "(no file)");
  EXPECT_EQ(read("book.bin"), "(no file)");
}

// A folder whose marker the card does not give is refused, not taken for a plain one: a file written then would put the
// book's text on the card in the clear.
TEST_P(BookFolderTest, AMarkerTheCardDoesNotGiveIsNoPlainFolder) {
  ASSERT_TRUE(Storage.markCacheFolderEnciphered(kFolder));
  const auto write = [] {
    HalFile file;
    if (Storage.openFileForWrite("TEST", std::string(kFolder) + "/book.bin", file)) {
      file.write("Call me Ishmael", 15);
      file.close();
    }
  };
  restart();
  const RamCard::Sectors before = card_.sectors();
  const uint32_t from = CardReadFault::status().reads;
  write();
  const uint32_t reads = CardReadFault::status().reads - from;
  ASSERT_GT(reads, 0u);
  bool anyFailed = false;
  for (uint32_t at = 0; at < reads && !HasFailure(); ++at) {
    const std::string when = "read " + std::to_string(at) + " of " + std::to_string(reads) + " failed";
    Storage.prepareForSleep();
    vol_.end();
    card_.put(before);
    restart();
    CardReadFault::arm(at, 1);
    write();
    anyFailed |= CardReadFault::status().failed > 0;
    CardReadFault::off();
    std::vector<std::string> clear;
    inTheClear(kFolder, clear);
    EXPECT_TRUE(clear.empty()) << clear.front() << " is in the clear, " << when;
  }
  EXPECT_TRUE(anyFailed);
}

// A clear asks the folder's listing what the reader made. One the card cut short names none of it, which is no reason
// to delete the folder.
TEST_P(BookFolderTest, AClearWhoseListingIsCutKeepsTheReadersFiles) {
  for (int i = 0; i < 40; ++i) put("derived_" + std::to_string(i) + ".bin", "x");
  for (const auto& [name, text] : kState) put(name, text);
  restart();
  const RamCard::Sectors before = card_.sectors();
  ASSERT_TRUE(BookCache::clear(kFolder, BookCache::Keep::ReadingState));
  const uint32_t reads = CardReadFault::status().reads;
  bool anyCut = false;
  for (uint32_t at = 0; at < reads && !HasFailure(); ++at) {
    const std::string when = "read " + std::to_string(at) + " of " + std::to_string(reads) + " failed";
    Storage.prepareForSleep();
    vol_.end();
    card_.put(before);
    restart();
    CardReadFault::arm(at, 1);
    const bool cleared = BookCache::clear(kFolder, BookCache::Keep::ReadingState);
    const bool failed = CardReadFault::status().failed > 0;
    CardReadFault::off();
    anyCut |= failed && !cleared;
    for (const auto& [name, text] : kState) EXPECT_TRUE(read(name) == text) << name << " is lost, " << when;
    if (cleared) {
      for (int i = 0; i < 40; ++i) {
        const std::string left = std::string(kFolder) + "/derived_" + std::to_string(i) + ".bin";
        EXPECT_FALSE(vol_.exists(left.c_str())) << left << " is left and the clear said yes, " << when;
      }
    }
  }
  EXPECT_TRUE(anyCut);
}

INSTANTIATE_TEST_SUITE_P(Formats, BookFolderTest, ::testing::Values(CardFormat::Fat, CardFormat::ExFat),
                         [](const auto& info) { return info.param == CardFormat::Fat ? "Fat" : "ExFat"; });

}  // namespace
