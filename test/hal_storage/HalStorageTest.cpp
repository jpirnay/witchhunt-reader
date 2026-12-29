// HalFile handles from lib/hal/HalStorage.cpp, built as the firmware builds it, over SdFat on an
// in-memory card. Whatever an open returns, its handle may be closed: an open that fails holds the
// Impl all failed opens share, costing no heap, and an open whose own Impl cannot be had fails like
// any other instead of aborting the device, an open for writing before it touches the card. A
// handle never opened keeps its assert. A remove deletes a file the card marks read-only. A path inside a
// book's cache folder is found from the folder's held handle, which is let go before the folder is removed,
// moved or grown behind it, on FAT and on exFAT.
// As in HalStorage.cpp: FsFile is SdFat's here, which the test mounts and writes through.
#define HAL_STORAGE_IMPL
#include <BookCache.h>
#include <FolderWalk.h>
#include <HalClock.h>
#include <HalSpiBus.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <RecordFile.h>
#include <SDCardManager.h>
#include <SdFat.h>
#include <UnreadPlace.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// --- What HalStorage.cpp links against ---------------------------------------------------------

HalSpiBus::Lock::Lock() {}
HalSpiBus::Lock::~Lock() {}

void HalSystem::feedWatchdog() {}

namespace HalClock {
bool isSynced() { return false; }
time_t now() { return 0; }
}  // namespace HalClock

// The heap: every allocation counted, and the nothrow ones refused on demand. Only those: a
// throwing new that fails aborts the device (-fno-exceptions), so the HAL must not rely on one.
namespace {
bool refuseNothrowNew = false;
size_t refuseNothrowSize = 0;  // not 0: only the nothrow ones of this size are refused
size_t heapNews = 0;
size_t heapDeletes = 0;
}  // namespace

void* operator new(const std::size_t size) {
  ++heapNews;
  if (void* block = std::malloc(size != 0 ? size : 1)) return block;
  throw std::bad_alloc();
}
void* operator new(const std::size_t size, const std::nothrow_t&) noexcept {
  if (refuseNothrowNew || (refuseNothrowSize != 0 && size == refuseNothrowSize)) return nullptr;
  ++heapNews;
  return std::malloc(size != 0 ? size : 1);
}
void operator delete(void* block) noexcept {
  if (block) ++heapDeletes;
  std::free(block);
}
void operator delete(void* block, std::size_t) noexcept {
  if (block) ++heapDeletes;
  std::free(block);
}

namespace {

// Keeps only the sectors that are not all zero.
class RamCard final : public FsBlockDeviceInterface {
 public:
  explicit RamCard(const Sector_t sectors) : sectors_(sectors) {}
  void setSectorCount(const Sector_t sectors) { sectors_ = sectors; }

  bool isBusy() override { return false; }
  bool readSector(const Sector_t sector, uint8_t* dst) override {
    if (sector >= sectors_ || failReads || sector == badSector) return false;
    const size_t number = reads_++;
    if (number >= failRead && number - failRead < failCount) return false;
    const auto it = data_.find(sector);
    if (it == data_.end()) {
      memset(dst, 0, 512);
    } else {
      memcpy(dst, it->second.data(), 512);
    }
    return true;
  }
  bool readSectors(const Sector_t sector, uint8_t* dst, const size_t count) override {
    for (size_t i = 0; i < count; ++i) {
      if (!readSector(sector + i, dst + 512 * i)) return false;
    }
    return true;
  }
  Sector_t sectorCount() override { return sectors_; }
  size_t reads() const { return reads_; }  // sectors read from the card so far
  bool failReads = false;                  // every read answers with an error
  static constexpr Sector_t kNone = static_cast<Sector_t>(-1);
  Sector_t badSector = kNone;                // one that can never be read again
  size_t failRead = SIZE_MAX;                // the read, by its number in reads(), that answers with an error
  size_t writes() const { return writes_; }  // sectors written to the card so far
  size_t failWrite = SIZE_MAX;               // the write, by its number in writes(), that the card refuses
  size_t failCount = 1;                      // so many in a row, from that one on
  // The sector that begins with `text`.
  Sector_t sectorHolding(const std::string& text) const {
    for (const auto& [sector, bytes] : data_) {
      if (memcmp(bytes.data(), text.data(), text.size()) == 0) return sector;
    }
    return kNone;
  }

  using Sector = std::array<uint8_t, 512>;
  bool logWrites = false;  // keep every sector written from here on, in order
  std::vector<std::pair<Sector_t, Sector>> writeLog;

  bool syncDevice() override { return true; }
  bool writeSector(const Sector_t sector, const uint8_t* src) override {
    const size_t number = writes_++;
    if (sector >= sectors_ || (number >= failWrite && number - failWrite < failCount)) return false;
    std::array<uint8_t, 512> bytes;
    memcpy(bytes.data(), src, bytes.size());
    if (logWrites) writeLog.emplace_back(sector, bytes);
    // A sector never written reads as zeros: most of a FAT32 table is that, and the tests copy the card often.
    if (std::all_of(bytes.begin(), bytes.end(), [](const uint8_t b) { return b == 0; })) {
      data_.erase(sector);
    } else {
      data_[sector] = bytes;
    }
    return true;
  }
  bool writeSectors(const Sector_t sector, const uint8_t* src, const size_t count) override {
    for (size_t i = 0; i < count; ++i) {
      if (!writeSector(sector + i, src + 512 * i)) return false;
    }
    return true;
  }

 private:
  Sector_t sectors_;
  size_t reads_ = 0;
  size_t writes_ = 0;
  std::unordered_map<Sector_t, std::array<uint8_t, 512>> data_;
};

class HalStorageTest : public ::testing::Test {
 protected:
  void SetUp() override {
    uint8_t buffer[512];
    ASSERT_TRUE(formatCard(buffer));
    ASSERT_TRUE(vol_.begin(&card_));
    SDCardManager::getInstance().vol = &vol_;
    ASSERT_TRUE(Storage.begin());
    refuseNothrowNew = false;
    refuseNothrowSize = 0;
    heapNews = 0;
    heapDeletes = 0;
  }
  void TearDown() override {
    refuseNothrowNew = false;
    refuseNothrowSize = 0;
    EXPECT_EQ(hostSemaphoreDepth(), 0) << "a StorageLock was not given back";
    // The folder HalStorage holds open is closed while its card is still mounted: the next test mounts another.
    Storage.prepareForSleep();
    SDCardManager::getInstance().vol = nullptr;
  }

  virtual bool formatCard(uint8_t* buffer) {
    FatFormatter formatter;
    return formatter.format(&card_, buffer, nullptr);
  }

  // A file of `text` at `path`, written straight through SdFat.
  void put(const char* path, const std::string& text) {
    FsFile file = vol_.open(path, O_RDWR | O_CREAT | O_TRUNC);
    ASSERT_TRUE(file);
    ASSERT_EQ(file.write(text.data(), text.size()), text.size());
    ASSERT_TRUE(file.close());
  }

  // A file of `text` at `path`, written through Storage.
  void write(const char* path, const std::string& text) {
    HalFile file;
    ASSERT_TRUE(Storage.openFileForWrite("TEST", path, file));
    ASSERT_EQ(file.write(text.data(), text.size()), text.size());
    ASSERT_TRUE(file.close());
  }

  // The file at `path` as Storage reads it; "<none>" when there is none.
  std::string read(const char* path) {
    HalFile file;
    if (!Storage.openFileForRead("TEST", path, file)) return "<none>";
    std::string text(file.fileSize(), '\0');
    EXPECT_EQ(file.read(text.data(), text.size()), static_cast<int>(text.size()));
    file.close();
    return text;
  }

  // The file at `path` as SdFat reads it; "<none>" when there is none.
  std::string contents(const char* path) {
    FsFile file = vol_.open(path, O_RDONLY);
    if (!file) return "<none>";
    std::string text(static_cast<size_t>(file.fileSize()), '\0');
    EXPECT_EQ(file.read(text.data(), text.size()), static_cast<int>(text.size()));
    file.close();
    return text;
  }

  // The user-settable attributes of `path`, as a PC sets them: through a handle open for reading,
  // since SdFat sets no read-only flag on one open for writing.
  void setAttributes(const char* path, const uint8_t bits) {
    FsFile file = vol_.open(path, O_RDONLY);
    ASSERT_TRUE(file);
    ASSERT_TRUE(file.attrib(bits));
    ASSERT_TRUE(file.close());
  }
  int attributes(const char* path) {
    FsFile file = vol_.open(path, O_RDONLY);
    return file ? file.attrib() : -1;
  }

