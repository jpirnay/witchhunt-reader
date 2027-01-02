#include <BuildArena.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>
#include <openssl/evp.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "ProtectedEpub.h"
#include "ProtectionManifest.h"
#include "TestZip.h"
#include "ZipFile.h"

// A protected book's encryption.xml into protect.bin, and the book read back through ZipFile with
// real AES: an Adobe-style book (AES-128, PKCS#7, deflated, no sizes) and a Readium LCP-style one
// (AES-256, xmlenc padding, OriginalLength, a stored resource), written here from moby-dick.epub's
// DEFLATE streams.

#ifndef FIXTURE_EPUB
#error "FIXTURE_EPUB must be defined (path to test/fixtures/moby-dick.epub)"
#endif

using book_protection::ManifestStatus;
using test_zip::EntrySpec;

namespace {

constexpr const char* kBigChapter = "OEBPS/3308270851576161417_2701-h-0.htm.html";
constexpr const char* kSmallChapter = "OEBPS/3308270851576161417_2701-h-26.htm.html";
constexpr const char* kOtherChapter = "OEBPS/3308270851576161417_2701-h-27.htm.html";
constexpr const char* kStylesheet = "OEBPS/pgepub.css";

constexpr const char* kAes128 = "http://www.w3.org/2001/04/xmlenc#aes128-cbc";
constexpr const char* kAes256 = "http://www.w3.org/2001/04/xmlenc#aes256-cbc";
constexpr const char* kFontObfuscation = "http://www.idpf.org/2008/embedding";

using protected_epub::encryptAes;

struct ManifestItem {
  std::string uri;
  const char* algorithm;
  const char* method = nullptr;  // Compression Method, when given
  long originalLength = -1;
};

// encryption.xml as Adobe writes it (prefixed elements), or as LCP does (default namespace).
std::string encryptionXml(const std::vector<ManifestItem>& items, const bool lcpStyle = false) {
  std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>)";
  xml += R"(<encryption xmlns="urn:oasis:names:tc:opendocument:xmlns:container")";
  xml += lcpStyle ? ">" : R"( xmlns:enc="http://www.w3.org/2001/04/xmlenc#">)";
  const std::string p = lcpStyle ? "" : "enc:";
  for (const auto& item : items) {
    xml += "<" + p + "EncryptedData" + (lcpStyle ? R"( xmlns="http://www.w3.org/2001/04/xmlenc#">)" : ">");
    xml += "<" + p + "EncryptionMethod Algorithm=\"" + item.algorithm + "\"/>";
    xml +=
        R"(<ds:KeyInfo xmlns:ds="http://www.w3.org/2000/09/xmldsig#"><ds:RetrievalMethod URI="license.lcpl#/encryption/content_key"/></ds:KeyInfo>)";
    xml += "<" + p + "CipherData><" + p + "CipherReference URI=\"" + item.uri + "\"/></" + p + "CipherData>";
    if (item.method != nullptr) {
      xml += "<" + p + "EncryptionProperties><" + p + "EncryptionProperty>";
      xml += R"(<Compression xmlns="http://www.idpf.org/2016/encryption#compression" Method=")";
      xml += item.method;
      xml += "\" OriginalLength=\"" + std::to_string(item.originalLength) + "\"/>";
      xml += "</" + p + "EncryptionProperty></" + p + "EncryptionProperties>";
    }
    xml += "</" + p + "EncryptedData>";
  }
  return xml + "</encryption>";
}

std::string readAll(ZipFile& zip, const char* name) {
  test_zip::StringSink sink;
  EXPECT_TRUE(zip.readFileToStream(name, sink, 1024)) << name;
  return sink.data;
}

uint64_t fingerprintOf(const std::string& path) {
  ZipFile zip(path);
  uint64_t fp = 0;
  EXPECT_TRUE(zip.contentFingerprint(&fp));
  return fp;
}

class BookProtectionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const std::string fixture = FIXTURE_EPUB;
    big_ = test_zip::deflatedEntry(fixture, kBigChapter);
    small_ = test_zip::deflatedEntry(fixture, kSmallChapter);
    other_ = test_zip::deflatedEntry(fixture, kOtherChapter);
    css_ = test_zip::deflatedEntry(fixture, kStylesheet);
    dir_ = ::testing::TempDir() + "book_protection_" + std::to_string(getpid()) + "/";
    std::filesystem::create_directories(dir_);
    book_ = dir_ + "book.epub";
    manifest_ = dir_ + "protect.bin";
  }
  void TearDown() override {
    ZipFile::unprotect(book_);
    std::filesystem::remove_all(dir_);
  }

  // An Adobe-style book: chapters, a stylesheet and a "cover" (any bytes; .jpg is what counts)
  // encrypted, a font only obfuscated, and a listed entry the archive lacks.
  void writeAdobeBook() {
    writeBook({{"mimetype", "application/epub+zip"},
               {"META-INF/encryption.xml", encryptionXml({{"OEBPS/chapter%20one.xhtml", kAes128},
                                                          {"OEBPS/small.xhtml", kAes128},
                                                          {"OEBPS/style.css", kAes128},
                                                          {"OEBPS/cover.jpg", kAes128},
                                                          {"OEBPS/font.otf", kFontObfuscation},
                                                          {"OEBPS/missing.xhtml", kAes128}})},
               {"OEBPS/content.opf", "<package/>"},
               {"OEBPS/chapter one.xhtml", encryptAes(big_.stream, key_)},
               {"OEBPS/small.xhtml", encryptAes(small_.stream, key_)},
               {"OEBPS/style.css", encryptAes(css_.stream, key_)},
               {"OEBPS/cover.jpg", encryptAes(other_.stream, key_)},
               {"OEBPS/font.otf", "obfuscated font bytes"}});
  }

  void writeBook(const std::vector<EntrySpec>& entries) {
    test_zip::writeZip(book_, entries);
    fingerprint_ = fingerprintOf(book_);
  }

  ManifestStatus build(const std::vector<uint8_t>& key, BuildArena* scratch = nullptr) {
    return book_protection::buildManifest(book_, fingerprint_, key.data(), key.size(), manifest_, scratch);
  }

  // Opens the manifest and registers its protection.
  void attach(const std::vector<uint8_t>& key) {
    std::unique_ptr<ZipFile::Protection> protection;
    ASSERT_EQ(book_protection::openManifest(manifest_, fingerprint_, key.data(), key.size(), &protection),
              ManifestStatus::Protected);
    ASSERT_TRUE(ZipFile::protect(book_, std::move(protection)));
  }

  const std::vector<uint8_t> key_ = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                                     0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
  test_zip::DeflatedEntry big_, small_, other_, css_;
  std::string dir_, book_, manifest_;
  uint64_t fingerprint_ = 0;
};

}  // namespace

