// FontManifestReader: the glue the Font Manager, Check for updates and the web font API share -- the manifest file read
// in two streamed passes and handed over family by family, each checked and in an exactly sized FontCatalog.

#include <FontManifestParser.h>
#include <FontManifestReader.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "FailingArrayNew.h"

namespace {

// Stand-ins for FontInstaller's checks, with the same shape: a family name is 1-31 characters of
// [A-Za-z0-9_-]; a file name is 1-60 characters with no "..".
bool familyNameOk(const char* name) {
  const std::string n(name);
  if (n.empty() || n.size() > 31) return false;
  for (const char c : n) {
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') return false;
  }
  return true;
}

bool fileNameOk(const char* name) {
  const std::string n(name);
  return !n.empty() && n.size() <= 60 && n.find("..") == std::string::npos;
}

bool anyName(const char*) { return true; }

// The families a read handed over, each kept in the block it came in, and read by index as one list.
struct Families {
  std::vector<FontCatalog> all;

  size_t count() const { return all.size(); }
  bool empty() const { return all.empty(); }
  const char* name(const size_t i) const { return all[i].name(0); }
  const char* description(const size_t i) const { return all[i].description(0); }
  size_t fileCount(const size_t i) const { return all[i].fileCount(0); }
  size_t totalSize(const size_t i) const { return all[i].totalSize(0); }
  const char* fileName(const size_t i, const size_t j) const { return all[i].fileName(0, j); }
  const char* fileLocalName(const size_t i, const size_t j) const { return all[i].fileLocalName(0, j); }
  uint32_t fileSize(const size_t i, const size_t j) const { return all[i].fileSize(0, j); }
  uint32_t fileCrc32(const size_t i, const size_t j) const { return all[i].fileCrc32(0, j); }
  bool fileHasCrc32(const size_t i, const size_t j) const { return all[i].fileHasCrc32(0, j); }
  bool outline(const size_t i) const { return all[i].outline(0); }
  bool inDownloadAll(const size_t i) const { return all[i].inDownloadAll(0); }
  bool hyphenation(const size_t i) const { return all[i].hyphenation(0); }
  bool languagePack(const size_t i) const { return all[i].languagePack(0); }
  bool pack(const size_t i) const { return all[i].pack(0); }
};

// The strings of one family, with their terminators: with its records, all its block may hold.
size_t stringBytes(const FontCatalog& one) {
  size_t bytes = strlen(one.name(0)) + 1 + strlen(one.description(0)) + 1;
  for (size_t j = 0; j < one.fileCount(0); ++j) bytes += strlen(one.fileName(0, j)) + 1;
  return bytes;
}

struct Outcome {
  FontManifestStatus status = FontManifestStatus::Invalid;
  Families catalog;
  int checked = 0;
  size_t familiesBeforeChecked = 0;
  size_t largestBlock = 0;
  std::string baseUrl = "untouched";
  std::string failure;
  int version = -1;
};

Outcome readFile(HalFile& file, FontManifestReader::NameCheck familyCheck, FontManifestReader::NameCheck fileCheck,
                 const bool takesPacks) {
  FontManifestReader reader("TEST", familyCheck, fileCheck, takesPacks);
  Outcome out;
  FontManifestReader::FamilyVisitor visitor;
  visitor.ctx = &out;
  visitor.checked = [](void* ctx, const size_t largestBlock) {
    auto& o = *static_cast<Outcome*>(ctx);
    ++o.checked;
    o.familiesBeforeChecked = o.catalog.count();
    o.largestBlock = largestBlock;
  };
  visitor.family = [](void* ctx, FontCatalog& one) {
    auto& o = *static_cast<Outcome*>(ctx);
    // One family, alone in a block of exactly its size, no larger than was announced.
    EXPECT_EQ(one.count(), 1u);
    EXPECT_EQ(one.blockBytes(), FontCatalog::blockBytesFor({1, one.fileCount(0), stringBytes(one)})) << one.name(0);
    EXPECT_LE(one.blockBytes(), o.largestBlock) << one.name(0);
    o.catalog.all.emplace_back();
    o.catalog.all.back().swap(one);
  };
  out.status = reader.forEachFamily(file, visitor, out.baseUrl);
  out.failure = reader.failure() ? reader.failure() : "";
  out.version = reader.version();
  if (out.status == FontManifestStatus::Ok) {
    EXPECT_EQ(out.checked, 1);
  }
  EXPECT_EQ(out.familiesBeforeChecked, 0u);
  return out;
}

Outcome read(const std::string& json, FontManifestReader::NameCheck familyCheck = familyNameOk,
             FontManifestReader::NameCheck fileCheck = fileNameOk, const bool takesPacks = false) {
  HalFile file = HalFile::fromString(json);
  return readFile(file, familyCheck, fileCheck, takesPacks);
}

std::vector<std::string> names(const Families& catalog) {
  std::vector<std::string> out;
  for (size_t i = 0; i < catalog.count(); ++i) out.push_back(catalog.name(i));
  return out;
}

const std::string kManifest = R"({
  "version": 2,
  "baseUrl": "https://example.com/fonts/",
  "families": [
    {"name": "Alpha", "description": "First", "styles": ["regular"],
     "files": [{"name": "Alpha/Alpha_10.cpfont", "size": 1000, "crc32": 11},
               {"name": "Alpha/Alpha_12.cpfont", "size": 2000, "crc32": 22}]},
    {"name": "Beta", "description": "Second",
     "files": [{"name": "Beta/Beta_10.cpfont", "size": 3000}]}
  ]
})";