  RamCard card_{64 * 2048};  // 64 MB
  FsVolume vol_;
};

TEST_F(HalStorageTest, AFileThatOpensHoldsAnImplOfItsOwn) {
  put("/book.txt", "page");
  HalFile file;
  heapNews = 0;

  ASSERT_TRUE(Storage.openFileForRead("TEST", "/book.txt", file));
  EXPECT_EQ(heapNews, 1u);
  char text[8] = {};
  EXPECT_EQ(file.read(text, sizeof(text)), 4);
  EXPECT_STREQ(text, "page");
  EXPECT_TRUE(file.close());
}

// writeFile() moves the old copy to <path>.bak, then the new one in. A power cut between the two left only the
// .bak, and the load that asked exists() took defaults, which the next save wrote over the .bak.
TEST_F(HalStorageTest, ASaveCutBetweenItsRenamesIsPutBackForTheLoad) {
  ASSERT_TRUE(vol_.mkdir("/.crosspoint"));
  put("/.crosspoint/settings.json.bak", "previous");

  EXPECT_TRUE(Storage.savedFileExists("/.crosspoint/settings.json"));
  EXPECT_EQ(contents("/.crosspoint/settings.json"), "previous");
  EXPECT_EQ(contents("/.crosspoint/settings.json.bak"), "<none>");
}

// A file beside its .bak is the published save; the next writeFile() clears the .bak, not the load.
TEST_F(HalStorageTest, ASavedFileThatIsThereIsLeftAsItIs) {
  ASSERT_TRUE(vol_.mkdir("/.crosspoint"));
  put("/.crosspoint/settings.json", "replacement");
  put("/.crosspoint/settings.json.bak", "previous");

  EXPECT_TRUE(Storage.savedFileExists("/.crosspoint/settings.json"));
  EXPECT_EQ(contents("/.crosspoint/settings.json"), "replacement");
  EXPECT_EQ(contents("/.crosspoint/settings.json.bak"), "previous");
}

TEST_F(HalStorageTest, ASavedFileNeverWrittenIsMissing) {
  ASSERT_TRUE(vol_.mkdir("/.crosspoint"));
  EXPECT_FALSE(Storage.savedFileExists("/.crosspoint/settings.json"));
  EXPECT_EQ(Storage.lookUpSaved("/.crosspoint/settings.json"), HalStorage::Found::No);
  EXPECT_EQ(contents("/.crosspoint/settings.json"), "<none>");
}

// A card error on the way to it, or to its .bak, is no first start.
TEST_F(HalStorageTest, ASavedFileTheCardCannotLookForMayBeThere) {
  ASSERT_TRUE(vol_.mkdir("/.crosspoint"));
  put("/.crosspoint/settings.json", "kept");
  put("/.crosspoint/wifi.json.bak", "previous");
  put("/other.txt", "elsewhere");
  for (const char* path : {"/.crosspoint/settings.json", "/.crosspoint/wifi.json"}) {
    EXPECT_EQ(contents("/other.txt"), "elsewhere");  // the sector SdFat keeps is none of the lookup's
    card_.failReads = true;
    EXPECT_EQ(Storage.lookUpSaved(path), HalStorage::Found::Unknown) << path;
    EXPECT_FALSE(Storage.savedFileExists(path));
    card_.failReads = false;
    EXPECT_EQ(Storage.lookUpSaved(path), HalStorage::Found::Yes) << path;
  }
  EXPECT_EQ(contents("/.crosspoint/settings.json"), "kept");
  EXPECT_EQ(contents("/.crosspoint/wifi.json"), "previous");
}

// readFile(): the whole file or nothing. A part of one parses as corrupt, or as valid.
TEST_F(HalStorageTest, AWholeFileThatCannotBeHadComesBackEmpty) {
  const std::string text = std::string(700, 'a') + std::string(700, 'b');
  put("/whole.json", text);
  put("/old.json.bak", "previous");
  EXPECT_EQ(std::string(Storage.readFile("/whole.json").c_str()), text);
  EXPECT_STREQ(Storage.readFile("/old.json").c_str(), "previous");
  EXPECT_STREQ(Storage.readFile("/none.json").c_str(), "");

  card_.badSector = card_.sectorHolding(text.substr(512, 512));
  ASSERT_NE(card_.badSector, RamCard::kNone);
  EXPECT_STREQ(Storage.readFile("/whole.json").c_str(), "");
  card_.badSector = RamCard::kNone;

  String::growLimit() = 1000;
  EXPECT_STREQ(Storage.readFile("/whole.json").c_str(), "");
  String::growLimit() = static_cast<size_t>(-1);
  EXPECT_EQ(std::string(Storage.readFile("/whole.json").c_str()), text);
}

TEST_F(HalStorageTest, AFailedOpenTakesNoHeapAndMayBeClosed) {
  HalFile opened = Storage.open("/missing.txt");
  HalFile read;
  HalFile updated;

  EXPECT_FALSE(opened);
  EXPECT_FALSE(Storage.openFileForRead("TEST", "/missing.txt", read));
  EXPECT_FALSE(read);
  EXPECT_FALSE(Storage.openFileForUpdate("TEST", "/missing.txt", updated));
  EXPECT_EQ(heapNews, 0u);
  // As on a closed file: nothing to read, nothing written, and close() is allowed.
  char byte = 0;
  EXPECT_EQ(opened.read(&byte, 1), -1);
  EXPECT_EQ(read.write("x", 1), 0u);
  opened.close();
  read.close();
  updated.close();
}

TEST_F(HalStorageTest, TheEndOfAListingTakesNoHeap) {
  ASSERT_TRUE(vol_.mkdir("/books"));
  put("/books/a.txt", "a");
  put("/books/b.txt", "b");
  HalFile folder = Storage.open("/books");
  ASSERT_TRUE(folder);
  heapNews = 0;

  int listed = 0;
  for (HalFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) ++listed;

  EXPECT_EQ(listed, 2);
  EXPECT_EQ(heapNews, 2u);  // the entries; the end of the listing took none
  EXPECT_FALSE(folder.listingCut());
}

// What used to abort the device: std::make_unique under -fno-exceptions.
TEST_F(HalStorageTest, AnOpenWhoseImplCannotBeHadFailsAndMayBeClosed) {
  put("/book.txt", "page");
  ASSERT_TRUE(vol_.mkdir("/books"));
  put("/books/a.txt", "a");
  HalFile folder = Storage.open("/books");
  ASSERT_TRUE(folder);
  refuseNothrowNew = true;

  HalFile opened = Storage.open("/book.txt");
  HalFile read;
  HalFile written;
  EXPECT_FALSE(opened);
  EXPECT_FALSE(Storage.openFileForRead("TEST", "/book.txt", read));
  EXPECT_FALSE(read);
  EXPECT_FALSE(Storage.openFileForWrite("TEST", "/new.txt", written));
  EXPECT_FALSE(written);
  EXPECT_FALSE(folder.openNextFile());  // ends the listing
  EXPECT_TRUE(folder.listingCut());     // with an entry left
  EXPECT_EQ(written.write("x", 1), 0u);
  opened.close();
  read.close();
  written.close();

  // The files the failed opens had open were closed: once there is heap again, all open as before.
  refuseNothrowNew = false;
  ASSERT_TRUE(Storage.openFileForRead("TEST", "/book.txt", read));
  char text[8] = {};
  EXPECT_EQ(read.read(text, sizeof(text)), 4);
  EXPECT_STREQ(text, "page");
  EXPECT_FALSE(Storage.exists("/new.txt"));  // the open for writing failed before it made the file
}

// It used to create or empty the file first and fail after: what an existing file held was lost.
TEST_F(HalStorageTest, AnOpenForWritingWhoseImplCannotBeHadLeavesTheCardAsItWas) {
  put("/book.txt", "page");
  refuseNothrowNew = true;

  HalFile written;
  EXPECT_FALSE(Storage.openFileForWrite("TEST", "/book.txt", written));
  HalFile truncated = Storage.open("/book.txt", O_RDWR | O_TRUNC);
  EXPECT_FALSE(truncated);
  HalFile created = Storage.open("/new.txt", O_RDWR | O_CREAT);
  EXPECT_FALSE(created);
  HalFile alsoCreated;
  EXPECT_FALSE(Storage.openFileForWrite("TEST", "/new-too.txt", alsoCreated));
  written.close();
  truncated.close();
  created.close();
  alsoCreated.close();

  refuseNothrowNew = false;
  EXPECT_EQ(contents("/book.txt"), "page");
  EXPECT_EQ(contents("/new.txt"), "<none>");
  EXPECT_EQ(contents("/new-too.txt"), "<none>");
}

TEST_F(HalStorageTest, AnOpenForWritingHoldsOneImplAndAFailedOneGivesItBack) {
  put("/book.txt", "page");
  HalFile written;
  heapNews = heapDeletes = 0;
  ASSERT_TRUE(Storage.openFileForWrite("TEST", "/book.txt", written));
  EXPECT_EQ(heapNews, 1u);
  EXPECT_EQ(heapDeletes, 0u);
  EXPECT_EQ(written.write("leaf", 4), 4u);
  EXPECT_TRUE(written.close());
  EXPECT_EQ(contents("/book.txt"), "leaf");

  // No such folder: the Impl taken for the open goes back, and the handle holds the shared one.
  HalFile missing;
  heapNews = heapDeletes = 0;
  EXPECT_FALSE(Storage.openFileForWrite("TEST", "/no-folder/book.txt", missing));
  EXPECT_FALSE(missing);
  HalFile created = Storage.open("/no-folder/new.txt", O_RDWR | O_CREAT);
  EXPECT_FALSE(created);
  EXPECT_EQ(heapNews, 2u);
  EXPECT_EQ(heapDeletes, 2u);
  missing.close();
  created.close();
  EXPECT_EQ(heapDeletes, 2u);  // the shared Impl is never freed
}

TEST_F(HalStorageTest, ManyFailedOpensShareOneImplAndNeverFreeIt) {
  for (int i = 0; i < 1000; ++i) {
    HalFile file = Storage.open("/missing.txt");
    HalFile moved = std::move(file);
    file = Storage.open("/missing-too.txt");
    EXPECT_FALSE(moved);
    EXPECT_FALSE(file);
  }
  EXPECT_EQ(heapNews, 0u);
}

// The tripwire stays: a handle no open ever filled is a caller's bug.
TEST_F(HalStorageTest, ClosingAHandleNeverOpenedStillAsserts) {
  EXPECT_DEATH(
      {
        HalFile never;
        never.close();
      },
      "impl != nullptr");
}

// A book a PC marked read-only (#750): SdFat alone will not remove it, the HAL does.
TEST_F(HalStorageTest, AReadOnlyFileIsRemovedAllTheSame) {
  ASSERT_TRUE(vol_.mkdir("/Books"));
  put("/Books/Done.epub", "PK");
  setAttributes("/Books/Done.epub", FS_ATTRIB_READ_ONLY | FS_ATTRIB_ARCHIVE);
  ASSERT_FALSE(vol_.remove("/Books/Done.epub")) << "SdFat removes read-only files now: the HAL's retry is moot";

  EXPECT_TRUE(Storage.remove("/Books/Done.epub"));
  EXPECT_FALSE(vol_.exists("/Books/Done.epub"));
  EXPECT_TRUE(vol_.exists("/Books"));
}

TEST_F(HalStorageTest, ARemoveOfAMissingFileStillFails) {
  EXPECT_FALSE(Storage.remove("/missing.epub"));
  EXPECT_FALSE(Storage.remove("/no-folder/missing.epub"));
}

// remove() is for files: a folder stays, and a read-only one keeps its flag.
TEST_F(HalStorageTest, ARemoveLeavesAFolderAsItWas) {
  ASSERT_TRUE(vol_.mkdir("/Kept"));
  setAttributes("/Kept", FS_ATTRIB_READ_ONLY);

  EXPECT_FALSE(Storage.remove("/Kept"));
  EXPECT_TRUE(vol_.exists("/Kept"));
  EXPECT_EQ(attributes("/Kept") & FS_ATTRIB_READ_ONLY, FS_ATTRIB_READ_ONLY);
}

// --- The at-rest cipher of a book cache folder (lib/CacheCipher/CacheCipherFile.h, D2) -------------------------------

bool testFolderKey(const uint8_t (&salt)[cache_cipher::kSaltBytes], uint8_t (&key)[cache_cipher::kKeyBytes]) {
  for (size_t i = 0; i < sizeof(key); ++i) key[i] = static_cast<uint8_t>(0x3C ^ (i * 7) ^ salt[i % sizeof(salt)]);
  return true;
}

class CacheCipherStorageTest : public HalStorageTest {
 protected:
  static constexpr const char* kFolder = "/.crosspoint/epub_7";
  static constexpr const char* kFile = "/.crosspoint/epub_7/spines/0/html_1.bin";
  static constexpr const char* kText = "Call me Ishmael. Some years ago - never mind how long precisely";

