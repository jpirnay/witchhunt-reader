// SerialTransferDevice (src/SerialTransferDevice.cpp): what a file uploaded or removed on the USB Transfer screen does
// to what the reader keeps for the book at its path. On the in-memory card of WebDAVHandlerTest, with the real
// BookCacheReset and BookCache. The wire protocol has its own test (test/serial_transfer).

#include <Arduino.h>
#include <gtest/gtest.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "BookRelocation.h"
#include "HalStorage.h"
#include "RecentBooksStore.h"
#include "SerialTransferDevice.h"

extern std::vector<std::pair<std::string, std::string>> singleBookMoves;  // stubs/BookRelocation.cpp

// The recent list, which only the book listing reads: the books in it, and how often it was asked.
namespace {
std::map<std::string, RecentBook> recentBooks;
int recentAsked = 0;
}  // namespace
struct RecentBooksStore::Lookup::Impl {};
RecentBooksStore::Lookup::Lookup() = default;
RecentBooksStore::Lookup::~Lookup() = default;
bool RecentBooksStore::Lookup::find(const std::string& path, RecentBook& out) {
  ++recentAsked;
  const auto found = recentBooks.find(path);
  if (found == recentBooks.end()) return false;
  out = found->second;
  return true;
}

namespace {

class SerialTransferDeviceTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    Storage.putFolder("/.crosspoint");
    Storage.putFolder("/Books");
    recentBooks.clear();
    recentAsked = 0;
    Serial.sent.clear();
    Serial.keepSent = true;
  }
  void TearDown() override {
    Serial.keepSent = false;
    Serial.hostGone = false;
  }

  // What the reader answers to a command of the host's, line by line.
  std::vector<std::string> answer(const std::string& command) {
    Serial.sent.clear();
    Serial.input += command;
    EXPECT_TRUE(device_.poll());
    std::vector<std::string> lines;
    for (size_t at = 0; at < Serial.sent.size();) {
      const size_t end = Serial.sent.find('\n', at);
      if (end == std::string::npos) {
        ADD_FAILURE() << "no line end after: " << Serial.sent.substr(at);
        break;
      }
      lines.push_back(Serial.sent.substr(at, end - at));
      at = end + 1;
    }
    return lines;
  }
  std::vector<std::string> bookList() { return answer("CMNDL"); }
  std::vector<std::string> folderList(const std::string& path) {
    return answer(std::string("CMNDA") + static_cast<char>(path.size()) + '\0' + path);
  }

  // A book with what a reader keeps for it: position and bookmarks, a layout, a cover and a thumbnail.
  static std::string book(const std::string& path) {
    Storage.put(path, "old bytes");
    const std::string dir = BookRelocation::cacheDirFor(path);
    for (const char* name : {"progress.bin", "bookmarks.bin", "book.bin", "fingerprint.bin", "cover.bmp",
                             "thumb_240.bmp", "spines/0/0_1a2b3c4d.bin", "spines/0/html_0.bin", "img/0.1bit.pxc"}) {
      Storage.put(dir + "/" + name, name);
    }
    return dir;
  }
  static bool has(const std::string& dir, const char* name) { return Storage.exists((dir + "/" + name).c_str()); }

  void upload(const std::string& path, const bool keep = true) {
    const std::string bytes = "new bytes";
    ASSERT_TRUE(device_.fileBegin(path));
    ASSERT_TRUE(device_.fileWrite(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
    EXPECT_EQ(device_.fileEnd(keep), keep);
  }

  // The same through the wire protocol: the reader's last answer to the whole upload.
  std::string uploadAnswer(const std::string& path, const std::string& bytes) {
    const auto le = [](const uint32_t value, const int count) {
      std::string out;
      for (int i = 0; i < count; ++i) out += static_cast<char>(value >> (8 * i) & 0xFF);
      return out;
    };
    const uint32_t crc = serialtransfer::crc32Update(0, reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    const std::string last =
        answer("CMNDW" + le(path.size(), 2) + path + le(bytes.size(), 4) + bytes + le(crc, 4)).back();
    return last.substr(last.find_first_not_of('\x06'));  // the chunks' ACKs stand before it
  }

  SerialTransferDevice device_;
};

// Seen on a Murphy M3 on 2026-12-25: a book removed over USB and another uploaded under its name opened at page 20 of
// 36, where the removed one had been left.
TEST_F(SerialTransferDeviceTest, ARemovedBookLeavesNothingForAnotherToFind) {
  for (const char* path : {"/Books/novel.epub", "/Books/notes.txt", "/Books/README.md", "/Books/comic.xtc"}) {
    const std::string dir = book(path);
    EXPECT_TRUE(device_.removeFile(path));
    EXPECT_FALSE(Storage.exists(path));
    EXPECT_FALSE(Storage.exists(dir.c_str())) << path;
  }
}

// A newer copy of a book: its place and bookmarks stay, everything made from the old bytes goes.
TEST_F(SerialTransferDeviceTest, AReplacedBookKeepsItsPlaceAndNothingElse) {
  for (const char* path : {"/Books/novel.epub", "/Books/notes.txt"}) {
    const std::string dir = book(path);
    upload(path);
    EXPECT_EQ(Storage.content(path), "new bytes");
    EXPECT_TRUE(has(dir, "progress.bin")) << path;
    EXPECT_TRUE(has(dir, "bookmarks.bin")) << path;
    for (const char* name : {"book.bin", "fingerprint.bin", "cover.bmp", "thumb_240.bmp", "spines", "img"}) {
      EXPECT_FALSE(has(dir, name)) << path << " " << name;
    }
  }
}

// Also seen there: Home kept the old picture after book.jpg was replaced, with the clock set (the single-height
// thumbnail of the Lyra theme is compared with nothing).
TEST_F(SerialTransferDeviceTest, AReplacedPictureDropsTheThumbnailsOnly) {
  const std::string dir = book("/Books/novel.epub");
  Storage.put("/Books/novel.jpg", "old picture");
  upload("/Books/novel.jpg");
  EXPECT_FALSE(has(dir, "thumb_240.bmp"));
  EXPECT_FALSE(has(dir, "cover.bmp"));
  EXPECT_TRUE(has(dir, "progress.bin"));
  EXPECT_TRUE(has(dir, "spines/0/0_1a2b3c4d.bin"));
}

// "Novel.epub" replaces "novel.epub", one name on FAT, and what the reader keeps for a book goes by its path as
// spelled: it has to go along, or the new copy opens at its first page.
TEST_F(SerialTransferDeviceTest, ABookSentUnderAnotherSpellingTakesThePlaceAlong) {
  Storage.put("/Books/novel.epub", "old bytes");
  singleBookMoves.clear();
  upload("/Books/Novel.epub");
  EXPECT_EQ(Storage.content("/Books/Novel.epub"), "new bytes");
  const std::vector<std::pair<std::string, std::string>> along = {{"/Books/novel.epub", "/Books/Novel.epub"}};
  EXPECT_EQ(singleBookMoves, along);

  // The same spelling, a name that was free, an upload that failed: nothing to take along.
  singleBookMoves.clear();
  upload("/Books/Novel.epub");
  upload("/Books/another.epub");
  upload("/Books/NOVEL.epub", /*keep=*/false);
  EXPECT_TRUE(singleBookMoves.empty());
}

TEST_F(SerialTransferDeviceTest, AFailedUploadLeavesTheBookAndItsCache) {
  const std::string dir = book("/Books/novel.epub");
  upload("/Books/novel.epub", /*keep=*/false);
  EXPECT_EQ(Storage.content("/Books/novel.epub"), "old bytes");
  EXPECT_FALSE(Storage.exists("/Books/novel.epub.part"));
  EXPECT_TRUE(has(dir, "book.bin"));
  EXPECT_TRUE(has(dir, "spines/0/html_0.bin"));
}

// The last bytes go to the card only at the end, after every chunk had its ACK. The host was told "OK" although they,
// the close or the replace had failed, and could delete its own copy of a book that was not on the reader.
TEST_F(SerialTransferDeviceTest, AnUploadTheCardRefusesAtTheEndIsNotReportedAsSaved) {
  constexpr char kPath[] = "/Books/novel.epub";
  constexpr char kPart[] = "/Books/novel.epub.part";
  const std::string bytes(20000, 'n');  // one full block during the upload, the rest at its end
  const std::vector<std::pair<const char*, std::function<void()>>> faults = {
      {"the last write", [&] { Storage.failWritesFrom(kPart, bytes.size() - 1); }},
      {"the close", [&] { Storage.failClose(kPart); }},
      {"the replace", [&] { Storage.failRename(kPart); }},
  };
  for (const auto& [what, breakCard] : faults) {
    SCOPED_TRACE(what);
    Storage.reset();
    Storage.putFolder("/.crosspoint");
    const std::string dir = book(kPath);
    breakCard();
    EXPECT_EQ(uploadAnswer(kPath, bytes), "ERR:io");
    EXPECT_EQ(Storage.content(kPath), "old bytes");
    EXPECT_FALSE(Storage.exists(kPart));
    EXPECT_TRUE(has(dir, "progress.bin"));
    EXPECT_TRUE(has(dir, "book.bin"));

    Storage.clearFailures();
    EXPECT_EQ(uploadAnswer(kPath, bytes), "OK") << "sent again, it is saved";
    EXPECT_EQ(Storage.content(kPath), bytes);
  }
}

TEST_F(SerialTransferDeviceTest, WithNoUploadThereIsNothingSaved) {
  EXPECT_FALSE(device_.fileEnd(/*keep=*/true));
  upload("/Books/novel.epub");
  EXPECT_FALSE(device_.fileEnd(/*keep=*/true)) << "ended already";
  EXPECT_EQ(Storage.content("/Books/novel.epub"), "new bytes");
}

TEST_F(SerialTransferDeviceTest, ARemovedFolderTakesItsBooksCachesWithIt) {
  const std::string outer = book("/Books/Shelf/novel.epub");
  const std::string inner = book("/Books/Shelf/More/notes.txt");
  const std::string other = book("/Books/other.epub");
  EXPECT_TRUE(device_.removeFile("/Books/Shelf"));
  EXPECT_FALSE(Storage.exists("/Books/Shelf"));
  EXPECT_FALSE(Storage.exists(outer.c_str()));
  EXPECT_FALSE(Storage.exists(inner.c_str()));
  EXPECT_TRUE(has(other, "progress.bin"));
}

// The reader names a book's cache folder after its path as it spells it; a PC program may spell it another way.
TEST_F(SerialTransferDeviceTest, APathSpelledLooselyIsTheSameBook) {
  const std::string dir = book("/Books/novel.epub");
  EXPECT_TRUE(device_.removeFile("Books//novel.epub"));
  EXPECT_FALSE(Storage.exists(dir.c_str()));
}

// A folder is removed with everything in it, and these all come to the card's root.
TEST_F(SerialTransferDeviceTest, TheWholeCardIsNeverRemoved) {
  const std::string dir = book("/Books/novel.epub");
  for (const char* path : {"", "/", "//", "/Books/..", "."}) {
    EXPECT_FALSE(device_.removeFile(path)) << "'" << path << "'";
  }
  EXPECT_EQ(Storage.content("/Books/novel.epub"), "old bytes");
  EXPECT_TRUE(has(dir, "progress.bin"));
}

// The host waits for the answer, so an upload and a removal only move the old layout out of the way. It goes while the
// host is quiet, a slice at a time.
TEST_F(SerialTransferDeviceTest, WhatWasSetAsideGoesInSlices) {
  constexpr char kSetAside[] = "/.crosspoint/aside_0";
  const std::string dir = book("/Books/novel.epub");
  for (int i = 0; i < 40; ++i) Storage.put(dir + "/spines/1/" + std::to_string(i) + "_1a2b3c4d.bin", "x");
  book("/Books/notes.txt");
  upload("/Books/novel.epub");
  EXPECT_TRUE(device_.removeFile("/Books/notes.txt"));
  EXPECT_TRUE(Storage.exists(kSetAside));

  const host_clock::Ticking ticking(20);
  int slices = 0;
  while (Storage.exists(kSetAside) && slices < 100) {
    device_.tidy();
    ++slices;
  }
  EXPECT_FALSE(Storage.exists(kSetAside));
  EXPECT_GT(slices, 5);
  EXPECT_TRUE(has(dir, "progress.bin"));
}

// The list used to stop at 500 books, and a program like Calibre takes the rest for books that are not on the reader.
TEST_F(SerialTransferDeviceTest, EveryBookIsListedHoweverMany) {
  std::vector<std::string> expected = {"BOOKS:"};
  for (int i = 0; i < 700; ++i) {
    const std::string path = "/Books/Author " + std::to_string(i / 100) + "/" + std::to_string(i) + ".epub";
    Storage.put(path, "x");
    expected.push_back(path + "||");
  }
  expected.push_back("END");
  EXPECT_EQ(bookList(), expected);
}

TEST_F(SerialTransferDeviceTest, TheListHasTheBooksAnywhereOnTheCardButHiddenOnes) {
  std::string deep = "/Deep";
  for (int i = 0; i < 40; ++i) deep += "/" + std::to_string(i);
  Storage.put("/root.epub", "x");
  Storage.put("/Books/a.epub", "x");
  Storage.put("/Books/notes.txt", "x");
  Storage.put("/Books/.b.epub", "x");
  Storage.put("/Books/.trash/c.epub", "x");
  Storage.put("/.crosspoint/epub_1/d.epub", "x");
  Storage.put(deep + "/e.epub", "x");
  EXPECT_EQ(bookList(),
            (std::vector<std::string>{"BOOKS:", "/Books/a.epub||", "/root.epub||", deep + "/e.epub||", "END"}));
}

TEST_F(SerialTransferDeviceTest, TitleAndAuthorComeFromTheRecentList) {
  Storage.put("/Books/a.epub", "x");
  Storage.put("/Books/b.epub", "x");
  recentBooks["/Books/b.epub"] = RecentBook{"/Books/b.epub", "Beta", "Author B"};
  EXPECT_EQ(bookList(), (std::vector<std::string>{"BOOKS:", "/Books/a.epub||", "/Books/b.epub|Beta|Author B", "END"}));
}

// 255 characters are up to 765 bytes. Read into 256, a longer name came back empty, and the walk went into the folder
// it was in again, and again.
TEST_F(SerialTransferDeviceTest, AFolderWithAVeryLongNameIsWalkedLikeAnother) {
  std::string name;
  for (int i = 0; i < 100; ++i) name += "\xE4\xB9\xA6";
  Storage.put("/Books/" + name + "/a.epub", "x");
  Storage.put("/Books/" + name + ".epub", "x");
  Storage.put("/Books/z.epub", "x");
  EXPECT_EQ(bookList(), (std::vector<std::string>{"BOOKS:", "/Books/" + name + "/a.epub||",
                                                  "/Books/" + name + ".epub||", "/Books/z.epub||", "END"}));
}

TEST_F(SerialTransferDeviceTest, AFolderListingHasVeryLongNamesToo) {
  std::string name;
  for (int i = 0; i < 100; ++i) name += "\xE4\xB9\xA6";
  Storage.put("/Books/" + name + ".epub", "x");
  Storage.put("/Books/" + std::string(800, 'n') + ".epub", "x");  // longer than a card can name it: no name at all
  Storage.put("/Books/z.epub", "x");
  EXPECT_EQ(folderList("/Books"),
            (std::vector<std::string>{"DIR:/Books", "f|" + name + ".epub|1|0", "f|z.epub|1|0", "ERR:list"}))
      << "the host is to know that the list lacks one";
  ASSERT_TRUE(Storage.remove(("/Books/" + std::string(800, 'n') + ".epub").c_str()));
  EXPECT_EQ(folderList("/Books").back(), "END");
}

TEST_F(SerialTransferDeviceTest, AListTheCardCutShortSaysSo) {
  for (const char* path : {"/Books/A/1.epub", "/Books/A/2.epub", "/Books/A/3.epub", "/Books/z.epub"})
    Storage.put(path, "x");
  Storage.failListing("/Books/A", 2);
  EXPECT_EQ(bookList(), (std::vector<std::string>{"BOOKS:", "/Books/A/1.epub||", "/Books/A/2.epub||", "/Books/z.epub||",
                                                  "ERR:list"}));
}

TEST_F(SerialTransferDeviceTest, AFolderListingTheCardCutShortSaysSo) {
  for (const char* path : {"/Books/1.epub", "/Books/2.epub"}) Storage.put(path, "x");
  Storage.failListing("/Books", 1);
  EXPECT_EQ(folderList("/Books"), (std::vector<std::string>{"DIR:/Books", "f|1.epub|1|0", "ERR:list"}));
}

// MicroReader's Calibre plugin takes 5 s without a byte for the end of the list, and strips the blanks around a line.
TEST_F(SerialTransferDeviceTest, TheHostHearsFromTheReaderWhileItLooks) {
  for (int i = 0; i < 1000; ++i) Storage.put("/Pictures/" + std::to_string(i) + ".jpg", "x");
  Storage.put("/Shelf/a.epub", "x");
  const host_clock::Ticking ticking(10);  // 10 s and more for the pictures
  const std::vector<std::string> lines = bookList();
  ASSERT_EQ(lines.size(), 3u);
  const size_t blanks = lines[1].find_first_not_of(' ');
  EXPECT_GE(blanks, 4u);
  EXPECT_LE(blanks, 20u);
  EXPECT_EQ(lines[1].substr(blanks), "/Shelf/a.epub||");
  EXPECT_EQ(lines[2], "END");
}

// Every write waits 15 s for a host that has stopped reading; one a book would hold the reader for hours.
TEST_F(SerialTransferDeviceTest, AHostThatIsGoneEndsTheList) {
  for (int i = 0; i < 50; ++i) Storage.put("/Books/" + std::to_string(i) + ".epub", "x");
  Serial.hostGone = true;
  Serial.input += "CMNDL";
  const host_clock::Ticking ticking(1000);
  EXPECT_TRUE(device_.poll());
  EXPECT_LE(recentAsked, 1);
  Storage.put("/Books/later.epub", "x");
  Serial.hostGone = false;
  EXPECT_EQ(bookList().back(), "END") << "a host that is back gets its list";
}

// A session cut off in the middle (opening the port restarts an X3) leaves some; the next one finishes it.
TEST_F(SerialTransferDeviceTest, AnEarlierSessionsLeftoversGoToo) {
  Storage.put("/.crosspoint/aside_0/epub_1.spines/0/0_1a2b3c4d.bin", "x");
  device_.tidy();
  EXPECT_FALSE(Storage.exists("/.crosspoint/aside_0"));
}

}  // namespace
