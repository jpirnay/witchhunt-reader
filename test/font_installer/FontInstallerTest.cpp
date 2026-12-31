// FontInstaller over an in-memory card (test/file_replace/HalStorage.h): whether a family on the card has an update, a
// pack's files compared by their CRC as well as their size and a font's by their size alone, and the CRC of a file as
// computeFileCrc32() reads it, 1 KB at a time.

#include <CjkUiPacks.h>
#include <FontInstaller.h>
#include <HalStorage.h>
#include <SdCardFont.h>
#include <esp_rom_crc.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "CjkUiPack.h"
#include "CrossPointSettings.h"
#include "HyphenationPacks.h"

// What FontInstaller.cpp links against and these tests never reach: the setting it clears when the reader's family is
// deleted, the registry it refreshes, and HyphenationPacks, which it tells of a pack installed or removed.
CrossPointSettings CrossPointSettings::instance;
bool CrossPointSettings::saveToFile() const { return true; }
bool SdCardFontRegistry::discover() { return false; }
bool SdCardFontRegistry::mayLackNames() const { return false; }
namespace {
int registryIndex = -1;        // of any name
bool registryOutline = false;  // the family there is a TrueType or OpenType one
HalStorage::Found registryFinds = HalStorage::Found::No;
}  // namespace
int SdCardFontRegistry::nameIndex(const char*) const { return registryIndex; }
bool SdCardFontRegistry::outline(uint16_t) const { return registryOutline; }
HalStorage::Found SdCardFontRegistry::findOnCard(const char*, SdCardFontFamilyInfo&) const { return registryFinds; }
// CjkUiPack.cpp opens a pack with these; here it is only asked whether one is there.
SdCardFont::~SdCardFont() = default;
bool SdCardFont::load(const char*) { return false; }
bool SdCardFont::isOverflowGlyph(const EpdGlyph*) const { return false; }
const uint8_t* SdCardFont::getOverflowBitmap(const EpdGlyph*) const { return nullptr; }
int32_t SdCardFont::findGlobalGlyphIndex(const PerStyle&, uint32_t) const { return -1; }
const EpdGlyph* SdCardFont::onGlyphMiss(void*, uint32_t) { return nullptr; }
bool SdCardFont::hasStyle(uint8_t) const { return false; }
EpdFont* SdCardFont::getEpdFont(uint8_t) { return nullptr; }
int SdCardFont::prewarm(const char*, uint8_t, bool, bool) { return 0; }
namespace HyphenationPacks {
bool codeOfPackFile(const char*, char (&)[3]) { return false; }
void packInstalled(const char*) {}
void packRemoved(const char*) {}
bool packOnCard(const char*) { return false; }
}  // namespace HyphenationPacks

namespace {

enum class Kind { Font, Outline, Hyphenation, Language };

struct FileSpec {
  std::string name;  // as the manifest gives it: "<family>/<file>"
  uint32_t size = 0;
  uint32_t crc32 = 0;
  bool hasCrc32 = false;
};

void feed(FontCatalog::Builder& builder, const std::string& family, const Kind kind,
          const std::vector<FileSpec>& files) {
  builder.beginFamily();
  builder.outline(kind == Kind::Outline);
  builder.hyphenation(kind == Kind::Hyphenation);
  builder.languagePack(kind == Kind::Language);
  for (const auto& file : files)
    builder.addFile(file.name.data(), file.name.size(), file.size, file.crc32, file.hasCrc32);
  builder.keepFamily(family.data(), family.size());
}

// A catalog of the one family, built in the manifest reader's two passes.
void build(FontCatalog& catalog, const std::string& family, const Kind kind, const std::vector<FileSpec>& files) {
  FontCatalog::Builder counter;
  feed(counter, family, kind, files);
  ASSERT_TRUE(catalog.allocate(counter.size()));
  FontCatalog::Builder filler(catalog);
  feed(filler, family, kind, files);
  ASSERT_FALSE(filler.overflowed());
  ASSERT_EQ(catalog.count(), 1u);
}

uint32_t crcOf(const std::string& bytes) {
  return esp_rom_crc32_le(0, reinterpret_cast<const uint8_t*>(bytes.data()), static_cast<uint32_t>(bytes.size()));
}

// The CRC as computeFileCrc32() read it before, 128 bytes at a time, chained.
uint32_t crcIn128ByteReads(const std::string& bytes) {
  uint32_t crc = 0;
  for (size_t at = 0; at < bytes.size(); at += 128) {
    const size_t n = std::min<size_t>(128, bytes.size() - at);
    crc = esp_rom_crc32_le(crc, reinterpret_cast<const uint8_t*>(bytes.data() + at), static_cast<uint32_t>(n));
  }
  return crc;
}

// `n` bytes that differ from offset to offset and from seed to seed.
std::string bytesOf(const size_t n, uint32_t seed) {
  std::string bytes(n, '\0');
  for (auto& c : bytes) {
    seed = seed * 1664525u + 1013904223u;
    c = static_cast<char>(seed >> 24);
  }
  return bytes;
}

std::string readHostFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

class FontInstallerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    registryIndex = -1;
    registryOutline = false;
    registryFinds = HalStorage::Found::No;
  }
};