  void SetUp() override {
    HalStorageTest::SetUp();
    Storage.setCacheKeySource(testFolderKey);  // also forgets the folders of the last test's card
    ASSERT_TRUE(vol_.mkdir("/.crosspoint/epub_7/spines/0"));
    ASSERT_TRUE(Storage.markCacheFolderEnciphered(kFolder));
  }
  void TearDown() override {
    Storage.setCacheKeySource(nullptr);
    HalStorageTest::TearDown();
  }
};

TEST_F(CacheCipherStorageTest, AFileIsPlainThroughItsHandleAndEncipheredOnTheCard) {
  write(kFile, kText);
  const std::string onCard = contents(kFile);
  ASSERT_EQ(onCard.size(), strlen(kText) + cache_cipher::kHeaderBytes);
  EXPECT_EQ(onCard.compare(0, 4, "WCC1"), 0);
  EXPECT_EQ(onCard.find("Ishmael"), std::string::npos) << "the text is on the card in the clear";
  EXPECT_TRUE(Storage.cacheFolderEnciphered(kFolder));

  HalFile file;
  ASSERT_TRUE(Storage.openFileForRead("TEST", kFile, file));
  EXPECT_EQ(file.fileSize(), strlen(kText));
  EXPECT_EQ(file.position(), 0u);
  ASSERT_TRUE(file.seek(8));
  EXPECT_EQ(file.position(), 8u);
  EXPECT_EQ(file.available(), static_cast<int>(strlen(kText) - 8));
  char word[8] = {};
  ASSERT_EQ(file.read(word, 7), 7);
  EXPECT_STREQ(word, "Ishmael");
  EXPECT_EQ(file.read(), '.');
  ASSERT_TRUE(file.seekCur(-8));
  EXPECT_EQ(file.read(), 'I');
  file.close();
  EXPECT_EQ(read(kFile), kText);
}

// A patch in place (a section header's offsets) and a rename (every .part file put in place) keep the file readable.
TEST_F(CacheCipherStorageTest, APatchInPlaceAndARenameKeepTheFile) {
  const std::string part = std::string(kFile) + ".part";
  write(part.c_str(), kText);
  ASSERT_TRUE(Storage.rename(part.c_str(), kFile));
  HalFile file;
  ASSERT_TRUE(Storage.openFileForUpdate("TEST", kFile, file));
  ASSERT_TRUE(file.seek(0));
  ASSERT_EQ(file.write("CALL", 4), 4u);
  ASSERT_TRUE(file.close());
  EXPECT_EQ(read(kFile), "CALL" + std::string(kText).substr(4));
}

// The same text written twice is two different files on the card: no keystream serves two writes.
TEST_F(CacheCipherStorageTest, EveryFileWrittenGetsItsOwnKeystream) {
  write(kFile, kText);
  const std::string first = contents(kFile);
  write(kFile, kText);
  const std::string second = contents(kFile);
  EXPECT_NE(first.substr(4, 12), second.substr(4, 12)) << "the nonce was reused";
  EXPECT_NE(first.substr(cache_cipher::kHeaderBytes), second.substr(cache_cipher::kHeaderBytes));
  EXPECT_EQ(read(kFile), kText);
}

// What hands a file to the outside (the web download, the serial transfers) gets the card's bytes.
TEST_F(CacheCipherStorageTest, ARawOpenGivesTheCardsBytes) {
  write(kFile, kText);
  HalFile raw = Storage.openRaw(kFile);
  ASSERT_TRUE(raw);
  std::string bytes(raw.fileSize(), '\0');
  ASSERT_EQ(raw.read(bytes.data(), bytes.size()), static_cast<int>(bytes.size()));
  raw.close();
  EXPECT_EQ(bytes, contents(kFile));
}

TEST_F(CacheCipherStorageTest, TheWholeFileHelpersGoThroughTheCipher) {
  const char* path = "/.crosspoint/epub_7/koreader_docid.txt";
  ASSERT_TRUE(Storage.writeFile(path, String("0123456789abcdef")));
  EXPECT_EQ(contents(path).find("0123456789"), std::string::npos);
  EXPECT_STREQ(Storage.readFile(path).c_str(), "0123456789abcdef");
  String::growLimit() = 10;  // no room for it: nothing, not a text with a hole
  EXPECT_STREQ(Storage.readFile(path).c_str(), "");
  String::growLimit() = static_cast<size_t>(-1);
  char buffer[8];
  EXPECT_EQ(Storage.readFileToBuffer(path, buffer, sizeof(buffer)), 7u);
  EXPECT_STREQ(buffer, "0123456");
}

// Without the folder's key nothing in it opens: not read as if plain, and not emptied by an open for writing.
TEST_F(CacheCipherStorageTest, AFolderWithoutItsKeyOpensNothing) {
  write(kFile, kText);
  const std::string before = contents(kFile);
  Storage.setCacheKeySource(nullptr);
  HalFile file;
  EXPECT_FALSE(Storage.openFileForRead("TEST", kFile, file));
  EXPECT_FALSE(Storage.openFileForWrite("TEST", kFile, file));
  EXPECT_FALSE(Storage.openFileForUpdate("TEST", kFile, file));
  EXPECT_FALSE(Storage.open(kFile, O_RDWR | O_CREAT | O_TRUNC));
  EXPECT_FALSE(Storage.open("/.crosspoint/epub_7/new.bin", O_RDWR | O_CREAT | O_TRUNC));
  EXPECT_EQ(contents(kFile), before) << "a refused open changed the file";
  EXPECT_EQ(contents("/.crosspoint/epub_7/new.bin"), "<none>");
  file.close();
}

// A file in a marked folder that the cipher did not write (copied in from a computer, damaged, an older layout) is
// never read as the book's: it is damaged cache, removed, and made again like a missing one.
TEST_F(CacheCipherStorageTest, AFileWithoutAHeaderIsRemovedAndMadeAgain) {
  put(kFile, kText);
  HalFile file;
  EXPECT_FALSE(Storage.openFileForRead("TEST", kFile, file));
  file.close();
  EXPECT_EQ(contents(kFile), "<none>");
  write(kFile, kText);
  EXPECT_EQ(read(kFile), kText);
}

// An open whose cipher cannot be had (about 120 B, which a fragmented X3 heap can refuse) fails like any open the heap
// refuses, and the file stays for the next one. Taken for damaged cache, it was removed: a valid progress.bin lost.
TEST_F(CacheCipherStorageTest, AnOpenWithoutMemoryForItsCipherKeepsTheFile) {
  write(kFile, kText);
  const std::string before = contents(kFile);
  put("/book.txt", "plain");
  refuseNothrowSize = sizeof(cache_cipher::CipherStream);
  HalFile file;
  EXPECT_FALSE(Storage.openFileForRead("TEST", kFile, file));
  file.close();
  HalFile plain;
  EXPECT_TRUE(Storage.openFileForRead("TEST", "/book.txt", plain)) << "the refusal took the handle, not the cipher";
  plain.close();
  refuseNothrowSize = 0;
  EXPECT_EQ(contents(kFile), before) << "a valid file was removed for want of memory";
  EXPECT_EQ(read(kFile), kText);
}

// A folder without the marker, and any other folder, are not touched.
TEST_F(CacheCipherStorageTest, APlainFolderStaysPlain) {
  ASSERT_TRUE(vol_.mkdir("/.crosspoint/epub_8"));
  write("/.crosspoint/epub_8/book.bin", kText);
  EXPECT_EQ(contents("/.crosspoint/epub_8/book.bin"), kText);
  EXPECT_FALSE(Storage.cacheFolderEnciphered("/.crosspoint/epub_8"));
}

// A remove through Storage forgets what it knew of the folder (emptied file by file, as BookCache::clear() empties
// one): without its marker, the same folder is plain again.
TEST_F(CacheCipherStorageTest, ARemovedMarkerIsForgotten) {
  write(kFile, kText);
  EXPECT_TRUE(Storage.cacheFolderEnciphered(kFolder));
  ASSERT_TRUE(Storage.remove(kFile));
  ASSERT_TRUE(Storage.remove("/.crosspoint/epub_7/cipher.bin"));
  EXPECT_FALSE(Storage.cacheFolderEnciphered(kFolder));
  write("/.crosspoint/epub_7/book.bin", kText);
  EXPECT_EQ(contents("/.crosspoint/epub_7/book.bin"), kText);
}

// --- The held folder (HeldFolder, HalStorage.cpp) ------------------------------------------------------------------

enum class CardFormat : uint8_t { Fat, Fat32, ExFat };

// On FAT (FAT16 at this card's 64 MB) and on exFAT, whose handles keep a folder's length.
class HeldFolderTest : public HalStorageTest, public testing::WithParamInterface<CardFormat> {
 protected:
  bool formatCard(uint8_t* buffer) override {
    if (GetParam() == CardFormat::Fat32) card_.setSectorCount(0x800000);  // 4 GB; SdFat formats no 2 GB as FAT32
    if (GetParam() != CardFormat::ExFat) return HalStorageTest::formatCard(buffer);
    card_.setSectorCount(0x100000);  // 512 MB, the least SdFat formats as exFAT
    ExFatFormatter formatter;
    return formatter.format(&card_, buffer, nullptr);
  }

  // /.crosspoint and `count` book folders in it, bookFolder(0) first, made straight through SdFat.
  void makeBookFolders(const int count) {
    ASSERT_TRUE(vol_.mkdir("/.crosspoint"));
    for (int i = 0; i < count; ++i) ASSERT_TRUE(vol_.mkdir(bookFolder(i).c_str()));
  }
  static std::string bookFolder(const int i) { return "/.crosspoint/epub_" + std::to_string(1000000000 + i); }
  static std::string in(const int i, const std::string& name) { return bookFolder(i) + "/" + name; }