std::string slurp(const char* path) {
  std::ifstream in(path, std::ios::binary);
  EXPECT_TRUE(in.good()) << path;
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

}  // namespace

TEST(FontManifestReaderTest, BuildsEachFamilyWithItsFilesAndTotal) {
  const Outcome out = read(kManifest);
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  EXPECT_EQ(out.version, 2);
  EXPECT_EQ(out.baseUrl, "https://example.com/fonts/");
  const Families& catalog = out.catalog;
  ASSERT_EQ(catalog.count(), 2u);

  EXPECT_STREQ(catalog.name(0), "Alpha");
  EXPECT_STREQ(catalog.description(0), "First");
  ASSERT_EQ(catalog.fileCount(0), 2u);
  EXPECT_STREQ(catalog.fileName(0, 0), "Alpha/Alpha_10.cpfont");
  EXPECT_EQ(catalog.fileSize(0, 0), 1000u);
  EXPECT_TRUE(catalog.fileHasCrc32(0, 0));
  EXPECT_EQ(catalog.fileCrc32(0, 0), 11u);
  EXPECT_EQ(catalog.fileCrc32(0, 1), 22u);
  EXPECT_EQ(catalog.totalSize(0), 3000u);

  EXPECT_STREQ(catalog.name(1), "Beta");
  EXPECT_STREQ(catalog.description(1), "Second");
  ASSERT_EQ(catalog.fileCount(1), 1u);
  EXPECT_FALSE(catalog.fileHasCrc32(1, 0));
  EXPECT_EQ(catalog.fileCrc32(1, 0), 0u);
  EXPECT_EQ(catalog.totalSize(1), 3000u);

  for (const FontCatalog& one : catalog.all) {  // set by the callers afterwards
    EXPECT_FALSE(one.installed(0));
    EXPECT_FALSE(one.hasUpdate(0));
    EXPECT_FALSE(one.hasResumableDownload(0));
  }
}

// The first pass finds the largest of the families that pass their checks, so that one block fits each and the caller
// knows how large a record it needs: the entries that fail count for nothing, however large.
TEST(FontManifestReaderTest, TheLargestBlockIsThatOfTheFamiliesThatPassTheirChecks) {
  const Outcome out = read(R"({"version":2,"families":[
    {"name":"A","description":"longer than the others"},
    {"name":"bad name","description":")" +
                           std::string(300, 'd') + R"("},
    {"name":"Files","files":[{"name":"1.cpfont","size":1},{"name":"2.cpfont","size":1}]}
  ]})");
  ASSERT_EQ(out.status, FontManifestStatus::Ok);
  EXPECT_EQ(names(out.catalog), (std::vector<std::string>{"A", "Files"}));
  // Files' two files, and A's strings: room for either.
  EXPECT_EQ(out.largestBlock, FontCatalog::blockBytesFor({1, 2, sizeof("A") + sizeof("longer than the others")}));
}