// A pack rebuilt at the size it had: only its CRC tells.
TEST_F(FontInstallerTest, APacksFileAtItsSizeWithAnotherCrcIsAnUpdate) {
  const std::string onCard = bytesOf(4000, 1);
  Storage.put("/.crosspoint/hyphenation/hyph-de.cphyph", onCard);
  FontCatalog catalog;
  build(catalog, "Hyphenation-German", Kind::Hyphenation,
        {{"Hyphenation-German/hyph-de.cphyph", 4000, crcOf(onCard) ^ 1u, true}});
  EXPECT_TRUE(FontInstaller::hasUpdate(catalog, 0));
}

TEST_F(FontInstallerTest, APacksFileAsTheManifestListsItIsNoUpdate) {
  const std::string onCard = bytesOf(4000, 1);
  Storage.put("/.crosspoint/hyphenation/hyph-de.cphyph", onCard);
  FontCatalog catalog;
  build(catalog, "Hyphenation-German", Kind::Hyphenation,
        {{"Hyphenation-German/hyph-de.cphyph", 4000, crcOf(onCard), true}});
  EXPECT_FALSE(FontInstaller::hasUpdate(catalog, 0));
}

TEST_F(FontInstallerTest, ALanguagePacksFileIsComparedByItsCrcToo) {
  const std::string onCard = bytesOf(11530, 2);
  Storage.put("/.crosspoint/lang/de.cplang", onCard);
  FontCatalog changed;
  build(changed, "Language-German", Kind::Language, {{"Language-German/de.cplang", 11530, crcOf(onCard) + 1u, true}});
  EXPECT_TRUE(FontInstaller::hasUpdate(changed, 0));
  FontCatalog same;
  build(same, "Language-German", Kind::Language, {{"Language-German/de.cplang", 11530, crcOf(onCard), true}});
  EXPECT_FALSE(FontInstaller::hasUpdate(same, 0));
}

// A manifest without CRCs (version 1) leaves the size to decide, as before.
TEST_F(FontInstallerTest, APacksFileWithoutAListedCrcGoesByItsSize) {
  Storage.put("/.crosspoint/lang/de.cplang", bytesOf(500, 3));
  FontCatalog catalog;
  build(catalog, "Language-German", Kind::Language, {{"Language-German/de.cplang", 500, 0, false}});
  HalFile::reads = 0;
  EXPECT_FALSE(FontInstaller::hasUpdate(catalog, 0));
  EXPECT_EQ(HalFile::reads, 0u);
}

// As a language pack converted from a 2.40 slot is: stored uncompressed, larger than the manifest's.
TEST_F(FontInstallerTest, APacksFileAtAnotherSizeIsAnUpdate) {
  const std::string onCard = bytesOf(30000, 4);
  Storage.put("/.crosspoint/lang/de.cplang", onCard);
  FontCatalog catalog;
  build(catalog, "Language-German", Kind::Language, {{"Language-German/de.cplang", 11530, crcOf(onCard), true}});
  EXPECT_TRUE(FontInstaller::hasUpdate(catalog, 0));
}

