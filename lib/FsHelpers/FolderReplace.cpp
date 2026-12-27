#include "FolderReplace.h"

#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>

#include <atomic>
#include <cstring>
#include <string>

namespace FolderReplace {
namespace {

using Found = HalStorage::Found;

// A long name's 255 UTF-16 units as UTF-8, and the NUL.
constexpr size_t kNameBytes = 255 * 3 + 1;

// A replace() is under way: its folder set aside is not one a cut left.
std::atomic<bool> replacing{false};

struct Replacing {
  Replacing() { replacing.store(true); }
  ~Replacing() { replacing.store(false); }
};

// Moves the entries of `aside` that `keeps` asks for and `dest` lacks into `dest`. False when one may still be there.
bool moveKept(const char* aside, const char* dest, const Keeps keeps) {
  // 766 B until the return: too much for the stack beside the card's own frames.
  const auto name = makeUniqueNoThrow<char[]>(kNameBytes);
  if (!name) {
    LOG_ERR("FRP", "No %u B to read the names in %s", static_cast<unsigned>(kNameBytes), aside);
    return false;
  }
  HalFile folder = Storage.open(aside);
  if (!folder || !folder.isDirectory()) return false;
  bool all = true;
  for (HalFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) {
    const bool named = entry.getName(name.get(), kNameBytes) != 0;
    entry.close();
    if (!named) {
      all = false;
      continue;
    }
    if (!keeps(name.get())) continue;
    const std::string to = std::string(dest) + "/" + name.get();
    const Found there = Storage.lookUp(to.c_str());
    if (there == Found::Yes) continue;  // the new folder's own stands
    if (there == Found::Unknown || !Storage.rename((std::string(aside) + "/" + name.get()).c_str(), to.c_str())) {
      LOG_ERR("FRP", "Could not move %s out of %s", name.get(), aside);
      all = false;
    }
  }
  return all && !folder.listingCut();
}

// With the new folder in place: what `keeps` asks for moves in, then the old folder goes. What is left of it stays as
// `aside` when either fails, for the next recover().
void settle(const char* dest, const char* aside, const Keeps keeps) {
  if (keeps && !moveKept(aside, dest, keeps)) {
    LOG_ERR("FRP", "Replaced %s; what it had saved stays in %s", dest, aside);
    return;
  }
  if (!Storage.removeDir(aside)) {
    LOG_ERR("FRP", "Replaced %s; the old folder stays as %s", dest, aside);
  }
}

bool recoverCut(const char* dest, const char* aside, const Keeps keeps) {
  if (Storage.lookUp(aside) != Found::Yes) return false;
  const Found there = Storage.lookUp(dest);
  if (there == Found::Unknown) return false;
  if (there == Found::Yes) {
    settle(dest, aside, keeps);
    return false;
  }
  if (!Storage.rename(aside, dest)) {
    LOG_ERR("FRP", "Could not put %s back", aside);
    return false;
  }
  LOG_INF("FRP", "%s is back, from a replace that was cut short", dest);
  return true;
}

}  // namespace

bool replace(const char* from, const char* dest, const char* aside, const Keeps keeps) {
  const Replacing guard;
  recoverCut(dest, aside, keeps);
  const Found there = Storage.lookUp(dest);
  if (there == Found::Unknown || Storage.lookUp(aside) != Found::No) {
    LOG_ERR("FRP", "Not replacing %s: the card gives an error, or %s is in the way", dest, aside);
    return false;
  }
  if (there == Found::No) return Storage.rename(from, dest);
  if (!Storage.rename(dest, aside)) {
    LOG_ERR("FRP", "Not replacing %s: it could not be set aside", dest);
    return false;
  }
  if (!Storage.rename(from, dest)) {
    LOG_ERR("FRP", "Could not move %s to %s", from, dest);
    if (!Storage.rename(aside, dest)) {
      LOG_ERR("FRP", "The old folder stays as %s", aside);
    }
    return false;
  }
  settle(dest, aside, keeps);
  return true;
}

bool recover(const char* dest, const char* aside, const Keeps keeps) {
  return !replacing.load() && recoverCut(dest, aside, keeps);
}

void recoverAll(const char* root, const char* asideSuffix, const Keeps keeps) {
  if (replacing.load()) return;
  const auto name = makeUniqueNoThrow<char[]>(kNameBytes);
  if (!name) return;
  const size_t suffixLength = strlen(asideSuffix);
  // Read from the start again after each one, as a rename and a removal change the folder. `stay`: how many were met
  // and are still there.
  for (size_t stay = 0;;) {
    HalFile folder = Storage.open(root);
    if (!folder || !folder.isDirectory()) return;
    bool found = false;
    size_t met = 0;
    for (HalFile entry = folder.openNextFile(); entry && !found; entry = folder.openNextFile()) {
      if (!entry.isDirectory() || entry.getName(name.get(), kNameBytes) == 0) continue;
      const size_t length = strlen(name.get());
      if (length <= suffixLength || strcmp(name.get() + length - suffixLength, asideSuffix) != 0) continue;
      found = met++ == stay;
    }
    folder.close();
    if (!found) return;
    const std::string aside = std::string(root) + "/" + name.get();
    const std::string dest = aside.substr(0, aside.size() - suffixLength);
    recoverCut(dest.c_str(), aside.c_str(), keeps);
    if (Storage.lookUp(aside.c_str()) != Found::No) ++stay;
  }
}

}  // namespace FolderReplace
