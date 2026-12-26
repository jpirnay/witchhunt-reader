#include "SleepPictures.h"

#include <FsHelpers.h>
#include <Logging.h>
#include <esp_random.h>

#include <array>
#include <cstdio>
#include <string_view>

namespace SleepPictures {
namespace {

constexpr const char* const kFolders[] = {"/.sleep", "/sleep"};

// Kept rows looked after at each pick(). Finding out whether a picture is still
// there goes through its whole folder, and the reader is waiting to sleep.
constexpr size_t kRowCachesPerPick = 4;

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

// A few of the kept rows met on the way, each as likely as the others, so all
// get their turn.
class RowCacheSample {
 public:
  void add(const char* path) {
    ++met_;
    const size_t slot = met_ <= paths_.size() ? met_ - 1 : esp_random() % met_;
    if (slot < paths_.size()) paths_[slot] = path;
  }

  void removeThoseWithoutPicture() const {
    for (const std::string& path : paths_) {
      if (path.empty()) continue;
      const size_t nameAt = path.rfind('/') + 1;
      std::string picture = path.substr(0, nameAt);
      picture += pictureOfRows(std::string_view(path).substr(nameAt));
      if (Storage.exists(picture.c_str())) continue;
      LOG_INF("SLP", "Removing the row cache of a picture that is gone: %s", path.c_str());
      Storage.remove(path.c_str());
    }
  }

 private:
  std::array<std::string, kRowCachesPerPick> paths_;
  size_t met_ = 0;
};

}  // namespace

std::string pick(const Order order, const std::string& last, const BmpCheck isGoodBmp) {
  std::string chosen;
  std::string otherwise;  // ByName: the first of all, to start over with.
                          // Random: `last`, met again.
  size_t drawnAmong = 0;  // Random: the pictures `chosen` was drawn from so far
  RowCacheSample rowCaches;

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
      if (!pictureOfRows(name).empty()) rowCaches.add(path);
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
        case Order::Random:
          if (path == last) {
            otherwise = path;
            break;
          }
          // The n-th picture takes the place of the one drawn before it once in n
          // times: each is as likely in the end.
          if (esp_random() % (drawnAmong + 1) == 0) {
            if (!isGood()) break;
            chosen = path;
          }
          ++drawnAmong;
          break;
      }
    }
  }
  rowCaches.removeThoseWithoutPicture();
  return chosen.empty() ? otherwise : chosen;
}

}  // namespace SleepPictures