// A family whose name or any file name fails its check is left out; the rest still load.
TEST(FontManifestReaderTest, LeavesOutFamiliesThatFailTheirChecks) {
  const std::string longName(200, 'x');
  const Outcome out = read(R"({"version":2,"families":[
    {"name":"Good","files":[{"name":"Good/Good_10.cpfont","size":1}]},
    {"name":"../evil","files":[{"name":"x.cpfont","size":1}]},
    {"name":"BadFile","files":[{"name":"ok.cpfont","size":1},{"name":"../../etc","size":1}]},
    {"name":"TooLong","files":[{"name":")" +
                           longName + R"(","size":1}]},
    {"name":"NotAnObject","files":[{"name":"ok.cpfont","size":1}, 42]},
    7,
    {"files":[{"name":"NoName/x.cpfont","size":1}]},
    {"name":"AlsoGood"}
  ]})");
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  EXPECT_EQ(names(out.catalog), (std::vector<std::string>{"Good", "AlsoGood"}));
  EXPECT_EQ(out.catalog.fileCount(0), 1u);
  EXPECT_STREQ(out.catalog.fileName(0, 0), "Good/Good_10.cpfont");
  EXPECT_EQ(out.catalog.fileCount(1), 0u);
}

// A family that is rejected after its description and files went into the block is taken back out,
// in the second pass too, where it is larger than the block: what follows it is intact.
TEST(FontManifestReaderTest, ARejectedFamilyLeavesTheNextIntact) {
  const Outcome out = read(R"({"version":2,"families":[
    {"description":")" + std::string(300, 'd') +
                           R"(","files":[{"name":"Bad/a.cpfont","size":5},{"name":"Bad/b.cpfont","size":6}],
     "name":"bad name"},
    {"name":"Kept","description":"Here","files":[{"name":"Kept/k.cpfont","size":7,"crc32":9}]}
  ]})");
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  ASSERT_EQ(out.catalog.count(), 1u);
  EXPECT_STREQ(out.catalog.name(0), "Kept");
  EXPECT_STREQ(out.catalog.description(0), "Here");
  ASSERT_EQ(out.catalog.fileCount(0), 1u);
  EXPECT_STREQ(out.catalog.fileName(0, 0), "Kept/k.cpfont");
  EXPECT_EQ(out.catalog.fileCrc32(0, 0), 9u);
  EXPECT_EQ(out.catalog.totalSize(0), 7u);
}

// No key order is assumed: a name after the files still names the family they belong to.
TEST(FontManifestReaderTest, TheNameMayComeLast) {
  const Outcome out =
      read(R"({"families":[{"files":[{"size":4,"name":"Late/l.cpfont"}],"description":"D","name":"Late"}],
               "version":1})");
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  ASSERT_EQ(out.catalog.count(), 1u);
  EXPECT_STREQ(out.catalog.name(0), "Late");
  EXPECT_STREQ(out.catalog.description(0), "D");
  EXPECT_STREQ(out.catalog.fileLocalName(0, 0), "l.cpfont");
  EXPECT_EQ(out.catalog.totalSize(0), 4u);
}

// A file name over the parser's buffer is rejected even when the check alone would pass it.
TEST(FontManifestReaderTest, AnOverflowedFileNameRejectsItsFamily) {
  const std::string longName(FontManifestParser::FILE_NAME_BUF_SIZE + 10, 'y');
  const Outcome out =
      read(R"({"version":2,"families":[{"name":"F","files":[{"name":")" + longName + R"(","size":1}]},{"name":"G"}]})",
           familyNameOk, anyName);
  ASSERT_EQ(out.status, FontManifestStatus::Ok);
  EXPECT_EQ(names(out.catalog), (std::vector<std::string>{"G"}));
}