TEST_F(BookProtectionTest, ProbeCountsTheAesEntries) {
  writeAdobeBook();
  const auto probe = book_protection::probeManifest(book_);
  EXPECT_EQ(probe.status, ManifestStatus::Protected);
  EXPECT_EQ(probe.entries, 5u);  // the obfuscated font is not one
  EXPECT_EQ(probe.cipherBits, 128);
}

TEST_F(BookProtectionTest, PlainBooks) {
  const std::string fixture = FIXTURE_EPUB;
  EXPECT_EQ(book_protection::probeManifest(fixture).status, ManifestStatus::Plain);

  // Font obfuscation alone: a plain book, whose manifest says so for the next open.
  writeBook({{"mimetype", "application/epub+zip"},
             {"META-INF/encryption.xml", encryptionXml({{"OEBPS/font.otf", kFontObfuscation}})},
             {"OEBPS/font.otf", "obfuscated"}});
  EXPECT_EQ(book_protection::probeManifest(book_).status, ManifestStatus::Plain);
  EXPECT_EQ(build(key_), ManifestStatus::Plain);
  std::unique_ptr<ZipFile::Protection> protection;
  EXPECT_EQ(book_protection::openManifest(manifest_, fingerprint_, key_.data(), key_.size(), &protection),
            ManifestStatus::Plain);
  EXPECT_FALSE(protection);
  EXPECT_FALSE(ZipFile::isProtected(book_));
}

// A plain book lists its obfuscated fonts here too. The address of one that names nothing, or that the parser does not
// hold, made such a book count as protected, and it did not open.
TEST_F(BookProtectionTest, AnObfuscatedFontsAddressMakesNoBookProtected) {
  for (const std::string& uri : {std::string("OEBPS/100%.otf"), std::string("OEBPS/a%2.otf"), std::string(),
                                 "OEBPS/" + std::string(600, 'f') + ".otf",      // more than the parser holds
                                 "OEBPS/" + std::string(3000, 'f') + ".otf"}) {  // more than SaxParser holds
    SCOPED_TRACE(uri);
    writeBook({{"mimetype", "application/epub+zip"},
               {"META-INF/encryption.xml", encryptionXml({{uri, kFontObfuscation}})},
               {"OEBPS/font.otf", "obfuscated"}});
    EXPECT_EQ(book_protection::probeManifest(book_).status, ManifestStatus::Plain);
    EXPECT_EQ(build(key_), ManifestStatus::Plain);
  }
}

