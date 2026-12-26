// Which EPUB is another copy of a book: what a catalog's download asks before it takes the place of a file of its name.
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "Epub.h"
#include "StoredZipWriter.h"

namespace fs = std::filesystem;

namespace {

class SameBook : public testing::Test {
 protected:
  fs::path work;

  void SetUp() override {
    work = fs::temp_directory_path() / ("same_book_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  std::string path(const std::string& name) const { return (work / name).string(); }

  // A book with nothing but its package document: `identifiers` as they stand in <metadata>.
  std::string book(const std::string& name, const std::string& identifiers, const std::string& title,
                   const std::string& author, const std::string& manifest = "") const {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?><container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile "
            "full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>");
    zip.add("OEBPS/content.opf",
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">" +
                identifiers + "<dc:title>" + title + "</dc:title><dc:creator>" + author +
                "</dc:creator></metadata><manifest>" + manifest + "</manifest><spine/></package>");
    zip.write(path(name));
    return path(name);
  }
};

// As the download asks (src/util/OpdsOlderCopy.cpp).
bool isSameBook(const std::string& path, const std::string& otherPath) {
  PackageMetadata one;
  PackageMetadata other;
  return Epub(path, "").readPackageMetadata(one) && Epub(otherPath, "").readPackageMetadata(other) &&
         one.isSameBook(other);
}

const std::string kId = "<dc:identifier id=\"id\">urn:uuid:1</dc:identifier>";

}  // namespace

TEST_F(SameBook, ANewerCopyOfABookIsTheSameBook) {
  const std::string old = book("a.epub", kId, "Poems", "Ada");
  const std::string newer = book("b.epub", "<dc:identifier>isbn:2</dc:identifier>" + kId, "Poems", "Ada",
                                 "<item id=\"x\" href=\"x.xhtml\" media-type=\"application/xhtml+xml\"/>");
  EXPECT_TRUE(isSameBook(newer, old));
}

TEST_F(SameBook, AnotherIdentifierTitleOrAuthorIsAnotherBook) {
  const std::string old = book("a.epub", kId, "Poems", "Ada");
  EXPECT_FALSE(isSameBook(book("b.epub", "<dc:identifier id=\"id\">urn:uuid:2</dc:identifier>", "Poems", "Ada"), old));
  // One identifier for all the volumes of an edition, or for every book a tool made.
  EXPECT_FALSE(isSameBook(book("c.epub", kId, "Poems, volume 2", "Ada"), old));
  EXPECT_FALSE(isSameBook(book("d.epub", kId, "Poems", "Bea"), old));
}

TEST_F(SameBook, WhatCannotBeToldIsNotTheSameBook) {
  const std::string unnamed = book("a.epub", "", "Poems", "Ada");
  EXPECT_FALSE(isSameBook(book("b.epub", "", "Poems", "Ada"), unnamed));
  const std::string old = book("c.epub", kId, "Poems", "Ada");
  std::ofstream(path("broken.epub"), std::ios::binary) << "no archive";
  EXPECT_FALSE(isSameBook(old, path("broken.epub")));
  EXPECT_FALSE(isSameBook(path("broken.epub"), old));
  EXPECT_FALSE(isSameBook(old, path("gone.epub")));
  std::ofstream(path("a.txt"), std::ios::binary) << "Poems";
  std::ofstream(path("b.txt"), std::ios::binary) << "Poems";
  EXPECT_FALSE(isSameBook(path("a.txt"), path("b.txt")));
}
