// A card after the power was cut at any write to it, and after it refused any read or write, on SdFat as the firmware
// builds it (scripts/sdfat_patches/), over an in-memory card.
//
// One operation on one file or folder is recorded write by write. For each point at which the power can go, a card is
// put together from the writes made until then and mounted, as at the next start. Whatever the operation left behind,
// - the folder lists every other file, and each reads right;
// - the file itself is as it was, or as it was to become, or empty where it was being written;
// - the operation can be done again, and files written afterwards take no cluster of a file that is there;
// - the folder can be emptied and removed.
// The same after each read and each write the card can refuse, and then the operation says what it did, too.
#include <FsLib/FsLib.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using Sector = std::array<uint8_t, 512>;
using Image = std::unordered_map<Sector_t, Sector>;  // the sectors that are not all zero

void store(Image& image, const Sector_t sector, const Sector& data) {
  if (std::all_of(data.begin(), data.end(), [](const uint8_t b) { return b == 0; })) {
    image.erase(sector);
  } else {
    image[sector] = data;
  }
}

class RecordingCard final : public FsBlockDeviceInterface {
 public:
  RecordingCard(const Sector_t sectors, Image image) : image(std::move(image)), sectors_(sectors) {}

  Image image;
  bool recording = false;
  std::vector<std::pair<Sector_t, Sector>> writes;
  std::vector<size_t> cuts;  // numbers of writes after which the power may go

  // The reads, or the writes, from number `failFrom` on fail, `failCount` of them.
  enum class Failing : uint8_t { Nothing, Reads, Writes } failing = Failing::Nothing;
  size_t failFrom = 0;
  size_t failCount = 0;
  size_t accesses = 0;  // of the kind that fails

