// FontCatalogFile: the font manifest's families on the card, one read back at a time, and FontCatalogRows, the rows of
// them a list shows. Over the in-memory card of test/file_replace.

#include <FontCatalogFile.h>
#include <FontManifestReader.h>
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "HeapMeter.h"

namespace {

using ReadStatus = FontCatalogFile::ReadStatus;
constexpr char kPath[] = "/families.bin";
constexpr char kManifestPath[] = "/manifest.tmp";

bool anyName(const char*) { return true; }

struct FamilySpec {
  std::string name;
  std::string description;
  std::vector<std::string> files;
  bool installed = false;
  bool update = false;
  bool resumable = false;
};

void build(FontCatalog& one, const FamilySpec& spec) {
  const auto feed = [&](FontCatalog::Builder& builder) {
    builder.beginFamily();
    builder.description(spec.description.data(), spec.description.size());
    uint32_t size = 1000;
    for (const std::string& file : spec.files) {
      builder.addFile(file.data(), file.size(), size, size + 7, true);
      ++size;
    }
    builder.keepFamily(spec.name.data(), spec.name.size());
  };
  FontCatalog::Builder counter;
  feed(counter);
  ASSERT_TRUE(one.allocate(counter.size()));
  FontCatalog::Builder filler(one);
  feed(filler);
  one.setInstalled(0, spec.installed);
  one.setHasUpdate(0, spec.update);
  one.setHasResumableDownload(0, spec.resumable);
}

std::string dump(const FontCatalog& one) {
  if (one.count() != 1) return "<" + std::to_string(one.count()) + " families>";
  std::string out = std::string(one.name(0)) + "|" + one.description(0) + "|" + std::to_string(one.totalSize(0)) + "|" +
                    std::to_string(one.installed(0)) + std::to_string(one.hasUpdate(0)) +
                    std::to_string(one.hasResumableDownload(0)) + std::to_string(one.outline(0)) +
                    std::to_string(one.inDownloadAll(0)) + std::to_string(one.hyphenation(0)) +
                    std::to_string(one.languagePack(0));
  for (size_t j = 0; j < one.fileCount(0); ++j) {
    out += "|" + std::string(one.fileName(0, j)) + ":" + std::to_string(one.fileSize(0, j)) + ":" +
           std::to_string(one.fileCrc32(0, j));
  }
  return out;
}

const std::vector<FamilySpec> kSample = {
    {"Alpha", "First", {"Alpha/Alpha_10.cpfont", "Alpha/Alpha_12.cpfont"}, true, true, false},
    {"Beta", "", {"Beta/Beta_10.cpfont"}, false, false, true},
    {"Gamma", "Third", {}, true, false, false},
};

// The families of `specs`, written to `file`; each as text in the answer.
std::vector<std::string> write(FontCatalogFile& file, const std::vector<FamilySpec>& specs) {
  std::vector<FontCatalog> built(specs.size());
  size_t largest = 0;
  std::vector<std::string> dumps;
  for (size_t i = 0; i < specs.size(); ++i) {
    build(built[i], specs[i]);
    largest = std::max(largest, built[i].blockBytes());
    dumps.push_back(dump(built[i]));
  }
  file.begin(largest);
  for (const FontCatalog& one : built) file.add(one);
  return dumps;
}

std::vector<FamilySpec> numbered(const size_t count) {
  std::vector<FamilySpec> specs;
  for (size_t i = 0; i < count; ++i) {
    const std::string name = "Family" + std::to_string(1000 + i);
    specs.push_back({name, "Number " + std::to_string(i), {name + "/" + name + "_10.cpfont"}});
  }
  return specs;
}

// The manifest at kManifestPath into `file`, as the Font Manager reads it.
FontManifestStatus readInto(FontCatalogFile& file) {
  HalFile manifest;
  EXPECT_TRUE(Storage.openFileForRead("TEST", kManifestPath, manifest));
  FontManifestReader reader("TEST", anyName, anyName, /*takesPacks=*/true);
  FontManifestReader::FamilyVisitor visitor;
  visitor.ctx = &file;
  visitor.checked = [](void* ctx, const size_t largestBlock) {
    static_cast<FontCatalogFile*>(ctx)->begin(largestBlock);
  };
  visitor.family = [](void* ctx, FontCatalog& one) { static_cast<FontCatalogFile*>(ctx)->add(one); };
  std::string baseUrl;
  return reader.forEachFamily(manifest, visitor, baseUrl);
}

class FontCatalogFileTest : public ::testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }
};

}  // namespace