  // The sectors `step` reads from the card.
  template <class Step>
  size_t readsOf(Step&& step) {
    const size_t before = card_.reads();
    step();
    return card_.reads() - before;
  }
};

// What the held folder is for. On the X3, with 250 book folders, finding a book's folder in /.crosspoint took up to
// 21 ms before each lookup inside it. Held, a lookup reads that folder's own entries, for a name that is not there too.
TEST_P(HeldFolderTest, ALookupInsideTheHeldFolderReadsOnlyThatFolder) {
  makeBookFolders(200);
  const std::string progress = in(199, "progress.bin");  // made last: at the end of /.crosspoint
  put(progress.c_str(), "page");
  const size_t fromRoot = readsOf([&] { EXPECT_TRUE(vol_.exists(progress.c_str())); });
  EXPECT_TRUE(Storage.exists(progress.c_str()));  // finds the folder and holds it

  const size_t held = readsOf([&] { EXPECT_TRUE(Storage.exists(progress.c_str())); });
  const size_t missing = readsOf([&] { EXPECT_FALSE(Storage.exists(in(199, "bookmarks.bin").c_str())); });

  EXPECT_GT(fromRoot, 30u) << "too few book folders to tell the two apart";
  EXPECT_LE(held, 2u) << "from the root: " << fromRoot;
  EXPECT_LE(missing, 2u) << "from the root: " << fromRoot;
}

// A folder that grew by a cluster through the held handle left it marked as changed, and each long name a lookup passed
// then wrote the folder's entry in /.crosspoint again: on the X3 up to 92 writes for one picture, 159 ms instead of 5.
TEST_P(HeldFolderTest, ALookupWritesNothingAfterTheHeldFolderGrew) {
  makeBookFolders(1);
  const auto picture = [](const int i) {
    char name[40];
    snprintf(name, sizeof(name), "img_%016d.60x40.1bit.pxc", i);
    return in(0, name);
  };
  const auto lookUp = [&](const int i) { EXPECT_FALSE(Storage.exists(picture(i).c_str())); };
  const int fewer = static_cast<int>(vol_.bytesPerCluster() / 32 / 6);  // four or five entries a name
  int count = 0;
  const auto make = [&](const int upTo) {
    for (; count < upTo; ++count) {
      HalFile file;
      ASSERT_TRUE(Storage.openFileForWrite("TEST", picture(count), file));
    }
  };
  make(fewer);
  const size_t readsBefore = readsOf([&] { lookUp(9999); });

  make(2 * fewer);  // past the first cluster

  const size_t writes = card_.writes();
  const size_t reads = readsOf([&] { lookUp(9999); });
  EXPECT_EQ(card_.writes() - writes, 0u);
  EXPECT_LE(reads, 2 * readsBefore + 4) << "with half as many files: " << readsBefore;
  // What was made is there, through the handle and from the root.
  for (const int i : {0, fewer, count - 1}) {
    EXPECT_TRUE(Storage.exists(picture(i).c_str())) << i;
    EXPECT_TRUE(vol_.exists(picture(i).c_str())) << i;
  }
}

// The held folder is there while its handle is: asked for, it costs no lookup (Epub::setupCacheDir asks at each open).
TEST_P(HeldFolderTest, TheHeldFolderItselfIsThereWithoutALookup) {
  makeBookFolders(200);
  put(in(199, "progress.bin").c_str(), "page");
  EXPECT_TRUE(Storage.exists(in(199, "progress.bin").c_str()));  // holds bookFolder(199)

  EXPECT_EQ(readsOf([&] { EXPECT_TRUE(Storage.exists(bookFolder(199).c_str())); }), 0u);
  ASSERT_TRUE(Storage.removeDir(bookFolder(199).c_str()));
  EXPECT_FALSE(Storage.exists(bookFolder(199).c_str()));
}

// fonts and hyphenation are looked in once at an open and found from the root: the book's folder stays held.
TEST_P(HeldFolderTest, OnlyABooksFolderIsHeld) {
  makeBookFolders(200);
  ASSERT_TRUE(vol_.mkdir("/.crosspoint/fonts"));
  put("/.crosspoint/fonts/family.bin", "glyphs");
  put(in(199, "progress.bin").c_str(), "page");
  EXPECT_TRUE(Storage.exists(in(199, "progress.bin").c_str()));  // holds bookFolder(199)
  EXPECT_EQ(read("/.crosspoint/fonts/family.bin"), "glyphs");

  EXPECT_LE(readsOf([&] { EXPECT_TRUE(Storage.exists(in(199, "progress.bin").c_str())); }), 2u);
}

// FileReplace's renames inside the folder, and a replace of a file in /.crosspoint itself, leave it held.
TEST_P(HeldFolderTest, ARenameOfAnotherPathKeepsTheFolderHeld) {
  makeBookFolders(200);
  write(in(199, "progress.bin.part").c_str(), "new");
  ASSERT_TRUE(Storage.rename(in(199, "progress.bin.part").c_str(), in(199, "progress.bin").c_str()));
  put("/.crosspoint/state.json.part", "{}");
  ASSERT_TRUE(Storage.rename("/.crosspoint/state.json.part", "/.crosspoint/state.json"));

  EXPECT_LE(readsOf([&] { EXPECT_EQ(read(in(199, "progress.bin").c_str()), "new"); }), 3u);
}

// Made, replaced, renamed, updated and removed inside the held folder, the folder growing past its first cluster on
// the way: the card holds what SdFat finds from the root, after the folder is let go as well.
TEST_P(HeldFolderTest, WhatIsDoneInsideTheHeldFolderIsWhatTheCardHolds) {
  makeBookFolders(3);
  // FileReplace's steps.
  put(in(1, "progress.bin").c_str(), "old");
  write(in(1, "progress.bin.part").c_str(), "new");
  ASSERT_TRUE(Storage.rename(in(1, "progress.bin").c_str(), in(1, "progress.bin.aside").c_str()));
  ASSERT_TRUE(Storage.rename(in(1, "progress.bin.part").c_str(), in(1, "progress.bin").c_str()));
  ASSERT_TRUE(Storage.remove(in(1, "progress.bin.aside").c_str()));
  // A section file, in a bucket folder made with its parent.
  ASSERT_TRUE(Storage.mkdir(in(1, "spines/0").c_str()));
  write(in(1, "spines/0/html_3.bin").c_str(), "section");
  HalFile updated;
  ASSERT_TRUE(Storage.openFileForUpdate("TEST", in(1, "spines/0/html_3.bin"), updated));
  ASSERT_EQ(updated.write("S", 1), 1u);
  ASSERT_TRUE(updated.close());
  // Three entries each for a long name: a third of a cluster's worth of them takes the folder past its first.
  const int pictures = static_cast<int>(vol_.bytesPerCluster() / 32 / 3 + 8);
  const auto picture = [](const int i) { return "img_" + std::to_string(i) + ".264x126.1bit.pxc"; };
  for (int i = 0; i < pictures; ++i) write(in(1, picture(i)).c_str(), std::to_string(i));

  Storage.prepareForSleep();  // lets the folder go

  EXPECT_EQ(contents(in(1, "progress.bin").c_str()), "new");
  EXPECT_EQ(contents(in(1, "progress.bin.part").c_str()), "<none>");
  EXPECT_EQ(contents(in(1, "progress.bin.aside").c_str()), "<none>");
  EXPECT_EQ(contents(in(1, "spines/0/html_3.bin").c_str()), "Section");
  for (int i = 0; i < pictures; ++i) EXPECT_EQ(contents(in(1, picture(i)).c_str()), std::to_string(i));
  FsFile folder = vol_.open(bookFolder(1).c_str(), O_RDONLY);
  ASSERT_TRUE(folder);
  int listed = 0;
  for (FsFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) ++listed;
  EXPECT_EQ(listed, pictures + 2);  // progress.bin, spines and the pictures
  for (const int i : {0, 2}) {
    FsFile other = vol_.open(bookFolder(i).c_str(), O_RDONLY);
    ASSERT_TRUE(other);
    EXPECT_FALSE(other.openNextFile()) << bookFolder(i) << " is not empty";
  }
}

TEST_P(HeldFolderTest, EachFolderAnswersForItself) {
  makeBookFolders(3);
  put(in(0, "book.bin").c_str(), "zero");
  put(in(2, "book.bin").c_str(), "two");
  for (int round = 0; round < 2; ++round) {
    EXPECT_EQ(read(in(0, "book.bin").c_str()), "zero");
    EXPECT_EQ(read(in(2, "book.bin").c_str()), "two");
    EXPECT_FALSE(Storage.exists(in(1, "book.bin").c_str()));
  }
  write(in(1, "book.bin").c_str(), "one");
  EXPECT_EQ(contents(in(1, "book.bin").c_str()), "one");
  EXPECT_EQ(read(in(0, "book.bin").c_str()), "zero");
}

// As from the root: nothing is found or made inside a folder that is not there, or is a file. mkdir makes the folder,
// with its parents when asked to.
TEST_P(HeldFolderTest, NothingIsFoundOrMadeInAFolderThatIsNotThere) {
  makeBookFolders(1);
  EXPECT_FALSE(Storage.exists(in(0, "progress.bin").c_str()));  // holds bookFolder(0)
  const char* kAbsent = "/.crosspoint/epub_42/progress.bin";
  EXPECT_FALSE(Storage.exists(kAbsent));
  EXPECT_FALSE(Storage.open(kAbsent, O_RDWR | O_CREAT));
  EXPECT_FALSE(Storage.remove(kAbsent));
  EXPECT_FALSE(Storage.rename(kAbsent, "/.crosspoint/epub_42/other.bin"));
  EXPECT_FALSE(vol_.exists("/.crosspoint/epub_42"));
  put("/.crosspoint/state.json", "{}");
  EXPECT_FALSE(Storage.exists("/.crosspoint/state.json/x"));

  EXPECT_TRUE(Storage.mkdir("/.crosspoint/epub_42/spines/0"));
  EXPECT_TRUE(vol_.exists("/.crosspoint/epub_42/spines/0"));
  write(kAbsent, "page");
  EXPECT_EQ(contents(kAbsent), "page");
}

// A book's first open asks after its cache folder before load() makes it: the caches, the cipher marker in front of
// each open, the language. Each ask walked the whole of /.crosspoint, about 100 ms on an X3 whose /.crosspoint held
// 299 entries. Found missing once, the folder is not looked for again until something may have made it.
TEST_P(HeldFolderTest, AFolderFoundMissingIsNotLookedForAgain) {
  makeBookFolders(200);
  const std::string absent = "/.crosspoint/epub_42";
  const size_t first = readsOf([&] { EXPECT_FALSE(Storage.exists((absent + "/book.bin").c_str())); });

  const size_t again = readsOf([&] {
    EXPECT_FALSE(Storage.exists((absent + "/book.bin").c_str()));
    EXPECT_EQ(read((absent + "/book.bin").c_str()), "<none>");
    EXPECT_EQ(read((absent + "/fingerprint.bin").c_str()), "<none>");
    EXPECT_FALSE(Storage.open((absent + "/progress.bin").c_str(), O_RDWR | O_CREAT));
    EXPECT_FALSE(Storage.exists(absent.c_str()));
  });

  EXPECT_GT(first, 30u) << "too few book folders to tell a walk of /.crosspoint";
  EXPECT_EQ(again, 0u) << "a walk of /.crosspoint reads " << first;
}

// What a first open asks of the card, from the probe to the first cache written: /.crosspoint is walked twice, once to
// find the folder missing and once by the mkdir that makes it, which hands the made folder over held.
TEST_P(HeldFolderTest, AFirstOpenWalksSlashCrosspointTwice) {
  makeBookFolders(200);
  const std::string folder = "/.crosspoint/epub_42";
  const std::string bookBin = folder + "/book.bin";
  const size_t walk = readsOf([&] { EXPECT_FALSE(vol_.exists(folder.c_str())); });

  const size_t reads = readsOf([&] {
    EXPECT_FALSE(Storage.exists(bookBin.c_str()));        // clearCacheIfContentChanged
    EXPECT_EQ(read(bookBin.c_str()), "<none>");           // needsFirstOpenIndexing
    EXPECT_EQ(read(bookBin.c_str()), "<none>");           // readCachedLanguage
    EXPECT_FALSE(Storage.exists(bookBin.c_str()));        // load(): clearCacheIfContentChanged
    EXPECT_EQ(read(bookBin.c_str()), "<none>");           // load(): BookMetadataCache::load
    EXPECT_FALSE(Storage.exists(folder.c_str()));         // setupCacheDir
    ASSERT_TRUE(Storage.mkdir(folder.c_str()));           // setupCacheDir
    write((folder + "/spine.bin.tmp").c_str(), "spine");  // beginWrite
  });

  EXPECT_GT(walk, 30u) << "too few book folders to tell a walk of /.crosspoint";
  EXPECT_LE(reads, 2 * walk + 8) << "a walk of /.crosspoint reads " << walk;
  EXPECT_EQ(contents((folder + "/spine.bin.tmp").c_str()), "spine");
}

// exists() answers false for a file that is not there and for a card that gave an error. A store that took the second
// for the first started its file anew, over the one it had. The error passes: the next lookup finds the file.
TEST_P(HeldFolderTest, ALookupTellsAMissingFileFromACardThatGaveAnError) {
  using Found = HalStorage::Found;
  makeBookFolders(200);
  write("/other.txt", "elsewhere");
  for (const std::string& path : {in(0, "overrides.bin"), in(1, "spines/0/1.bin"), bookFolder(2) + "/deep.bin",
                                  std::string("/.crosspoint/ble-remotes.bin"), std::string("/book.txt")}) {
    SCOPED_TRACE(path);
    if (path.find("/spines/") != std::string::npos) ASSERT_TRUE(Storage.mkdir(in(1, "spines/0").c_str()));
    write(path.c_str(), "kept");
    for (const bool held : {true, false}) {
      SCOPED_TRACE(held ? "its folder held" : "no folder held");
      if (held) {
        EXPECT_TRUE(Storage.exists(path.c_str()));
      } else {
        Storage.prepareForSleep();
      }
      EXPECT_EQ(contents("/other.txt"), "elsewhere");  // the sector SdFat keeps is none of the lookup's

      card_.failReads = true;
      EXPECT_FALSE(Storage.exists(path.c_str()));
      EXPECT_EQ(Storage.lookUp(path.c_str()), Found::Unknown);
      card_.failReads = false;

      EXPECT_EQ(Storage.lookUp(path.c_str()), Found::Yes);
      EXPECT_TRUE(Storage.exists(path.c_str()));
      EXPECT_EQ(Storage.lookUp((path + ".none").c_str()), Found::No);
      EXPECT_EQ(contents(path.c_str()), "kept");
    }
  }
  EXPECT_EQ(Storage.lookUp(bookFolder(3).c_str()), Found::Yes);
  EXPECT_EQ(Storage.lookUp("/.crosspoint/epub_42/overrides.bin"), Found::No);
  EXPECT_EQ(Storage.lookUp("/no-folder/book.txt"), Found::No);
  EXPECT_EQ(Storage.lookUp(("/" + std::string(300, 'n')).c_str()), Found::Unknown) << "too long to be looked for";
}

// Whatever may make the folder lets go of what was found: each of these makes it after it was found missing, and what
// is written in it then is on the card.
TEST_P(HeldFolderTest, AFolderFoundMissingIsFoundOnceMade) {
  makeBookFolders(2);
  struct Way {
    const char* name;
    std::function<void(const std::string& folder)> make;
  };
  const Way ways[] = {
      {"mkdir", [](const std::string& f) { ASSERT_TRUE(Storage.mkdir(f.c_str())); }},
      {"mkdir of a folder in it", [](const std::string& f) { ASSERT_TRUE(Storage.mkdir((f + "/spines/0").c_str())); }},
      {"ensureDirectoryExists", [](const std::string& f) { ASSERT_TRUE(Storage.ensureDirectoryExists(f.c_str())); }},
      {"rename of another folder",
       [](const std::string& f) { ASSERT_TRUE(Storage.rename(bookFolder(0).c_str(), f.c_str())); }},
      {"rename through a folder's handle",
       [](const std::string& f) {
         HalFile folder = Storage.open(bookFolder(1).c_str());
         ASSERT_TRUE(folder);
         ASSERT_TRUE(folder.rename(f.c_str()));
       }},
      // Made by someone else, as a USB Drive host does: the card is let go of before such a session and mounted again.
      {"made behind, then a remount",
       [this](const std::string& f) {
         ASSERT_TRUE(vol_.mkdir(f.c_str()));
         Storage.prepareForSleep();
       }},
  };
  int n = 50;
  for (const Way& way : ways) {
    SCOPED_TRACE(way.name);
    const std::string folder = "/.crosspoint/epub_" + std::to_string(n++);
    EXPECT_FALSE(Storage.exists((folder + "/book.bin").c_str()));  // found missing
    way.make(folder);
    write((folder + "/book.bin").c_str(), way.name);
    EXPECT_EQ(contents((folder + "/book.bin").c_str()), way.name);
    EXPECT_TRUE(Storage.exists(folder.c_str()));
  }
}

// Not a folder: nothing is found in it, as before, and it is there.
TEST_P(HeldFolderTest, AFileWhereABooksFolderGoesIsThere) {
  makeBookFolders(1);
  put("/.crosspoint/epub_7", "not a folder");
  EXPECT_FALSE(Storage.exists("/.crosspoint/epub_7/book.bin"));
  EXPECT_TRUE(Storage.exists("/.crosspoint/epub_7"));
}

// SdFat makes a folder as an empty file first. A power cut leaves that, and so did a full card before our patches. The
// firmware took it for the book's folder, and nothing could be saved for the book any more.
TEST_P(HeldFolderTest, AnEmptyFileWhereABooksFolderGoesGivesWayToTheFolder) {
  makeBookFolders(2);
  const std::string folder = "/.crosspoint/epub_7";
  put(folder.c_str(), "");
  EXPECT_FALSE(Storage.exists((folder + "/book.bin").c_str()));
  EXPECT_FALSE(Storage.exists(folder.c_str())) << "it is no folder";
  EXPECT_EQ(Storage.lookUp(folder.c_str()), HalStorage::Found::No);

  EXPECT_TRUE(Storage.mkdir(folder.c_str()));

  EXPECT_TRUE(Storage.exists(folder.c_str()));
  write((folder + "/progress.bin").c_str(), "page");
  EXPECT_EQ(contents((folder + "/progress.bin").c_str()), "page");
}

// The same one deeper, where the chapters go, and for a folder of the firmware's that is no book's.
TEST_P(HeldFolderTest, AnEmptyFileWhereAnyOfOurFoldersGoesGivesWay) {
  makeBookFolders(1);
  put(in(0, "spines").c_str(), "");
  EXPECT_TRUE(Storage.mkdir(in(0, "spines/0").c_str()));
  write(in(0, "spines/0/1.bin").c_str(), "laid out");
  EXPECT_EQ(contents(in(0, "spines/0/1.bin").c_str()), "laid out");

  put("/.crosspoint/library", "");
  EXPECT_TRUE(Storage.ensureDirectoryExists("/.crosspoint/library"));
  write("/.crosspoint/library/index.bin", "books");
  EXPECT_EQ(contents("/.crosspoint/library/index.bin"), "books");
}

// /.crosspoint itself, which the first start with a new card makes: with a file there, nothing was ever saved on it.
TEST_P(HeldFolderTest, AnEmptyFileWhereOurOwnFolderGoesGivesWay) {
  const std::vector<std::pair<const char*, std::function<bool()>>> ways = {
      {"mkdir", [] { return Storage.mkdir("/.crosspoint"); }},
      {"ensure", [] { return Storage.ensureDirectoryExists("/.crosspoint"); }},
      {"a book's folder", [] { return Storage.mkdir("/.crosspoint/epub_7"); }},
      {"the chapters' folder", [] { return Storage.mkdir("/.crosspoint/epub_7/spines/0"); }},
      {"a folder of ours", [] { return Storage.ensureDirectoryExists("/.crosspoint/library"); }}};
  for (const auto& [name, make] : ways) {
    SCOPED_TRACE(name);
    put("/.crosspoint", "");
    EXPECT_FALSE(Storage.exists("/.crosspoint/epub_7"));

    EXPECT_TRUE(make());

    write("/.crosspoint/settings.json", "{}");
    EXPECT_EQ(contents("/.crosspoint/settings.json"), "{}");
    ASSERT_TRUE(Storage.removeDir("/.crosspoint"));
  }
}

// Nothing that holds something goes, and nothing outside /.crosspoint, where the reader's own files are.
TEST_P(HeldFolderTest, OnlyAnEmptyFileOfOursGivesWayToAFolder) {
  put("/.crosspoint", "not a folder");
  EXPECT_FALSE(Storage.mkdir("/.crosspoint"));
  EXPECT_FALSE(Storage.mkdir("/.crosspoint/epub_7"));
  EXPECT_EQ(contents("/.crosspoint"), "not a folder");
  ASSERT_TRUE(vol_.remove("/.crosspoint"));

  put("/.crosspoint2", "");
  EXPECT_FALSE(Storage.mkdir("/.crosspoint2"));
  EXPECT_FALSE(Storage.mkdir("/.crosspoint2/epub_7"));
  EXPECT_EQ(contents("/.crosspoint2"), "");

  makeBookFolders(1);
  put("/.crosspoint/epub_7", "not a folder");
  EXPECT_FALSE(Storage.mkdir("/.crosspoint/epub_7"));
  EXPECT_FALSE(Storage.ensureDirectoryExists("/.crosspoint/epub_7"));
  EXPECT_EQ(contents("/.crosspoint/epub_7"), "not a folder");

  put("/Books", "");
  EXPECT_FALSE(Storage.mkdir("/Books"));
  EXPECT_FALSE(Storage.mkdir("/Books/Series"));
  EXPECT_FALSE(Storage.ensureDirectoryExists("/Books"));
  EXPECT_EQ(contents("/Books"), "");

  EXPECT_FALSE(Storage.mkdir(bookFolder(0).c_str())) << "it is there already";
  EXPECT_TRUE(Storage.ensureDirectoryExists(bookFolder(0).c_str()));
}

// A card that gives an error for a name has not shown that the file is empty.
TEST_P(HeldFolderTest, AFileWithSomethingInItStaysThroughARefusedRead) {
  makeBookFolders(40);
  const char* kFile = "/.crosspoint/epub_7";
  put(kFile, "not a folder");
  size_t refused = 0;
  for (size_t read = 0;; ++read) {
    SCOPED_TRACE("read " + std::to_string(read));
    ASSERT_TRUE(vol_.begin(&card_));  // nothing in SdFat's cache
    card_.failRead = card_.reads() + read;
    EXPECT_FALSE(Storage.mkdir("/.crosspoint/epub_7/spines"));
    EXPECT_FALSE(Storage.ensureDirectoryExists(kFile));
    const bool reached = card_.reads() > card_.failRead;
    card_.failRead = SIZE_MAX;
    ASSERT_EQ(contents(kFile), "not a folder");
    if (!reached) break;
    ++refused;
  }
  EXPECT_GT(refused, 5u);
}

// load() makes the book's folder and writes its caches into it at once. Made from the root, the folder is the last of
// /.crosspoint's entries, and found again from there it cost a walk of all of them.
TEST_P(HeldFolderTest, AFolderMadeIsHeld) {
  makeBookFolders(200);
  const std::string folder = "/.crosspoint/epub_42";
  ASSERT_TRUE(Storage.mkdir(folder.c_str()));
  const size_t walk = readsOf([&] { EXPECT_TRUE(vol_.exists(folder.c_str())); });

  const size_t reads = readsOf([&] {
    EXPECT_TRUE(Storage.exists(folder.c_str()));
    write((folder + "/book.bin").c_str(), "made");
  });

  EXPECT_GT(walk, 30u) << "too few book folders to tell a walk of /.crosspoint";
  EXPECT_LE(reads, 4u) << "a walk of /.crosspoint reads " << walk;
  EXPECT_EQ(contents((folder + "/book.bin").c_str()), "made");
  EXPECT_FALSE(Storage.mkdir(folder.c_str())) << "it is there already";
}

// BookCache moves a replaced book's layout to kSetAsideFolder and deletes it from there file by file. In a folder that
// is not held each file cost a walk of /.crosspoint: 50 ms on the X3 instead of 20.
TEST_P(HeldFolderTest, AFileSetAsideIsRemovedWithoutAWalk) {
  makeBookFolders(200);
  ASSERT_TRUE(Storage.mkdir(in(1, "spines/0").c_str()));
  for (int i = 0; i < 10; ++i) write(in(1, "spines/0/" + std::to_string(i) + ".bin").c_str(), "section");
  const std::string setAside = std::string("/.crosspoint/") + BookCache::kSetAsideFolder;
  ASSERT_TRUE(Storage.mkdir(setAside.c_str()));
  ASSERT_TRUE(Storage.rename(in(1, "spines").c_str(), (setAside + "/epub_1.spines").c_str()));
  const size_t walk = readsOf([&] { EXPECT_TRUE(vol_.exists(setAside.c_str())); });
  ASSERT_TRUE(Storage.remove((setAside + "/epub_1.spines/0/0.bin").c_str()));

  const size_t reads = readsOf([&] {
    for (int i = 1; i < 10; ++i) {
      EXPECT_TRUE(Storage.remove((setAside + "/epub_1.spines/0/" + std::to_string(i) + ".bin").c_str()));
    }
  });

  EXPECT_GT(walk, 30u) << "too few book folders to tell a walk of /.crosspoint";
  EXPECT_LT(reads, 2 * walk) << "for 9 files; a walk of /.crosspoint reads " << walk;
}

// The held folder goes with its folder. Kept, its handle would find files in the clusters the folder left, and an open
// for writing would make one there with no folder on the card to hold it.
TEST_P(HeldFolderTest, ARemovedFolderIsNotUsedAgain) {
  makeBookFolders(3);
  ASSERT_TRUE(Storage.mkdir(in(1, "spines/0").c_str()));
  write(in(1, "spines/0/html_1.bin").c_str(), "section");
  write(in(1, "progress.bin").c_str(), "old");
  ASSERT_TRUE(Storage.removeDir(bookFolder(1).c_str()));
  ASSERT_FALSE(vol_.exists(bookFolder(1).c_str()));

  EXPECT_FALSE(Storage.exists(in(1, "progress.bin").c_str()));
  EXPECT_FALSE(Storage.open(in(1, "bookmarks.bin").c_str(), O_RDWR | O_CREAT));
  ASSERT_TRUE(Storage.mkdir(bookFolder(1).c_str()));
  write(in(1, "progress.bin").c_str(), "new");
  EXPECT_EQ(contents(in(1, "progress.bin").c_str()), "new");
  EXPECT_EQ(contents(in(1, "bookmarks.bin").c_str()), "<none>");
}

TEST_P(HeldFolderTest, AnEmptiedFolderRemovedByRmdirIsNotUsedAgain) {
  makeBookFolders(3);
  write(in(1, "progress.bin").c_str(), "old");
  ASSERT_TRUE(Storage.remove(in(1, "progress.bin").c_str()));
  ASSERT_TRUE(Storage.rmdir(bookFolder(1).c_str()));

  EXPECT_FALSE(Storage.open(in(1, "progress.bin").c_str(), O_RDWR | O_CREAT));
  EXPECT_FALSE(vol_.exists(bookFolder(1).c_str()));
}

TEST_P(HeldFolderTest, ARenamedFolderIsFoundUnderItsNewNameOnly) {
  makeBookFolders(2);
  write(in(0, "book.bin").c_str(), "zero");
  ASSERT_TRUE(Storage.rename(bookFolder(0).c_str(), "/.crosspoint/epub_7"));

  EXPECT_FALSE(Storage.exists(in(0, "book.bin").c_str()));
  EXPECT_FALSE(Storage.open(in(0, "progress.bin").c_str(), O_RDWR | O_CREAT));
  EXPECT_EQ(read("/.crosspoint/epub_7/book.bin"), "zero");
  EXPECT_EQ(contents("/.crosspoint/epub_7/progress.bin"), "<none>");
}

// FAT names are the same in any letter case.
TEST_P(HeldFolderTest, AFolderRenamedInOtherLettersIsLetGo) {
  makeBookFolders(2);
  write(in(0, "book.bin").c_str(), "zero");
  ASSERT_TRUE(Storage.rename("/.CROSSPOINT/EPUB_1000000000", "/.crosspoint/epub_7"));

  EXPECT_FALSE(Storage.exists(in(0, "book.bin").c_str()));
  EXPECT_EQ(read("/.crosspoint/epub_7/book.bin"), "zero");
}

TEST_P(HeldFolderTest, AFolderMovedWithItsParentIsLetGo) {
  makeBookFolders(1);
  write(in(0, "book.bin").c_str(), "zero");
  ASSERT_TRUE(Storage.rename("/.crosspoint", "/.crosspoint-old"));

  EXPECT_FALSE(Storage.exists(in(0, "book.bin").c_str()));
  EXPECT_FALSE(Storage.open(in(0, "progress.bin").c_str(), O_RDWR | O_CREAT));
  EXPECT_EQ(contents("/.crosspoint-old/epub_1000000000/book.bin"), "zero");
  EXPECT_EQ(contents("/.crosspoint-old/epub_1000000000/progress.bin"), "<none>");
}

TEST_P(HeldFolderTest, AFolderRenamedThroughItsHandleIsLetGo) {
  makeBookFolders(1);
  write(in(0, "book.bin").c_str(), "zero");
  {
    HalFile folder = Storage.open(bookFolder(0).c_str());
    ASSERT_TRUE(folder);
    ASSERT_TRUE(folder.isDirectory());
    ASSERT_TRUE(folder.rename("/.crosspoint/epub_7"));
  }

  EXPECT_FALSE(Storage.exists(in(0, "book.bin").c_str()));
  EXPECT_EQ(read("/.crosspoint/epub_7/book.bin"), "zero");
}

// What the held folder must never be grown behind: an exFAT handle keeps its folder's length, and the first write
// through a handle that missed a cluster added from the root cuts that cluster off, with the names in it. Here the
// files come from a folder outside /.crosspoint, so the book folder stays held while the renames go from the root.
TEST_P(HeldFolderTest, AFolderGrownFromTheRootIsLetGo) {
  makeBookFolders(1);
  write(in(0, "progress.bin").c_str(), "page");  // holds bookFolder(0)
  ASSERT_TRUE(vol_.mkdir("/inbox"));
  // Three entries each on exFAT: more than a 128 KB cluster holds.
  const int moved = static_cast<int>(vol_.bytesPerCluster() / 32 / 3 + 40);
  const auto name = [](const char* stem, const int i) { return std::string(stem) + std::to_string(i) + ".bin"; };
  for (int i = 0; i < moved; ++i) put(("/inbox/" + name("m", i)).c_str(), std::to_string(i));
  for (int i = 0; i < moved; ++i) {
    ASSERT_TRUE(Storage.rename(("/inbox/" + name("m", i)).c_str(), in(0, name("m", i)).c_str())) << i;
  }
  for (int i = 0; i < 40; ++i) write(in(0, name("w", i)).c_str(), std::to_string(i));

  Storage.prepareForSleep();
  FsFile folder = vol_.open(bookFolder(0).c_str(), O_RDONLY);
  ASSERT_TRUE(folder);
  int listed = 0;
  for (FsFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) ++listed;
  EXPECT_EQ(listed, 1 + moved + 40);
  for (int i = 0; i < moved; ++i) ASSERT_EQ(contents(in(0, name("m", i)).c_str()), std::to_string(i)) << i;
  for (int i = 0; i < 40; ++i) ASSERT_EQ(contents(in(0, name("w", i)).c_str()), std::to_string(i)) << i;
}

INSTANTIATE_TEST_SUITE_P(Formats, HeldFolderTest,
                         testing::Values(CardFormat::Fat, CardFormat::Fat32, CardFormat::ExFat),
                         [](const testing::TestParamInfo<CardFormat>& info) {
                           return info.param == CardFormat::Fat     ? std::string("Fat")
                                  : info.param == CardFormat::Fat32 ? std::string("Fat32")
                                                                    : std::string("ExFat");
                         });

// The power goes in the middle of a folder's rename, and the folder is there by both names. The user takes one for a
// copy and deletes it, or the firmware clears it away: that must not empty the folder that the other name still shows.
class TwoNamesTest : public HeldFolderTest {
 protected:
  static constexpr const char* kFiles[] = {"one.epub", "two.epub", "sub/three.epub"};