  bool isBusy() override { return false; }
  bool syncDevice() override { return true; }
  Sector_t sectorCount() override { return sectors_; }
  bool readSector(const Sector_t sector, uint8_t* dst) override {
    if (fails(Failing::Reads)) {
      memset(dst, 0xA5, 256);  // half a transfer
      return false;
    }
    const auto it = image.find(sector);
    if (it == image.end()) {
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
  bool writeSector(const Sector_t sector, const uint8_t* src) override { return writeSectors(sector, src, 1); }
  bool writeSectors(const Sector_t sector, const uint8_t* src, const size_t count) override {
    if (fails(Failing::Writes)) return false;
    // In the middle of a write of many sectors too, but not after each of them.
    if (recording && count > 1) cuts.push_back(writes.size() + count / 2);
    for (size_t i = 0; i < count; ++i) {
      Sector data;
      memcpy(data.data(), src + 512 * i, 512);
      store(image, sector + i, data);
      if (recording) writes.emplace_back(sector + i, data);
    }
    if (recording) cuts.push_back(writes.size());
    return true;
  }

 private:
  bool fails(const Failing kind) {
    if (failing != kind) return false;
    const size_t number = accesses++;
    return number >= failFrom && number - failFrom < failCount;
  }

  Sector_t sectors_;
};

enum class CardFormat : uint8_t { Fat16, Fat32, ExFat };
enum class Operation : uint8_t {
  Create,
  CreateShort,
  Append,
  Rewrite,
  Shorten,
  Remove,
  Rename,
  Move,
  MoveFolder,
  MakeFolder,
  RemoveFolder
};

constexpr Operation kOperations[] = {Operation::Create,     Operation::CreateShort, Operation::Append,
                                     Operation::Rewrite,    Operation::Shorten,     Operation::Remove,
                                     Operation::Rename,     Operation::Move,        Operation::MoveFolder,
                                     Operation::MakeFolder, Operation::RemoveFolder};

const char* nameOf(const Operation operation) {
  switch (operation) {
    case Operation::Create:
      return "create a file";
    case Operation::CreateShort:
      return "create a file with a short name";
    case Operation::Append:
      return "append to a file";
    case Operation::Rewrite:
      return "rewrite a file";
    case Operation::Shorten:
      return "shorten a file";
    case Operation::Remove:
      return "remove a file";
    case Operation::Rename:
      return "rename a file";
    case Operation::Move:
      return "move a file to another folder";
    case Operation::MoveFolder:
      return "move a folder to another folder";
    case Operation::MakeFolder:
      return "make a folder";
    case Operation::RemoveFolder:
      return "remove a folder";
  }
  return "";
}

constexpr char kBox[] = "/box";
constexpr char kOther[] = "/other";
constexpr char kObject[] = "/box/the file it is about.bin";
constexpr char kShortObject[] = "/box/OBJECT.BIN";
constexpr char kRenamed[] = "/box/the file by its new name.bin";
constexpr char kMoved[] = "/other/the file it is about.bin";
constexpr char kInObject[] = "/box/the file it is about.bin/in it.bin";
constexpr char kInMoved[] = "/other/the file it is about.bin/in it.bin";
constexpr char kBefore[] = "/box/a file that was there before.bin";
constexpr char kAfter[] = "/box/a file that came after it.bin";
constexpr const char* kNew[] = {"/box/N0.BIN", "/box/a new file with a long name.bin", "/box/N1.BIN", "/box/N2.BIN"};

std::string textOf(const std::string& word, const size_t length) {
  std::string text;
  text.reserve(length + word.size());
  while (text.size() < length) text += word;
  text.resize(length);
  return text;
}

class SdFatPowerCut : public ::testing::TestWithParam<CardFormat> {
 protected:
  // As a start does: SdFat knows nothing but what is on the card.
  struct Mounted {
    RecordingCard card;
    FsVolume vol;
    Mounted(const Sector_t sectors, Image image) : card(sectors, std::move(image)) {
      EXPECT_TRUE(vol.begin(&card));
      longText = vol.bytesPerCluster() + 100;  // two clusters
    }
    size_t longText = 0;

    bool put(const char* path, const std::string& text, const oflag_t flags = O_CREAT | O_TRUNC) {
      FsFile file = vol.open(path, O_RDWR | flags);
      return file && file.write(text.data(), text.size()) == text.size() && file.close();
    }
    std::string get(const char* path) {
      FsFile file = vol.open(path, O_RDONLY);
      if (!file) return "(cannot be opened)";
      std::string text(static_cast<size_t>(file.fileSize()), '\0');
      const int got = file.read(text.data(), text.size());
      return got == static_cast<int>(text.size()) ? text : "(cannot be read)";
    }
    std::string before() const { return textOf("There before. ", 700); }
    std::string after() const { return textOf("Came after it. ", 700); }
    std::string first() const { return textOf("As it was. ", longText); }
    std::string second() const { return textOf("As it is to become. ", longText - 60); }
    std::string shortened() const { return first().substr(0, 600); }
  };

  void SetUp() override {
    constexpr uint64_t MB = 1ull << 20;
    const uint64_t bytes = GetParam() == CardFormat::Fat16   ? 256 * MB
                           : GetParam() == CardFormat::Fat32 ? 4096 * MB
                                                             : 1024 * MB;
    sectors_ = static_cast<Sector_t>(bytes / 512);
    RecordingCard card(sectors_, {});
    uint8_t buffer[512];
    if (GetParam() == CardFormat::ExFat) {
      ExFatFormatter formatter;
      ASSERT_TRUE(formatter.format(&card, buffer, nullptr));
    } else {
      FatFormatter formatter;
      ASSERT_TRUE(formatter.format(&card, buffer, nullptr));
    }
    formatted_ = card.image;
    Mounted mounted(sectors_, formatted_);
    ASSERT_EQ(mounted.vol.fatType(), GetParam() == CardFormat::Fat16   ? 16
                                     : GetParam() == CardFormat::Fat32 ? 32
                                                                       : FAT_TYPE_EXFAT);
  }

  // `padding` short names first: 16 of them move the entries over every place in a sector, so that a name of several
  // entries lies in one sector or in two.
  Image prepare(const Operation operation, const int padding) {
    Mounted m(sectors_, formatted_);
    EXPECT_TRUE(m.vol.mkdir(kBox) && m.vol.mkdir(kOther));
    for (int i = 0; i < padding; ++i) EXPECT_TRUE(m.put(pad(i).c_str(), pad(i)));
    EXPECT_TRUE(m.put(kBefore, m.before()));
    switch (operation) {
      case Operation::Create:
      case Operation::CreateShort:
      case Operation::MakeFolder:
        break;
      case Operation::Append:
      case Operation::Rewrite:
      case Operation::Shorten:
      case Operation::Remove:
      case Operation::Rename:
      case Operation::Move:
        if (padding % 2 == 0) {
          EXPECT_TRUE(m.put(kObject, m.first()));
        } else {
          // In two pieces, with another file between them.
          const size_t cluster = m.longText - 100;
          EXPECT_TRUE(m.put(kObject, m.first().substr(0, cluster)));
          EXPECT_TRUE(m.put("/between.bin", "between"));
          EXPECT_TRUE(m.put(kObject, m.first().substr(cluster), O_AT_END));
        }
        break;
      case Operation::MoveFolder:
        EXPECT_TRUE(m.vol.mkdir(kObject) && m.put(kInObject, m.first()));
        break;
      case Operation::RemoveFolder:
        EXPECT_TRUE(m.vol.mkdir(kObject));
        break;
    }
    EXPECT_TRUE(m.put(kAfter, m.after()));
    m.vol.end();
    return m.card.image;
  }

  static std::string pad(const int i) { return std::string(kBox) + "/PAD" + std::to_string(i) + ".BIN"; }

  static bool run(Mounted& m, const Operation operation) {
    switch (operation) {
      case Operation::Create:
        return m.put(kObject, m.first());
      case Operation::CreateShort:
        return m.put(kShortObject, m.first());
      case Operation::Append:
        return m.put(kObject, m.second(), O_AT_END);
      case Operation::Rewrite:
        return m.put(kObject, m.second());
      case Operation::Shorten: {
        FsFile file = m.vol.open(kObject, O_RDWR);
        return file && file.truncate(m.shortened().size()) && file.close();
      }
      case Operation::Remove:
        return m.vol.remove(kObject);
      case Operation::Rename:
        return m.vol.rename(kObject, kRenamed);
      case Operation::Move:
      case Operation::MoveFolder:
        return m.vol.rename(kObject, kMoved);
      case Operation::MakeFolder:
        return m.vol.mkdir(kObject);
      case Operation::RemoveFolder:
        return m.vol.rmdir(kObject);
    }
    return false;
  }

  static std::vector<std::string> list(Mounted& m, const char* path) {
    std::vector<std::string> names;
    FsFile dir = m.vol.open(path, O_RDONLY);
    EXPECT_TRUE(dir && dir.isDir()) << path;
    FsFile entry;
    char name[128];
    while (entry.openNext(&dir, O_RDONLY)) {
      EXPECT_GT(entry.getName(name, sizeof(name)), 0u) << path;
      names.push_back(std::string(path) + "/" + name);
      entry.close();
    }
    EXPECT_EQ(dir.getError(), 0) << path;
    return names;
  }

  static void othersAreWhole(Mounted& m, const int padding) {
    const std::vector<std::string> names = list(m, kBox);
    const auto listed = [&](const std::string& path) {
      return std::find(names.begin(), names.end(), path) != names.end();
    };
    for (int i = 0; i < padding; ++i) {
      EXPECT_TRUE(listed(pad(i))) << pad(i);
      EXPECT_EQ(m.get(pad(i).c_str()), pad(i));
    }
    EXPECT_TRUE(listed(kBefore));
    EXPECT_TRUE(listed(kAfter));
    EXPECT_TRUE(m.get(kBefore) == m.before()) << "the file from before";
    EXPECT_TRUE(m.get(kAfter) == m.after()) << "the file after it";
  }

  // What the file may be: as it was, as it is to become, or empty while it is written. After a write the card refused
  // (`refused`), also as far as it was written: the writer is told.
  static void objectIsOneOrTheOther(Mounted& m, const Operation operation, const bool refused) {
    const auto there = [&](const char* path) { return m.vol.exists(path); };
    const auto isWritten = [&](const char* path, const std::string& before, const std::string& after) {
      const std::string text = m.get(path);
      if (text == before || text == after) return true;
      return refused && text.size() < after.size() && after.compare(0, text.size(), text) == 0;
    };
    switch (operation) {
      case Operation::Create:
        EXPECT_TRUE(!there(kObject) || isWritten(kObject, "", m.first()));
        break;
      case Operation::CreateShort:
        EXPECT_TRUE(!there(kShortObject) || isWritten(kShortObject, "", m.first()));
        break;
      case Operation::Append:
        EXPECT_TRUE(isWritten(kObject, m.first(), m.first() + m.second()));
        EXPECT_GE(m.get(kObject).size(), m.first().size());
        break;
      case Operation::Rewrite:
        EXPECT_TRUE(isWritten(kObject, m.first(), m.second()) || m.get(kObject).empty());
        break;
      case Operation::Shorten:
        EXPECT_TRUE(isWritten(kObject, m.first(), m.shortened()));
        EXPECT_GE(m.get(kObject).size(), m.shortened().size());
        break;
      case Operation::Remove:
        EXPECT_TRUE(!there(kObject) || m.get(kObject) == m.first());
        break;
      case Operation::Rename:
      case Operation::Move: {
        const char* target = operation == Operation::Rename ? kRenamed : kMoved;
        EXPECT_TRUE(there(kObject) || there(target)) << "by neither name";
        EXPECT_TRUE(!there(kObject) || m.get(kObject) == m.first()) << "by its old name";
        EXPECT_TRUE(!there(target) || m.get(target) == m.first()) << "by its new name";
        break;
      }
      case Operation::MoveFolder:
        EXPECT_TRUE(there(kObject) || there(kMoved)) << "by neither name";
        EXPECT_TRUE(!there(kObject) || m.get(kInObject) == m.first()) << "in it by its old name";
        EXPECT_TRUE(!there(kMoved) || m.get(kInMoved) == m.first()) << "in it by its new name";
        break;
      case Operation::MakeFolder:
      case Operation::RemoveFolder:
        break;
    }
  }

  // Takes every cluster that is free, the last one with a file of its own.
  static bool fill(Mounted& m) {
    FsFile big = m.vol.open("/big.bin", O_RDWR | O_CREAT);
    const uint64_t length = static_cast<uint64_t>(m.vol.freeClusterCount() - 1) * m.vol.bytesPerCluster();
    return big.preAllocate(length) && big.close() && m.put("/last.bin", "the last cluster") &&
           m.vol.freeClusterCount() == 0;
  }

  static bool isFolder(Mounted& m, const char* path) {
    FsFile entry = m.vol.open(path, O_RDONLY);
    return entry && entry.isDir();
  }

  // Whether the operation has been done, by what is on the card.
  static bool isDone(Mounted& m, const Operation operation) {
    const auto there = [&](const char* path) { return m.vol.exists(path); };
    switch (operation) {
      case Operation::Create:
        return m.get(kObject) == m.first();
      case Operation::CreateShort:
        return m.get(kShortObject) == m.first();
      case Operation::Append:
        return m.get(kObject) == m.first() + m.second();
      case Operation::Rewrite:
        return m.get(kObject) == m.second();
      case Operation::Shorten:
        return m.get(kObject) == m.shortened();
      case Operation::Rename:
        return there(kRenamed) && !there(kObject);
      case Operation::Move:
        return there(kMoved) && !there(kObject);
      case Operation::MoveFolder:
        return m.get(kInMoved) == m.first() && !there(kObject);
      case Operation::MakeFolder:
        return isFolder(m, kObject);
      case Operation::Remove:
      case Operation::RemoveFolder:
        return !there(kObject);
    }
    return false;
  }

  static bool removeWhateverItIs(Mounted& m, const char* path) {
    if (!m.vol.exists(path)) return false;
    if (!isFolder(m, path)) return m.vol.remove(path);
    for (const std::string& inIt : list(m, path)) {
      if (!removeWhateverItIs(m, inIt.c_str())) return false;
    }
    return m.vol.rmdir(path);
  }

  // Again, as the reader does after a start: over what is there.
  static void again(Mounted& m, const Operation operation) {
    switch (operation) {
      case Operation::Create:
      case Operation::CreateShort:
      case Operation::Rewrite: {
        const char* path = operation == Operation::CreateShort ? kShortObject : kObject;
        EXPECT_TRUE(run(m, operation));
        EXPECT_TRUE(m.get(path) == (operation == Operation::Rewrite ? m.second() : m.first()));
        break;
      }
      case Operation::Append:
        EXPECT_TRUE(m.put(kObject, m.second(), O_AT_END));
        break;
      case Operation::Shorten:
        EXPECT_TRUE(run(m, operation));
        EXPECT_TRUE(m.get(kObject) == m.shortened());
        break;
      case Operation::Remove:
        EXPECT_TRUE(!m.vol.exists(kObject) || run(m, operation));
        EXPECT_FALSE(m.vol.exists(kObject));
        break;
      case Operation::Rename:
      case Operation::Move:
      case Operation::MoveFolder:
        // By both names it is one file: EitherNameOfACutRenameCanGo.
        break;
      case Operation::MakeFolder:
        if (m.vol.exists(kObject)) EXPECT_TRUE(removeWhateverItIs(m, kObject));
        EXPECT_TRUE(run(m, operation));
        EXPECT_TRUE(list(m, kObject).empty());
        EXPECT_TRUE(m.put((std::string(kObject) + "/in it.bin").c_str(), "in it"));
        EXPECT_TRUE(m.vol.remove((std::string(kObject) + "/in it.bin").c_str()));
        break;
      case Operation::RemoveFolder:
        EXPECT_TRUE(!m.vol.exists(kObject) || removeWhateverItIs(m, kObject));
        EXPECT_FALSE(m.vol.exists(kObject));
        break;
    }
  }

  // New files with short names, each right after the last entry of the folder, and long ones; none of them takes a
  // cluster of a file that is there.
  static void newFilesAreTheirOwn(Mounted& m) {
    for (const std::string path : kNew) EXPECT_TRUE(m.put(path.c_str(), textOf(path, m.longText))) << path;
    newFilesAreWhole(m);
  }
  static void newFilesAreWhole(Mounted& m) {
    for (const std::string path : kNew) EXPECT_TRUE(m.get(path.c_str()) == textOf(path, m.longText)) << path;
  }

  static void folderCanBeEmptiedAndRemoved(Mounted& m) {
    for (const std::string& path : list(m, kBox)) EXPECT_TRUE(removeWhateverItIs(m, path.c_str())) << path;
    EXPECT_TRUE(list(m, kBox).empty());
    EXPECT_TRUE(m.vol.rmdir(kBox));
    EXPECT_FALSE(m.vol.exists(kBox));
    EXPECT_TRUE(m.vol.mkdir(kBox) && m.put(kBefore, m.before()) && m.get(kBefore) == m.before());
  }

  Sector_t sectors_ = 0;
  Image formatted_;
};

// The card refuses one access of an operation, two in a row, or all from one on. The reader goes on without a restart,
// or is started again; either way no file is on clusters that another one is on, or gets later.
TEST_P(SdFatPowerCut, NoFileLosesItsClustersToOneThatFailed) {
  size_t failuresTried = 0;
  for (const Operation operation : kOperations) {
    // One of them puts the entries over two sectors: those of the file, of a new one, of the new name.
    for (const int padding : GetParam() == CardFormat::ExFat ? std::vector{0, 1, 3} : std::vector{0, 5, 9}) {
      const Image image = prepare(operation, padding);
      for (const auto failing : {RecordingCard::Failing::Reads, RecordingCard::Failing::Writes}) {
        for (const size_t count : {size_t{1}, size_t{2}, size_t{1000}}) {
          for (size_t from = 0;; ++from) {
            SCOPED_TRACE(std::string(nameOf(operation)) + ", " + std::to_string(padding) + " files before it, " +
                         std::to_string(count) + (failing == RecordingCard::Failing::Reads ? " reads" : " writes") +
                         " refused from number " + std::to_string(from) + " on");
            Mounted m(sectors_, image);
            const int32_t free = operation == Operation::MakeFolder && count == 1 ? m.vol.freeClusterCount() : 0;
            m.card.accesses = 0;
            m.card.failing = failing;
            m.card.failFrom = from;
            m.card.failCount = count;
            const bool done = run(m, operation);
            m.card.failing = RecordingCard::Failing::Nothing;
            if (m.card.accesses <= from) {
              EXPECT_TRUE(done);
              break;
            }
            Mounted restarted(sectors_, m.card.image);
            for (Mounted* reader : {&m, &restarted}) {
              SCOPED_TRACE(reader == &m ? "without a restart" : "after a restart");
              if (done) EXPECT_TRUE(isDone(*reader, operation)) << "said to be done";
              // Told that a file could not be removed or renamed, a caller goes on with the file as it was.
              if (!done && reader == &m &&
                  (operation == Operation::Remove || operation == Operation::RemoveFolder ||
                   operation == Operation::Rename || operation == Operation::Move ||
                   operation == Operation::MoveFolder)) {
                EXPECT_FALSE(isDone(*reader, operation)) << "said to have failed";
              }
              if (count < 1000) {
                // Under both names it would be one file whose clusters go with either.
                EXPECT_FALSE(reader->vol.exists(kObject) &&
                             (reader->vol.exists(kRenamed) || reader->vol.exists(kMoved)));
                // A file by the folder's name would be in the way of every later try.
                if (!done && operation == Operation::MakeFolder) {
                  EXPECT_FALSE(reader->vol.exists(kObject));
                  if (count == 1) EXPECT_EQ(reader->vol.freeClusterCount(), free);
                }
              }
              othersAreWhole(*reader, padding);
              objectIsOneOrTheOther(*reader, operation, true);
              newFilesAreTheirOwn(*reader);
              objectIsOneOrTheOther(*reader, operation, true);
              again(*reader, operation);
              newFilesAreWhole(*reader);
              othersAreWhole(*reader, padding);
              folderCanBeEmptiedAndRemoved(*reader);
              if (HasFailure()) return;
            }
            ++failuresTried;
          }
        }
      }
    }
  }
  EXPECT_GT(failuresTried, 500u);
}

TEST_P(SdFatPowerCut, AFolderGoesOnWhateverTheCutLeft) {
  size_t cutsTried = 0;
  for (const Operation operation : kOperations) {
    for (int padding = 0; padding < 16; ++padding) {
      Image image = prepare(operation, padding);
      Mounted recorded(sectors_, image);
      recorded.card.recording = true;
      ASSERT_TRUE(run(recorded, operation)) << nameOf(operation);
      recorded.card.recording = false;
      const std::vector<std::pair<Sector_t, Sector>>& writes = recorded.card.writes;
      std::vector<size_t> cuts = recorded.card.cuts;
      cuts.insert(cuts.begin(), 0);

      size_t written = 0;
      for (const size_t cut : cuts) {
        SCOPED_TRACE(std::string(nameOf(operation)) + ", " + std::to_string(padding) +
                     " files before it, the power gone after " + std::to_string(cut) + " of " +
                     std::to_string(writes.size()) + " writes");
        for (; written < cut; ++written) store(image, writes[written].first, writes[written].second);
        Mounted m(sectors_, image);
        othersAreWhole(m, padding);
        objectIsOneOrTheOther(m, operation, false);
        again(m, operation);
        if (operation != Operation::Rename && operation != Operation::Move && operation != Operation::MoveFolder) {
          newFilesAreTheirOwn(m);
        }
        othersAreWhole(m, padding);
        folderCanBeEmptiedAndRemoved(m);
        ++cutsTried;
        if (HasFailure()) return;  // the first is enough, and the others mostly follow from it
      }
    }
  }
  EXPECT_GT(cutsTried, 500u);
}

// A file or a folder by both names, after a cut in the middle of a rename. The firmware finds such pairs without
// knowing it: it removes the copy that a save had set aside, writes a temporary file anew, or the user removes what
// looks like a second copy of a book, or of a folder of books. Whichever name goes, the file stays whole by the other,
// and the folder keeps its files.
TEST_P(SdFatPowerCut, EitherNameOfACutRenameCanGo) {
  enum class Way : uint8_t { Remove, Rewrite, Shorten, RenameAndRemove };
  constexpr char kThird[] = "/box/the file by a third name.bin";
  size_t pairs = 0;
  for (const Operation operation : {Operation::Rename, Operation::Move, Operation::MoveFolder}) {
    const char* target = operation == Operation::Rename ? kRenamed : kMoved;
    for (int padding = 0; padding < 16; ++padding) {
      Image image = prepare(operation, padding);
      Mounted recorded(sectors_, image);
      recorded.card.recording = true;
      ASSERT_TRUE(run(recorded, operation)) << nameOf(operation);
      const std::vector<std::pair<Sector_t, Sector>>& writes = recorded.card.writes;
      size_t written = 0;
      for (const size_t cut : recorded.card.cuts) {
        for (; written < cut; ++written) store(image, writes[written].first, writes[written].second);
        {
          Mounted m(sectors_, image);
          if (!m.vol.exists(kObject) || !m.vol.exists(target)) continue;
        }
        ++pairs;
        for (const bool oldGoes : {true, false}) {
          const char* goes = oldGoes ? kObject : target;
          const char* stays = oldGoes ? target : kObject;
          for (const Way way : {Way::Remove, Way::Rewrite, Way::Shorten, Way::RenameAndRemove}) {
            if (operation == Operation::MoveFolder && way == Way::Shorten) continue;
            SCOPED_TRACE(std::string(nameOf(operation)) + ", " + std::to_string(padding) +
                         " files before it, the power gone after " + std::to_string(cut) + " of " +
                         std::to_string(writes.size()) + " writes, " + goes + " goes, way " +
                         std::to_string(static_cast<int>(way)));
            Mounted m(sectors_, image);
            if (operation == Operation::MoveFolder) {
              const std::string inIt = std::string(stays) + (kInObject + strlen(kObject));
              if (way == Way::Rewrite) {
                // Emptied file by file, it is empty by both names: they are one folder. It holds new files.
                for (const std::string& file : list(m, goes)) EXPECT_TRUE(m.vol.remove(file.c_str()));
                EXPECT_TRUE(list(m, stays).empty());
                EXPECT_TRUE(m.put(inIt.c_str(), m.first()));
                EXPECT_TRUE(m.vol.rmdir(goes));
              } else if (way == Way::Remove) {
                EXPECT_TRUE(m.vol.rmdir(goes)) << "the name alone, with a file in the folder";
              } else {
                EXPECT_TRUE(m.vol.rename(goes, kThird));
                EXPECT_TRUE(m.vol.rmdir(kThird));
              }
              newFilesAreTheirOwn(m);
              EXPECT_FALSE(m.vol.exists(goes));
              EXPECT_EQ(list(m, stays).size(), 1u);
              EXPECT_TRUE(m.get(inIt.c_str()) == m.first()) << "by the name that stays";
              EXPECT_TRUE(removeWhateverItIs(m, stays));
              newFilesAreWhole(m);
            } else {
              switch (way) {
                case Way::Remove:
                  EXPECT_TRUE(m.vol.remove(goes));
                  break;
                case Way::Rewrite:
                  EXPECT_TRUE(m.put(goes, m.second()));
                  break;
                case Way::Shorten: {
                  FsFile file = m.vol.open(goes, O_RDWR);
                  EXPECT_TRUE(file && file.truncate(m.shortened().size()) && file.close());
                  break;
                }
                case Way::RenameAndRemove:
                  EXPECT_TRUE(m.vol.rename(goes, kThird));
                  EXPECT_TRUE(m.get(kThird) == m.first());
                  EXPECT_TRUE(m.vol.remove(kThird));
                  break;
              }
              newFilesAreTheirOwn(m);
              EXPECT_TRUE(m.get(stays) == m.first()) << "by the name that stays";
              if (way == Way::Rewrite) EXPECT_TRUE(m.get(goes) == m.second());
              if (way == Way::Shorten) EXPECT_TRUE(m.get(goes) == m.shortened());
              // What was written anew is a file of its own again: its clusters go with it.
              if (way == Way::Rewrite) {
                const int32_t free = m.vol.freeClusterCount();
                EXPECT_TRUE(m.vol.remove(goes));
                EXPECT_EQ(m.vol.freeClusterCount(), free + 2);
              }
              EXPECT_TRUE(m.vol.remove(stays));
              newFilesAreWhole(m);
            }
            othersAreWhole(m, padding);
            if (HasFailure()) return;
          }
        }
      }
    }
  }
  EXPECT_GT(pairs, 0u);
}

// Only a folder that may have another name goes with files in it.
TEST_P(SdFatPowerCut, AFolderWithAFileInItIsNotRemoved) {
  Mounted m(sectors_, prepare(Operation::MoveFolder, 0));
  EXPECT_FALSE(m.vol.rmdir(kObject));
  ASSERT_TRUE(run(m, Operation::MoveFolder));
  EXPECT_FALSE(m.vol.rmdir(kMoved)) << "renamed without a cut, it has one name";
  EXPECT_EQ(list(m, kMoved).size(), 1u);
}

// A rename that was not cut leaves an entry like any other: removed, it gives its clusters back.
TEST_P(SdFatPowerCut, ARenamedFileGivesItsClustersBack) {
  for (const Operation operation : {Operation::Rename, Operation::Move, Operation::MoveFolder}) {
    const char* target = operation == Operation::Rename ? kRenamed : kMoved;
    for (int padding = 0; padding < 16; ++padding) {
      SCOPED_TRACE(std::string(nameOf(operation)) + ", " + std::to_string(padding) + " files before it");
      Mounted m(sectors_, prepare(operation, padding));
      const int32_t free = m.vol.freeClusterCount();
      ASSERT_TRUE(run(m, operation));
      EXPECT_EQ(m.vol.freeClusterCount(), free);
      Mounted restarted(sectors_, m.card.image);
      for (Mounted* reader : {&m, &restarted}) {
        EXPECT_TRUE(removeWhateverItIs(*reader, target));
        EXPECT_EQ(reader->vol.freeClusterCount(), free + (operation == Operation::MoveFolder ? 3 : 2));
      }
      // A name that is taken: nothing happens, to neither of the two.
      Mounted taken(sectors_, prepare(operation, padding));
      EXPECT_FALSE(taken.vol.rename(kObject, kBefore));
      othersAreWhole(taken, padding);
      EXPECT_TRUE(removeWhateverItIs(taken, kObject));
      EXPECT_EQ(taken.vol.freeClusterCount(), free + (operation == Operation::MoveFolder ? 3 : 2));
      if (HasFailure()) return;
    }
  }
}

// An exFAT entry has a checksum. SdFat does not ask for it, but a PC does not show a file whose checksum is wrong.
TEST_P(SdFatPowerCut, EveryEntryHasItsChecksum) {
  if (GetParam() != CardFormat::ExFat) return;
  for (const Operation operation : kOperations) {
    for (int padding = 0; padding < 16; ++padding) {
      SCOPED_TRACE(std::string(nameOf(operation)) + ", " + std::to_string(padding) + " files before it");
      Mounted m(sectors_, prepare(operation, padding));
      ASSERT_TRUE(run(m, operation));
      ASSERT_TRUE(m.put("/box/an empty file is written once.bin", ""));
      int files = 0;
      for (const char* path : {kBox, kOther}) {
        FsFile dir = m.vol.open(path, O_RDONLY);
        uint8_t entry[32];
        int left = 0;
        uint16_t sum = 0;
        uint16_t expected = 0;
        while (dir.read(entry, sizeof(entry)) == static_cast<int>(sizeof(entry)) && entry[0] != 0) {
          const bool first = entry[0] == EXFAT_TYPE_FILE;
          if (first) {
            EXPECT_EQ(left, 0);
            left = entry[1] + 1;
            sum = 0;
            expected = static_cast<uint16_t>(entry[2] | entry[3] << 8);
          }
          if (left == 0) continue;
          for (int i = 0; i < 32; ++i) {
            if (first && (i == 2 || i == 3)) continue;
            sum = static_cast<uint16_t>((sum << 15 | sum >> 1) + entry[i]);
          }
          if (--left > 0) continue;
          EXPECT_EQ(sum, expected) << path << ", file " << files;
          ++files;
        }
      }
      EXPECT_GE(files, padding + 3);
    }
  }
}

// What SdFat left before our patches when the power went, or a read was refused, between the clusters and the entry: a
// file whose clusters are free. Opening it to write it anew failed for good, and so did removing it.
TEST_P(SdFatPowerCut, AFileOnFreeClustersCanBeWrittenAnewAndRemoved) {
  for (const int padding : {0, 1}) {  // the file in one piece, and in two
    Image damaged = prepare(Operation::Remove, padding);
    Mounted removed(sectors_, damaged);
    ASSERT_TRUE(run(removed, Operation::Remove));
    // The tables from after the removal, everything else from before it. exFAT's bitmap is the first of the clusters.
    Sector_t files = removed.vol.dataStartSector();
    if (GetParam() == CardFormat::ExFat) files += removed.vol.clusterCount() / (8 * 512) + 1;
    std::erase_if(damaged, [&](const auto& entry) { return entry.first < files; });
    for (const auto& [sector, data] : removed.card.image) {
      if (sector < files) damaged[sector] = data;
    }
    for (const Operation operation : {Operation::Rewrite, Operation::Remove}) {
      SCOPED_TRACE(std::string(nameOf(operation)) + ", " + std::to_string(padding) + " files before it");
      Mounted m(sectors_, damaged);
      ASSERT_TRUE(m.vol.exists(kObject));
      EXPECT_TRUE(run(m, operation));
      EXPECT_TRUE(isDone(m, operation));
      newFilesAreTheirOwn(m);
      EXPECT_TRUE(isDone(m, operation));
      othersAreWhole(m, padding);
    }
  }
}

// SdFat's search for a free cluster went on for good on exFAT.
TEST_P(SdFatPowerCut, AFullCardRefusesAFile) {
  Mounted m(sectors_, prepare(Operation::Create, 0));
  ASSERT_TRUE(fill(m));
  EXPECT_FALSE(run(m, Operation::Create));
  EXPECT_TRUE(m.vol.remove("/last.bin") && m.vol.remove("/big.bin"));
  EXPECT_TRUE(run(m, Operation::Create));
  EXPECT_TRUE(isDone(m, Operation::Create));
  othersAreWhole(m, 0);
}

// The folder of a new book on a full card. An empty file by its name would stay, and no folder could be made there
// later.
TEST_P(SdFatPowerCut, AFolderThatDoesNotFitLeavesNothingBehind) {
  Mounted m(sectors_, prepare(Operation::MakeFolder, 0));
  ASSERT_TRUE(fill(m));
  EXPECT_FALSE(run(m, Operation::MakeFolder));
  EXPECT_FALSE(m.vol.exists(kObject));
  EXPECT_TRUE(m.vol.remove("/last.bin"));
  EXPECT_TRUE(run(m, Operation::MakeFolder));
  EXPECT_TRUE(isDone(m, Operation::MakeFolder));
  othersAreWhole(m, 0);
}

// A folder that is full gets a further cluster, which holds what was there before: here, the entries of a folder. The
// card refuses an access before they are gone.
TEST_P(SdFatPowerCut, AFolderDoesNotGrowByWhatWasOnTheCard) {
  std::string old;  // a sector full of entries
  {
    Mounted m(sectors_, formatted_);
    ASSERT_TRUE(m.vol.mkdir("/old"));
    for (int i = 10; i < 50; ++i) ASSERT_TRUE(m.put(("/old/OLD" + std::to_string(i) + ".BIN").c_str(), "old"));
    const std::string name =
        GetParam() == CardFormat::ExFat ? std::string("O\0L\0D\0003\0000\0.\0", 12) : "OLD30   BIN";
    for (const auto& [sector, data] : m.card.image) {
      const std::string text(reinterpret_cast<const char*>(data.data()), data.size());
      if (text.find(name) != std::string::npos) old = text;
    }
    ASSERT_FALSE(old.empty());
  }
  for (const std::string folder : {"/full", ""}) {
    if (folder.empty() && GetParam() == CardFormat::Fat16) continue;  // its root has a fixed size
    Mounted full(sectors_, formatted_);
    ASSERT_TRUE(full.vol.mkdir("/full"));
    const auto name = [&](const int i) { return folder + "/F" + std::to_string(i) + ".BIN"; };
    const std::string other = folder.empty() ? "/full/other.bin" : "/other.bin";  // not in the folder itself
    const size_t cluster = full.vol.bytesPerCluster();
    const size_t entries = cluster / 32 / (GetParam() == CardFormat::ExFat ? 3 : 1) + 2;
    // One file fewer than would make the folder grow.
    int files = 0;
    Image image;
    for (const int32_t free = full.vol.freeClusterCount(); full.vol.freeClusterCount() == free; ++files) {
      ASSERT_LT(files, static_cast<int>(entries));
      image = full.card.image;
      FsFile file = full.vol.open(name(files).c_str(), O_RDWR | O_CREAT);
      ASSERT_TRUE(file && file.close());
    }
    --files;
    {
      Mounted m(sectors_, image);
      ASSERT_TRUE(m.put(other.c_str(), textOf(old, 8 * cluster)) && m.vol.remove(other.c_str()));
      image = m.card.image;
    }
    for (const auto failing : {RecordingCard::Failing::Reads, RecordingCard::Failing::Writes}) {
      for (size_t from = 0;; ++from) {
        SCOPED_TRACE((folder.empty() ? "root" : folder) + ", one of the " +
                     (failing == RecordingCard::Failing::Reads ? "reads" : "writes") + " refused, number " +
                     std::to_string(from));
        Mounted m(sectors_, image);
        const int32_t free = m.vol.freeClusterCount();
        m.card.accesses = 0;
        m.card.failing = failing;
        m.card.failFrom = from;
        m.card.failCount = 1;
        FsFile file = m.vol.open((folder + "/one more file.bin").c_str(), O_RDWR | O_CREAT);
        const bool made = file && file.close();
        m.card.failing = RecordingCard::Failing::Nothing;
        if (m.card.accesses <= from) {
          EXPECT_TRUE(made);
          break;
        }
        ASSERT_TRUE(m.put(other.c_str(), "after"));  // what is still in the cache goes to the card
        Mounted restarted(sectors_, m.card.image);
        for (Mounted* reader : {&m, &restarted}) {
          const std::vector<std::string> names = list(*reader, folder.empty() ? "/" : folder.c_str());
          EXPECT_LE(names.size(), files + 1 + (folder.empty() ? 1u : 0u));
          for (const std::string& path : names) EXPECT_EQ(path.find("/OLD"), std::string::npos) << path;
          if (!made) EXPECT_GE(reader->vol.freeClusterCount(), free - 2);
        }
        if (HasFailure()) return;
      }
    }
  }
}

// What came of it before our patches: a file on clusters that a later one has taken over. On exFAT its own table says
// so where the later one is in one piece, and then they stay with that one.
TEST_P(SdFatPowerCut, ClustersThatWereTakenOverStayWithTheirNewFile) {
  if (GetParam() != CardFormat::ExFat) return;
  Image damaged = prepare(Operation::Remove, 1);  // the file in two pieces
  Mounted removed(sectors_, damaged);
  ASSERT_TRUE(run(removed, Operation::Remove));
  const Sector_t files = removed.vol.dataStartSector() + removed.vol.clusterCount() / (8 * 512) + 1;
  std::erase_if(damaged, [&](const auto& entry) { return entry.first < files; });
  for (const auto& [sector, data] : removed.card.image) {
    if (sector < files) damaged[sector] = data;
  }
  Mounted m(sectors_, damaged);
  EXPECT_TRUE(m.put("/taker.bin", "it has the first of them"));
  EXPECT_TRUE(m.vol.remove(kObject));
  newFilesAreTheirOwn(m);
  EXPECT_EQ(m.get("/taker.bin"), "it has the first of them");
}

INSTANTIATE_TEST_SUITE_P(Formats, SdFatPowerCut,
                         ::testing::Values(CardFormat::Fat16, CardFormat::Fat32, CardFormat::ExFat),
                         [](const ::testing::TestParamInfo<CardFormat>& info) {
                           return info.param == CardFormat::Fat16   ? "Fat16"
                                  : info.param == CardFormat::Fat32 ? "Fat32"
                                                                    : "ExFat";
                         });

}  // namespace
