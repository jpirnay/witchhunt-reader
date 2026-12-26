// A folder after the power was cut at any write to the card, on SdFat as the firmware builds it
// (scripts/sdfat_patches/), over an in-memory card.
//
// One operation on one file or folder is recorded write by write. For each point at which the power can go, a card is
// put together from the writes made until then and mounted, as at the next start. Whatever the operation left behind,
// - the folder lists every other file, and each reads right;
// - the file itself is as it was, or as it was to become, or empty where it was being written;
// - the operation can be done again, and files written afterwards take no cluster of a file that is there;
// - the folder can be emptied and removed.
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

  bool isBusy() override { return false; }
  bool syncDevice() override { return true; }
  Sector_t sectorCount() override { return sectors_; }
  bool readSector(const Sector_t sector, uint8_t* dst) override {
    const auto it = image.find(sector);
    if (it == image.end()) {
      memset(dst, 0, 512);
    } else {
      memcpy(dst, it->second.data(), 512);
    }
    return true;
  }
  bool readSectors(const Sector_t sector, uint8_t* dst, const size_t count) override {
    for (size_t i = 0; i < count; ++i) readSector(sector + i, dst + 512 * i);
    return true;
  }
  bool writeSector(const Sector_t sector, const uint8_t* src) override { return writeSectors(sector, src, 1); }
  bool writeSectors(const Sector_t sector, const uint8_t* src, const size_t count) override {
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
  Sector_t sectors_;
};

enum class CardFormat : uint8_t { Fat16, Fat32, ExFat };
enum class Operation : uint8_t { Create, CreateShort, Append, Rewrite, Remove, Rename, Move, MakeFolder, RemoveFolder };

constexpr Operation kOperations[] = {Operation::Create,  Operation::CreateShort, Operation::Append,
                                     Operation::Rewrite, Operation::Remove,      Operation::Rename,
                                     Operation::Move,    Operation::MakeFolder,  Operation::RemoveFolder};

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
    case Operation::Remove:
      return "remove a file";
    case Operation::Rename:
      return "rename a file";
    case Operation::Move:
      return "move a file to another folder";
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
constexpr char kBefore[] = "/box/a file that was there before.bin";
constexpr char kAfter[] = "/box/a file that came after it.bin";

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
      case Operation::Remove:
        return m.vol.remove(kObject);
      case Operation::Rename:
        return m.vol.rename(kObject, kRenamed);
      case Operation::Move:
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

  // What the file may be: as it was, as it is to become, or empty while it is written.
  static void objectIsOneOrTheOther(Mounted& m, const Operation operation) {
    const auto is = [&](const char* path, const std::vector<std::string>& texts) {
      const std::string text = m.get(path);
      return std::find(texts.begin(), texts.end(), text) != texts.end();
    };
    const auto there = [&](const char* path) { return m.vol.exists(path); };
    switch (operation) {
      case Operation::Create:
        EXPECT_TRUE(!there(kObject) || is(kObject, {"", m.first()}));
        break;
      case Operation::CreateShort:
        EXPECT_TRUE(!there(kShortObject) || is(kShortObject, {"", m.first()}));
        break;
      case Operation::Append:
        EXPECT_TRUE(is(kObject, {m.first(), m.first() + m.second()}));
        break;
      case Operation::Rewrite:
        EXPECT_TRUE(is(kObject, {m.first(), "", m.second()}));
        break;
      case Operation::Remove:
        EXPECT_TRUE(!there(kObject) || is(kObject, {m.first()}));
        break;
      case Operation::Rename:
      case Operation::Move: {
        const char* target = operation == Operation::Rename ? kRenamed : kMoved;
        EXPECT_TRUE(is(kObject, {m.first()}) || is(target, {m.first()})) << "by neither name";
        break;
      }
      case Operation::MakeFolder:
      case Operation::RemoveFolder:
        break;
    }
  }

  static bool removeWhateverItIs(Mounted& m, const char* path) {
    FsFile entry = m.vol.open(path, O_RDONLY);
    if (!entry) return false;
    const bool folder = entry.isDir();
    entry.close();
    return folder ? m.vol.rmdir(path) : m.vol.remove(path);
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
      case Operation::Remove:
        EXPECT_TRUE(!m.vol.exists(kObject) || run(m, operation));
        EXPECT_FALSE(m.vol.exists(kObject));
        break;
      case Operation::Rename:
      case Operation::Move:
        // By both names it is one file: which one goes is for the caller to say.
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
    const std::string paths[] = {"/box/N0.BIN", "/box/a new file with a long name.bin", "/box/N1.BIN", "/box/N2.BIN"};
    for (const std::string& path : paths) EXPECT_TRUE(m.put(path.c_str(), textOf(path, m.longText))) << path;
    for (const std::string& path : paths) EXPECT_TRUE(m.get(path.c_str()) == textOf(path, m.longText)) << path;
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
        objectIsOneOrTheOther(m, operation);
        again(m, operation);
        if (operation != Operation::Rename && operation != Operation::Move) newFilesAreTheirOwn(m);
        othersAreWhole(m, padding);
        folderCanBeEmptiedAndRemoved(m);
        ++cutsTried;
        if (HasFailure()) return;  // the first is enough, and the others mostly follow from it
      }
    }
  }
  EXPECT_GT(cutsTried, 500u);
}

INSTANTIATE_TEST_SUITE_P(Formats, SdFatPowerCut,
                         ::testing::Values(CardFormat::Fat16, CardFormat::Fat32, CardFormat::ExFat),
                         [](const ::testing::TestParamInfo<CardFormat>& info) {
                           return info.param == CardFormat::Fat16   ? "Fat16"
                                  : info.param == CardFormat::Fat32 ? "Fat32"
                                                                    : "ExFat";
                         });

}  // namespace
