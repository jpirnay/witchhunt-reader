#pragma once
#include <FsHelpers.h>
#include <ProtectedPaths.h>

#include <string>
#include <vector>

// Ported from crosspoint-reader PR #2734 ("feat: Add browser-side plugin system
// with SD card support", Justin Mitchell / @itsthisjustin), whose design this
// follows closely: the three SD roots, earliest-root-wins collision handling,
// and the marker-file classification are all his. Reduced here to the browser
// plugin surface only - none of that branch's device-capability endpoints,
// on-device catalog or content-protection work is carried over - and bounded
// with a per-root directory cap.
//
// Where web-UI plugins live on the SD card. A plugin is just a folder holding a
// plugin.js (and optionally a manifest.json); the web server discovers it and
// the browser loads it, so adding one needs no firmware build.
//
// /.crosspoint/plugins is the canonical home. /plugins and /.plugins are also
// scanned because a dot-prefixed folder is awkward to create on some desktop
// file managers, and copying a folder onto the card should be all it takes.
namespace PluginLocations {
inline constexpr const char* kRoots[] = {"/.crosspoint/plugins", "/plugins", "/.plugins"};
inline constexpr size_t kRootCount = sizeof(kRoots) / sizeof(kRoots[0]);
// Where the Plugins page installs: the canonical root. Being inside a dot folder, the web file
// endpoints leave it alone unless Show Hidden Files is on, so a plugin there normally changes only
// through that page.
inline constexpr const char* kInstallRoot = kRoots[0];

// Where the files of a plugin `name` that is being installed are collected.
std::string stagingDir(const char* name);
// Where the installed plugin `name` waits while the staged one takes its place.
std::string asideDir(const char* name);

// Puts the staged plugin `name` in its place. What the one there has saved in its folder (a token, its settings, its
// queued events, the "disabled" marker) moves into the new one; a file the new one brings stands. False leaves the
// installed plugin as it was.
bool installStaged(const char* name);

// Directories examined per root before the scan gives up. Each candidate costs
// two SD stats to classify, and the scan runs inside a single request, so an
// unbounded loop over a folder that happens to hold hundreds of subdirectories
// could outlast the task watchdog. Far above any real plugin count.
inline constexpr size_t kMaxDirsPerRoot = 64;

// One plugin folder, classified by the marker files it carries.
struct Entry {
  std::string name;            // folder name
  std::string dir;             // "<root>/<name>"
  bool hasPluginJs = false;    // browser-side plugin (plugin.js)
  bool hasDeviceJson = false;  // upstream's catalog manifest (device.json), run by the Plugins page
  bool hasManifest = false;    // optional card metadata (manifest.json)
  bool disabled = false;       // a "disabled" marker file: listed, but the pages do not load it
  const char* root = "";       // the kRoots entry it was found in
};

// Scans every root. The earliest root holding a folder name claims it - matching
// findPluginDir, which serves that folder's files - and folders carrying no
// marker file are omitted. Callers filter by the markers they need.
std::vector<Entry> scanPlugins();

// Directory of the named plugin ("<root>/<name>"), or "" when absent. The caller
// must have validated `name` as a single path component.
std::string findPluginDir(const char* name);

// True when a normalised card path names something inside a plugin folder: "<root>/<name>/<rest>" for one of
// kRoots, with a plugin name and a non-empty rest. Plugins written for upstream read their own token and settings
// with /download?path=<dir>/<file>, and the canonical root sits in /.crosspoint, which the file endpoints otherwise
// refuse: /download serves such a path anyway, and the folders stay out of every listing.
inline bool isInsidePluginFolder(const std::string& path) {
  for (const char* root : kRoots) {
    const std::string prefix = std::string(root) + "/";
    if (path.compare(0, prefix.size(), prefix) != 0) continue;
    const size_t slash = path.find('/', prefix.size());
    if (slash == std::string::npos || slash == prefix.size()) return false;  // the folder itself, or no name
    return slash + 1 < path.size();
  }
  return false;
}

// The card path of `named`, a file a plugin's device.json names as its own (token.file, token.refresh_file,
// config.file), or "" when it names nothing. A relative name is in the plugin's folder, as upstream's inPluginDir()
// reads it; an absolute one is taken as written, then normalised. A name with ".." in it names nothing, as in
// upstream's isPluginPath(): a relative one could otherwise climb out of the folder. The web server (namesPath()) and
// the device events (plugin_events::pluginFile()) both resolve these names here, so both reach the same file.
inline std::string namedFilePath(const std::string& named, const std::string& pluginDir) {
  if (named.empty() || named.find("..") != std::string::npos) return "";
  const std::string resolved = FsHelpers::normalisePath(named[0] == '/' ? named : pluginDir + "/" + named);
  if (resolved.empty()) return "";
  return resolved[0] == '/' ? resolved : "/" + resolved;
}

// Whether `path` (normalised) is `named` (namedFilePath()). FAT names compare without case.
inline bool namesPath(const std::string& named, const std::string& pluginDir, const std::string& path) {
  if (path.empty()) return false;
  const std::string resolved = namedFilePath(named, pluginDir);
  return !resolved.empty() && ProtectedPaths::equalsIgnoreCase(resolved, path);
}

}  // namespace PluginLocations
