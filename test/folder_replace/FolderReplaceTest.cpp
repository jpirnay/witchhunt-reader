// FolderReplace over an in-memory card with folders (test/webdav_handler/stubs/HalStorage.h): a folder that takes
// another's place never leaves the card without one of the two, whatever fails or wherever the power is cut.

#include <FolderReplace.h>
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <cstring>
#include <string>

namespace {

constexpr char kRoot[] = "/.crosspoint/plugins";
constexpr char kLive[] = "/.crosspoint/plugins/clock";
constexpr char kNew[] = "/.crosspoint/plugins/clock.new";
constexpr char kAside[] = "/.crosspoint/plugins/clock.replaced";
constexpr char kSuffix[] = ".replaced";

std::string in(const char* folder, const char* name) { return std::string(folder) + "/" + name; }
bool has(const std::string& path) { return Storage.exists(path.c_str()); }

// What an update of a plugin keeps: anything but the parts an install brings.
bool keepsSaved(const char* name) { return strcmp(name, "plugin.js") != 0 && strcmp(name, "device.json") != 0; }

class FolderReplaceTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    Storage.putFolder(kRoot);
  }
  static void putOld(const char* folder) {
    Storage.put(in(folder, "plugin.js"), "old");
    Storage.put(in(folder, "device.json"), "old events");
    Storage.put(in(folder, "token"), "secret");
    Storage.put(in(folder, "disabled"), "");
  }
  static void putNew(const char* folder) { Storage.put(in(folder, "plugin.js"), "new"); }
};

TEST_F(FolderReplaceTest, AFolderMovesToAFreeName) {
  putNew(kNew);
  EXPECT_TRUE(FolderReplace::replace(kNew, kLive, kAside));
  EXPECT_EQ("new", Storage.content(in(kLive, "plugin.js")));
  EXPECT_FALSE(has(kNew));
  EXPECT_FALSE(has(kAside));
}

TEST_F(FolderReplaceTest, TheNewFolderTakesThePlaceOfTheOld) {
  putOld(kLive);
  putNew(kNew);
  EXPECT_TRUE(FolderReplace::replace(kNew, kLive, kAside));
  EXPECT_EQ("new", Storage.content(in(kLive, "plugin.js")));
  EXPECT_FALSE(has(in(kLive, "token")));  // nothing asked to keep it
  EXPECT_FALSE(has(kNew));
  EXPECT_FALSE(has(kAside));
}