// A '%' that starts no escape is one of the name, as in every other address of a book.
TEST_F(BookProtectionTest, AnEncryptedEntryKeepsThePercentSignOfItsName) {
  writeBook({{"mimetype", "application/epub+zip"},
             {"META-INF/encryption.xml", encryptionXml({{"OEBPS/100%.otf", kFontObfuscation},
                                                        {"OEBPS/100%.xhtml", kAes128},
                                                        {"OEBPS/5%2g%20%25.xhtml", kAes128}})},
             {"OEBPS/100%.xhtml", encryptAes(small_.stream, key_)},
             {"OEBPS/5%2g %.xhtml", encryptAes(css_.stream, key_)}});
  const auto probe = book_protection::probeManifest(book_);
  EXPECT_EQ(probe.status, ManifestStatus::Protected);
  EXPECT_EQ(probe.entries, 2u);
  ASSERT_EQ(build(key_), ManifestStatus::Protected);
  attach(key_);
  ZipFile zip(book_);
  EXPECT_EQ(readAll(zip, "OEBPS/100%.xhtml"), small_.plain);
  EXPECT_EQ(readAll(zip, "OEBPS/5%2g %.xhtml"), css_.plain);
}

// Some books have the escapes of their names in the archive too. ZipFile finds such an entry by the name they stand
// for, so it has to be known as encrypted.
TEST_F(BookProtectionTest, AnEncryptedEntryMayHaveItsNameInEscapes) {
  writeBook({{"mimetype", "application/epub+zip"},
             {"META-INF/encryption.xml", encryptionXml({{"My%20Book/chapter%20one.xhtml", kAes128},
                                                        {"My%20Book/small.xhtml", kAes128},
                                                        {"My%20Book/Gr%C3%B6%C3%9Fe.jpg", kAes128}})},
             {"My%20Book/chapter%20one.xhtml", encryptAes(big_.stream, key_)},
             {"My%20Book/small.xhtml", encryptAes(small_.stream, key_)},
             {"My%20Book/Gr%c3%b6%c3%9fe.jpg", encryptAes(other_.stream, key_)}});
  ASSERT_EQ(build(key_), ManifestStatus::Protected);
  attach(key_);
  ZipFile zip(book_);
  EXPECT_EQ(readAll(zip, "My Book/chapter one.xhtml"), big_.plain);
  EXPECT_EQ(readAll(zip, "My Book/small.xhtml"), small_.plain);
  EXPECT_EQ(readAll(zip, "My Book/Größe.jpg"), other_.plain);
}

// Beside an entry of that very name the one in escapes is another file, whichever comes first.
TEST_F(BookProtectionTest, OnlyTheEntryOfTheVeryNameIsEncryptedThen) {
  const EntrySpec listed{"OEBPS/a b.xhtml", encryptAes(small_.stream, key_)};
  const EntrySpec other{"OEBPS/a%20b.xhtml", "not encrypted"};
  for (const bool otherFirst : {true, false}) {
    SCOPED_TRACE(otherFirst);
    ZipFile::unprotect(book_);
    writeBook({{"mimetype", "application/epub+zip"},
               {"META-INF/encryption.xml", encryptionXml({{"OEBPS/a%20b.xhtml", kAes128}})},
               otherFirst ? other : listed,
               otherFirst ? listed : other});
    ASSERT_EQ(build(key_), ManifestStatus::Protected);
    attach(key_);
    ZipFile zip(book_);
    EXPECT_EQ(readAll(zip, "OEBPS/a b.xhtml"), small_.plain);
    EXPECT_EQ(readAll(zip, "OEBPS/a%20b.xhtml"), "not encrypted");
  }
}