// A font's files can run to megabytes: at the manifest's size they are not read, whatever their CRC.
TEST_F(FontInstallerTest, AFontsFileAtItsSizeIsNoUpdateWhateverItsCrc) {
  const std::string onCard = bytesOf(4000, 5);
  Storage.put("/.crosspoint/fonts/Alpha/Alpha_10.cpfont", onCard);
  FontCatalog catalog;
  build(catalog, "Alpha", Kind::Font, {{"Alpha/Alpha_10.cpfont", 4000, crcOf(onCard) ^ 1u, true}});
  HalFile::reads = 0;
  EXPECT_FALSE(FontInstaller::hasUpdate(catalog, 0));
  EXPECT_EQ(HalFile::reads, 0u);
}

TEST_F(FontInstallerTest, AFontsFileAtAnotherSizeIsAnUpdate) {
  const std::string onCard = bytesOf(4000, 6);
  Storage.put("/.crosspoint/fonts/Alpha/Alpha_10.cpfont", onCard);
  FontCatalog catalog;
  build(catalog, "Alpha", Kind::Font, {{"Alpha/Alpha_10.cpfont", 4001, crcOf(onCard), true}});
  EXPECT_TRUE(FontInstaller::hasUpdate(catalog, 0));
}

// How the Font Manager's list, Check for updates and the web's list mark a family.
TEST_F(FontInstallerTest, AFamilyIsMarkedAsTheCardHoldsIt) {
  SdCardFontRegistry registry;
  const FontInstaller installer(registry);
  FontCatalog family;
  build(family, "Alpha", Kind::Font, {{"Alpha/Alpha_10.cpfont", 100, 1, true}});
  family.setInstalled(0, true);
  family.setHasUpdate(0, true);
  installer.markOnCard(family, 0);  // not on the card, whatever it was marked before
  EXPECT_FALSE(family.installed(0));
  EXPECT_FALSE(family.hasUpdate(0));

  Storage.putFolder("/.crosspoint/fonts/Alpha");
  Storage.put("/.crosspoint/fonts/Alpha/Alpha_10.cpfont", bytesOf(100, 1));
  installer.markOnCard(family, 0);
  EXPECT_TRUE(family.installed(0));
  EXPECT_FALSE(family.hasUpdate(0));

  Storage.put("/.crosspoint/fonts/Alpha/Alpha_10.cpfont", bytesOf(99, 1));
  installer.markOnCard(family, 0);
  EXPECT_TRUE(family.installed(0));
  EXPECT_TRUE(family.hasUpdate(0));
}

// CrossPoint's .cpfont family of a script has our TrueType family's name, in its own folder: with it on the card the
// Font Manager showed ours as installed, and a book's offer to download it did nothing.
TEST_F(FontInstallerTest, ACrossPointFamilyOfTheNameIsNotOurTrueTypeFamily) {
  SdCardFontRegistry registry;
  const FontInstaller installer(registry);
  FontCatalog ours;
  build(ours, "NotoSansBengali", Kind::Outline, {{"NotoSansBengali/NotoSansBengali-Regular.ttf", 100, 1, true}});
  Storage.putFolder("/.fonts/NotoSansBengali");
  registryIndex = 3;
  installer.markOnCard(ours, 0);
  EXPECT_FALSE(ours.installed(0));
  EXPECT_FALSE(ours.hasUpdate(0));

  // One the reader draws, wherever it is.
  registryOutline = true;
  installer.markOnCard(ours, 0);
  EXPECT_TRUE(ours.installed(0));

  // The reader's own .cpfont files in our folder: a download would replace them, so it is not offered as missing.
  registryOutline = false;
  Storage.putFolder("/.crosspoint/fonts/NotoSansBengali");
  installer.markOnCard(ours, 0);
  EXPECT_TRUE(ours.installed(0));
  EXPECT_TRUE(FontInstaller::holdsOwnFiles(ours, 0));
}

