// A name with its escapes in the archive too: "das%20Bild.png" for the picture the book writes "das%20Bild.png". The
// standard has "das Bild.png" there, which is what the reader looks for, so a chapter, a picture, a stylesheet or a
// font with such a name was not found.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "HalStorage.h"
#include "StoredZipWriter.h"
#include "ZipFile.h"

namespace {

class ZipEscapedNames : public ::testing::Test {
 protected:
  void SetUp() override {
    path_ =
        (std::filesystem::temp_directory_path() / ("zip_escaped_names_" + std::to_string(getpid()) + ".zip")).string();
  }
  void TearDown() override {
    std::error_code ec;
    std::filesystem::remove(path_, ec);
  }

  // An archive of these names, each entry's data its own name.
  void write(const std::vector<std::string>& names) {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    for (const std::string& name : names) zip.add(name, name);
    zip.write(path_);
  }

  // The name of the entry a lookup of `wanted` finds, by its data; empty when there is none.
  std::string found(const std::string& wanted) {
    ZipFile zip(path_);
    return found(zip, wanted);
  }
  static std::string found(ZipFile& zip, const std::string& wanted) {
    ZipFile::FileStatSlim stat = {};
    if (!zip.loadFileStatSlim(wanted.c_str(), &stat)) return {};
    size_t size = 0;
    uint8_t* const data = zip.readFileToMemory(wanted.c_str(), &size);
    if (data == nullptr) return "no data";
    std::string name(reinterpret_cast<const char*>(data), size);
    free(data);
    EXPECT_EQ(name.size(), stat.uncompressedSize);
    return name;
  }

  // What one lookup reads: walks of the central directory, and the entries in them.
  ZipScanStats cost(const std::string& wanted) {
    ZipFile zip(path_);
    zipScanStats() = {};
    ZipFile::FileStatSlim stat = {};
    zip.loadFileStatSlim(wanted.c_str(), &stat);
    return zipScanStats();
  }