// So is a family name too long for the reader to hold, which no family name check would pass anyway.
TEST(FontManifestReaderTest, AFamilyNameTooLongToHoldRejectsItsFamily) {
  const std::string fits(FontManifestReader::FAMILY_NAME_BUF_SIZE - 1, 'f');
  const std::string tooLong(FontManifestReader::FAMILY_NAME_BUF_SIZE, 't');
  const Outcome out =
      read(R"({"version":2,"families":[{"name":")" + tooLong + R"("},{"name":")" + fits + R"("}]})", anyName, anyName);
  ASSERT_EQ(out.status, FontManifestStatus::Ok);
  EXPECT_EQ(names(out.catalog), (std::vector<std::string>{fits}));
}

// A document that is no manifest is refused before `checked`: no family is handed over, and the caller can still answer
// with an error.
TEST(FontManifestReaderTest, AnInvalidDocumentIsRefusedBeforeTheFirstFamily) {
  for (const std::string& json : {
           kManifest.substr(0, kManifest.size() / 2),                        // cut short
           std::string(R"({"version":2,"families":[{"name":nope}]})"),       // not JSON
           std::string(""),                                                  // empty
           R"({"version":2,"baseUrl":")" + std::string(300, 'u') + R"("})",  // base URL too long
       }) {
    SCOPED_TRACE(json.substr(0, 60));
    const Outcome out = read(json);
    EXPECT_EQ(out.status, FontManifestStatus::Invalid);
    EXPECT_FALSE(out.failure.empty());
    EXPECT_EQ(out.checked, 0);
    EXPECT_TRUE(out.catalog.empty());
    EXPECT_EQ(out.baseUrl, "");
  }
}

TEST(FontManifestReaderTest, AnUnreadableFileIsInvalid) {
  HalFile file;  // no backing data: seek and read fail
  const Outcome out = readFile(file, familyNameOk, fileNameOk, false);
  EXPECT_EQ(out.status, FontManifestStatus::Invalid);
  EXPECT_EQ(out.checked, 0);
  EXPECT_FALSE(out.failure.empty());
}

// Only versions 1 to 3 are read; any other is refused before the first family, with the version found.
TEST(FontManifestReaderTest, OnlyVersions1To3AreAccepted) {
  Outcome out = read(R"({"version":4,"families":[{"name":"A"}]})");
  EXPECT_EQ(out.status, FontManifestStatus::UnsupportedVersion);
  EXPECT_EQ(out.version, 4);
  EXPECT_EQ(out.checked, 0);
  EXPECT_TRUE(out.catalog.empty());
  EXPECT_EQ(out.baseUrl, "");

  out = read(R"({"families":[{"name":"A"}]})");
  EXPECT_EQ(out.status, FontManifestStatus::UnsupportedVersion);
  EXPECT_EQ(out.version, 0);

  out = read(R"({"version":1,"families":[{"name":"A"}]})");
  EXPECT_EQ(out.status, FontManifestStatus::Ok);
  EXPECT_EQ(names(out.catalog), (std::vector<std::string>{"A"}));

  out = read(R"({"version":3,"families":[{"name":"A"}]})");
  EXPECT_EQ(out.status, FontManifestStatus::Ok);
  EXPECT_EQ(names(out.catalog), (std::vector<std::string>{"A"}));
}

