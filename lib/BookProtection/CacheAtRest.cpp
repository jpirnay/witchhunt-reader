#include "CacheAtRest.h"

#include <BookCache.h>
#include <CacheKeys.h>
#include <DeviceSecret.h>
#include <HalStorage.h>
#include <Logging.h>
#include <wolfssl/wolfcrypt/hash.h>  // GPL-2.0-or-later (LICENSES/README.md)

#include <algorithm>
#include <cstring>
#include <string_view>

#include "BookSession.h"

namespace book_protection {

static_assert(cache_cipher::kSaltBytes == cachekeys::kSaltBytes, "one salt for the marker and the derivation");
static_assert(cache_cipher::kKeyBytes == cachekeys::kBookKeyBytes, "one key size for the derivation and the cipher");

bool cacheFolderKey(const uint8_t (&salt)[cache_cipher::kSaltBytes], uint8_t (&key)[cache_cipher::kKeyBytes]) {
  uint8_t secret[32];
  if (!deviceSecret(secret)) return false;
  // Its own label: no other key made from the secret (the book keys' wrap, the plugins' device IDs) is this one.
  static constexpr char LABEL[] = "cache-key:";
  uint8_t input[sizeof(LABEL) - 1 + sizeof(secret)];
  memcpy(input, LABEL, sizeof(LABEL) - 1);
  memcpy(input + sizeof(LABEL) - 1, secret, sizeof(secret));
  uint8_t deviceKey[cachekeys::kDeviceKeyBytes];
  const bool ok = wc_Sha256Hash(input, sizeof(input), deviceKey) == 0;
  memset(secret, 0, sizeof(secret));
  memset(input, 0, sizeof(input));
  if (ok) cachekeys::deriveBookKey(deviceKey, salt, key);
  memset(deviceKey, 0, sizeof(deviceKey));
  return ok;
}

namespace {

// What survives emptying a folder: the reader's state, which nothing else can give back, and the manifest, which takes
// an Adobe book seconds to build again, and can be.
constexpr char kManifestName[] = "protect.bin";
bool kept(const std::string_view name) { return BookCache::isReadingState(name) || name == kManifestName; }

// The empty file that says the copies in kPlainStateFolder are whole. With it they are what the reader made, whatever
// stands beside them; without it the files in the cache folder itself are.
constexpr char kWholeName[] = "whole";

std::string plainFolder(const std::string& cacheDir) { return cacheDir + "/" + BookCache::kPlainStateFolder; }

// removeDir() refuses a file, which is what a mkdir() that failed half way leaves.
bool removePlainFolder(const std::string& plain) {
  return Storage.removeDir(plain.c_str()) || Storage.remove(plain.c_str());
}

bool copyInto(HalFile& from, const std::string& to) {
  HalFile file;
  if (!Storage.openFileForWrite("EBC", to, file)) return false;
  uint8_t buffer[512];  // a sector: what the cipher and the card take whole
  size_t left = from.fileSize();
  bool copied = true;
  while (copied && left > 0) {
    const size_t part = std::min(left, sizeof(buffer));
    copied = from.read(buffer, part) == static_cast<int>(part) && file.write(buffer, part) == part;
    left -= part;
  }
  memset(buffer, 0, sizeof(buffer));
  return file.close() && copied;
}

enum class Copies : uint8_t { None, Whole, Failed };

// Copies the kept files of a folder not yet enciphered into its kPlainStateFolder. Nothing is changed that is there.
Copies copyOut(const std::string& cacheDir) {
  const std::string plain = plainFolder(cacheDir);
  HalFile dir = Storage.open(cacheDir.c_str());
  if (!dir || !dir.isDirectory()) return Copies::Failed;
  char name[48];
  bool any = false;
  for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    entry.getName(name, sizeof(name));
    const bool wanted = !entry.isDirectory() && kept(name) && entry.fileSize() > 0;
    entry.close();
    if (!wanted) continue;
    if (!any && !Storage.mkdir(plain.c_str())) return Copies::Failed;
    any = true;
    // By path: a folder listing's entry is the directory's, not a stream of the file (on the host shim, no stream).
    const std::string to = plain + "/" + name;
    HalFile file;
    if (Storage.openFileForRead("EBC", cacheDir + "/" + name, file) && copyInto(file, to)) continue;
    LOG_ERR("EBC", "Could not copy %s/%s", cacheDir.c_str(), name);
    // The manifest can be made again; the reader's files cannot, and stay as they are for the next open to try.
    if (std::string_view(name) != kManifestName || !Storage.remove(to.c_str())) return Copies::Failed;
  }
  if (dir.listingCut()) return Copies::Failed;
  if (!any) return Copies::None;
  HalFile whole;
  return Storage.openFileForWrite("EBC", plain + "/" + kWholeName, whole) && whole.close() ? Copies::Whole
                                                                                           : Copies::Failed;
}

// Once more, after copyOut() failed: mostly the card is full. What makes the room goes in any case, all but the
// reader's files. The manifest goes with it, and is made again.
Copies makeRoomAndCopyOut(const std::string& cacheDir) {
  LOG_INF("EBC", "Clearing %s for room to copy the reader's files", cacheDir.c_str());
  if (!BookCache::clear(cacheDir, BookCache::Keep::ReadingState)) return Copies::Failed;
  switch (Storage.lookUp(cacheDir.c_str())) {
    case HalStorage::Found::No:  // nothing of the reader's was in it, and it went as a whole
      return Copies::None;
    case HalStorage::Found::Unknown:
      return Copies::Failed;
    case HalStorage::Found::Yes:
      break;
  }
  const std::string plain = plainFolder(cacheDir);
  if (Storage.exists(plain.c_str()) && !removePlainFolder(plain)) return Copies::Failed;
  return copyOut(cacheDir);
}

// The copies back into the folder, which is enciphered now, and gone.
bool copyBack(const std::string& cacheDir) {
  const std::string plain = plainFolder(cacheDir);
  HalFile dir = Storage.open(plain.c_str());
  if (!dir || !dir.isDirectory()) return false;
  char name[48];
  for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    entry.getName(name, sizeof(name));
    entry.close();
    if (std::string_view(name) == kWholeName) continue;
    // Raw: in an enciphered folder a file in the clear is taken for damaged cache, and removed as it is opened.
    HalFile file = Storage.openRaw((plain + "/" + name).c_str());
    if (!file || !copyInto(file, cacheDir + "/" + name)) {
      LOG_ERR("EBC", "Could not encipher %s/%s", cacheDir.c_str(), name);
      return false;
    }
  }
  const bool all = !dir.listingCut();
  dir.close();
  // The mark first, and nothing before it is gone: with it, the next open would copy these over what is newer by then.
  return all && Storage.remove((plain + "/" + kWholeName).c_str()) && removePlainFolder(plain);
}