// Each spelling of a name in the archive: when a lookup of the name finds the entry, it has to be known as encrypted,
// or its ciphertext is shown as text. And no other entry may be taken for it.
TEST_F(BookProtectionTest, WhatALookupFindsIsKnownAsEncrypted) {
  const struct {
    const char* entry;
    bool found;
  } spellings[] = {
      {"OEBPS/Text/a b~c.xhtml", true},
      {"OEBPS/text/A B~c.XHTML", true},
      {"OEBPS\\Text\\a b~c.xhtml", true},
      {"/OEBPS/Text/a b~c.xhtml", true},
      {"OEBPS/Text/a%20b~c.xhtml", true},
      {"oebps/Text/A%20b%7ec.xhtml", true},
      {"\\OEBPS\\Text\\a%20b~c.xhtml", true},
      {"OEBPS%2FText%2fa%20b~c.xhtml", true},
      {"%4fEBPS/Te%78t/a b%7Ec.xhtml", true},
      {"OEBPS/Text/a%2520b~c.xhtml", false},
      {"OEBPS/Text/a+b~c.xhtml", false},
      {"OEBPS/Text/ab~c.xhtml", false},
      {"OEBPS/Text/a%2 b~c.xhtml", false},
      {"OEBPS/Text/a b~c.xhtm", false},
      {"Text/a b~c.xhtml", false},
      {"OEBPS/Text/a b~c.xhtml/", false},
  };
  for (const auto& [entry, found] : spellings) {
    SCOPED_TRACE(entry);
    ZipFile::unprotect(book_);
    writeBook({{"mimetype", "application/epub+zip"},
               {"META-INF/encryption.xml",
                encryptionXml({{"OEBPS/Text/a%20b~c.xhtml", kAes128}, {"OEBPS/style.css", kAes128}})},
               {"OEBPS/style.css", encryptAes(css_.stream, key_)},
               {entry, encryptAes(small_.stream, key_)}});
    ASSERT_EQ(build(key_), ManifestStatus::Protected);
    attach(key_);
    ZipFile zip(book_);
    ZipFile::FileStatSlim stat{};
    ASSERT_EQ(zip.loadFileStatSlim("OEBPS/Text/a b~c.xhtml", &stat), found);
    if (found) {
      EXPECT_TRUE(ZipFile::isEncrypted(stat));
      EXPECT_EQ(readAll(zip, "OEBPS/Text/a b~c.xhtml"), small_.plain);
    } else {
      ASSERT_TRUE(zip.loadFileStatSlim(entry, &stat));
      EXPECT_FALSE(ZipFile::isEncrypted(stat)) << "taken for the one that is listed";
    }
    EXPECT_EQ(readAll(zip, "OEBPS/style.css"), css_.plain);
  }
}

// Of several spellings in one archive the one listed is that very name, else the one in another case, else the one in
// escapes, wherever they stand.
TEST_F(BookProtectionTest, OfSeveralSpellingsTheNearestIsListed) {
  std::vector<std::string> order = {"OEBPS/A b.xhtml", "OEBPS/a b.xhtml", "OEBPS/a%20b.xhtml"};
  do {
    for (const std::string& nearest : {std::string("OEBPS/a b.xhtml"), std::string("OEBPS/A b.xhtml")}) {
      SCOPED_TRACE(order[0] + ", " + order[1] + ", " + order[2] + ": " + nearest);
      ZipFile::unprotect(book_);
      std::vector<EntrySpec> entries = {{"mimetype", "application/epub+zip"},
                                        {"META-INF/encryption.xml", encryptionXml({{"OEBPS/a%20b.xhtml", kAes128}})}};
      std::vector<ZipFile::StatTarget> targets;
      for (const std::string& name : order) {
        if (nearest != "OEBPS/a b.xhtml" && name == "OEBPS/a b.xhtml") continue;  // the very name is not there
        entries.push_back({name, name == nearest ? encryptAes(small_.stream, key_) : std::string("plain")});
        targets.push_back(ZipFile::StatTarget::named(name));
      }
      writeBook(entries);
      ASSERT_EQ(build(key_), ManifestStatus::Protected);
      attach(key_);
      ZipFile zip(book_);
      std::sort(targets.begin(), targets.end(), ZipFile::StatTarget::before);
      std::vector<uint8_t> window(1024);
      ASSERT_EQ(zip.fillFileStats(targets.data(), targets.size(), window.data(), window.size()),
                static_cast<int>(targets.size()));
      for (const std::string& name : order) {
        const auto* t = ZipFile::StatTarget::find(targets.data(), targets.data() + targets.size(), name);
        if (t != nullptr) {
          EXPECT_EQ(ZipFile::isEncrypted(t->stat()), name == nearest) << name;
        }
      }
    }
  } while (std::next_permutation(order.begin(), order.end()));
}

// The package document's folder may be asked for as the archive has it, the names in it decoded.
TEST_F(BookProtectionTest, AnEncryptedEntryIsKnownBehindAFolderWithEscapes) {
  writeBook({{"mimetype", "application/epub+zip"},
             {"META-INF/encryption.xml", encryptionXml({{"My%2520Book/a%20b.xhtml", kAes128}})},
             {"My%20Book/a%20b.xhtml", encryptAes(small_.stream, key_)}});
  ASSERT_EQ(build(key_), ManifestStatus::Protected);
  attach(key_);
  ZipFile zip(book_);
  EXPECT_EQ(readAll(zip, "My%20Book/a b.xhtml"), small_.plain);
}