  void makeFolder(const std::string& folder) {
    ASSERT_TRUE(Storage.mkdir((folder + "/sub").c_str()));
    for (const char* file : kFiles) write((folder + "/" + file).c_str(), std::string(3000, file[0]));
  }
  void folderIsWhole(const std::string& folder) {
    for (const char* file : kFiles) {
      EXPECT_TRUE(contents((folder + "/" + file).c_str()) == std::string(3000, file[0])) << folder << "/" << file;
    }
  }

  // On FAT the two names are written at once where they share a sector: this puts one between them.
  void fillASector(const std::string& folder) {
    for (int i = 0; i < 16; ++i) write((folder + "/filler " + std::to_string(i) + ".txt").c_str(), "f");
  }

  // Renames `from`, and calls `act` on the card of each cut that left it by both names. The folder it answers with is
  // whole then, and after another file was written.
  void cutRename(const std::string& from, const std::string& to, const std::function<std::string()>& act) {
    Storage.prepareForSleep();  // no handle held open
    RamCard cut = card_;
    card_.writeLog.clear();
    card_.logWrites = true;
    ASSERT_TRUE(Storage.rename(from.c_str(), to.c_str()));
    Storage.prepareForSleep();
    const auto writes = std::move(card_.writeLog);
    int byBothNames = 0;
    for (const auto& [sector, bytes] : writes) {
      cut.writeSector(sector, bytes.data());
      card_ = cut;
      ASSERT_TRUE(vol_.begin(&card_));
      if (!vol_.exists(from.c_str()) || !vol_.exists(to.c_str())) continue;
      ++byBothNames;
      const std::string stays = act();
      write("/written next.bin", std::string(9000, 'n'));
      folderIsWhole(stays);
      Storage.prepareForSleep();
      if (HasFailure()) return;
    }
    EXPECT_GT(byBothNames, 0);
  }