TEST_F(FontCatalogFileTest, EveryFamilyReadsBackAsItWasWritten) {
  FontCatalogFile file(kPath);
  const std::vector<std::string> written = write(file, kSample);
  EXPECT_EQ(file.count(), 0u);  // nothing to read before finish()
  ASSERT_TRUE(file.finish());
  ASSERT_EQ(file.count(), 3u);

  FontCatalog one;
  for (const size_t i : {2u, 0u, 1u}) {  // in any order
    ASSERT_EQ(file.read(i, one), ReadStatus::Ok) << i;
    EXPECT_EQ(dump(one), written[i]);
  }
  EXPECT_EQ(file.read(3, one), ReadStatus::CardError);
  EXPECT_TRUE(one.empty());
}

TEST_F(FontCatalogFileTest, ARowShowsWhatTheListShows) {
  FontCatalogFile file(kPath);
  write(file, kSample);
  ASSERT_TRUE(file.finish());

  FontCatalogFile::Row rows[4];
  ASSERT_EQ(file.readRows(0, rows, 4), 3u);
  EXPECT_STREQ(rows[0].name, "Alpha");
  EXPECT_STREQ(rows[0].description, "First");
  EXPECT_EQ(rows[0].totalSize, 2001u);
  EXPECT_TRUE(rows[0].installed());
  EXPECT_TRUE(rows[0].hasUpdate());
  EXPECT_FALSE(rows[0].hasResumableDownload());
  EXPECT_STREQ(rows[1].description, "");
  EXPECT_FALSE(rows[1].installed());
  EXPECT_TRUE(rows[1].hasResumableDownload());
  EXPECT_STREQ(rows[2].name, "Gamma");
  EXPECT_EQ(file.readRows(2, rows, 4), 1u);
  EXPECT_EQ(file.readRows(3, rows, 4), 0u);
}

// A row is of one size: a longer text is cut, between two characters, and the family itself keeps it whole.
TEST_F(FontCatalogFileTest, ATextTooLongForARowIsCutBetweenCharacters) {
  std::string description(94, 'd');
  description += "\xC3\xA4rest";  // a two-byte character across the row's end
  FontCatalogFile file(kPath);
  const std::vector<std::string> written = write(file, {{"Long", description, {}}});
  ASSERT_TRUE(file.finish());
  FontCatalogFile::Row row;
  ASSERT_EQ(file.readRows(0, &row, 1), 1u);
  EXPECT_EQ(std::string(row.description), std::string(94, 'd'));
  FontCatalog one;
  ASSERT_EQ(file.read(0, one), ReadStatus::Ok);
  EXPECT_EQ(dump(one), written[0]);
}

TEST_F(FontCatalogFileTest, AChangedStateIsKeptAndTouchesNoOtherFamily) {
  FontCatalogFile file(kPath);
  const std::vector<std::string> written = write(file, kSample);
  ASSERT_TRUE(file.finish());
  const size_t bytes = Storage.content(kPath).size();

  FontCatalog one;
  ASSERT_EQ(file.read(1, one), ReadStatus::Ok);
  one.setInstalled(0, true);
  one.setHasResumableDownload(0, false);
  const std::string changed = dump(one);
  ASSERT_TRUE(file.setState(1, one));

  FontCatalog again;
  ASSERT_EQ(file.read(1, again), ReadStatus::Ok);
  EXPECT_EQ(dump(again), changed);
  FontCatalogFile::Row row;
  ASSERT_EQ(file.readRows(1, &row, 1), 1u);
  EXPECT_TRUE(row.installed());
  EXPECT_FALSE(row.hasResumableDownload());
  for (const size_t i : {0u, 2u}) {
    ASSERT_EQ(file.read(i, again), ReadStatus::Ok);
    EXPECT_EQ(dump(again), written[i]);
  }
  EXPECT_EQ(Storage.content(kPath).size(), bytes);
  EXPECT_FALSE(file.setState(3, one));
}