// An archive can hold a name twice. The list, the stats of all chapters at once and a lookup mean the same one.
TEST_F(BookProtectionTest, OfTwoEntriesOfOneNameTheFirstCounts) {
  writeBook({{"mimetype", "application/epub+zip"},
             {"META-INF/encryption.xml", encryptionXml({{"OEBPS/a.xhtml", kAes128}, {"OEBPS/b.xhtml", kAes128}})},
             {"OEBPS/a.xhtml", encryptAes(small_.stream, key_)},
             {"OEBPS/a.xhtml", encryptAes(other_.stream, key_)},
             {"OEBPS/b.xhtml", encryptAes(css_.stream, key_)}});
  ASSERT_EQ(build(key_), ManifestStatus::Protected);
  attach(key_);
  ZipFile zip(book_);
  ZipFile::FileStatSlim stat{};
  ASSERT_TRUE(zip.loadFileStatSlim("OEBPS/a.xhtml", &stat));
  EXPECT_TRUE(ZipFile::isEncrypted(stat));
  ZipFile::StatTarget targets[2] = {ZipFile::StatTarget::named("OEBPS/a.xhtml"),
                                    ZipFile::StatTarget::named("OEBPS/b.xhtml")};
  std::sort(targets, targets + 2, ZipFile::StatTarget::before);
  std::vector<uint8_t> window(1024);
  EXPECT_EQ(zip.fillFileStats(targets, 2, window.data(), window.size()), 2);
  const auto* a = ZipFile::StatTarget::find(targets, targets + 2, "OEBPS/a.xhtml");
  const auto* b = ZipFile::StatTarget::find(targets, targets + 2, "OEBPS/b.xhtml");
  ASSERT_TRUE(a && b);
  EXPECT_EQ(a->localHeaderOffset, stat.localHeaderOffset);
  EXPECT_TRUE(ZipFile::isEncrypted(a->stat()));
  EXPECT_TRUE(b->found()) << "the second of one name ended the walk";
  EXPECT_TRUE(ZipFile::isEncrypted(b->stat()));
}

// A lookup goes on from the entry found last, so it could come to the second one, which the list does not know: its
// ciphertext would be shown as text.
TEST_F(BookProtectionTest, NoLookupTakesTheSecondOfTwoEntriesOfOneName) {
  const std::pair<const char*, const char*> spellings[] = {{"OEBPS/a b.xhtml", "OEBPS/a b.xhtml"},
                                                           {"OEBPS/A b.xhtml", "OEBPS/a B.xhtml"},
                                                           {"OEBPS/a%20b.xhtml", "OEBPS/a%20b.xhtml"}};
  for (const auto& [first, second] : spellings) {
    SCOPED_TRACE(first);
    writeBook({{"mimetype", "application/epub+zip"},
               {"META-INF/encryption.xml", encryptionXml({{"OEBPS/a b.xhtml", kAes128}})},
               {first, encryptAes(small_.stream, key_)},
               {second, encryptAes(other_.stream, key_)}});
    ASSERT_EQ(build(key_), ManifestStatus::Protected);
    attach(key_);
    ZipFile zip(book_);
    for (int i = 0; i < 3; ++i) EXPECT_EQ(readAll(zip, "OEBPS/a b.xhtml"), small_.plain) << "lookup " << i;
  }
}

// Every lookup starting at the front costs time in a long book, so only a book that has a name twice pays for it.
TEST_F(BookProtectionTest, OnlyANameThatIsThereTwiceMakesLookupsStartAtTheFront) {
  const auto nameTwice = [&](const std::vector<const char*>& names) {
    std::vector<EntrySpec> entries = {{"META-INF/encryption.xml", encryptionXml({{"OEBPS/a b.xhtml", kAes128}})}};
    for (const char* name : names) entries.push_back({name, encryptAes(small_.stream, key_)});
    writeBook(entries);
    EXPECT_EQ(build(key_), ManifestStatus::Protected);
    std::unique_ptr<ZipFile::Protection> protection;
    EXPECT_EQ(book_protection::openManifest(manifest_, fingerprint_, key_.data(), key_.size(), &protection),
              ManifestStatus::Protected);
    return protection && protection->hasNameTwice();
  };
  EXPECT_FALSE(nameTwice({"OEBPS/a b.xhtml", "OEBPS/c.xhtml", "OEBPS/c.xhtml"}));
  EXPECT_FALSE(nameTwice({"OEBPS/a%20b.xhtml"})) << "one entry, matched from its start and from behind the folder";
  EXPECT_FALSE(nameTwice({"OEBPS/a%20b.xhtml", "OEBPS/A b.xhtml", "OEBPS/a b.xhtml"}));
  EXPECT_TRUE(nameTwice({"OEBPS/a b.xhtml", "OEBPS/a b.xhtml"}));
  EXPECT_TRUE(nameTwice({"OEBPS/a%20b.xhtml", "OEBPS/a%20b.xhtml"}));
}