  struct Fault {
    const char* what;
    bool reads;
    size_t count;
  };
  static constexpr Fault kFaults[] = {{"a read", true, 1},   {"two reads", true, 2},   {"the reads", true, 1000000},
                                      {"a write", false, 1}, {"two writes", false, 2}, {"the writes", false, 1000000}};
  // Runs `act` while the card refuses `count` accesses from number `access` on. Whether it came that far.
  bool refusing(const bool reads, const size_t access, const size_t count, const std::function<void()>& act) {
    (reads ? card_.failRead : card_.failWrite) = (reads ? card_.reads() : card_.writes()) + access;
    card_.failCount = count;
    act();
    const bool reached = reads ? card_.reads() > card_.failRead : card_.writes() > card_.failWrite;
    card_.failRead = card_.failWrite = SIZE_MAX;
    card_.failCount = 1;
    return reached;
  }

  // As the web File Manager deletes a folder, a slice for each request, and the reader's own browser in one go.
  static bool deleteFolder(const std::string& path, const bool inSlices) {
    FolderWalk::Removal removal;
    int slices = 0;
    do {
      removal = FolderWalk::removeTree(
          path, [](const std::string&, void* sliced) { return sliced == nullptr; },
          inSlices ? reinterpret_cast<void*>(1) : nullptr);
    } while (removal == FolderWalk::Removal::More && ++slices < 100);
    return removal == FolderWalk::Removal::Done;
  }
};

TEST_P(TwoNamesTest, DeletingOneKeepsTheBooksUnderTheOther) {
  ASSERT_TRUE(Storage.mkdir("/books"));
  makeFolder("/books/Novels");
  fillASector("/books");
  for (const bool oldGoes : {true, false}) {
    for (const bool inSlices : {true, false}) {
      const RamCard before = card_;
      const std::string goes = oldGoes ? "/books/Novels" : "/books/Novels 2";
      const std::string stays = oldGoes ? "/books/Novels 2" : "/books/Novels";
      cutRename("/books/Novels", "/books/Novels 2", [&] {
        EXPECT_TRUE(deleteFolder(goes, inSlices));
        EXPECT_FALSE(vol_.exists(goes.c_str()));
        return stays;
      });
      card_ = before;
      ASSERT_TRUE(vol_.begin(&card_));
    }
  }
}

// Moved from one folder into another, and then the whole folder that it came from is deleted.
TEST_P(TwoNamesTest, DeletingTheFolderAroundItKeepsTheBooksWhereTheyWent) {
  ASSERT_TRUE(Storage.mkdir("/read"));
  ASSERT_TRUE(Storage.mkdir("/unread"));
  makeFolder("/unread/Novels");
  write("/unread/another.epub", "another");
  for (const bool byWalk : {true, false}) {
    const RamCard before = card_;
    cutRename("/unread/Novels", "/read/Novels", [&] {
      EXPECT_TRUE(byWalk ? deleteFolder("/unread", false) : Storage.removeDir("/unread"));
      EXPECT_FALSE(vol_.exists("/unread"));
      return "/read/Novels";
    });
    card_ = before;
    ASSERT_TRUE(vol_.begin(&card_));
  }
}

// BookRelocation::bookMoved() clears what is under the new name before it moves the cache folder there: after a cut
// that is the folder itself, with the place and the bookmarks. The user renames the book again.
TEST_P(TwoNamesTest, ABooksFolderIsMovedOverItsOwnSecondName) {
  makeBookFolders(1);
  makeFolder(bookFolder(0));
  fillASector("/.crosspoint");
  cutRename(bookFolder(0), bookFolder(1), [&] {
    EXPECT_TRUE(Storage.removeDir(bookFolder(1).c_str()));
    EXPECT_TRUE(Storage.rename(bookFolder(0).c_str(), bookFolder(1).c_str()));
    EXPECT_FALSE(vol_.exists(bookFolder(0).c_str()));
    return bookFolder(1);
  });
}

// A folder set aside to be deleted later is a renamed one, too.
TEST_P(TwoNamesTest, SweepingWhatWasSetAsideKeepsTheFolderThatStayed) {
  makeBookFolders(1);
  makeFolder(bookFolder(0));
  const std::string setAside = std::string("/.crosspoint/") + BookCache::kSetAsideFolder;
  ASSERT_TRUE(Storage.mkdir(setAside.c_str()));
  cutRename(bookFolder(0), setAside + "/epub_1", [&] {
    EXPECT_EQ(BookCache::sweepSetAside("/.crosspoint", 60000), BookCache::Sweep::Done);
    EXPECT_FALSE(vol_.exists((setAside + "/epub_1").c_str()));
    return bookFolder(0);
  });
}

// The card refuses a read or a write, two in a row or all from one on, while one of the names is removed. What failed
// says nothing about what is in the folder: emptied then, file by file, it was empty under the name that stays, too.
TEST_P(TwoNamesTest, ACardErrorDoesNotEmptyTheFolderThatStays) {
  const std::string setAside = std::string("/.crosspoint/") + BookCache::kSetAsideFolder;
  const std::string goes = setAside + "/epub_1";
  const std::vector<std::pair<const char*, std::function<bool()>>> ways = {
      {"removeDir", [&] { return Storage.removeDir(goes.c_str()); }},
      {"removeDir of the folder around it", [&] { return Storage.removeDir(setAside.c_str()); }},
      {"the web File Manager", [&] { return deleteFolder(goes, true); }},
      {"the reader's browser", [&] { return deleteFolder(goes, false); }},
      {"the sweep", [] { return BookCache::sweepSetAside("/.crosspoint", 60000) == BookCache::Sweep::Done; }}};
  makeBookFolders(1);
  makeFolder(bookFolder(0));
  ASSERT_TRUE(Storage.mkdir(setAside.c_str()));
  size_t refused = 0;
  // The entries of the name that goes, in one sector or over two.
  for (int filesBefore = 0; filesBefore < 6; ++filesBefore) {
    const RamCard before = card_;
    cutRename(bookFolder(0), goes, [&] {
      Storage.prepareForSleep();
      const RamCard both = card_;
      for (const auto& [name, remove] : ways) {
        for (const auto& [what, reads, count] : kFaults) {
          for (size_t access = 0;; ++access) {
            SCOPED_TRACE(std::to_string(filesBefore) + " files before it, " + name + ", " + what +
                         " refused from number " + std::to_string(access) + " on");
            card_ = both;
            EXPECT_TRUE(vol_.begin(&card_));
            const bool reached = refusing(reads, access, count, [&, &remove = remove] {
              if (remove()) EXPECT_FALSE(vol_.exists(goes.c_str()));
            });
            folderIsWhole(bookFolder(0));
            // Asked again, the card gives what it did not give before.
            EXPECT_TRUE(!vol_.exists(goes.c_str()) || remove());
            EXPECT_FALSE(vol_.exists(goes.c_str()));
            folderIsWhole(bookFolder(0));
            Storage.prepareForSleep();
            if (HasFailure()) return bookFolder(0);
            if (!reached) break;
            ++refused;
          }
        }
      }
      return bookFolder(0);
    });
    card_ = before;
    ASSERT_TRUE(vol_.begin(&card_));
    if (HasFailure()) return;
    write((setAside + "/" + std::to_string(filesBefore) + ".bin").c_str(), "before it");
  }
  EXPECT_GT(refused, 1000u);
}

// The longest names a card has are 255 characters, three bytes each in UTF-8 for these.
TEST_P(TwoNamesTest, AFolderGoesWithTheLongestNamesInIt) {
  std::string longest;
  for (int i = 0; i < 250; ++i) longest += "\xE6\x9C\xAC";
  ASSERT_TRUE(Storage.mkdir(("/shelf/" + longest).c_str()));
  write(("/shelf/" + longest + "/" + longest + ".txt").c_str(), "text");
  write("/shelf/after it.txt", "text");
  EXPECT_TRUE(Storage.removeDir("/shelf"));
  EXPECT_FALSE(vol_.exists("/shelf"));
}

// Any other folder has its files to lose: refused a read or a write, its removal is done or can be asked for again.
TEST_P(TwoNamesTest, AFolderWithOneNameIsRemovedAllTheSame) {
  const std::string folder = "/.crosspoint/library";
  const std::vector<std::pair<const char*, std::function<bool()>>> ways = {
      {"removeDir", [&] { return Storage.removeDir(folder.c_str()); }},
      {"the reader's browser", [&] { return deleteFolder(folder, false); }}};
  makeBookFolders(1);
  makeFolder(bookFolder(0));
  makeFolder(folder);
  Storage.prepareForSleep();
  const RamCard before = card_;
  for (const auto& [name, remove] : ways) {
    for (const auto& [what, reads, count] : kFaults) {
      for (size_t access = 0;; ++access) {
        SCOPED_TRACE(std::string(name) + ", " + what + " refused from number " + std::to_string(access) + " on");
        card_ = before;
        ASSERT_TRUE(vol_.begin(&card_));
        bool removed = false;
        const bool reached = refusing(reads, access, count, [&, &remove = remove] { removed = remove(); });
        EXPECT_TRUE(reached || removed);
        if (removed) EXPECT_FALSE(vol_.exists(folder.c_str()));
        EXPECT_TRUE(!vol_.exists(folder.c_str()) || remove());
        EXPECT_FALSE(vol_.exists(folder.c_str()));
        write("/written next.bin", std::string(9000, 'n'));
        folderIsWhole(bookFolder(0));
        Storage.prepareForSleep();
        if (HasFailure()) return;
        if (!reached) break;
      }
    }
  }
}

INSTANTIATE_TEST_SUITE_P(Formats, TwoNamesTest, testing::Values(CardFormat::Fat, CardFormat::Fat32, CardFormat::ExFat),
                         [](const auto& info) {
                           return info.param == CardFormat::Fat     ? "Fat"
                                  : info.param == CardFormat::Fat32 ? "Fat32"
                                                                    : "ExFat";
                         });

// --- A small file rewritten in place (RecordFile) --------------------------------------------------------------------

std::string record(const char fill, const size_t size) { return std::string(size, fill); }
bool writeRecord(const char* path, const std::string& bytes) {
  return RecordFile::write("TEST", path, reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
}

class RecordFileTest : public HeldFolderTest {
 protected:
  // The file at kPath on `card`, mounted anew as after a reset; "<none>" when there is none.
  static std::string afterReset(RamCard card) {
    FsVolume vol;
    if (!vol.begin(&card)) return "<no volume>";
    FsFile file = vol.open(kPath, O_RDONLY);
    if (!file) return "<none>";
    std::string text(static_cast<size_t>(file.fileSize()), '\0');
    EXPECT_EQ(file.read(text.data(), text.size()), static_cast<int>(text.size()));
    file.close();
    return text;
  }

  // Saves `before`, then `after`, and cuts the power after each sector the second save writes: what the card holds
  // is always one of the two, whole or cut to the length of the other.
  void saveSurvivesACut(const std::string& before, const std::string& after) {
    ASSERT_TRUE(writeRecord(kPath, before));
    RamCard card = card_;
    card_.writeLog.clear();
    card_.logWrites = true;
    const size_t readsBefore = card_.reads();
    ASSERT_TRUE(writeRecord(kPath, after));
    card_.logWrites = false;
    printf("save of %zu bytes over %zu: %zu sectors written, %zu read\n", after.size(), before.size(),
           card_.writeLog.size(), card_.reads() - readsBefore);
    EXPECT_EQ(read(kPath), after);

    const size_t least = std::min(before.size(), after.size());
    for (size_t cut = 0; cut <= card_.writeLog.size(); ++cut) {
      if (cut > 0) card.writeSector(card_.writeLog[cut - 1].first, card_.writeLog[cut - 1].second.data());
      const std::string held = afterReset(card);
      EXPECT_TRUE(held.size() >= least &&
                  (held == before.substr(0, held.size()) || held == after.substr(0, held.size())))
          << "cut after " << cut << " of " << card_.writeLog.size() << " sectors: " << held.size() << " bytes, \""
          << held << '"';
    }
    EXPECT_EQ(afterReset(card), after);
  }

  static constexpr const char* kPath = "/.crosspoint/epub_1000000000/progress.bin";
};

// What the reader saves at each page: progress.bin's 7 bytes, and its longer record as a book is closed.
TEST_P(RecordFileTest, ASaveOfTheSameSizeSurvivesACut) {
  makeBookFolders(1);
  saveSurvivesACut(record('a', 7), record('b', 7));
}

TEST_P(RecordFileTest, ALongerSaveSurvivesACut) {
  makeBookFolders(1);
  saveSurvivesACut(record('a', 7), record('b', 33));
}

TEST_P(RecordFileTest, AShorterSaveSurvivesACutAndLeavesNoTail) {
  makeBookFolders(1);
  saveSurvivesACut(record('a', 33), record('b', 7));
}

TEST_P(RecordFileTest, TheFirstSaveMakesTheFile) {
  makeBookFolders(1);
  ASSERT_TRUE(writeRecord(kPath, record('a', 7)));
  EXPECT_EQ(read(kPath), record('a', 7));
}

TEST_P(RecordFileTest, ASaveThatCannotOpenItsFileFailsAndKeepsTheOld) {
  makeBookFolders(1);
  EXPECT_FALSE(writeRecord("/.crosspoint/epub_9/progress.bin", record('a', 7))) << "its folder is not there";
  ASSERT_TRUE(writeRecord(kPath, record('a', 7)));
  refuseNothrowNew = true;
  EXPECT_FALSE(writeRecord(kPath, record('b', 7)));
  refuseNothrowNew = false;
  EXPECT_EQ(read(kPath), record('a', 7));
}

// What a read says of a record: read, never made, empty, or there and out of reach.
TEST_P(RecordFileTest, AReadTellsAMissingRecordFromACardError) {
  makeBookFolders(1);
  write("/other.txt", "elsewhere");
  uint8_t bytes[8] = {};
  size_t size = 9;
  EXPECT_EQ(RecordFile::read("TEST", kPath, bytes, sizeof(bytes), size), RecordFile::Read::None);
  EXPECT_EQ(size, 0u);
  write(kPath, "");
  EXPECT_EQ(RecordFile::read("TEST", kPath, bytes, sizeof(bytes), size), RecordFile::Read::None);
  ASSERT_TRUE(writeRecord(kPath, "1234567"));
  EXPECT_EQ(RecordFile::read("TEST", kPath, bytes, sizeof(bytes), size), RecordFile::Read::Whole);
  EXPECT_EQ(std::string(reinterpret_cast<char*>(bytes), size), "1234567");
  EXPECT_EQ(RecordFile::read("TEST", kPath, bytes, 4, size), RecordFile::Read::Whole)
      << "no more than there is room for";
  EXPECT_EQ(size, 4u);

  EXPECT_EQ(contents("/other.txt"), "elsewhere");
  card_.failReads = true;
  EXPECT_EQ(RecordFile::read("TEST", kPath, bytes, sizeof(bytes), size), RecordFile::Read::Unread);
  EXPECT_EQ(size, 0u);
  card_.failReads = false;
  EXPECT_EQ(RecordFile::read("TEST", kPath, bytes, sizeof(bytes), size), RecordFile::Read::Whole);
}

// A book opened while its place could not be read (UnreadPlace): the place is kept, and found by the next save.
TEST_P(RecordFileTest, APlaceThatCouldNotBeReadIsNotSavedOver) {
  makeBookFolders(1);
  write("/other.txt", "elsewhere");
  ASSERT_TRUE(writeRecord(kPath, "1234567"));
  uint8_t bytes[8] = {};
  size_t size = 0;
  UnreadPlace place;
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::Write) << "nothing waits";
  place.begin();
  EXPECT_EQ(contents("/other.txt"), "elsewhere");
  card_.failReads = true;
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::PutOff);
  card_.failReads = false;
  EXPECT_TRUE(place.waiting());
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::GoBack);
  EXPECT_EQ(std::string(reinterpret_cast<char*>(bytes), size), "1234567");
  EXPECT_FALSE(place.waiting());
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::Write);
  EXPECT_EQ(read(kPath), "1234567");
}