// A batch goes from one family to the next that it takes, changing them on the way.
TEST_F(FontCatalogFileTest, FindGoesFromMatchToMatch) {
  FontCatalogFile file(kPath);
  write(file, numbered(40));
  ASSERT_TRUE(file.finish());
  const auto wanted = [](const void* ctx, const FontCatalog& one) {
    return !one.installed(0) && strchr(one.name(0), *static_cast<const char*>(ctx)) != nullptr;
  };
  const char digit = '7';  // 1007, 1017, 1027, 1037

  std::vector<size_t> found;
  FontCatalog one;
  for (size_t i = 0;; ++i) {
    ASSERT_EQ(file.find(i, one, wanted, &digit), ReadStatus::Ok);
    if (i == file.count()) break;
    found.push_back(i);
    EXPECT_EQ(std::string(one.name(0)), "Family" + std::to_string(1000 + i));
    one.setInstalled(0, true);
    ASSERT_TRUE(file.setState(i, one));
  }
  EXPECT_EQ(found, (std::vector<size_t>{7, 17, 27, 37}));
  EXPECT_TRUE(one.empty());

  size_t none = 0;
  ASSERT_EQ(file.find(none, one, wanted, &digit), ReadStatus::Ok);
  EXPECT_EQ(none, file.count());
}

// Whatever keeps the card from taking the list -- at its opening, in the middle, at its end -- there is no list, and
// no file.
TEST_F(FontCatalogFileTest, AListTheCardDidNotTakeIsNoList) {
  size_t whole = 0;
  {
    FontCatalogFile file(kPath);
    write(file, kSample);
    ASSERT_TRUE(file.finish());
    whole = Storage.content(kPath).size();
  }
  for (size_t room = 0; room < whole; ++room) {
    SCOPED_TRACE(room);
    Storage.reset();
    Storage.writeBudget = static_cast<long>(room);
    FontCatalogFile file(kPath);
    write(file, kSample);
    ASSERT_FALSE(file.finish());
    EXPECT_EQ(file.count(), 0u);
    EXPECT_EQ(Storage.content(kPath), "<none>");
    FontCatalog one;
    EXPECT_NE(file.read(0, one), ReadStatus::Ok);
  }
}

// A family larger than was announced is refused, not written over the next one's record.
TEST_F(FontCatalogFileTest, AFamilyLargerThanAnnouncedIsNoList) {
  FontCatalog small;
  FontCatalog large;
  build(small, kSample[1]);
  build(large, kSample[0]);
  FontCatalogFile file(kPath);
  file.begin(small.blockBytes());
  file.add(small);
  file.add(large);
  EXPECT_FALSE(file.finish());
  EXPECT_EQ(file.count(), 0u);
}

// A damaged or cut file: the families it hits are card errors, the others still read, and nothing is read past a
// block.
TEST_F(FontCatalogFileTest, ADamagedFileIsACardErrorNotAFamily) {
  FontCatalogFile file(kPath);
  const std::vector<std::string> written = write(file, kSample);
  ASSERT_TRUE(file.finish());
  std::string& bytes = Storage.entries[HalStorage::key(kPath)].content;
  const std::string good = bytes;
  const size_t stride = good.size() / 3;

  FontCatalog one;
  for (size_t at = 0; at < stride; ++at) {
    SCOPED_TRACE(at);
    bytes = good;
    bytes[stride + at] = static_cast<char>(bytes[stride + at] ^ 0x5A);
    const ReadStatus status = file.read(1, one);
    EXPECT_TRUE(status == ReadStatus::Ok || (status == ReadStatus::CardError && one.empty()));
    if (status == ReadStatus::Ok) dump(one);  // reads only what is in the block (under the sanitizers)
    FontCatalogFile::Row row;
    ASSERT_EQ(file.readRows(1, &row, 1), 1u);
    EXPECT_LT(strlen(row.name), sizeof(row.name));
    EXPECT_LT(strlen(row.description), sizeof(row.description));
    ASSERT_EQ(file.read(2, one), ReadStatus::Ok);
    EXPECT_EQ(dump(one), written[2]);
  }

  bytes = good.substr(0, stride + 20);  // cut in the second family's row
  EXPECT_EQ(file.read(0, one), ReadStatus::Ok);
  EXPECT_EQ(file.read(1, one), ReadStatus::CardError);
  size_t from = 0;
  const auto third = [](const void*, const FontCatalog& family) { return strcmp(family.name(0), "Gamma") == 0; };
  EXPECT_EQ(file.find(from, one, third, nullptr), ReadStatus::CardError);
  EXPECT_EQ(from, 1u);  // where it stopped
  FontCatalogFile::Row rows[3];
  EXPECT_EQ(file.readRows(0, rows, 3), 1u);

  Storage.entries.clear();
  EXPECT_EQ(file.read(0, one), ReadStatus::CardError);
  EXPECT_EQ(file.readRows(0, rows, 3), 0u);
}