// What encryption.xml says must be all there is: read past an error, as a chapter is, it could miss an entry.
TEST_F(BookProtectionTest, AnEncryptionXmlWithAnErrorFailsTheBook) {
  const std::string good = encryptionXml({{"OEBPS/small.xhtml", kAes128}});
  const auto statusOf = [this](const std::string& xml) {
    writeBook({{"mimetype", "application/epub+zip"},
               {"META-INF/encryption.xml", xml},
               {"OEBPS/small.xhtml", encryptAes(small_.stream, key_)}});
    return book_protection::probeManifest(book_).status;
  };
  ASSERT_EQ(statusOf(good), ManifestStatus::Protected);
  const size_t dataEnd = good.find("</enc:EncryptedData>");
  ASSERT_NE(dataEnd, std::string::npos);
  EXPECT_EQ(statusOf(good.substr(0, dataEnd) + "</enc:Other>" + good.substr(dataEnd)), ManifestStatus::Failed);
  EXPECT_EQ(statusOf(good.substr(0, dataEnd) + "</encryption>"), ManifestStatus::Failed);
  const size_t quote = good.find("URI=\"OEBPS") + 4;
  EXPECT_EQ(statusOf(good.substr(0, quote) + good.substr(quote + 1)), ManifestStatus::Failed);
}

// Passed over, an encrypted entry would be shown as its ciphertext.
TEST_F(BookProtectionTest, AnEncryptedEntryWithoutAUsableAddressFailsTheBook) {
  for (const std::string& uri :
       {std::string(), "OEBPS/" + std::string(600, 'c') + ".xhtml", "OEBPS/" + std::string(3000, 'c') + ".xhtml"}) {
    SCOPED_TRACE(uri);
    writeBook({{"mimetype", "application/epub+zip"},
               {"META-INF/encryption.xml", encryptionXml({{"OEBPS/small.xhtml", kAes128}, {uri, kAes128}})},
               {"OEBPS/small.xhtml", encryptAes(small_.stream, key_)}});
    EXPECT_EQ(book_protection::probeManifest(book_).status, ManifestStatus::Failed);
    EXPECT_EQ(build(key_), ManifestStatus::Failed);
  }
}

TEST_F(BookProtectionTest, AdobeBookReadsBack) {
  writeAdobeBook();
  ASSERT_EQ(build(key_), ManifestStatus::Protected);
  EXPECT_FALSE(ZipFile::isProtected(book_));  // the build leaves nothing registered
  attach(key_);

  ZipFile zip(book_);
  EXPECT_EQ(readAll(zip, "OEBPS/chapter one.xhtml"), big_.plain);
  EXPECT_EQ(readAll(zip, "OEBPS/small.xhtml"), small_.plain);
  EXPECT_EQ(readAll(zip, "OEBPS/style.css"), css_.plain);
  EXPECT_EQ(readAll(zip, "OEBPS/cover.jpg"), other_.plain);
  EXPECT_EQ(readAll(zip, "OEBPS/font.otf"), "obfuscated font bytes");
  EXPECT_EQ(readAll(zip, "OEBPS/content.opf"), "<package/>");

  // Measured at the build, but for the image, whose size stays an estimate.
  ZipFile::FileStatSlim stat{};
  ASSERT_TRUE(zip.loadFileStatSlim("OEBPS/chapter one.xhtml", &stat));
  EXPECT_TRUE(ZipFile::isEncrypted(stat));
  EXPECT_TRUE(ZipFile::hasExactSize(stat));
  EXPECT_EQ(stat.uncompressedSize, big_.plain.size());
  ASSERT_TRUE(zip.loadFileStatSlim("OEBPS/style.css", &stat));
  EXPECT_EQ(stat.uncompressedSize, css_.plain.size());
  ASSERT_TRUE(zip.loadFileStatSlim("OEBPS/cover.jpg", &stat));
  EXPECT_TRUE(ZipFile::isEncrypted(stat));
  EXPECT_FALSE(ZipFile::hasExactSize(stat));
  ASSERT_TRUE(zip.loadFileStatSlim("OEBPS/font.otf", &stat));
  EXPECT_FALSE(ZipFile::isEncrypted(stat));

  size_t size = 0;
  uint8_t* small = zip.readFileToMemory("OEBPS/small.xhtml", &size, true);
  ASSERT_NE(small, nullptr);
  EXPECT_EQ(std::string(reinterpret_cast<char*>(small), size), small_.plain);
  free(small);
}

TEST_F(BookProtectionTest, ManifestPinsTheContent) {
  writeAdobeBook();
  ASSERT_EQ(build(key_), ManifestStatus::Protected);
  std::unique_ptr<ZipFile::Protection> protection;
  EXPECT_EQ(book_protection::openManifest(manifest_, fingerprint_ + 1, key_.data(), key_.size(), &protection),
            ManifestStatus::Missing);
  EXPECT_EQ(book_protection::openManifest(dir_ + "none.bin", fingerprint_, key_.data(), key_.size(), &protection),
            ManifestStatus::Missing);
  const std::vector<uint8_t> longKey(32, 7);
  EXPECT_EQ(book_protection::openManifest(manifest_, fingerprint_, longKey.data(), longKey.size(), &protection),
            ManifestStatus::Failed);
  EXPECT_FALSE(protection);
}