// A manifest whose every family fails its checks is an empty list, not an error.
TEST(FontManifestReaderTest, NoFamilyThatPassesIsAnEmptyList) {
  const Outcome out = read(R"({"version":2,"baseUrl":"https://x/","families":[{"name":"bad name"}]})");
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  EXPECT_TRUE(out.catalog.empty());
  EXPECT_EQ(out.baseUrl, "https://x/");
}

// No block for a family: no family is handed over any more, and the call says why.
TEST(FontManifestReaderTest, ABlockTheHeapCannotGiveIsOutOfMemory) {
  const FailingArrayNew noHeap(1);
  const Outcome out = read(kManifest);
  EXPECT_EQ(out.status, FontManifestStatus::OutOfMemory);
  EXPECT_EQ(out.failure, "out of memory");
  EXPECT_EQ(out.checked, 1);
  EXPECT_TRUE(out.catalog.empty());
  EXPECT_EQ(out.baseUrl, "");
}

// A family's files and strings must fit its block's 16-bit counts; the manifest's all together need not.
TEST(FontManifestReaderTest, OnlyOneFamilysSizeIsLimitedNotTheManifests) {
  const std::string part(400, 'd');
  std::string many = R"({"version":2,"families":[)";
  for (int i = 0; i < 300; ++i) {
    many += (i ? "," : "") + (R"({"name":"F)" + std::to_string(i)) + R"(","description":")" + part + R"("})";
  }
  const Outcome all = read(many + "]}");
  ASSERT_EQ(all.status, FontManifestStatus::Ok) << all.failure;
  EXPECT_EQ(all.catalog.count(), 300u);

  std::string one = R"({"version":2,"families":[{"name":"Huge","files":[)";
  for (int i = 0; i < 1300; ++i) {
    one +=
        (i ? "," : "") + (R"({"name":")" + std::to_string(10000 + i)) + std::string(47, 'x') + R"(.cpfont","size":1})";
  }
  const Outcome huge = read(one + "]}]}");
  EXPECT_EQ(huge.status, FontManifestStatus::OutOfMemory);
  EXPECT_EQ(huge.failure, "font family too large");
  EXPECT_EQ(huge.checked, 0);
}

// The shipped manifest, end to end: every family loads, each with the sum of its file sizes. Structural checks only, so
// regenerating the manifest does not break them.
TEST(FontManifestReaderTest, ReadsTheShippedManifest) {
  std::ifstream in(FONT_MANIFEST_PATH, std::ios::binary);
  ASSERT_TRUE(in.good()) << FONT_MANIFEST_PATH;
  const std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

  const Outcome out = read(json);
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  EXPECT_EQ(out.version, 2);
  EXPECT_EQ(out.baseUrl, "https://raw.githubusercontent.com/jpirnay/witchhunt-reader/master/assets/sd-fonts/");
  const Families& catalog = out.catalog;
  ASSERT_GT(catalog.count(), 0u);
  for (size_t i = 0; i < catalog.count(); ++i) {
    size_t sum = 0;
    for (size_t j = 0; j < catalog.fileCount(i); ++j) {
      sum += catalog.fileSize(i, j);
      EXPECT_TRUE(catalog.fileHasCrc32(i, j)) << catalog.fileName(i, j);
    }
    EXPECT_GT(sum, 0u) << catalog.name(i);
    EXPECT_EQ(catalog.totalSize(i), sum) << catalog.name(i);
  }
  for (size_t i = 0; i < catalog.count(); ++i) {
    EXPECT_NE(*catalog.name(i), '\0') << i;
    for (size_t j = 0; j < catalog.fileCount(i); ++j) {
      EXPECT_NE(*catalog.fileName(i, j), '\0') << catalog.name(i);
      EXPECT_NE(*catalog.fileLocalName(i, j), '\0') << catalog.name(i);
    }
  }
}

// Version 3 names each family's format. An outline family (ttf or otf) is marked, and a family may say it is not
// part of "Download all"; a family that says neither is a .cpfont family that is.
TEST(FontManifestReaderTest, AnOutlineFamilyIsMarkedAndMayStayOutOfDownloadAll) {
  const Outcome out = read(R"({"version":3,"baseUrl":"https://x/","families":[
    {"name":"Alpha","format":"cpfont","files":[{"name":"Alpha/Alpha_10.cpfont","size":1}]},
    {"name":"Beta","files":[{"name":"Beta/Beta_10.cpfont","size":1}]},
    {"name":"Gamma","format":"ttf","files":[{"name":"Gamma/Gamma-Regular.ttf","size":2}]},
    {"name":"NotoSansJP","format":"otf","inDownloadAll":false,
     "files":[{"name":"NotoSansJP/NotoSansJP-Regular.OTF","size":3}]}
  ]})");
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  EXPECT_EQ(out.version, 3);
  const Families& catalog = out.catalog;
  ASSERT_EQ(names(catalog), (std::vector<std::string>{"Alpha", "Beta", "Gamma", "NotoSansJP"}));
  EXPECT_FALSE(catalog.outline(0));
  EXPECT_FALSE(catalog.outline(1));
  EXPECT_TRUE(catalog.outline(2));
  EXPECT_TRUE(catalog.outline(3));
  EXPECT_TRUE(catalog.inDownloadAll(0));
  EXPECT_TRUE(catalog.inDownloadAll(1));
  EXPECT_TRUE(catalog.inDownloadAll(2));
  EXPECT_FALSE(catalog.inDownloadAll(3));
  EXPECT_STREQ(catalog.fileLocalName(3, 0), "NotoSansJP-Regular.OTF");
}

// A format a newer app may add is not an error: the family is for firmware that knows it, and takes no room.
TEST(FontManifestReaderTest, AFamilyOfAFormatThisReaderDoesNotKnowIsLeftOut) {
  const Outcome out = read(R"({"version":3,"families":[
    {"name":"Future","format":"woff2","files":[{"name":"Future/Future.woff2","size":1}]},
    {"name":"Fine","format":"cpfont","files":[{"name":"Fine/Fine_10.cpfont","size":1}]}
  ]})");
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  EXPECT_EQ(names(out.catalog), (std::vector<std::string>{"Fine"}));
  EXPECT_EQ(out.largestBlock, out.catalog.all[0].blockBytes());
}