// A .cpfont family of the list is what CrossPoint has under its name.
TEST_F(FontInstallerTest, ACrossPointFamilyOfTheNameIsACpfontFamily) {
  SdCardFontRegistry registry;
  const FontInstaller installer(registry);
  FontCatalog family;
  build(family, "Alpha", Kind::Font, {{"Alpha/Alpha_10.cpfont", 100, 1, true}});
  registryIndex = 0;
  installer.markOnCard(family, 0);
  EXPECT_TRUE(family.installed(0));
}

// Only an outline family that the registry surely does not read as one: not after a card error, which says nothing.
TEST_F(FontInstallerTest, OnlyAnOutlineFamilyTheRegistryRefusesIsNotListed) {
  SdCardFontRegistry registry;
  const FontInstaller installer(registry);
  FontCatalog cpfont;
  build(cpfont, "Alpha", Kind::Font, {{"Alpha/Alpha_10.cpfont", 100, 1, true}});
  FontCatalog outline;
  {
    const auto feedOutline = [](FontCatalog::Builder& builder) {
      builder.beginFamily();
      builder.outline(true);
      builder.keepFamily("Huge", 4);
    };
    FontCatalog::Builder counter;
    feedOutline(counter);
    ASSERT_TRUE(outline.allocate(counter.size()));
    FontCatalog::Builder filler(outline);
    feedOutline(filler);
  }
  EXPECT_FALSE(installer.installedButNotListed(cpfont, 0));
  EXPECT_TRUE(installer.installedButNotListed(outline, 0));
  registryFinds = HalStorage::Found::Yes;
  EXPECT_FALSE(installer.installedButNotListed(outline, 0));
  registryFinds = HalStorage::Found::Unknown;
  EXPECT_FALSE(installer.installedButNotListed(outline, 0));
}

// The pieces the CRC is read in change nothing of what it is: the result the 128-byte reads gave, at every size around
// a piece's edges, in one read call per KB begun.
TEST_F(FontInstallerTest, TheCrcReadIn1KbPiecesIsTheOneReadIn128BytePieces) {
  for (const size_t n : {0u, 1u, 127u, 128u, 129u, 1023u, 1024u, 1025u, 4096u, 70001u}) {
    const std::string bytes = bytesOf(n, static_cast<uint32_t>(n) + 7u);
    Storage.put("/file.bin", bytes);
    HalFile::reads = 0;
    uint32_t crc = 0;
    ASSERT_TRUE(FontInstaller::computeFileCrc32("/file.bin", crc)) << n;
    EXPECT_EQ(crc, crcIn128ByteReads(bytes)) << n;
    EXPECT_EQ(crc, crcOf(bytes)) << n;
    EXPECT_EQ(HalFile::reads, (n + 1023) / 1024) << n;
  }
}

TEST_F(FontInstallerTest, TheShippedPacksHaveTheCrcThe128ByteReadsGave) {
  for (const char* file :
       {"Language-German/de.cplang", "Hyphenation-German/hyph-de.cphyph", "Hyphenation-Hindi/hyph-hi.cphyph"}) {
    const std::string bytes = readHostFile(std::string(SD_FONTS_DIR) + "/" + file);
    ASSERT_FALSE(bytes.empty()) << file;
    Storage.put("/pack", bytes);
    uint32_t crc = 0;
    ASSERT_TRUE(FontInstaller::computeFileCrc32("/pack", crc)) << file;
    EXPECT_EQ(crc, crcIn128ByteReads(bytes)) << file;
  }
}

// A read the card fails is not the end of the file: the CRC of what came before it would call a good file damaged.
TEST_F(FontInstallerTest, AFileTheCardFailsOnHasNoCrc) {
  Storage.put("/file.bin", bytesOf(3000, 8));
  for (const long failsFrom : {0L, 1024L, 2048L}) {
    HalFile::failReadsFrom = failsFrom;
    uint32_t crc = 0;
    EXPECT_FALSE(FontInstaller::computeFileCrc32("/file.bin", crc)) << failsFrom;
  }
  HalFile::failReadsFrom = -1;
  uint32_t crc = 0;
  EXPECT_TRUE(FontInstaller::computeFileCrc32("/file.bin", crc));
}