// A card that does not give the archive's directory says nothing about encryption.xml. "Plain", written down, has the
// book laid out from its ciphertext at every later open.
TEST_F(BookProtectionTest, ACardErrorIsNoPlainBook) {
  writeAdobeBook();
  uint32_t directory = 0;
  {
    ZipFile zip(book_);
    ASSERT_NE(zip.loadDetails(), nullptr);
    directory = zip.details().centralDirOffset;
  }
  HalFile::failReadAt = directory;
  const auto probe = book_protection::probeManifest(book_).status;
  const auto built = build(key_);
  HalFile::failReadAt = -1;
  EXPECT_EQ(probe, ManifestStatus::Failed);
  EXPECT_EQ(built, ManifestStatus::Failed);
  EXPECT_FALSE(std::filesystem::exists(manifest_));

  EXPECT_EQ(build(key_), ManifestStatus::Protected);
}

// Version 1 of a record that says "plain" was also written after such an error, and one of a protected book lacks the
// entries whose names have their escapes in the archive. The book is asked again, once.
TEST_F(BookProtectionTest, AnOldRecordIsNotTrusted) {
  std::unique_ptr<ZipFile::Protection> protection;
  const auto open = [&] {
    return book_protection::openManifest(manifest_, fingerprint_, key_.data(), key_.size(), &protection);
  };
  for (const ManifestStatus kind : {ManifestStatus::Plain, ManifestStatus::Protected}) {
    SCOPED_TRACE(kind == ManifestStatus::Plain ? "plain" : "protected");
    if (kind == ManifestStatus::Plain) {
      writeBook({{"mimetype", "application/epub+zip"}, {"OEBPS/content.opf", "<package/>"}});
    } else {
      writeAdobeBook();
    }
    ASSERT_EQ(build(key_), kind);
    EXPECT_EQ(open(), kind);
    protection.reset();
    {
      std::fstream record(manifest_, std::ios::in | std::ios::out | std::ios::binary);
      record.seekp(4);  // the version, behind the magic
      const uint16_t old = 1;
      record.write(reinterpret_cast<const char*>(&old), sizeof(old));
    }
    EXPECT_EQ(open(), ManifestStatus::Missing);
    // Home and the Library build none, and a cover they cannot read is one the book does not have.
    EXPECT_EQ(book_protection::openManifest(manifest_, fingerprint_, key_.data(), key_.size(), &protection,
                                            /*older=*/true),
              kind == ManifestStatus::Protected ? kind : ManifestStatus::Missing);
    protection.reset();
    ASSERT_EQ(build(key_), kind);
    EXPECT_EQ(open(), kind);
    protection.reset();
  }
}

// A wrong key does not inflate: the build fails, writes nothing and leaves nothing registered.
TEST_F(BookProtectionTest, WrongKeyFails) {
  writeAdobeBook();
  std::vector<uint8_t> wrong = key_;
  wrong[0] ^= 1;
  EXPECT_EQ(build(wrong), ManifestStatus::Failed);
  EXPECT_FALSE(std::filesystem::exists(manifest_));
  EXPECT_FALSE(std::filesystem::exists(manifest_ + ".tmp"));
  EXPECT_FALSE(ZipFile::isProtected(book_));
  const std::vector<uint8_t> longKey(32, 7);
  EXPECT_EQ(build(longKey), ManifestStatus::Failed);
}

TEST_F(BookProtectionTest, LcpBookReadsBack) {
  std::vector<uint8_t> key(32);
  for (size_t i = 0; i < key.size(); ++i) key[i] = static_cast<uint8_t>(0x60 + i);
  const std::string notes(1000, 'n');
  writeBook({{"mimetype", "application/epub+zip"},
             {"META-INF/encryption.xml",
              encryptionXml({{"OEBPS/chapter.xhtml", kAes256, "8", static_cast<long>(big_.plain.size())},
                             {"OEBPS/notes.txt", kAes256, "0", static_cast<long>(notes.size())}},
                            true)},
             {"OEBPS/chapter.xhtml", encryptAes(big_.stream, key, true)},
             {"OEBPS/notes.txt", encryptAes(notes, key, true)}});
  EXPECT_EQ(book_protection::probeManifest(book_).cipherBits, 256);
  ASSERT_EQ(build(key), ManifestStatus::Protected);
  attach(key);
  ZipFile zip(book_);
  EXPECT_EQ(readAll(zip, "OEBPS/chapter.xhtml"), big_.plain);
  EXPECT_EQ(readAll(zip, "OEBPS/notes.txt"), notes);
  ZipFile::FileStatSlim stat{};
  ASSERT_TRUE(zip.loadFileStatSlim("OEBPS/notes.txt", &stat));
  EXPECT_EQ(stat.method, ZipFile::METHOD_ENCRYPTED | 0);
  EXPECT_EQ(stat.uncompressedSize, notes.size());
}