// A family's files are all of its format's kind; one that is not, or whose name is no kind at all, rejects the family.
TEST(FontManifestReaderTest, AFileNotOfItsFamilysFormatRejectsTheFamily) {
  const Outcome out = read(R"({"version":3,"families":[
    {"name":"OtfWithTtf","format":"otf","files":[{"name":"OtfWithTtf/a.ttf","size":1}]},
    {"name":"NoFormatWithOtf","files":[{"name":"NoFormatWithOtf/a.otf","size":1}]},
    {"name":"OtfPart","format":"otf","files":[{"name":"OtfPart/x.otf.part","size":1}]},
    {"name":"Fine","format":"cpfont","files":[{"name":"Fine/Fine_10.cpfont","size":1}]}
  ]})");
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  EXPECT_EQ(names(out.catalog), (std::vector<std::string>{"Fine"}));
  EXPECT_EQ(out.largestBlock, out.catalog.all[0].blockBytes());
}

// The format may follow the files, and the last one given wins; the family is judged when it closes.
TEST(FontManifestReaderTest, TheFormatMayFollowTheFilesAndTheLastOneWins) {
  const Outcome out = read(R"({"version":3,"families":[
    {"name":"Late","files":[{"name":"Late/Late-Regular.otf","size":1}],"format":"otf"},
    {"name":"Twice","format":"otf","files":[{"name":"Twice/Twice_10.cpfont","size":1}],"format":"cpfont"}
  ]})");
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  ASSERT_EQ(names(out.catalog), (std::vector<std::string>{"Late", "Twice"}));
  EXPECT_TRUE(out.catalog.outline(0));
  EXPECT_FALSE(out.catalog.outline(1));
}