// Downloading a pack again is what helps when its file cannot be read, so it is offered; not once it can be.
TEST_F(FontInstallerTest, APackTheCardFailsOnIsOfferedAgainWhileItDoes) {
  const std::string onCard = bytesOf(4000, 9);
  Storage.put("/.crosspoint/lang/de.cplang", onCard);
  FontCatalog catalog;
  build(catalog, "Language-German", Kind::Language, {{"Language-German/de.cplang", 4000, crcOf(onCard), true}});
  HalFile::failReadsFrom = 1024;
  EXPECT_TRUE(FontInstaller::hasUpdate(catalog, 0));
  HalFile::failReadsFrom = -1;
  EXPECT_FALSE(FontInstaller::hasUpdate(catalog, 0));
}

// A deleted family is chosen nowhere any more: not as the reading font, not as the one for missing characters.
TEST_F(FontInstallerTest, ADeletedFamilyIsNoLongerChosen) {
  SdCardFontRegistry registry;
  FontInstaller installer(registry);
  const auto choose = [](const char* reading, const char* backup) {
    snprintf(SETTINGS.sdFontFamilyName, sizeof(SETTINGS.sdFontFamilyName), "%s", reading);
    snprintf(SETTINGS.backupFontFamilyName, sizeof(SETTINGS.backupFontFamilyName), "%s", backup);
    Storage.put("/.crosspoint/fonts/Alpha/Alpha.ttf", "x");
    Storage.putFolder("/.crosspoint/fonts/Alpha");
  };
  choose("Beta", "Alpha");
  EXPECT_EQ(FontInstaller::Error::OK, installer.deleteFamily("Alpha"));
  EXPECT_STREQ("Beta", SETTINGS.sdFontFamilyName);
  EXPECT_STREQ("", SETTINGS.backupFontFamilyName);
  choose("Alpha", "Beta");
  EXPECT_EQ(FontInstaller::Error::OK, installer.deleteFamily("Alpha"));
  EXPECT_STREQ("", SETTINGS.sdFontFamilyName);
  EXPECT_STREQ("Beta", SETTINGS.backupFontFamilyName);
}

// What the deleted family's last update could not clear away would come back as the family itself.
TEST_F(FontInstallerTest, ADeletedFamilyLeavesNothingSetAside) {
  Storage.putFolder("/.crosspoint/fonts/Alpha");
  Storage.put("/.crosspoint/fonts/Alpha/Alpha.ttf", "new");
  Storage.putFolder("/.crosspoint/fonts/Alpha__backup");
  Storage.put("/.crosspoint/fonts/Alpha__backup/Alpha.ttf", "old");
  SdCardFontRegistry registry;
  FontInstaller installer(registry);
  EXPECT_EQ(FontInstaller::Error::OK, installer.deleteFamily("Alpha"));
  EXPECT_TRUE(Storage.entries.empty());
}

TEST_F(FontInstallerTest, AnInstalledFamilyGivesWayOnlyToACompleteOne) {
  constexpr char kStaging[] = "/.crosspoint/fonts/Alpha__staging";
  for (const bool fails : {true, false}) {
    SCOPED_TRACE(fails ? "the new folder cannot be moved" : "it can");
    Storage.reset();
    Storage.putFolder("/.crosspoint/fonts/Alpha");
    Storage.put("/.crosspoint/fonts/Alpha/Alpha.ttf", "old");
    Storage.putFolder(kStaging);
    Storage.put(std::string(kStaging) + "/Alpha.ttf", "new");
    if (fails) Storage.failRenameFrom = {HalStorage::key(kStaging)};
    EXPECT_EQ(!fails, FontInstaller::installStagedFamily("Alpha", kStaging));
    EXPECT_EQ(fails ? "old" : "new", Storage.content("/.crosspoint/fonts/Alpha/Alpha.ttf"));
    EXPECT_FALSE(Storage.exists("/.crosspoint/fonts/Alpha__backup"));
  }
}