TEST_F(FolderReplaceTest, AFailedMoveLeavesTheOldFolder) {
  putOld(kLive);
  putNew(kNew);
  Storage.failRename(kNew);
  EXPECT_FALSE(FolderReplace::replace(kNew, kLive, kAside, &keepsSaved));
  EXPECT_EQ("old", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ("secret", Storage.content(in(kLive, "token")));
  EXPECT_TRUE(has(in(kNew, "plugin.js")));  // for the caller
  EXPECT_FALSE(has(kAside));
}

TEST_F(FolderReplaceTest, AnOldFolderThatCannotStepAsideStays) {
  putOld(kLive);
  putNew(kNew);
  Storage.failRename(kLive);
  EXPECT_FALSE(FolderReplace::replace(kNew, kLive, kAside));
  EXPECT_EQ("old", Storage.content(in(kLive, "plugin.js")));
  EXPECT_TRUE(has(in(kNew, "plugin.js")));
}

TEST_F(FolderReplaceTest, WhatWasSavedInTheOldFolderMovesIntoTheNew) {
  putOld(kLive);
  putNew(kNew);
  Storage.put(in(kNew, "disabled"), "of the new");
  EXPECT_TRUE(FolderReplace::replace(kNew, kLive, kAside, &keepsSaved));
  EXPECT_EQ("new", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ("secret", Storage.content(in(kLive, "token")));
  EXPECT_EQ("of the new", Storage.content(in(kLive, "disabled")));  // the new version's own file stands
  EXPECT_FALSE(has(in(kLive, "device.json")));                      // a part the new version no longer has
  EXPECT_FALSE(has(kAside));
}

// A cut after the first of the two renames: only the folder set aside is left, and the staged one.
TEST_F(FolderReplaceTest, AfterACutBetweenTheRenamesTheOldFolderComesBack) {
  putOld(kAside);
  putNew(kNew);
  EXPECT_TRUE(FolderReplace::recover(kLive, kAside, &keepsSaved));
  EXPECT_EQ("old", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ("secret", Storage.content(in(kLive, "token")));
  EXPECT_FALSE(has(kAside));
  EXPECT_TRUE(has(in(kNew, "plugin.js")));
}

// A cut after the second: the new folder is complete, and what the old one had saved still waits in it.
TEST_F(FolderReplaceTest, AfterACutBehindTheRenamesTheRestIsMovedIn) {
  putOld(kAside);
  putNew(kLive);
  EXPECT_FALSE(FolderReplace::recover(kLive, kAside, &keepsSaved));
  EXPECT_EQ("new", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ("secret", Storage.content(in(kLive, "token")));
  EXPECT_TRUE(has(in(kLive, "disabled")));
  EXPECT_FALSE(has(in(kLive, "device.json")));
  EXPECT_FALSE(has(kAside));
}

TEST_F(FolderReplaceTest, ReplaceEndsACutOneFirst) {
  putOld(kAside);
  putNew(kNew);
  EXPECT_TRUE(FolderReplace::replace(kNew, kLive, kAside, &keepsSaved));
  EXPECT_EQ("new", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ("secret", Storage.content(in(kLive, "token")));
  EXPECT_FALSE(has(kAside));
}

// The card's "no" may be an error: neither name is then written over.
TEST_F(FolderReplaceTest, ACardErrorTouchesNothing) {
  for (const char* const unread : {kLive, kAside}) {
    SetUp();
    putOld(kAside);
    putNew(kNew);
    Storage.failLookUp(unread);
    EXPECT_FALSE(FolderReplace::recover(kLive, kAside)) << unread;
    EXPECT_FALSE(FolderReplace::replace(kNew, kLive, kAside)) << unread;
    EXPECT_EQ("secret", Storage.content(in(kAside, "token"))) << unread;
    EXPECT_TRUE(has(in(kNew, "plugin.js"))) << unread;
  }
}

// What could not be moved is not removed with the rest.
TEST_F(FolderReplaceTest, AFileThatCannotMoveKeepsTheOldFolder) {
  putOld(kLive);
  putNew(kNew);
  Storage.failRename(in(kAside, "token"));
  EXPECT_TRUE(FolderReplace::replace(kNew, kLive, kAside, &keepsSaved));  // the new version is in place
  EXPECT_EQ("new", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ("secret", Storage.content(in(kAside, "token")));
  Storage.clearFailures();
  FolderReplace::recover(kLive, kAside, &keepsSaved);
  EXPECT_EQ("secret", Storage.content(in(kLive, "token")));
  EXPECT_FALSE(has(kAside));
}

TEST_F(FolderReplaceTest, AListingCutByTheCardKeepsTheOldFolder) {
  putOld(kLive);
  putNew(kNew);
  Storage.failListing(kAside, 1);
  EXPECT_TRUE(FolderReplace::replace(kNew, kLive, kAside, &keepsSaved));
  EXPECT_TRUE(has(kAside));
}

TEST_F(FolderReplaceTest, EveryFolderSetAsideIsDealtWith) {
  putOld(kAside);
  putOld("/.crosspoint/plugins/map.replaced");
  putNew("/.crosspoint/plugins/map");
  putOld("/.crosspoint/plugins/stuck.replaced");
  putOld("/.crosspoint/plugins/tide.replaced");
  putOld("/.crosspoint/plugins/other");
  Storage.put("/.crosspoint/plugins/file.replaced", "no folder");
  Storage.putFolder("/.crosspoint/plugins/.replaced");  // no name before it
  Storage.failRename("/.crosspoint/plugins/stuck.replaced");
  FolderReplace::recoverAll(kRoot, kSuffix, &keepsSaved);
  EXPECT_EQ("old", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ("new", Storage.content("/.crosspoint/plugins/map/plugin.js"));
  EXPECT_EQ("secret", Storage.content("/.crosspoint/plugins/map/token"));
  EXPECT_EQ("old", Storage.content("/.crosspoint/plugins/tide/plugin.js"));
  EXPECT_EQ("old", Storage.content("/.crosspoint/plugins/other/plugin.js"));
  EXPECT_EQ("old", Storage.content("/.crosspoint/plugins/stuck.replaced/plugin.js"));
  EXPECT_EQ("no folder", Storage.content("/.crosspoint/plugins/file.replaced"));
  EXPECT_TRUE(has("/.crosspoint/plugins/.replaced"));
  EXPECT_FALSE(has("/.crosspoint/plugins/tide.replaced"));
}

}  // namespace
