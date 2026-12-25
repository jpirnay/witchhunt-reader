// SerialTransferDevice (src/SerialTransferDevice.cpp): what a file uploaded or removed on the USB Transfer screen does
// to what the reader keeps for the book at its path. On the in-memory card of WebDAVHandlerTest, with the real
// BookCacheReset and BookCache. The wire protocol has its own test (test/serial_transfer).

#include <Arduino.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "BookRelocation.h"
#include "HalStorage.h"
#include "RecentBooksStore.h"
#include "SerialTransferDevice.h"

// The recent list, which only the book listing reads.
struct RecentBooksStore::Lookup::Impl {};
RecentBooksStore::Lookup::Lookup() = default;
RecentBooksStore::Lookup::~Lookup() = default;
bool RecentBooksStore::Lookup::find(const std::string&, RecentBook&) { return false; }

namespace {

class SerialTransferDeviceTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    Storage.putFolder("/.crosspoint");
    Storage.putFolder("/Books");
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
    device_.fileEnd(keep);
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

TEST_F(SerialTransferDeviceTest, AFailedUploadLeavesTheBookAndItsCache) {
  const std::string dir = book("/Books/novel.epub");
  upload("/Books/novel.epub", /*keep=*/false);
  EXPECT_EQ(Storage.content("/Books/novel.epub"), "old bytes");
  EXPECT_FALSE(Storage.exists("/Books/novel.epub.part"));
  EXPECT_TRUE(has(dir, "book.bin"));
  EXPECT_TRUE(has(dir, "spines/0/html_0.bin"));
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

// A session cut off in the middle (opening the port restarts an X3) leaves some; the next one finishes it.
TEST_F(SerialTransferDeviceTest, AnEarlierSessionsLeftoversGoToo) {
  Storage.put("/.crosspoint/aside_0/epub_1.spines/0/0_1a2b3c4d.bin", "x");
  device_.tidy();
  EXPECT_FALSE(Storage.exists("/.crosspoint/aside_0"));
}

}  // namespace
