#include "SleepPictures.h"

#include <FsHelpers.h>
#include <Logging.h>
#include <esp_random.h>

#include <cstdint>
#include <cstdio>
#include <string_view>

namespace SleepPictures {
namespace {

constexpr const char* const kFolders[] = {"/.sleep", "/sleep"};

// The picture whose rows a file ".<picture>.t<n>[m].rows" keeps, or a
// recording's ".part" of one. Empty for any other.
std::string_view pictureOfRows(const std::string_view name) {
  if (name.empty() || name[0] != '.') return {};
  const size_t suffix = name.find(kRowCacheSuffix);
  if (suffix == std::string_view::npos) return {};
  const size_t tone = name.rfind(".t", suffix);
  if (tone == std::string_view::npos || tone < 2) return {};
  return name.substr(1, tone - 1);
}

// Removes the kept rows at `path` if their picture is gone.
void removeWithoutPicture(const std::string& path) {
  const size_t nameAt = path.rfind('/') + 1;
  std::string picture = path.substr(0, nameAt);
  picture += pictureOfRows(std::string_view(path).substr(nameAt));
  if (Storage.exists(picture.c_str())) return;
  LOG_INF("SLP", "Removing the row cache of a picture that is gone: %s", path.c_str());
  Storage.remove(path.c_str());
}

}  // namespace

std::string pick(const Order order, const std::string& last, const BmpCheck isGoodBmp) {
  std::string chosen;
  std::string otherwise;    // ByName: the first of all, to start over with.
                            // Random: `last`, met again.
  uint32_t highestLot = 0;  // Random: what `chosen` drew
  // One of the kept rows met on the way, each as likely as the others, so all get their turn. Only one: whether its
  // picture is still there takes another walk through the folder, and the reader is waiting to sleep.
  std::string rowCache;
  uint32_t rowCaches = 0;

  char path[sizeof("/.sleep/") + FsHelpers::MAX_FILE_NAME_BYTES];
  for (const char* const folder : kFolders) {
    HalFile dir = Storage.open(folder);
    if (!dir || !dir.isDirectory()) continue;
    const size_t nameAt = static_cast<size_t>(snprintf(path, sizeof(path), "%s/", folder));
    for (HalFile file = dir.openNextFile(); file; file = dir.openNextFile()) {
      if (file.isDirectory()) continue;
      path[nameAt] = '\0';
      file.getName(path + nameAt, sizeof(path) - nameAt);
      const std::string_view name(path + nameAt);
      if (!pictureOfRows(name).empty() && esp_random() % ++rowCaches == 0) rowCache = path;
      const bool isBmp = FsHelpers::hasBmpExtension(name);
      if (name.starts_with('.') || (!isBmp && !FsHelpers::hasPngExtension(name))) continue;

      // Asked last, and only of a picture that would be taken: it reads from
      // the file.
      const auto isGood = [&] {
        if (!isBmp || isGoodBmp(file)) return true;
        LOG_DBG("SLP", "Skipping invalid BMP file: %s", path);
        return false;
      };
      switch (order) {
        case Order::ByName: {
          const bool isNext = path > last && (chosen.empty() || path < chosen);
          const bool isFirst = otherwise.empty() || path < otherwise;
          if ((!isNext && !isFirst) || !isGood()) break;
          if (isNext) chosen = path;
          if (isFirst) otherwise = path;
          break;
        }
        case Order::Random: {
          if (path == last) {
            otherwise = path;
            break;
          }
          // Each draws a lot, and the highest wins that a picture that can be shown has drawn: they are all as likely,
          // and one that cannot be shown is only opened when it would have won so far.
          const uint32_t lot = esp_random();
          if ((!chosen.empty() && lot <= highestLot) || !isGood()) break;
          chosen = path;
          highestLot = lot;
          break;
        }
      }
    }
  }
  if (!rowCache.empty()) removeWithoutPicture(rowCache);
  return chosen.empty() ? otherwise : chosen;
}

}  // namespace SleepPictures