// Everything out of the folder but the copies.
bool emptyBesideTheCopies(const std::string& cacheDir) {
  HalFile dir = Storage.open(cacheDir.c_str());
  if (!dir || !dir.isDirectory()) return false;
  char name[48];
  for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    entry.getName(name, sizeof(name));
    const bool wanted = !entry.isDirectory() && kept(name);
    entry.close();
    if (wanted && !Storage.remove((cacheDir + "/" + name).c_str())) return false;
  }
  if (dir.listingCut()) return false;
  dir.close();
  return BookCache::clear(cacheDir, BookCache::Keep::ReadingState);
}

enum class Marker : uint8_t {
  None,
  Damaged,     // the card gave its bytes, and they are none: nobody can read what is under it
  Unreadable,  // the card did not give it, or it is as it should be and its key could not be had
};

Marker lookAtMarker(const std::string& cacheDir) {
  const std::string path = cacheDir + "/" + cache_cipher::kMarkerName;
  switch (Storage.lookUp(path.c_str())) {
    case HalStorage::Found::No:
      return Marker::None;
    case HalStorage::Found::Unknown:
      return Marker::Unreadable;
    case HalStorage::Found::Yes:
      break;
  }
  HalFile file = Storage.openRaw(path.c_str());
  if (!file) return Marker::Unreadable;
  uint8_t bytes[cache_cipher::kMarkerBytes];
  const size_t length = std::min<size_t>(file.fileSize(), sizeof(bytes));
  if (length > 0 && file.read(bytes, length) != static_cast<int>(length)) return Marker::Unreadable;
  uint8_t salt[cache_cipher::kSaltBytes];
  const bool good = cache_cipher::parseMarker(bytes, length, salt);
  memset(salt, 0, sizeof(salt));
  return good ? Marker::Unreadable : Marker::Damaged;
}