// Adobe's aes128-cbc-uncompressed: the bytes themselves under AES-128 and PKCS#7, not inflated when read.
TEST_F(BookProtectionTest, AdobeUncompressedEntriesReadBack) {
  constexpr const char* kAes128Uncompressed = "http://ns.adobe.com/adept/xmlenc#aes128-cbc-uncompressed";
  const std::string clip(3000, 'v');
  writeBook({{"mimetype", "application/epub+zip"},
             {"META-INF/encryption.xml", encryptionXml({{"OEBPS/chapter.xhtml", kAes128},
                                                        {"OEBPS/notes.txt", kAes128Uncompressed},
                                                        {"OEBPS/clip.jpg", kAes128Uncompressed}})},
             {"OEBPS/chapter.xhtml", encryptAes(big_.stream, key_)},
             {"OEBPS/notes.txt", encryptAes(small_.plain, key_)},
             {"OEBPS/clip.jpg", encryptAes(clip, key_)}});
  EXPECT_EQ(book_protection::probeManifest(book_).cipherBits, 128);
  ASSERT_EQ(build(key_), ManifestStatus::Protected);
  attach(key_);
  ZipFile zip(book_);
  EXPECT_EQ(readAll(zip, "OEBPS/chapter.xhtml"), big_.plain);
  EXPECT_EQ(readAll(zip, "OEBPS/notes.txt"), small_.plain);
  EXPECT_EQ(readAll(zip, "OEBPS/clip.jpg"), clip);
  ZipFile::FileStatSlim stat{};
  ASSERT_TRUE(zip.loadFileStatSlim("OEBPS/notes.txt", &stat));
  EXPECT_EQ(stat.method, ZipFile::METHOD_ENCRYPTED | 0);
  EXPECT_EQ(stat.uncompressedSize, small_.plain.size());
  ASSERT_TRUE(zip.loadFileStatSlim("OEBPS/clip.jpg", &stat));
  EXPECT_EQ(stat.method & 0xFF, 0);
  EXPECT_FALSE(ZipFile::hasExactSize(stat));
}

// More entries than the memory at hand holds: the manifest is built in runs, each sorted, and a
// lookup searches them all.
TEST_F(BookProtectionTest, RunsWhenTheTableDoesNotFit) {
  std::vector<ManifestItem> items;
  std::vector<EntrySpec> entries = {{"mimetype", "application/epub+zip"}, {"META-INF/encryption.xml", ""}};
  for (int i = 0; i < 40; ++i) {
    const std::string name = "OEBPS/part" + std::to_string(i) + ".xhtml";
    items.push_back({name, kAes128});
    entries.push_back({name, encryptAes(small_.stream, key_)});
  }
  entries[1].data = encryptionXml(items);
  writeBook(entries);
  {
    const HostLargestFreeBlock tight(20 * 24 + 64);  // 20 entries a run
    ASSERT_EQ(build(key_), ManifestStatus::Protected);
  }
  // The header's run count (protect.bin: magic, version, cipher, fingerprint, records, runs).
  FILE* f = fopen(manifest_.c_str(), "rb");
  ASSERT_NE(f, nullptr);
  uint8_t header[24];
  ASSERT_EQ(fread(header, 1, sizeof(header), f), sizeof(header));
  fclose(f);
  uint32_t records = 0, runs = 0;
  memcpy(&records, header + 16, 4);
  memcpy(&runs, header + 20, 4);
  EXPECT_EQ(records, 40u);
  EXPECT_EQ(runs, 2u);
  attach(key_);
  ZipFile zip(book_);
  for (int i = 0; i < 40; i += 7) {
    const std::string name = "OEBPS/part" + std::to_string(i) + ".xhtml";
    EXPECT_EQ(readAll(zip, name.c_str()), small_.plain) << name;
  }
  ZipFile::FileStatSlim stat{};
  ASSERT_TRUE(zip.loadFileStatSlim("OEBPS/part39.xhtml", &stat));
  EXPECT_EQ(stat.uncompressedSize, small_.plain.size());
}

// In a lent region the table and the measuring reads leave it as they found it.
TEST_F(BookProtectionTest, BuildInALentRegion) {
  writeAdobeBook();
  std::vector<uint8_t> region(48 * 1024);
  BuildArena arena(region.data(), region.size());
  const HostLargestFreeBlock noHeap(0);  // the table must come from the region
  ASSERT_EQ(build(key_, &arena), ManifestStatus::Protected);
  EXPECT_EQ(arena.used(), 0u);
}