TEST_F(FontCatalogFileTest, AFamilyWithoutMemoryIsNotACardError) {
  FontCatalogFile file(kPath);
  write(file, kSample);
  ASSERT_TRUE(file.finish());
  FontCatalog one;
  {
    const HeapMeter meter;
    HeapMeter::refuse(true);
    EXPECT_EQ(file.read(0, one), ReadStatus::LowMemory);
  }
  EXPECT_EQ(file.read(0, one), ReadStatus::Ok);
}

// The file goes with the list; one that another instance wrote stays.
TEST_F(FontCatalogFileTest, TheFileGoesWithTheListAndNoOther) {
  Storage.put(kPath, "someone's");
  {
    const FontCatalogFile unused(kPath);
  }
  EXPECT_EQ(Storage.content(kPath), "someone's");
  {
    FontCatalogFile file(kPath);
    write(file, kSample);
    ASSERT_TRUE(file.finish());
    EXPECT_NE(Storage.content(kPath), "<none>");
  }
  EXPECT_EQ(Storage.content(kPath), "<none>");

  // A manifest with no family: an empty list, no file and no failure.
  FontCatalogFile file(kPath);
  file.begin(0);
  EXPECT_TRUE(file.finish());
  EXPECT_EQ(file.count(), 0u);
  EXPECT_EQ(Storage.content(kPath), "<none>");
}

// A page of rows costs a reading or two of the file, a step at most one, and drawing it again none.
TEST_F(FontCatalogFileTest, TheRowsOnScreenAreReadOnce) {
  FontCatalogFile file(kPath);
  write(file, numbered(60));
  ASSERT_TRUE(file.finish());
  FontCatalogRows rows;
  constexpr size_t kDrawn = 12;
  const auto draw = [&](const size_t top) {
    const size_t before = HalFile::reads;
    for (size_t i = top; i < std::min(top + kDrawn, file.count()); ++i) {
      const FontCatalogFile::Row* const row = rows.at(file, i);
      EXPECT_NE(row, nullptr) << i;
      if (row) {
        EXPECT_EQ(std::string(row->name), "Family" + std::to_string(1000 + i));
      }
    }
    return HalFile::reads - before;
  };
  EXPECT_LE(draw(0), 16u);
  EXPECT_EQ(draw(0), 0u);  // drawn again
  size_t stepping = 0;
  for (size_t top = 1; top <= 48; ++top) stepping += draw(top);  // down, a row at a time
  EXPECT_LE(stepping, 48u);                                      // each row read once
  EXPECT_LE(draw(30), 20u);
  EXPECT_LE(draw(29), 8u);
  EXPECT_LE(draw(28), 8u);
  EXPECT_EQ(rows.at(file, 60), nullptr);

  // More on one screen than are held: read again, and still the right ones.
  for (size_t i = 0; i < 40; ++i) {
    ASSERT_NE(rows.at(file, i), nullptr);
    EXPECT_EQ(std::string(rows.at(file, i)->name), "Family" + std::to_string(1000 + i));
  }
}

