// PluginLocations over an in-memory card with folders (test/webdav_handler/stubs/HalStorage.h): an update of a plugin
// keeps what the plugin has saved in its folder, and one that a power cut stopped leaves the plugin on the card.

#include <HalStorage.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "util/PluginLocations.h"

namespace {

constexpr char kLive[] = "/.crosspoint/plugins/clock";

std::string in(const std::string& folder, const char* name) { return folder + "/" + name; }

std::vector<std::string> listed() {
  std::vector<std::string> names;
  for (const auto& plugin : PluginLocations::scanPlugins()) names.push_back(plugin.name);
  return names;
}

class PluginLocationsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    Storage.putFolder(PluginLocations::kInstallRoot);
  }
  static void putOld(const std::string& folder) {
    Storage.put(in(folder, "plugin.js"), "old");
    Storage.put(in(folder, "Device.json"), "{}");
    Storage.put(in(folder, "token"), "secret");
    Storage.put(in(folder, "events.jsonl"), "queued");
    Storage.put(in(folder, "wanted-hosts"), "asked");
    Storage.put(in(folder, "disabled"), "");
  }
  static void stage() { Storage.put(in(PluginLocations::stagingDir("clock"), "plugin.js"), "new"); }
};

TEST_F(PluginLocationsTest, AnUpdateKeepsWhatThePluginSaved) {
  putOld(kLive);
  stage();
  EXPECT_TRUE(PluginLocations::installStaged("clock"));
  EXPECT_EQ("new", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ("secret", Storage.content(in(kLive, "token")));
  EXPECT_EQ("queued", Storage.content(in(kLive, "events.jsonl")));
  EXPECT_FALSE(Storage.exists(in(kLive, "device.json").c_str()));   // the new version has no such part
  EXPECT_FALSE(Storage.exists(in(kLive, "wanted-hosts").c_str()));  // asked anew after an install
  const auto plugins = PluginLocations::scanPlugins();
  ASSERT_EQ(1u, plugins.size());
  EXPECT_TRUE(plugins[0].disabled);
}

TEST_F(PluginLocationsTest, AFailedUpdateLeavesThePlugin) {
  putOld(kLive);
  stage();
  Storage.failRename(PluginLocations::stagingDir("clock"));
  EXPECT_FALSE(PluginLocations::installStaged("clock"));
  EXPECT_EQ("old", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ((std::vector<std::string>{"clock"}), listed());
}

TEST_F(PluginLocationsTest, APluginThatACutUpdateSetAsideIsListedAgain) {
  Storage.put(in("/.crosspoint/plugins/anchor", "plugin.js"), "other");
  putOld(PluginLocations::asideDir("clock"));
  stage();
  EXPECT_EQ((std::vector<std::string>{"anchor", "clock"}), listed());
  EXPECT_EQ("old", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ("secret", Storage.content(in(kLive, "token")));
  EXPECT_FALSE(Storage.exists(PluginLocations::asideDir("clock").c_str()));
}

// The Plugins page offers an update for a plugin copied into /plugins by hand too. The update goes into the install
// folder, which is read first from then on.
TEST_F(PluginLocationsTest, AnUpdateOfAPluginCopiedByHandTakesOverWhatItSaved) {
  putOld("/plugins/clock");
  stage();
  EXPECT_TRUE(PluginLocations::installStaged("clock"));
  EXPECT_EQ("new", Storage.content(in(kLive, "plugin.js")));
  EXPECT_EQ("secret", Storage.content(in(kLive, "token")));
  EXPECT_TRUE(Storage.exists(in(kLive, "disabled").c_str()));
  EXPECT_EQ("old", Storage.content("/plugins/clock/plugin.js"));  // the user's copy is not taken apart further
}

// A copy that the installed plugin hides already is not the one that ran.
TEST_F(PluginLocationsTest, AHiddenCopyGivesNothingToAnUpdate) {
  for (const bool cut : {false, true}) {
    SCOPED_TRACE(cut ? "after an update that a cut stopped" : "beside an installed plugin");
    Storage.reset();
    Storage.putFolder(PluginLocations::kInstallRoot);
    Storage.put(in(cut ? PluginLocations::asideDir("clock") : kLive, "plugin.js"), "old");
    Storage.put("/plugins/clock/token", "stale");
    stage();
    EXPECT_TRUE(PluginLocations::installStaged("clock"));
    EXPECT_FALSE(Storage.exists(in(kLive, "token").c_str()));
    EXPECT_TRUE(Storage.exists("/plugins/clock/token"));
  }
}

// One that cannot be put back is no plugin of its own.
TEST_F(PluginLocationsTest, AFolderSetAsideIsNeverListed) {
  putOld(PluginLocations::asideDir("clock"));
  Storage.failRename(PluginLocations::asideDir("clock"));
  EXPECT_TRUE(listed().empty());
}

// The other two folders are the user's: a name ending like ours there is theirs.
TEST_F(PluginLocationsTest, OnlyTheInstallFolderIsPutRight) {
  Storage.put("/plugins/clock.replaced/plugin.js", "theirs");
  EXPECT_EQ((std::vector<std::string>{"clock.replaced"}), listed());
  EXPECT_FALSE(Storage.exists("/plugins/clock"));
}

}  // namespace