// Not there after all, or gone to a place that was asked for: saved as ever.
TEST_P(RecordFileTest, WithoutAPlaceToKeepTheSaveGoesOn) {
  makeBookFolders(1);
  uint8_t bytes[8] = {};
  size_t size = 0;
  UnreadPlace place;
  place.begin();
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::Lost);
  EXPECT_FALSE(place.waiting());
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::Write) << "said once";
  ASSERT_TRUE(writeRecord(kPath, "1234567"));
  place.begin();
  place.settle();
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::Write);
}

// A record that can never be read again: read on for ten pages, the place is where the reader is, and the old file goes
// aside. Only its own sector is bad here, so the folder can still be changed.
TEST_P(RecordFileTest, APlaceThatCanNeverBeReadIsGivenUp) {
  makeBookFolders(1);
  ASSERT_TRUE(writeRecord(kPath, "1234567"));
  card_.badSector = card_.sectorHolding("1234567");
  ASSERT_NE(card_.badSector, RamCard::kNone);
  write("/other.txt", "elsewhere");
  uint8_t bytes[8] = {};
  size_t size = 0;
  UnreadPlace place;
  place.begin();
  for (int save = 1; save < UnreadPlace::kPatience; ++save) {
    ASSERT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::PutOff) << save;
  }
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::Lost);
  EXPECT_FALSE(place.waiting());
  EXPECT_TRUE(Storage.exists((std::string(kPath) + ".unread").c_str()));
  ASSERT_TRUE(writeRecord(kPath, "7654321"));
  EXPECT_EQ(read(kPath), "7654321");
}