  std::string path_;
};

TEST_F(ZipEscapedNames, AnEntryIsFoundByTheNameItsEscapesStandFor) {
  write({"OEBPS/das%20Kapitel.xhtml", "OEBPS/Gr%C3%B6%c3%9Fe.png", "OEBPS/100%25.png", "OEBPS/a%26b.css",
         "OEBPS/Meine%20Bilder/x%201.png", "OEBPS/no%5b1%5D.ttf", "OEBPS/Teil%7E1.xhtml", "OEBPS/deep%2Fx%202.png"});
  EXPECT_EQ(found("OEBPS/das Kapitel.xhtml"), "OEBPS/das%20Kapitel.xhtml");
  EXPECT_EQ(found("OEBPS/Größe.png"), "OEBPS/Gr%C3%B6%c3%9Fe.png");
  EXPECT_EQ(found("OEBPS/100%.png"), "OEBPS/100%25.png");
  EXPECT_EQ(found("OEBPS/a&b.css"), "OEBPS/a%26b.css");
  EXPECT_EQ(found("OEBPS/Meine Bilder/x 1.png"), "OEBPS/Meine%20Bilder/x%201.png");
  EXPECT_EQ(found("OEBPS/no[1].ttf"), "OEBPS/no%5b1%5D.ttf");
  EXPECT_EQ(found("OEBPS/Teil~1.xhtml"), "OEBPS/Teil%7E1.xhtml") << "older encoders escape it";
  EXPECT_EQ(found("OEBPS/deep/x 2.png"), "OEBPS/deep%2Fx%202.png") << "the book's address of it is decoded as well";
  // In another case too, as a name without escapes is.
  EXPECT_EQ(found("oebps/Das kapitel.XHTML"), "OEBPS/das%20Kapitel.xhtml");
}

TEST_F(ZipEscapedNames, AFolderMayBeAskedForAsItIsWritten) {
  // The package document's folder is taken from the archive as it stands there, the names in it are decoded.
  write({"My%20Book/das%20Kapitel.xhtml", "My%20Book/plain.xhtml"});
  EXPECT_EQ(found("My%20Book/das Kapitel.xhtml"), "My%20Book/das%20Kapitel.xhtml");
  EXPECT_EQ(found("My Book/das Kapitel.xhtml"), "My%20Book/das%20Kapitel.xhtml");
  EXPECT_EQ(found("My Book/plain.xhtml"), "My%20Book/plain.xhtml");
}

TEST_F(ZipEscapedNames, TheEntryOfThatVeryNameComesFirst) {
  // Whichever stands first in the archive, and wherever the lookup before it ended.
  for (const bool escapedFirst : {true, false}) {
    write(escapedFirst ? std::vector<std::string>{"a%20b.png", "c.png", "a b.png", "d.png"}
                       : std::vector<std::string>{"a b.png", "c.png", "a%20b.png", "d.png"});
    ZipFile zip(path_);
    for (const char* const before : {"mimetype", "c.png", "d.png"}) {
      ASSERT_EQ(found(zip, before), before == std::string("mimetype") ? "application/epub+zip" : before);
      EXPECT_EQ(found(zip, "a b.png"), "a b.png") << before;
      EXPECT_EQ(found(zip, "a%20b.png"), "a%20b.png") << before;
    }
    // In another case still ahead of the escaped one.
    EXPECT_EQ(found("A B.png"), "a b.png");
  }
}

TEST_F(ZipEscapedNames, NothingElseIsTakenForIt) {
  write({"das%20Bild.png", "100%.png", "50%4.png", "deep/das%20Blatt.css"});
  EXPECT_EQ(found("das Bild.pn"), "");
  EXPECT_EQ(found("das Bild.png2"), "");
  EXPECT_EQ(found("as Bild.png"), "");
  EXPECT_EQ(found("das Blatt.css"), "");
  EXPECT_EQ(found("deep/das Blatt.css/x"), "");
  EXPECT_EQ(found("deep"), "");
  EXPECT_EQ(found("das%2520Bild.png"), "") << "escaped once more names another file";
  EXPECT_EQ(found("100%.png"), "100%.png") << "a % that starts no escape";
  EXPECT_EQ(found("50%4.png"), "50%4.png");
}

TEST_F(ZipEscapedNames, ANameThatIsThereCostsNoSecondWalk) {
  std::vector<std::string> names;
  for (int i = 0; i < 1700; i++) names.push_back("OEBPS/Kapitel " + std::to_string(i) + ".xhtml");
  write(names);
  ZipScanStats all;
  for (const std::string& name : names) {
    const ZipScanStats one = cost(name);
    all.walks += one.walks;
    all.entries += one.entries;
  }
  // From the first entry each time: "mimetype" and those up to the one looked for.
  EXPECT_EQ(all.walks, 1700u);
  EXPECT_EQ(all.entries, 1700u * 1701u / 2 + 1700u);
  // One that is not there: again only when its name could be written with escapes.
  EXPECT_EQ(cost("META-INF/encryption.xml").entries, 1701u);
  EXPECT_EQ(cost("OEBPS/Kapitel_1.2-3.xhtml").entries, 1701u);
  EXPECT_EQ(cost("OEBPS/Kapitel 1700.xhtml").entries, 2u * 1701u);
}

// The stats of many names at once (a long book's chapters).
class ZipEscapedNamesAtOnce : public ZipEscapedNames {
 protected:
  // The entries found for `wanted`, by their data's size; 0 for none.
  std::vector<uint32_t> sizes(const std::vector<std::string>& wanted) {
    ZipFile zip(path_);
    std::vector<ZipFile::StatTarget> targets;
    for (const std::string& name : wanted) targets.push_back(ZipFile::StatTarget::named(name));
    std::sort(targets.begin(), targets.end(), ZipFile::StatTarget::before);
    uint8_t window[1024];
    zipScanStats() = {};
    count_ = zip.fillFileStats(targets.data(), targets.size(), window, sizeof(window));
    std::vector<uint32_t> out;
    for (const std::string& name : wanted) {
      const auto* t = ZipFile::StatTarget::find(targets.data(), targets.data() + targets.size(), name);
      out.push_back(t != nullptr && t->found() ? t->uncompressedSize : 0);
    }
    return out;
  }
  void TearDown() override {
    HalFile::failReadAt = -1;
    ZipEscapedNames::TearDown();
  }
  int count_ = 0;
};

TEST_F(ZipEscapedNamesAtOnce, AreFoundInASecondWalk) {
  std::vector<std::string> names, wanted;
  std::vector<uint32_t> right;
  for (int i = 0; i < 300; i++) {
    names.push_back("My%20Book/Kapitel%20" + std::to_string(i) + ".xhtml");
    wanted.push_back("My Book/Kapitel " + std::to_string(i) + ".xhtml");
    right.push_back(static_cast<uint32_t>(names.back().size()));  // an entry's data is its name
  }
  write(names);
  EXPECT_EQ(sizes(wanted), right);
  EXPECT_EQ(count_, 300);
  EXPECT_EQ(zipScanStats().walks, 2u);
  // Names that are right, and one that is missing: none for them.
  EXPECT_EQ(sizes(names), right);
  EXPECT_EQ(zipScanStats().walks, 1u);
  write(wanted);
  wanted.push_back("My Book/none.xhtml");
  sizes(wanted);
  EXPECT_EQ(count_, 300);
  EXPECT_EQ(zipScanStats().walks, 1u) << "no entry has an escape";
}

TEST_F(ZipEscapedNamesAtOnce, TheEntryOfThatVeryNameComesFirst) {
  // "ab c.png" and "x.png" are there too, so that no walk ends before both spellings were seen.
  for (const bool escapedFirst : {true, false}) {
    write(escapedFirst ? std::vector<std::string>{"a%20b.png", "a b.png", "x.png"}
                       : std::vector<std::string>{"a b.png", "a%20b.png", "x.png"});
    EXPECT_EQ(sizes({"a b.png", "x.png"}), (std::vector<uint32_t>{7, 5})) << escapedFirst;
    EXPECT_EQ(count_, 2);
    EXPECT_EQ(sizes({"a b.png", "a%20b.png"}), (std::vector<uint32_t>{7, 9})) << escapedFirst;
    EXPECT_EQ(sizes({"a b.png", "none.png"}), (std::vector<uint32_t>{7, 0})) << escapedFirst;
    EXPECT_EQ(count_, 1);
  }
}

TEST_F(ZipEscapedNamesAtOnce, NoneIsTakenFromAPartOfTheDirectory) {
  std::vector<std::string> names = {"a%20b.png"};
  for (int i = 100; i < 200; i++) names.push_back("img/" + std::to_string(i) + ".png");
  names.push_back("a b.png");
  write(names);
  uint32_t directory = 0;
  {
    ZipFile zip(path_);
    ASSERT_NE(zip.loadDetails(), nullptr);
    directory = zip.details().centralDirOffset;
  }
  HalFile::failReadAt = static_cast<long>(directory + 1024);
  EXPECT_EQ(sizes({"a b.png"}), std::vector<uint32_t>{0}) << "the entry of that very name was not read";
  HalFile::failReadAt = -1;
  EXPECT_EQ(sizes({"a b.png"}), std::vector<uint32_t>{7});
}

}  // namespace