// The folder comes out of it enciphered, with the copies in it if there are any and nothing else. For one that is not
// enciphered as far as Storage can say, which is so after a card error too: then nothing is touched.
bool emptyAndMark(const std::string& cacheDir) {
  using Found = HalStorage::Found;
  const std::string plain = plainFolder(cacheDir);
  const Found folder = Storage.lookUp(cacheDir.c_str());
  const Marker marker = lookAtMarker(cacheDir);
  Found whole = Storage.lookUp((plain + "/" + kWholeName).c_str());
  if (folder == Found::Unknown || marker == Marker::Unreadable || whole == Found::Unknown) return false;
  if (whole == Found::No) {
    // Copies a cut left unfinished, if any: the files they were made from are still there.
    if (Storage.exists(plain.c_str()) && !removePlainFolder(plain)) return false;
    if (marker == Marker::None && folder == Found::Yes) {
      Copies copies = copyOut(cacheDir);
      if (copies == Copies::Failed) copies = makeRoomAndCopyOut(cacheDir);
      if (copies == Copies::Failed) return false;
      if (copies == Copies::Whole) whole = Found::Yes;
    }
  }
  if (!(whole == Found::Yes
            ? emptyBesideTheCopies(cacheDir)
            : BookCache::clear(cacheDir, BookCache::Keep::Nothing) && Storage.mkdir(cacheDir.c_str()))) {
    LOG_ERR("EBC", "Could not empty %s to encipher it", cacheDir.c_str());
    return false;
  }
  return Storage.markCacheFolderEnciphered(cacheDir.c_str());
}

}  // namespace

bool cacheEnciphered(const std::string& cacheDir) {
  return Storage.cacheFolderEnciphered(cacheDir.c_str()) &&
         Storage.lookUp(plainFolder(cacheDir).c_str()) == HalStorage::Found::No;
}

// A reset or a card error at any step leaves the reader's files whole in one place, and the next open goes on from
// there. In this order:
//   1. the files as they were            copies of them are made in kPlainStateFolder
//   2. kWholeName: the copies are whole  everything else goes, and the folder is marked
//   3. the folder is marked              the copies are written back, enciphered
//   4. kWholeName is gone                the copies go
bool encipherCache(const std::string& epubPath, const std::string& cacheDir) {
  if (cacheEnciphered(cacheDir)) return true;
  // The protection holds the manifest open, and the manifest goes with the folder (to come back enciphered).
  closeBook(epubPath);

  if (!Storage.cacheFolderEnciphered(cacheDir.c_str()) && !emptyAndMark(cacheDir)) {
    LOG_ERR("EBC", "Could not encipher %s", cacheDir.c_str());
    return false;
  }
  const std::string plain = plainFolder(cacheDir);
  using Found = HalStorage::Found;
  switch (Storage.lookUp((plain + "/" + kWholeName).c_str())) {
    case Found::Yes:
      if (!copyBack(cacheDir)) return false;
      break;
    case Found::No:
      if (Storage.exists(plain.c_str()) && !removePlainFolder(plain)) return false;
      break;
    case Found::Unknown:
      return false;
  }
  LOG_INF("EBC", "Enciphered the cache of %s", epubPath.c_str());
  return true;
}

}  // namespace book_protection