// Without this the folder made for one uploaded file would pass for the whole new family, and the family set aside
// would go as the old one.
TEST_F(FontInstallerTest, AnUploadIntoAFamilyThatACutInstallSetAsidePutsItBackFirst) {
  Storage.putFolder("/.crosspoint/fonts");
  Storage.putFolder("/.crosspoint/fonts/Alpha__backup");
  Storage.put("/.crosspoint/fonts/Alpha__backup/Alpha_12.cpfont", "old");
  SdCardFontRegistry registry;
  FontInstaller installer(registry);
  EXPECT_TRUE(installer.ensureFamilyDir("Alpha"));
  EXPECT_EQ("old", Storage.content("/.crosspoint/fonts/Alpha/Alpha_12.cpfont"));
  EXPECT_FALSE(Storage.exists("/.crosspoint/fonts/Alpha__backup"));
}

TEST_F(FontInstallerTest, AnUploadIntoAFamilyThatCannotBePutBackIsRefused) {
  constexpr char kAside[] = "/.crosspoint/fonts/Alpha__backup";
  Storage.putFolder("/.crosspoint/fonts");
  Storage.putFolder(kAside);
  Storage.put(std::string(kAside) + "/Alpha_12.cpfont", "old");
  Storage.failRenameFrom = {HalStorage::key(kAside)};
  SdCardFontRegistry registry;
  FontInstaller installer(registry);
  EXPECT_FALSE(installer.ensureFamilyDir("Alpha"));
  EXPECT_FALSE(Storage.exists("/.crosspoint/fonts/Alpha"));
  EXPECT_TRUE(Storage.exists(kAside));
}

// The CJK UI packs are installed as families, but opened by their path: no read of the font list puts them back.
TEST_F(FontInstallerTest, AnInterfacePackThatACutInstallSetAsideIsFoundAgain) {
  const std::string file = "/ChineseUI_" + std::to_string(cjk_ui_pack::FILE_POINTS) + ".cpfont";
  Storage.putFolder("/.crosspoint/fonts/ChineseUI__backup");
  Storage.put("/.crosspoint/fonts/ChineseUI__backup" + file, "old");
  CjkUiPack::release();
  CjkUiPack::setLanguage(Language::ZH);
  EXPECT_TRUE(CjkUiPack::covers(12, 0x4E00));
  EXPECT_EQ("old", Storage.content("/.crosspoint/fonts/ChineseUI" + file));
  CjkUiPack::release();
}

// The pack set aside was removed before the new one was tried, and after a power cut it is the only copy.
TEST_F(FontInstallerTest, APackThatACutInstallSetAsideOutlivesAFailedOne) {
  constexpr char kPack[] = "/.crosspoint/lang/de.cplang";
  FontCatalog catalog;
  build(catalog, "German", Kind::Language, {{"German/de.cplang", 3, 0, false}});
  Storage.putFolder("/.crosspoint/lang");
  Storage.put(std::string(kPack) + ".old", "old");
  Storage.putFolder("/staging");
  EXPECT_FALSE(FontInstaller::installStagedPack(catalog, 0, "/staging"));  // nothing was staged
  EXPECT_EQ("old", Storage.content(kPack));

  Storage.put("/staging/de.cplang", "new");
  EXPECT_TRUE(FontInstaller::installStagedPack(catalog, 0, "/staging"));
  EXPECT_EQ("new", Storage.content(kPack));
  EXPECT_FALSE(Storage.exists("/.crosspoint/lang/de.cplang.old"));
}

TEST_F(FontInstallerTest, AMissingFileHasNoCrc) {
  uint32_t crc = 0;
  EXPECT_FALSE(FontInstaller::computeFileCrc32("/missing.bin", crc));
}

}  // namespace
