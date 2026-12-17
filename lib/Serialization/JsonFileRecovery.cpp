// JsonFile::recoverCutSaves(), in a file of its own: it walks a folder, which the stores that only save through
// JsonFile do not need of their storage.
#include <HalStorage.h>
#include <Logging.h>

#include <string>
#include <string_view>
#include <vector>

#include "JsonFile.h"

namespace JsonFile {

void recoverCutSaves(const char* folder) {
  constexpr std::string_view kBackup = ".bak";
  constexpr std::string_view kJsonBackup = ".json.bak";
  // Collected first: a rename while the folder is being read would move its entries under the walk.
  std::vector<std::string> backups;
  {
    HalFile dir = Storage.open(folder);
    if (!dir || !dir.isDirectory()) return;
    char name[128];
    for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      name[0] = '\0';
      entry.getName(name, sizeof(name));
      if (std::string_view(name).ends_with(kJsonBackup) && !entry.isDirectory()) {
        backups.push_back(std::string(folder) + "/" + name);
      }
    }
  }
  for (const std::string& backup : backups) {
    const std::string path = backup.substr(0, backup.size() - kBackup.size());
    if (Storage.exists(path.c_str())) {
      if (!Storage.remove(backup.c_str())) {
        LOG_ERR("JSON", "Could not remove %s", backup.c_str());
      }
    } else if (Storage.rename(backup.c_str(), path.c_str())) {
      LOG_INF("JSON", "%s is back, from a save that was cut short", path.c_str());
    } else {
      LOG_ERR("JSON", "Could not put %s back", backup.c_str());
    }
  }
}

}  // namespace JsonFile