// The shipped version 3 manifest, end to end: the eight CJK families are outline and out of "Download all"; the rest
// are the .cpfont families, in it.
TEST(FontManifestReaderTest, ReadsTheShippedV3Manifest) {
  const Outcome out = read(slurp(FONT_MANIFEST_V3_PATH));
  ASSERT_EQ(out.status, FontManifestStatus::Ok) << out.failure;
  EXPECT_EQ(out.version, 3);
  EXPECT_EQ(out.baseUrl, "https://raw.githubusercontent.com/jpirnay/witchhunt-reader/master/assets/sd-fonts/");
  const Families& catalog = out.catalog;

  const std::vector<std::string> cjk = {"NotoSansJP",  "NotoSansKR",  "NotoSansSC",  "NotoSansTC",
                                        "NotoSerifJP", "NotoSerifKR", "NotoSerifSC", "NotoSerifTC"};
  // Plus the twenty Indic ones.
  std::vector<std::string> trueTypeFamilies = {"NotoNaskhArabic", "NotoSansArabic",  "NotoSansHebrew",
                                               "NotoSerifHebrew", "NotoSansMyanmar", "NotoSerifMyanmar"};
  for (const char* face : {"NotoSans", "NotoSerif"}) {
    for (const char* script : {"Devanagari", "Bengali", "Gurmukhi", "Gujarati", "Oriya", "Tamil", "Telugu", "Kannada",
                               "Malayalam", "Sinhala"}) {
      trueTypeFamilies.push_back(std::string(face) + script);
    }
  }
  size_t outlines = 0;
  size_t trueType = 0;
  size_t uiPacks = 0;
  for (size_t i = 0; i < catalog.count(); ++i) {
    const std::string name = catalog.name(i);
    EXPECT_NE(name, "NotoSansCJK");
    EXPECT_NE(name, "NotoSerifCJK");
    EXPECT_NE(name, "NotoSansHangul");
    if (std::find(cjk.begin(), cjk.end(), name) != cjk.end()) {
      ++outlines;
      EXPECT_TRUE(catalog.outline(i)) << name;
      EXPECT_FALSE(catalog.inDownloadAll(i)) << name;
      ASSERT_EQ(catalog.fileCount(i), 1u) << name;
      EXPECT_EQ(std::string(catalog.fileName(i, 0)), name + "/" + name + "-Regular.otf");
      EXPECT_TRUE(catalog.fileHasCrc32(i, 0)) << name;
    } else if (std::find(trueTypeFamilies.begin(), trueTypeFamilies.end(), name) != trueTypeFamilies.end()) {
      ++outlines;
      ++trueType;
      EXPECT_TRUE(catalog.outline(i)) << name;
      EXPECT_FALSE(catalog.inDownloadAll(i)) << name;
      ASSERT_EQ(catalog.fileCount(i), 2u) << name;
      // The manifest lists a family's files by name, so Bold comes before Regular.
      std::vector<std::string> files = {catalog.fileName(i, 0), catalog.fileName(i, 1)};
      std::sort(files.begin(), files.end());
      EXPECT_EQ(files[0], name + "/" + name + "-Bold.ttf");
      EXPECT_EQ(files[1], name + "/" + name + "-Regular.ttf");
      EXPECT_TRUE(catalog.fileHasCrc32(i, 0)) << name;
      EXPECT_TRUE(catalog.fileHasCrc32(i, 1)) << name;
    } else if (name == "ChineseUI" || name == "ChineseTradUI" || name == "JapaneseUI" || name == "KoreanUI") {
      // The CJK UI packs (format "uipack"): .cpfont files the interface draws from, not one of "Download all".
      ++uiPacks;
      EXPECT_FALSE(catalog.outline(i)) << name;
      EXPECT_FALSE(catalog.inDownloadAll(i)) << name;
      EXPECT_EQ(catalog.fileCount(i), 1u) << name;  // both sizes, one file
    } else {
      EXPECT_FALSE(catalog.outline(i)) << name;
      EXPECT_TRUE(catalog.inDownloadAll(i)) << name;
    }
  }
  EXPECT_EQ(uiPacks, 4u);
  EXPECT_EQ(outlines, 34u);
  EXPECT_EQ(trueType, 26u);
  // What the Font Manager holds of the list: a memory budget with real headroom, not an exact value (455 B today).
  RecordProperty("largestBlock", static_cast<int>(out.largestBlock));
  EXPECT_LE(out.largestBlock, 1024u);
}

