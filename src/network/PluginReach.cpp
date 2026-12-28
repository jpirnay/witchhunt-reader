#include "PluginReach.h"

#include <FileReplace.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <JsonFile.h>
#include <JsonText.h>
#include <Logging.h>
#include <ProtectedPaths.h>

#include <cstring>
#include <string_view>

#include "util/PluginLocations.h"

// The approvals are what a plugin may never name as a file of its own (isProtectedPluginFile()).
static_assert(std::string_view(PluginReach::kApprovalsPath) == ProtectedPaths::PLUGIN_FENCE_FILES[0],
              "the approvals must stay a plugin fence file");

namespace PluginReach {

namespace {

// A manifest carries a title, a mount point and allowedHosts; the cap keeps a stray large file in a plugin folder
// from being read into the heap. CrossPointWebServer reads manifests with the same cap.
constexpr size_t MANIFEST_MAX_BYTES = 4096;

// The File Manager's Details dialog is part of the web interface, not a plugin, but its cover search reads Goodreads
// and Google Books covers through the relay like the plugin it grew from. Its scope carries a ':', which no FAT folder
// name can, so no plugin can claim this list.
constexpr char DETAILS_SCOPE[] = ":details";
constexpr const char* const DETAILS_HOSTS[] = {"www.goodreads.com", ".gr-assets.com", "books.google.com"};

// A name that stays in the folder it is joined to: no separator, not "." or "..".
bool isFolderName(const std::string& name) {
  return !name.empty() && name.find_first_of("/\\") == std::string::npos && name != "." && name != "..";
}

// The bytes Reach takes for these entries: each one's length and its separator.
size_t entryBytes(const JsonArrayConst entries) {
  size_t bytes = 0;
  for (JsonVariantConst entry : entries) bytes += strlen(entry | "") + 1;
  return bytes;
}

void makeObject(JsonDocument& doc) {
  if (doc.is<JsonObject>()) return;
  doc.clear();
  doc.to<JsonObject>();
}

}  // namespace

bool loadApprovals(JsonDocument& doc) {
  if (!Storage.exists(kApprovalsPath)) FileReplace::recover(kApprovalsPath);
  const bool read = JsonFile::read("WEB", kApprovalsPath, doc) != JsonFile::Loaded::Unread;
  makeObject(doc);
  return read;
}

bool loadApprovalsToChange(JsonDocument& doc) {
  if (!Storage.exists(kApprovalsPath)) FileReplace::recover(kApprovalsPath);
  const bool mayChange = JsonFile::readToChange("WEB", kApprovalsPath, doc);
  makeObject(doc);
  return mayChange;
}

bool saveApprovals(const JsonDocument& doc) {
  String text;
  if (!JsonFile::serializeWhole("WEB", kApprovalsPath, doc, text) || text.length() > kApprovalsMaxBytes) {
    return false;
  }
  const std::string temp = std::string(kApprovalsPath) + ".tmp";
  return Storage.writeFile(temp.c_str(), text) && FileReplace::replaceOwn(temp.c_str(), kApprovalsPath);
}

namespace {

std::string wantedPath(const std::string& dir) { return dir + "/" + kWantedFile; }

// The list in the plugin folder `dir`, empty when there is none. False when it is there and could not be read: a list
// recorded over it would lose the other hosts, and which of them the user dismissed.
bool readWanted(const std::string& dir, std::string& list) {
  list.clear();
  const std::string path = wantedPath(dir);
  switch (Storage.lookUp(path.c_str())) {
    case HalStorage::Found::No:
      return true;
    case HalStorage::Found::Unknown:
      return false;
    case HalStorage::Found::Yes:
      break;
  }
  HalFile file;
  if (!heapHasBlockFor(PluginHosts::kWantedMaxBytes) || !Storage.openFileForRead("PLG", path, file)) return false;
  const size_t size = file.fileSize();
  // A list that is larger than any this firmware writes is read as none, and replaced by the next record.
  if (size == 0 || size > PluginHosts::kWantedMaxBytes) return true;
  list.resize(size);
  if (file.read(list.data(), size) == static_cast<int>(size)) return true;
  list.clear();
  return false;
}

// The list replaced whole (FileReplace), or the file removed once the list is empty.
bool saveWanted(const std::string& dir, const std::string& list) {
  const std::string path = wantedPath(dir);
  if (list.empty()) return Storage.lookUp(path.c_str()) == HalStorage::Found::No || Storage.remove(path.c_str());
  const std::string temp = path + ".tmp";
  // Not by way of a String: one that gets no memory is empty, and the empty file took the list's place.
  HalFile file;
  bool written = Storage.openFileForWrite("PLG", temp, file) && file.write(list.data(), list.size()) == list.size();
  if (file) written = file.close() && written;
  if (written && FileReplace::replaceOwn(temp.c_str(), path.c_str())) return true;
  Storage.remove(temp.c_str());
  return false;
}

}  // namespace

std::string loadWanted(const std::string& dir) {
  std::string list;
  if (!dir.empty()) (void)readWanted(dir, list);
  return list;
}

bool recordWanted(const std::string& dir, const std::string& host) {
  std::string old;
  if (dir.empty() || !readWanted(dir, old)) return false;
  const std::string next = PluginHosts::wantedWith(old, host);
  return next == old || saveWanted(dir, next);
}

bool settleWanted(const std::string& dir, const std::string& host, const bool dismiss) {
  std::string old;
  if (dir.empty() || !readWanted(dir, old)) return false;
  const std::string next = PluginHosts::wantedWithout(old, host, dismiss);
  return next == old || saveWanted(dir, next);
}

Load load(PluginHosts::Reach& reach, const std::string& plugin) {
  reach = PluginHosts::Reach{};
  if (plugin == DETAILS_SCOPE) {
    for (const char* host : DETAILS_HOSTS) reach.allow(host);
    return Load::Ok;
  }
  if (!isFolderName(plugin)) return Load::NoSuchPlugin;
  const std::string dir = PluginLocations::findPluginDir(plugin.c_str());
  return dir.empty() ? Load::NoSuchPlugin : load(reach, plugin, dir);
}

Load load(PluginHosts::Reach& reach, const std::string& plugin, const std::string& dir) {
  reach = PluginHosts::Reach{};
  // Each file is read whole into one block, the manifest and then the approvals, the first freed before the second:
  // the throwing operator new (-fno-exceptions) would abort on a heap without the room.
  if (!heapHasBlockFor(MANIFEST_MAX_BYTES) || !heapHasBlockFor(kApprovalsMaxBytes)) {
    LOG_ERR("PLG", "%s: no room to read the hosts it may reach", plugin.c_str());
    return Load::NoRoom;
  }
  {
    std::string text;
    JsonDocument manifest;
    const std::string path = dir + "/manifest.json";
    if (Storage.exists(path.c_str()) && Storage.readFileToString("PLG", path, MANIFEST_MAX_BYTES, text) &&
        JsonText::parse(manifest, text) == DeserializationError::Ok) {
      const JsonArrayConst hosts = manifest["allowedHosts"].as<JsonArrayConst>();
      const size_t bytes = entryBytes(hosts);  // no more than the manifest's own size
      if (!heapHasBlockFor(bytes)) {
        LOG_ERR("PLG", "%s: no room for the hosts it may reach", plugin.c_str());
        return Load::NoRoom;
      }
      reach.reservePatterns(bytes);
      for (JsonVariantConst entry : hosts) reach.allow(entry | "");
    }
  }
  JsonDocument approvals;
  (void)loadApprovals(approvals);  // unread, the plugin reaches its manifest's hosts only, for now
  const JsonArrayConst approved = approvals[plugin.c_str()].as<JsonArrayConst>();
  const size_t bytes = entryBytes(approved);
  if (!heapHasBlockFor(bytes)) {
    reach = PluginHosts::Reach{};
    LOG_ERR("PLG", "%s: no room for the hosts it may reach", plugin.c_str());
    return Load::NoRoom;
  }
  reach.reserveApproved(bytes);
  for (JsonVariantConst entry : approved) reach.approve(entry | "");
  return Load::Ok;
}

}  // namespace PluginReach
