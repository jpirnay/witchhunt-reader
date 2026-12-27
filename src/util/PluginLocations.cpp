#include "PluginLocations.h"

#include <FolderReplace.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>

namespace PluginLocations {

namespace {

// The firmware's folders beside the plugins': "<name>.new" of an install in progress, or one that a cut left, and
// "<name>.replaced" of an update between its two renames.
constexpr char kStagingSuffix[] = ".new";
constexpr char kAsideSuffix[] = ".replaced";

bool endsWith(const char* name, const char* suffix) {
  const size_t length = strlen(name);
  const size_t suffixLength = strlen(suffix);
  return length > suffixLength && strcmp(name + length - suffixLength, suffix) == 0;
}

// Whether an update keeps the file `name` of the old folder where the new version has none of that name. Not the parts
// an install brings, which a new version may have dropped, nor the hosts the plugin's events have asked for: those are
// asked again after an install (PluginReach::recordWanted()).
bool isSavedByPlugin(const char* name) {
  const auto is = [name](const char* other) { return ProtectedPaths::equalsIgnoreCase(name, other); };
  return !is("plugin.js") && !is("device.json") && !is("manifest.json") && !is("wanted-hosts");
}

// Adds the plugins of kRoots[r]. True when it met a folder that an update left aside.
bool scanRoot(const size_t r, std::vector<Entry>& plugins, std::vector<std::string>& seen) {
  HalFile root = Storage.open(kRoots[r]);
  if (!root || !root.isDirectory()) return false;
  const bool installRoot = r == 0;
  bool metAside = false;

  size_t examined = 0;
  for (HalFile entry = root.openNextFile(); entry; entry = root.openNextFile()) {
    if (!entry.isDirectory()) continue;
    if (++examined > kMaxDirsPerRoot) {
      LOG_ERR("PLG", "%s holds more than %u directories; ignoring the rest", kRoots[r],
              static_cast<unsigned>(kMaxDirsPerRoot));
      break;
    }
    char name[128];
    if (entry.getName(name, sizeof(name)) == 0 || name[0] == '.') continue;
    if (endsWith(name, kStagingSuffix)) continue;
    if (installRoot && endsWith(name, kAsideSuffix)) {
      metAside = true;
      continue;
    }
    if (std::find(seen.begin(), seen.end(), name) != seen.end()) continue;
    // Claimed even when it carries no marker: findPluginDir resolves this name
    // to this root, so a same-named folder in a later root must not be
    // reported in its place.
    seen.emplace_back(name);

    Entry e;
    e.name = name;
    e.dir = std::string(kRoots[r]) + "/" + name;
    e.hasPluginJs = Storage.exists((e.dir + "/plugin.js").c_str());
    e.hasDeviceJson = Storage.exists((e.dir + "/device.json").c_str());
    e.hasManifest = Storage.exists((e.dir + "/manifest.json").c_str());
    e.disabled = Storage.exists((e.dir + "/disabled").c_str());
    e.root = kRoots[r];
    if (e.hasPluginJs || e.hasDeviceJson || e.hasManifest) plugins.push_back(std::move(e));
  }
  return metAside;
}

}  // namespace

std::string stagingDir(const char* name) { return std::string(kInstallRoot) + "/" + name + kStagingSuffix; }
std::string asideDir(const char* name) { return std::string(kInstallRoot) + "/" + name + kAsideSuffix; }

bool installStaged(const char* name) {
  const std::string live = std::string(kInstallRoot) + "/" + name;
  const std::string aside = asideDir(name);
  FolderReplace::recover(live.c_str(), aside.c_str(), &isSavedByPlugin);
  const std::string installed = findPluginDir(name);
  if (!FolderReplace::replace(stagingDir(name).c_str(), live.c_str(), aside.c_str(), &isSavedByPlugin)) return false;
  // A plugin the user copied into another root by hand: the new one hides it from now on, and what it had saved.
  if (!installed.empty() && installed != live &&
      !FolderReplace::moveKept(installed.c_str(), live.c_str(), &isSavedByPlugin)) {
    LOG_ERR("PLG", "Not all that %s had saved moved to %s", installed.c_str(), live.c_str());
  }
  return true;
}

std::vector<Entry> scanPlugins() {
  static_assert(kRoots[0] == kInstallRoot);
  std::vector<Entry> plugins;
  plugins.reserve(8);
  std::vector<std::string> seen;
  seen.reserve(8);

  if (scanRoot(0, plugins, seen)) {
    // A power cut stopped an update: the plugin goes back, or gets the rest of what it had saved. Then read again.
    FolderReplace::recoverAll(kInstallRoot, kAsideSuffix, &isSavedByPlugin);
    plugins.clear();
    seen.clear();
    scanRoot(0, plugins, seen);
  }
  for (size_t r = 1; r < kRootCount; r++) scanRoot(r, plugins, seen);
  return plugins;
}

std::string findPluginDir(const char* name) {
  for (size_t i = 0; i < kRootCount; i++) {
    std::string dir = std::string(kRoots[i]) + "/" + name;
    if (Storage.exists(dir.c_str())) return dir;
  }
  return {};
}

}  // namespace PluginLocations