// An older reader sees what it always saw: a version 2 document of .cpfont families, no mention of format.
TEST(FontManifestReaderTest, TheShippedVersion2ManifestListsCpfontFamiliesOnly) {
  const std::string v2Text = slurp(FONT_MANIFEST_PATH);
  EXPECT_EQ(v2Text.find(R"("format")"), std::string::npos);
  EXPECT_EQ(v2Text.find("inDownloadAll"), std::string::npos);

  const Outcome v2 = read(v2Text);
  ASSERT_EQ(v2.status, FontManifestStatus::Ok) << v2.failure;
  EXPECT_EQ(v2.version, 2);
  for (size_t i = 0; i < v2.catalog.count(); ++i) {
    const std::string name = v2.catalog.name(i);
    EXPECT_NE(name, "NotoSansCJK");
    EXPECT_NE(name, "NotoSerifCJK");
    EXPECT_NE(name, "NotoSansHangul");
    for (size_t j = 0; j < v2.catalog.fileCount(i); ++j) {
      const std::string file = v2.catalog.fileName(i, j);
      ASSERT_GT(file.size(), 7u);
      EXPECT_EQ(file.substr(file.size() - 7), ".cpfont") << file;
    }
  }
  const Outcome v3 = read(slurp(FONT_MANIFEST_V3_PATH));
  ASSERT_EQ(v3.status, FontManifestStatus::Ok) << v3.failure;
  // The 34 outline families and the four UI packs are v3's alone.
  EXPECT_EQ(v2.catalog.count(), v3.catalog.count() - 34 - 4);
}

TEST(FontManifestReaderTest, TheManifestUrlIsTheV3ManifestOnMaster) {
  EXPECT_STREQ(FONT_MANIFEST_URL,
               "https://raw.githubusercontent.com/jpirnay/witchhunt-reader/master/assets/sd-fonts/fonts-v3.json");
}

// The shipped fonts-v3.json as the Font Manager and the web font API read it: after the fonts the 26 UI language
// packs, each a family of one <code>.cplang, then the 31 hyphenation packs, each of one hyph-<code>.cphyph; flagged,
// out of "Download all", no outline family. A reader that takes no packs reads it without them.
TEST(FontManifestReaderTest, TheShippedManifestListsTheLanguageAndHyphenationPacksAfterTheFonts) {
  std::ifstream in(FONT_MANIFEST_V3_PATH, std::ios::binary);
  const std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const Outcome fontManager = read(json, familyNameOk, fileNameOk, /*takesPacks=*/true);
  const Outcome web = read(json);
  ASSERT_EQ(fontManager.status, FontManifestStatus::Ok);
  ASSERT_EQ(web.status, FontManifestStatus::Ok);
  const Families& all = fontManager.catalog;
  size_t languages = 0;
  size_t hyphenation = 0;
  for (size_t i = 0; i < all.count(); ++i) {
    if (!all.pack(i)) {
      EXPECT_EQ(languages + hyphenation, 0u) << "a font after the packs: " << all.name(i);
      continue;
    }
    SCOPED_TRACE(all.name(i));
    EXPECT_FALSE(all.hyphenation(i) && all.languagePack(i));
    EXPECT_FALSE(all.outline(i));
    EXPECT_FALSE(all.inDownloadAll(i));
    ASSERT_EQ(all.fileCount(i), 1u);
    const std::string local = all.fileLocalName(i, 0);
    if (all.languagePack(i)) {
      EXPECT_EQ(hyphenation, 0u) << "a language pack after the hyphenation packs";
      ++languages;
      EXPECT_EQ(std::string(all.name(i)).rfind("Language-", 0), 0u);
      EXPECT_EQ(local.size(), 9u);  // de.cplang
      EXPECT_EQ(local.substr(2), ".cplang");
      continue;
    }
    ++hyphenation;
    EXPECT_EQ(std::string(all.name(i)).rfind("Hyphenation-", 0), 0u);
    EXPECT_EQ(local.size(), 14u);
    EXPECT_EQ(local.rfind("hyph-", 0), 0u);
  }
  EXPECT_EQ(languages, 31u);
  EXPECT_EQ(hyphenation, 32u);
  EXPECT_EQ(web.catalog.count(), all.count() - languages - hyphenation);
  for (size_t i = 0; i < web.catalog.count(); ++i) EXPECT_FALSE(web.catalog.pack(i));
  // The files hold every string the records do not cut: a list row takes the longest name and description whole.
  for (size_t i = 0; i < all.count(); ++i) {
    EXPECT_LT(strlen(all.name(i)), 32u) << all.name(i);
    EXPECT_LT(strlen(all.description(i)), 96u) << all.name(i);
  }
}