// The record can be read, and what goes with it cannot (the index of a text from an old reader): asked for again at
// each save, and not for ever.
TEST_P(RecordFileTest, ARecordThatLeadsNowhereIsGivenUpToo) {
  makeBookFolders(1);
  ASSERT_TRUE(writeRecord(kPath, "1234567"));
  uint8_t bytes[8] = {};
  size_t size = 0;
  UnreadPlace place;
  place.begin();
  for (int save = 1; save <= UnreadPlace::kPatience; ++save) {
    ASSERT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::GoBack) << save;
    place.again();
    ASSERT_TRUE(place.waiting());
  }
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::Lost);
  EXPECT_FALSE(place.waiting());
  EXPECT_EQ(read((std::string(kPath) + ".unread").c_str()), "1234567");
}

// A chapter picked from the contents list: the place is that one, read or not. A record that still cannot be read goes
// aside at once, as the save could not go over it.
TEST_P(RecordFileTest, APlaceThatWasAskedForIsSavedOverAnUnreadOne) {
  makeBookFolders(1);
  ASSERT_TRUE(writeRecord(kPath, "1234567"));
  uint8_t bytes[8] = {};
  size_t size = 0;
  UnreadPlace place;
  place.begin();
  place.settle();
  EXPECT_FALSE(place.waiting());
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::Write);
  EXPECT_FALSE(Storage.exists((std::string(kPath) + ".unread").c_str()));

  card_.badSector = card_.sectorHolding("1234567");
  ASSERT_NE(card_.badSector, RamCard::kNone);
  write("/other.txt", "elsewhere");
  place.begin();
  place.settle();
  // Not Lost: it is where the reader went, back too, and a sync has to know it from the start of a book.
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::Write);
  EXPECT_TRUE(Storage.exists((std::string(kPath) + ".unread").c_str()));
  // Nor where there is no record after all.
  place.begin();
  place.settle();
  EXPECT_EQ(place.beforeSave("TEST", kPath, bytes, sizeof(bytes), size), UnreadPlace::Save::Write);
  ASSERT_TRUE(writeRecord(kPath, "7654321"));
  EXPECT_EQ(read(kPath), "7654321");
}

// Each file put aside keeps its name; the fourth is one too many. A card that cannot say which are there changes none.
TEST_P(RecordFileTest, FilesPutAsideDoNotReplaceEachOther) {
  makeBookFolders(1);
  for (const char* const bytes : {"first", "second", "third", "fourth"}) {
    ASSERT_TRUE(writeRecord(kPath, bytes));
    EXPECT_TRUE(RecordFile::setAside("TEST", kPath));
    EXPECT_FALSE(Storage.exists(kPath));
  }
  EXPECT_EQ(read((std::string(kPath) + ".unread").c_str()), "first");
  EXPECT_EQ(read((std::string(kPath) + ".unread2").c_str()), "second");
  EXPECT_EQ(read((std::string(kPath) + ".unread3").c_str()), "third");
  ASSERT_TRUE(writeRecord(kPath, "fifth"));
  write("/other.txt", "elsewhere");  // the folder's sector is not the one in the cache
  EXPECT_EQ(contents("/other.txt"), "elsewhere");
  card_.failReads = true;
  EXPECT_FALSE(RecordFile::setAside("TEST", kPath));
  card_.failReads = false;
  EXPECT_EQ(read(kPath), "fifth");
}

INSTANTIATE_TEST_SUITE_P(Formats, RecordFileTest, testing::Values(CardFormat::Fat, CardFormat::ExFat),
                         [](const auto& info) { return info.param == CardFormat::Fat ? "Fat" : "ExFat"; });

// The same in a protected book's folder: the cipher's header stays out of the lengths.
TEST_F(CacheCipherStorageTest, ARecordRewrittenInPlaceIsStillEnciphered) {
  constexpr const char* path = "/.crosspoint/epub_7/progress.bin";
  for (const size_t size : {33u, 7u, 21u}) {
    const std::string bytes = record(static_cast<char>('a' + size % 26), size);
    ASSERT_TRUE(writeRecord(path, bytes));
    EXPECT_EQ(read(path), bytes);
    const std::string onCard = contents(path);
    ASSERT_EQ(onCard.size(), size + cache_cipher::kHeaderBytes);
    EXPECT_NE(onCard.substr(cache_cipher::kHeaderBytes), bytes);
  }
}

}  // namespace