TEST_F(FontCatalogFileTest, RowsShowAChangeOnceForgotten) {
  FontCatalogFile file(kPath);
  write(file, kSample);
  ASSERT_TRUE(file.finish());
  FontCatalogRows rows;
  EXPECT_TRUE(rows.at(file, 2)->installed());
  FontCatalog one;
  ASSERT_EQ(file.read(2, one), ReadStatus::Ok);
  one.setInstalled(0, false);
  ASSERT_TRUE(file.setState(2, one));
  rows.forget();
  EXPECT_FALSE(rows.at(file, 2)->installed());
  EXPECT_TRUE(rows.at(file, 0)->installed());
  rows.release();
  EXPECT_FALSE(rows.at(file, 2)->installed());
}

// A row the card or the heap does not give is none, and is asked for again.
TEST_F(FontCatalogFileTest, ARowThatCannotBeReadIsNone) {
  FontCatalogFile file(kPath);
  write(file, kSample);
  ASSERT_TRUE(file.finish());
  FontCatalogRows rows;
  {
    const HeapMeter meter;
    HeapMeter::refuse(true);
    EXPECT_EQ(rows.at(file, 0), nullptr);
  }
  Storage.failOpen.insert(HalStorage::key(kPath));
  EXPECT_EQ(rows.at(file, 0), nullptr);
  Storage.failOpen.clear();
  ASSERT_NE(rows.at(file, 0), nullptr);
  EXPECT_STREQ(rows.at(file, 0)->name, "Alpha");
}

// The shipped manifest through the reader into the file and back: no family lost, every one within its record.
TEST_F(FontCatalogFileTest, TheShippedManifestGoesToTheCardAndBack) {
  std::ifstream in(FONT_MANIFEST_V3_PATH, std::ios::binary);
  Storage.put(kManifestPath, {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
  FontCatalogFile file(kPath);
  ASSERT_EQ(readInto(file), FontManifestStatus::Ok);
  ASSERT_TRUE(file.finish());
  EXPECT_GT(file.count(), 100u);
  RecordProperty("fileBytes", static_cast<int>(Storage.content(kPath).size()));

  FontCatalogRows rows;
  FontCatalog one;
  for (size_t i = 0; i < file.count(); ++i) {
    ASSERT_EQ(file.read(i, one), ReadStatus::Ok) << i;
    const FontCatalogFile::Row* const row = rows.at(file, i);
    ASSERT_NE(row, nullptr);
    EXPECT_STREQ(row->name, one.name(0));
    EXPECT_STREQ(row->description, one.description(0));
    EXPECT_EQ(row->totalSize, one.totalSize(0));
  }
}

// What loading, showing and reading the list takes does not depend on how long it is: the reason it is on the card.
TEST_F(FontCatalogFileTest, ALongerListTakesNoMoreMemory) {
  const auto most = [](const int families) {
    Storage.reset();
    std::string json = R"({"version":3,"baseUrl":"https://x/","families":[)";
    for (int i = 0; i < families; ++i) {
      const std::string name = "Family" + std::to_string(10000 + i);
      json += (i ? "," : "") + (R"({"name":")" + name) + R"(","description":"One of many","files":[{"name":")" + name +
              "/" + name + R"(_10.cpfont","size":1000,"crc32":7}]})";
    }
    Storage.put(kManifestPath, json + "]}");
    const HeapMeter meter;
    {
      FontCatalogFile file(kPath);
      EXPECT_EQ(readInto(file), FontManifestStatus::Ok);
      EXPECT_TRUE(file.finish());
      EXPECT_EQ(file.count(), static_cast<size_t>(families));
      FontCatalogRows rows;
      FontCatalog one;
      for (size_t i = 0; i < file.count(); ++i) {
        EXPECT_NE(rows.at(file, i), nullptr);
        EXPECT_EQ(file.read(i, one), ReadStatus::Ok);
      }
    }
    EXPECT_EQ(HeapMeter::held(), 0u);
    return HeapMeter::peak();
  };
  const size_t few = most(20);
  EXPECT_EQ(most(2000), few);
  EXPECT_LE(few, 8u * 1024u);
}
