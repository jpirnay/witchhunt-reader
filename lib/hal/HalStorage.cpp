#define HAL_STORAGE_IMPL
#include "HalStorage.h"

#include <BoardConfig.h>
#include <FS.h>  // need to be included before SdFat.h for compatibility with FS.h's File class
#include <HalCapabilities.h>
#include <HalClock.h>
#include <Logging.h>
#include <Memory.h>
#include <SDCardManager.h>
#include <SdFat.h>
#if FREEINK_CAP_USB_MSC
#include <BatteryMonitor.h>
#include <UsbMassStorage.h>
#endif

#include <esp_memory_utils.h>
#include <esp_random.h>

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstring>
#include <ctime>
#include <new>
#include <optional>

#include "CardReadFault.h"
#include "HalI2cBus.h"
#include "HalSpiBus.h"

#define SDCard SDCardManager::getInstance()

#if FREEINK_CAP_USB_MSC
namespace {
// One session at a time, and it outlives any single activity object: the MSC
// callbacks fire from the TinyUSB task and must not chase a pointer into an
// activity that has already been torn down.
freeink::UsbMassStorage usbMassStorage;
}  // namespace
#endif

namespace {

using Found = HalStorage::Found;

// Opens `path` from the open folder `from`, name by name as SdFat does, and says whether it is not there or the card
// gave an error on the way: SdFat keeps that error with the folder it was reading, which its own open by path does not
// hand out.
Found openFrom(FsFile& from, const char* path, FsFile& out) {
  FsFile folder;
  FsFile* at = &from;
  while (true) {
    while (*path == '/') ++path;
    if (*path == '\0') break;
    const size_t n = strcspn(path, "/");
    char name[256];                                // the longest name a card has is 255
    if (n >= sizeof(name)) return Found::Unknown;  // not looked for
    memcpy(name, path, n);
    name[n] = '\0';
    FsFile next;
    if (!next.open(at, name, O_RDONLY)) return at->getError() != 0 ? Found::Unknown : Found::No;
    folder = std::move(next);
    at = &folder;
    path += n;
  }
  out = std::move(folder);
  return Found::Yes;
}

Found openFromRoot(const char* path, FsFile& out) {
  FsFile root = SDCard.open("/", O_RDONLY);
  return root.isOpen() ? openFrom(root, path, out) : Found::Unknown;
}

// A book's cache folder held open, so that a path inside it is found from there rather than from the root.
//
// SdFat finds a path one name at a time, reading each folder's entries in order until the name turns up, and
// /.crosspoint holds a folder for every book ever opened. Measured on the X3, whose /.crosspoint held 302 entries (250
// book folders): a lookup in the book folder at entry 299 took 21 to 24 ms, all but 1 to 3 ms of it spent finding that
// folder, and the reader makes a dozen such lookups before its first page. From the held folder's handle a lookup
// reads only that folder's own entries.
//
// Only a book's own folder (epub_<n>, txt_<n>, xtc_<n>) is held: it is the one looked in again and again, by the open,
// its pictures, its sections and every page turn. fonts and hyphenation are looked in once at an open and found from
// the root: held, each would push the book's folder out, and the next lookup there would walk to it again.
//
// A book's folder found missing is remembered as missing, until something may have made it: a first open asks after the
// folder a dozen times before load() makes it (its caches, the cipher marker in front of each open, its language), and
// each ask walked all of /.crosspoint, about 100 ms on an X3 whose /.crosspoint held 299 entries. Not so one the card
// gave an error for: it may be there, and the next ask looks again. Whatever makes
// something from the root at or above the folder, or inside it, forgets it (forgetIfInside), as do forget() and with it
// a mount, sleep and a USB Drive session. A folder made by mkdir is held at once, through the handle the mkdir leaves
// open: found again from the root, the newest of /.crosspoint's entries cost a walk of all of them.
//
// The handle is good only while its folder is where it was. Whatever may remove or move the folder, or one that holds
// it, drops the handle first, under the storage lock: any rmdir or removeDir, a rename of the folder or of one above
// it, a folder renamed through its own handle, a mount, sleep and a USB Drive session. Closed while its folder is still
// there, the handle writes nothing wrong; one kept past its folder would read names from, and write entries into,
// clusters that may hold another file by then.
//
// The folder also grows only through its handle: an exFAT handle keeps its folder's length, so a cluster added from
// the root behind it would be cut off by the handle's next write. Anything made inside the folder that is not made
// through the handle (a path spelled other than plainly, a rename into it from elsewhere, SdFat's own whole-file
// helpers) drops the handle first.
class HeldFolder {
 public:
  enum class Lookup : uint8_t {
    Root,     // not inside a folder below /.crosspoint: found from the root, as without a held folder
    Held,     // inside the held folder: `folder` is its handle and `rest` the path below it
    Missing,  // inside a folder below /.crosspoint that is not there, or is a file: nothing in it is found or made
    Unknown,  // inside one the card gave an error for: as Missing, but it may be there
  };

  // Holds the folder `path` lies in, unless it is held already.
  Lookup find(const char* path, FsFile*& folder, const char*& rest) {
    const size_t len = folderLength(path);
    if (len == 0) return Lookup::Root;
    // A handle keeps the error a read through it met, and SdFat then takes the end of the folder for one.
    if (len_ != 0 && handle_.getError() != 0) letGo();
    if (len != len_ || memcmp(path, path_, len) != 0) {
      if (len == missingLen_ && memcmp(path, missing_, len) == 0) return Lookup::Missing;
      char name[kMaxPath + 1];
      memcpy(name, path, len);
      name[len] = '\0';
      FsFile opened;
      switch (openFromRoot(name, opened)) {
        case Found::Yes:
          break;
        case Found::No:
          memcpy(missing_, name, len + 1);
          missingLen_ = static_cast<uint8_t>(len);
          return Lookup::Missing;
        case Found::Unknown:
          return Lookup::Unknown;
      }
      if (!opened.isDirectory()) return Lookup::Missing;  // a file: there, and asked for, exists() says so
      hold(std::move(opened), name, len);
    }
    folder = &handle_;
    rest = path + len + 1;
    return Lookup::Held;
  }

  // When `path` names a book's folder: makes it in /.crosspoint, holds it through the handle the mkdir leaves open,
  // sets `made` to what the mkdir answered and returns true. Else, or without a /.crosspoint, false: nothing is made.
  bool makeAndHold(const char* path, bool& made) {
    const size_t len = folderItselfLength(path);
    if (len == 0) return false;
    FsFile parent = SDCard.open(kParent, O_RDONLY);
    if (!parent.isOpen() || !parent.isDirectory()) return false;
    forgetIfInside(path);
    FsFile folder;
    made = folder.mkdir(&parent, path + kParentLength + 1, false);
    if (made) hold(std::move(folder), path, len);
    return true;
  }

  // Whether `path` names the held folder itself, spelled as it was found.
  bool isHeld(const char* path) const { return len_ != 0 && strncmp(path, path_, len_ + 1) == 0; }

  // Whether `path` names the folder last found missing, spelled as it was looked for.
  bool isMissing(const char* path) const { return missingLen_ != 0 && strncmp(path, missing_, missingLen_ + 1) == 0; }

  // Whether `path` names a book's cache folder itself.
  static bool isBookFolder(const char* path) { return folderItselfLength(path) != 0; }

  // Whether `path` lies inside the held folder, and the path below it. Opens nothing.
  bool holds(const char* path, const char*& rest) const {
    const size_t len = folderLength(path);
    if (len == 0 || len != len_ || memcmp(path, path_, len) != 0) return false;
    rest = path + len + 1;
    return true;
  }

  // Drops the held folder, and the one found missing.
  void forget() {
    letGo();
    forgetMissing();
  }

  // Before `path` is moved: drops the held folder when `path` is the folder or one that holds it. A move away makes
  // nothing where a folder was found missing; what it makes at its new path, cardRename asks forgetIfInside() about.
  void forgetIfAbove(const char* path) {
    if (relation(path, path_, len_) == Relation::Above) letGo();
  }
  // Before something is made at `path` from the root: drops the held folder when `path` lies inside it, and the one
  // found missing when `path` is that folder, one above it or inside it.
  void forgetIfInside(const char* path) {
    if (relation(path, path_, len_) == Relation::Inside) letGo();
    if (relation(path, missing_, missingLen_) != Relation::Apart) forgetMissing();
  }

 private:
  static constexpr size_t kMaxPath = 48;             // "/.crosspoint/epub_4294967295" is 28
  static constexpr char kParent[] = "/.crosspoint";  // the folder the books' folders are in
  static constexpr size_t kParentLength = sizeof(kParent) - 1;

  // An absolute path without an empty, "." or ".." name in it: one whose folders can be told from its spelling.
  static bool plainPath(const char* path) {
    if (path == nullptr || path[0] != '/') return false;
    for (const char* name = path + 1; *name != '\0';) {
      const char* end = strchr(name, '/');
      const size_t n = end ? static_cast<size_t>(end - name) : strlen(name);
      if ((n == 0 && end) || (n == 1 && name[0] == '.') || (n == 2 && name[0] == '.' && name[1] == '.')) return false;
      if (!end) break;
      name = end + 1;
    }
    return true;
  }

  // The length of "/.crosspoint/<kind>_<n>", a book's cache folder, when `path` is a plain path to something inside
  // it; else 0.
  static size_t folderLength(const char* path) {
    if (!inParent(path)) return 0;
    const char* name = path + kParentLength + 1;
    const char* slash = strchr(name, '/');
    if (slash == nullptr || slash[1] == '\0' || !bookFolderName(name, slash)) return 0;
    const size_t len = static_cast<size_t>(slash - path);
    return len <= kMaxPath ? len : 0;
  }

  // The length of `path` when it is a plain path to a book's cache folder itself; else 0.
  static size_t folderItselfLength(const char* path) {
    if (!inParent(path)) return 0;
    const char* name = path + kParentLength + 1;
    const char* end = name + strlen(name);
    if (strchr(name, '/') != nullptr || !bookFolderName(name, end)) return 0;
    const size_t len = static_cast<size_t>(end - path);
    return len <= kMaxPath ? len : 0;
  }

  // Whether `path` is a plain path to something in /.crosspoint.
  static bool inParent(const char* path) {
    return plainPath(path) && strncmp(path, kParent, kParentLength) == 0 && path[kParentLength] == '/';
  }

  // Lowercase letters, '_' and digits, as Epub, Txt and Xtc name their cache folders.
  static bool bookFolderName(const char* name, const char* end) {
    const char* at = name;
    while (at < end && *at >= 'a' && *at <= 'z') ++at;
    if (at == name || at == end || *at != '_') return false;
    const char* digits = ++at;
    while (at < end && *at >= '0' && *at <= '9') ++at;
    return at == end && at != digits;
  }

  enum class Relation : uint8_t {
    Apart,   // neither the folder, nor one above it, nor inside it
    Above,   // the folder itself, or a folder that holds it
    Inside,  // something inside the folder
  };

  // Where `path` lies from `folder`, however its slashes and letter case are spelled: SdFat reads "//" as "/", and FAT
  // compares names without case.
  static Relation relation(const char* path, const char* folder, const uint8_t folderLen) {
    if (folderLen == 0 || path == nullptr) return Relation::Apart;
    const char* p = path;
    const char* f = folder;
    while (true) {
      while (*p == '/') ++p;
      while (*f == '/') ++f;
      if (*p == '\0') return Relation::Above;  // every name of `path` is one of the folder's, in order
      if (*f == '\0') return Relation::Inside;
      while (*p != '\0' && *p != '/' && *f != '\0' && *f != '/' &&
             tolower(static_cast<unsigned char>(*p)) == tolower(static_cast<unsigned char>(*f))) {
        ++p;
        ++f;
      }
      if ((*p != '\0' && *p != '/') || (*f != '\0' && *f != '/')) return Relation::Apart;
    }
  }

  void hold(FsFile&& handle, const char* path, const size_t len) {
    letGo();
    handle_ = std::move(handle);
    memcpy(path_, path, len);
    path_[len] = '\0';
    len_ = static_cast<uint8_t>(len);
  }

  void letGo() {
    if (len_ == 0) return;
    handle_.close();
    len_ = 0;
    path_[0] = '\0';
  }

  void forgetMissing() {
    missingLen_ = 0;
    missing_[0] = '\0';
  }

  FsFile handle_;
  char path_[kMaxPath + 1] = {};
  uint8_t len_ = 0;  // 0: none held
  char missing_[kMaxPath + 1] = {};
  uint8_t missingLen_ = 0;  // 0: none found missing
};

HeldFolder heldFolder;

// An empty file. By the name of a folder of ours it is one that was never finished: SdFat's mkdir() makes a file first,
// and a power cut leaves that there, as a full card did before our patches (scripts/sdfat_patches/0005 and 0006). It
// was taken for the folder, which could then neither be made nor written into.
bool isEmptyFile(FsFile& entry) { return entry.isOpen() && !entry.isDirectory() && entry.fileSize() == 0; }

// SdFat's calls by path, each found from the held folder when the path lies inside one. Under the storage lock.
FsFile cardOpen(const char* path, const oflag_t oflag) {
  FsFile* folder = nullptr;
  const char* rest = nullptr;
  switch (heldFolder.find(path, folder, rest)) {
    case HeldFolder::Lookup::Held: {
      FsFile file;
      file.open(folder, rest, oflag);
      return file;
    }
    case HeldFolder::Lookup::Missing:
    case HeldFolder::Lookup::Unknown:
      return FsFile();
    case HeldFolder::Lookup::Root:
      break;
  }
  if ((oflag & O_CREAT) != 0) heldFolder.forgetIfInside(path);
  return SDCard.open(path, oflag);
}

// A book's folder, which an empty file by its name is not: whoever is told that there is none makes it.
Found lookUpBookFolder(const char* path) {
  FsFile entry;
  const Found found = openFromRoot(path, entry);
  return found == Found::Yes && isEmptyFile(entry) ? Found::No : found;
}

bool cardExists(const char* path) {
  if (heldFolder.isHeld(path)) return true;      // its handle is open: it is there
  if (heldFolder.isMissing(path)) return false;  // looked for, not found, and nothing has made it since
  if (HeldFolder::isBookFolder(path)) return lookUpBookFolder(path) == Found::Yes;
  FsFile* folder = nullptr;
  const char* rest = nullptr;
  switch (heldFolder.find(path, folder, rest)) {
    case HeldFolder::Lookup::Held:
      return folder->exists(rest);
    case HeldFolder::Lookup::Missing:
    case HeldFolder::Lookup::Unknown:
      return false;
    case HeldFolder::Lookup::Root:
      break;
  }
  return SDCard.exists(path);
}

Found cardLookUp(const char* path) {
  if (heldFolder.isHeld(path)) return Found::Yes;
  if (heldFolder.isMissing(path)) return Found::No;
  if (HeldFolder::isBookFolder(path)) return lookUpBookFolder(path);
  FsFile* folder = nullptr;
  const char* rest = nullptr;
  FsFile file;
  switch (heldFolder.find(path, folder, rest)) {
    case HeldFolder::Lookup::Held:
      return openFrom(*folder, rest, file);
    case HeldFolder::Lookup::Missing:
      return Found::No;
    case HeldFolder::Lookup::Unknown:
      return Found::Unknown;
    case HeldFolder::Lookup::Root:
      break;
  }
  return openFromRoot(path, file);
}

bool cardRemove(const char* path) {
  FsFile* folder = nullptr;
  const char* rest = nullptr;
  switch (heldFolder.find(path, folder, rest)) {
    case HeldFolder::Lookup::Held:
      return folder->remove(rest);
    case HeldFolder::Lookup::Missing:
    case HeldFolder::Lookup::Unknown:
      return false;
    case HeldFolder::Lookup::Root:
      break;
  }
  return SDCard.remove(path);
}

// Found from the held folder at both ends when both lie inside it, as SdFat's rename does from the root.
bool cardRename(const char* oldPath, const char* newPath) {
  FsFile* folder = nullptr;
  const char* oldRest = nullptr;
  const char* newRest = nullptr;
  switch (heldFolder.find(oldPath, folder, oldRest)) {
    case HeldFolder::Lookup::Held:
      if (heldFolder.holds(newPath, newRest)) {
        FsFile file;
        return file.open(folder, oldRest, O_RDONLY) && file.rename(folder, newRest);
      }
      break;
    case HeldFolder::Lookup::Missing:
    case HeldFolder::Lookup::Unknown:
      return false;
    case HeldFolder::Lookup::Root:
      break;
  }
  heldFolder.forgetIfInside(newPath);
  return SDCard.rename(oldPath, newPath);
}

bool cardMkdir(const char* path, const bool pFlag) {
  FsFile* folder = nullptr;
  const char* rest = nullptr;
  if (heldFolder.find(path, folder, rest) == HeldFolder::Lookup::Held) {
    FsFile made;
    return made.mkdir(folder, rest, pFlag);
  }
  bool made = false;
  if (heldFolder.makeAndHold(path, made)) return made;
  // From the root, which makes the folders above it too when pFlag asks for them.
  heldFolder.forgetIfInside(path);
  return SDCard.mkdir(path, pFlag);
}

// Removes the empty file that stands where the folder `path`, or one above it, goes. Only for /.crosspoint and what is
// in it, where nobody but the firmware names anything, and only one the card has shown to be empty: a name that does
// not open is left alone, whether it is not there or the card gave an error.
bool clearWayForFolder(const char* path) {
  constexpr char kOurs[] = "/.crosspoint";
  constexpr size_t kOursLength = sizeof(kOurs) - 1;
  char at[160];
  const size_t length = strlen(path);
  if (strncmp(path, kOurs, kOursLength) != 0 || length >= sizeof(at)) return false;
  if (path[kOursLength] != '\0' && path[kOursLength] != '/') return false;
  // The folder itself first. Mostly it is there already, and nothing above it needs to be looked for.
  size_t end = length;
  while (true) {
    memcpy(at, path, end);
    at[end] = '\0';
    FsFile entry = cardOpen(at, O_RDONLY);
    if (isEmptyFile(entry)) {
      entry.close();
      LOG_INF("SD", "Removing the empty file where the folder %s goes", at);
      return cardRemove(at);
    }
    if (entry.isOpen()) return false;
    if (end <= kOursLength) return false;
    do {
      --end;
    } while (path[end] != '/');
  }
}

bool cardMakeFolder(const char* path, const bool pFlag) {
  return cardMkdir(path, pFlag) || (clearWayForFolder(path) && cardMkdir(path, pFlag));
}

}  // namespace

HalStorage HalStorage::instance;

HalStorage::HalStorage() {}

// True when the SD card really is on the SPI bus the display also uses. Native
// SDMMC boards (X4 Pro: 1-bit slot 1, CLK41/CMD42/DAT0 40) share nothing with
// the panel, so serializing their card against panel refreshes is pure
// contention for no safety benefit.
static bool sdSharesDisplaySpiBus() { return BoardConfig::ACTIVE.sdmmc.busWidth == 0; }

// begin() and ready() are only called from setup, no need to acquire mutex for them

bool HalStorage::begin() {
  // Create the mutex here rather than in the constructor: HalStorage::instance
  // is a global, and its constructor runs before the FreeRTOS scheduler starts.
  // Calling xSemaphoreCreateRecursiveMutex() that early corrupts the TLSF heap metadata.
  // Recursive ownership lets HalStorage replace an existing HalFile while it
  // already holds StorageLock; destroying the replaced SdFat handle may close it.
  if (!storageMutex) {
    storageMutex = xSemaphoreCreateRecursiveMutex();
    assert(storageMutex != nullptr);
  }
  // SD-over-SPI clock ceiling on the S3 boards.
  //
  // The SDK defaults to 40 MHz whenever a profile leaves sd.spiHz at 0. That is
  // proven on the C3, whose wiring and card socket we have years of field data
  // for. On the T5S3 one board with one card read and wrote without an error at
  // 40 MHz, and faster, but a first open gained 10 % at best
  // (docs/contributing/board-support.md). The card runs without CRC, so one that
  // is not up to 40 MHz could hand over wrong data unnoticed.
  //
  // So the S3 boards stay at 20 MHz. This only touches profiles that expressed
  // no preference; a profile that sets spiHz explicitly is left alone, so
  // raising it later is a one-value profile change rather than an edit here.
  //
  // Gated on the board actually having an SD SPI bus. The X4 Pro and X4 Classic
  // mount through the native SDMMC peripheral, where sd.spiHz is dead config:
  // setting it changed nothing and the log line announced a clock for a bus that
  // does not exist, which is exactly the sort of line that costs someone an hour
  // when they are reading a boot log looking for why storage is slow.
#if !FREEINK_MCU_C3
  if (HalCapabilities::sdUsesSpi() && BoardConfig::ACTIVE.sd.spiHz == 0) {
    BoardConfig::ACTIVE.sd.spiHz = 20000000;
    LOG_INF("SD", "SPI clock held at 20 MHz on this board (SDK default is 40 MHz)");
  }
#endif

  {
    // SD init drives the shared bus, so it must be serialized against the
    // display too when this profile uses SPI. Native SDMMC is independent.
    const auto spiLock = sdSharesDisplaySpiBus() ? std::optional<HalSpiBus::Lock>(std::in_place) : std::nullopt;
    heldFolder.forget();  // a folder of the card mounted before, if any, closed while that is still mounted
    if (!SDCard.begin()) return false;
#if defined(SERIAL_TEST_API) && SERIAL_TEST_API
    CardReadFault::onMount();
#endif
  }
  FsDateTime::setCallback([](uint16_t* date, uint16_t* time) {
    if (!HalClock::isSynced()) {
      *date = FS_DATE(1980, 1, 1);
      *time = FS_TIME(0, 0, 0);
      return;
    }
    const time_t t = HalClock::now();
    const struct tm* tm = localtime(&t);
    if (!tm) {
      *date = FS_DATE(1980, 1, 1);
      *time = FS_TIME(0, 0, 0);
      return;
    }
    *date = FS_DATE(tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
    *time = FS_TIME(tm->tm_hour, tm->tm_min, tm->tm_sec);
  });
  return true;
}

bool HalStorage::ready() const { return SDCard.ready(); }

// For the rest of the methods, we acquire the mutex to ensure thread safety

class HalStorage::StorageLock {
 public:
  StorageLock()
      // Conditional in the member-init list, not the body, so the SPI lock is
      // still acquired BEFORE storageMutex when it is taken at all — see the
      // ordering note below.
      : spiLock(sdSharesDisplaySpiBus() ? std::optional<HalSpiBus::Lock>(std::in_place) : std::nullopt) {
    xSemaphoreTakeRecursive(HalStorage::getInstance().storageMutex, portMAX_DELAY);
  }
  ~StorageLock() { xSemaphoreGiveRecursive(HalStorage::getInstance().storageMutex); }

 private:
  // Declared first so it is acquired before storageMutex and released after it:
  // the bus stays locked for the whole SD operation, and the lock order is
  // always SPI-outer/storage-inner, matching display code (which takes only the
  // SPI lock). Do not reorder this below any other member.
  //
  // Engaged only when the card is actually on that bus. On the C3 it always is,
  // so this is behaviour-identical there; on an SDMMC board it is disengaged and
  // SD I/O no longer waits behind a 1-2 s panel refresh. Upstream has no
  // equivalent coupling at all — HalSpiBus is fork-local, added because our
  // display and SD genuinely share one bus on the C3.
  std::optional<HalSpiBus::Lock> spiLock;
};

void HalStorage::prepareForSleep() {
  {
    StorageLock lock;
    heldFolder.forget();  // closed while the card is still mounted
  }
  SDCard.prepareForSleep();
}

// --- USB Drive -------------------------------------------------------------
//
// beginUsbDrive() unmounts the filesystem and hands the bare block device to
// TinyUSB. Everything below takes the StorageLock so a session cannot be
// started, queried or ended while another task is mid-operation on the card;
// the MSC read/write callbacks themselves run lock-free by design, because by
// then the filesystem is gone and the host is the only owner.

bool HalStorage::beginUsbDrive() {
#if FREEINK_CAP_USB_MSC
  StorageLock lock;
  // Recorded while the card is still the firmware's to write: the host may change anything, and the
  // power may go before the session ends.
  noteContentChange(nullptr);
  cipherFolders_.clear();  // what it knew of the cache folders: the host may change any of them
  heldFolder.forget();     // closed while the card is still mounted
  auto* const blockDevice = SDCard.detachFilesystemForRawAccess();
  if (!blockDevice) {
    LOG_ERR("USB", "USB Drive needs a mounted SD card");
    return false;
  }

  if (!usbMassStorage.begin(blockDevice)) {
    LOG_ERR("USB", "USB Drive MSC initialization failed");
    // The volume is already unmounted at this point, so put it back rather than
    // leaving the caller on a filesystem-less device.
    if (!SDCard.begin()) LOG_ERR("USB", "Unable to remount SD card after the failed start");
    return false;
  }
  LOG_INF("USB", "USB Drive started; SD card handed to the host");
  return true;
#else
  return false;
#endif
}

bool HalStorage::disconnectUsbDriveHost() {
#if FREEINK_CAP_USB_MSC
  StorageLock lock;
  return usbMassStorage.disconnectHost();
#else
  return false;
#endif
}

void HalStorage::endUsbDrive() {
#if FREEINK_CAP_USB_MSC
  StorageLock lock;
  usbMassStorage.end();
  noteContentChange(nullptr);  // the host may have changed anything
  cipherFolders_.clear();      // a cache folder's marker among it
  heldFolder.forget();
#endif
}

UsbDriveState HalStorage::usbDriveState() const {
#if FREEINK_CAP_USB_MSC
  StorageLock lock;
  switch (usbMassStorage.state()) {
    case freeink::UsbMassStorageState::WaitingForHost:
      return UsbDriveState::WaitingForHost;
    // Accessed only tells us the host has started reading sectors; there is
    // nothing different to show for it, so it collapses into Connected.
    case freeink::UsbMassStorageState::Connected:
    case freeink::UsbMassStorageState::Accessed:
      return UsbDriveState::Connected;
    case freeink::UsbMassStorageState::Ejected:
      return UsbDriveState::Ejected;
    case freeink::UsbMassStorageState::Disconnected:
      return UsbDriveState::Disconnected;
    case freeink::UsbMassStorageState::IoError:
      return UsbDriveState::IoError;
    case freeink::UsbMassStorageState::Idle:
      break;
  }
#endif
  return UsbDriveState::Unsupported;
}

bool HalStorage::usbDriveHostSuspended() const {
#if FREEINK_CAP_USB_MSC
  StorageLock lock;
  return usbMassStorage.hostSuspended();
#else
  return false;
#endif
}

bool HalStorage::usbDriveExternalPower(bool& known) const {
#if FREEINK_CAP_USB_MSC
  // No StorageLock: this reads the charger IC, not the card, and holding the
  // storage mutex across a ~1 ms I2C transaction would serialize it against the
  // MSC callbacks for no reason.
  //
  // It DOES need the I2C lock. BatteryMonitor talks to Wire directly, and on a
  // touch board the bus is shared across tasks — GT911 from the input sampler,
  // and on the LilyGo the panel's PCA9535/TPS65185 power sequence from the
  // render task. Two concurrent transactions corrupt each other.
  HalI2cBus::Lock i2cLock;
  static const BatteryMonitor battery;
  return battery.isExternalPowerPresent(&known);
#else
  known = false;
  return false;
#endif
}

#define HAL_STORAGE_WRAPPED_CALL(method, ...) \
  HalStorage::StorageLock lock;               \
  return SDCard.method(__VA_ARGS__);

namespace {

// The firmware's own cache: written on every page turn, and never anything a folder count counts.
bool isCachePath(const char* path) {
  constexpr char kCacheRoot[] = "/.crosspoint";
  constexpr size_t kLength = sizeof(kCacheRoot) - 1;
  return strncmp(path, kCacheRoot, kLength) == 0 && (path[kLength] == '\0' || path[kLength] == '/');
}

// Left by the first change after HalStorage::markContentSeen(); inside the cache folder, so writing it
// is not itself a change.
constexpr char kChangeMarker[] = "/.crosspoint/content-changed";

bool opensForWriting(const oflag_t oflag) {
  return (oflag & O_ACCMODE) != O_RDONLY || (oflag & (O_CREAT | O_TRUNC | O_APPEND)) != 0;
}

// An open that may make its file or empty it: it changes the card before it returns.
bool changesOnOpen(const oflag_t oflag) { return (oflag & (O_CREAT | O_TRUNC)) != 0; }

}  // namespace

// `path` null: the change is somewhere unknown (a file renamed through its handle, a USB Drive
// session), which counts as a change.
void HalStorage::noteContentChange(const char* path) {
  if (path != nullptr && isCachePath(path)) return;
#if LOG_TO_CARD
  if (path != nullptr && strncmp(path, "/logs/", 6) == 0) return;  // the log itself (src/CardLog.h) is no change
#endif
  contentGeneration_.fetch_add(1, std::memory_order_relaxed);
  persistChangeMarker();
}

// The first change after the mark leaves the marker; later ones find it there. StorageLock is
// recursive, so this is safe from inside the operations that note a change.
void HalStorage::persistChangeMarker() {
  StorageLock lock;
  if (changeMarker_ == 1) return;
  FsFile marker = SDCard.open(kChangeMarker, O_WRONLY | O_CREAT);
  if (!marker) return;  // tried again at the next change
  marker.close();
  changeMarker_ = 1;
}

bool HalStorage::contentChangedSinceMark() {
  StorageLock lock;
  if (changeMarker_ < 0) changeMarker_ = SDCard.exists(kChangeMarker) ? 1 : 0;
  return changeMarker_ == 1;
}

// A change bumps the generation first and leaves the marker under the lock after, so whichever way
// it falls against this, it is kept: before the comparison, the generation differs and the marker
// stays; after it, the change waits for the lock and leaves the marker again.
void HalStorage::markContentSeen(const uint32_t generation) {
  StorageLock lock;
  if (contentGeneration_.load(std::memory_order_relaxed) != generation) return;
  SDCard.remove(kChangeMarker);
  changeMarker_ = 0;
}

std::vector<String> HalStorage::listFiles(const char* path, int maxFiles) {
  HAL_STORAGE_WRAPPED_CALL(listFiles, path, maxFiles);
}

// SdFat's own whole-file helpers read and write the card's bytes, so a file of an enciphered cache folder goes
// through HalFile instead, with the same limits.
String HalStorage::readFile(const char* path) {
  // Puts back a .bak, as SDCardManager::readFile() does; an enciphered folder has none.
  if (!insideEncipheredFolder(path) && !savedFileExists(path)) return String();
  HalFile file;
  String content;
  if (!openFileForRead("SD", path, file)) return content;
  // Whole or not at all: a file cut short, or with a hole where the heap had no room, parses as corrupt or as valid.
  constexpr size_t kMaxSize = 50000;
  const uint64_t size = file.fileSize64();
  if (size > kMaxSize) {
    LOG_ERR("SD", "%s is too large for readFile (%llu B)", path, static_cast<unsigned long long>(size));
    return content;
  }
  const size_t length = static_cast<size_t>(size);
  if (length > 0 && !content.reserve(length)) {
    LOG_ERR("SD", "No memory to read %s (%u B)", path, static_cast<unsigned>(length));
    return content;
  }
  char buf[256];
  for (size_t total = 0; total < length;) {
    const int got = file.read(buf, std::min(sizeof(buf), length - total));
    if (got <= 0 || !content.concat(buf, static_cast<unsigned int>(got))) {
      LOG_ERR("SD", "%s read only up to byte %u of %u", path, static_cast<unsigned>(total),
              static_cast<unsigned>(length));
      return String();
    }
    total += static_cast<size_t>(got);
  }
  return content;
}

bool HalStorage::readFileToStream(const char* path, Print& out, size_t chunkSize) {
  if (!insideEncipheredFolder(path)) {
    HAL_STORAGE_WRAPPED_CALL(readFileToStream, path, out, chunkSize);
  }
  HalFile file;
  if (!openFileForRead("SD", path, file)) return false;
  uint8_t buf[256];
  const size_t want = chunkSize == 0 || chunkSize > sizeof(buf) ? sizeof(buf) : chunkSize;
  size_t remaining = file.fileSize();
  while (remaining > 0) {
    const int got = file.read(buf, std::min(want, remaining));
    if (got <= 0 || out.write(buf, static_cast<size_t>(got)) != static_cast<size_t>(got)) return false;
    remaining -= static_cast<size_t>(got);
  }
  return true;
}

size_t HalStorage::readFileToBuffer(const char* path, char* buffer, size_t bufferSize, size_t maxBytes) {
  if (!insideEncipheredFolder(path)) {
    HAL_STORAGE_WRAPPED_CALL(readFileToBuffer, path, buffer, bufferSize, maxBytes);
  }
  if (buffer == nullptr || bufferSize == 0) return 0;
  buffer[0] = '\0';
  HalFile file;
  if (!openFileForRead("SD", path, file)) return 0;
  const size_t cap = maxBytes == 0 ? bufferSize - 1 : std::min(maxBytes, bufferSize - 1);
  size_t total = 0;
  int got = 0;
  while (total < cap && (got = file.read(buffer + total, cap - total)) > 0) total += static_cast<size_t>(got);
  buffer[total] = '\0';
  return total;
}

// Ported verbatim from crosspoint-reader PR #2734 by Justin Mitchell
// (@itsthisjustin).
//
// Composed of already-locked HalStorage/HalFile operations, so it takes no
// StorageLock of its own.
bool HalStorage::readFileToString(const char* moduleName, const std::string& path, size_t cap, std::string& out) {
  out.clear();
  HalFile file;
  if (!openFileForRead(moduleName, path, file)) return false;
  if (file.isDirectory()) return false;
  const size_t size = file.fileSize();
  if (size == 0 || size > cap) return false;
  out.resize(size);
  return file.read(out.data(), size) == static_cast<int>(size);
}

bool HalStorage::writeFile(const char* path, const String& content) {
  if (insideEncipheredFolder(path)) {
    HalFile file;
    if (!openFileForWrite("SD", path, file)) return false;
    const size_t len = content.length();
    const bool wrote = file.write(content.c_str(), len) == len;
    return file.close() && wrote;
  }
  noteContentChange(path);
  StorageLock lock;
  heldFolder.forgetIfInside(path);  // SdFat's helper makes its files from the root
  return SDCard.writeFile(path, content);
}

bool HalStorage::ensureDirectoryExists(const char* path) {
  noteContentChange(path);
  StorageLock lock;
  if (heldFolder.isHeld(path)) return true;
  {
    FsFile entry = cardOpen(path, O_RDONLY);
    if (entry.isOpen() && entry.isDirectory()) return true;
  }
  if (cardMakeFolder(path, true)) return true;
  LOG_ERR("SD", "Could not make the folder %s", path);
  return false;
}

uint64_t HalStorage::sdTotalBytes() const {
  StorageLock lock;
  return SDCard.sdTotalBytes();
}

uint64_t HalStorage::sdUsedBytes() {
  StorageLock lock;
  return SDCard.sdUsedBytes();
}

uint64_t HalStorage::sdFreeBytes() {
  uint64_t total = sdTotalBytes();
  uint64_t used = sdUsedBytes();
  if (total <= used) return 0;
  return total - used;
}

class HalFile::Impl {
 public:
  explicit Impl(FsFile&& fsFile) : file(std::move(fsFile)) {}
  Impl(const char* path, const oflag_t oflag) : file(cardOpen(path, oflag)) {}  // openInto()
  FsFile file;
  // Set for a file of an enciphered cache folder (HalStorage::attachCacheCipher): its bytes on the card start with
  // the cache_cipher header, which every size, position and seek below leaves out.
  std::unique_ptr<cache_cipher::CipherStream> cipher;
  bool entryRefused = false;  // openNextFile() found an entry of this folder and had no heap for its handle

  // The Impl for what an open returned, taken under the StorageLock. An open file gets one of its
  // own. A failed open gets `failed`, which costs no heap: a missing file or the end of a folder's
  // listing used to take and free an Impl each.
  //
  // When an open file's Impl cannot be had, the file is closed and the open fails like any other.
  // std::make_unique aborted the device there (-fno-exceptions); a handle without an Impl would be
  // one never opened, whose close() asserts, and callers may close any handle an open returned.
  static Impl* adopt(FsFile&& opened) {
    if (!opened.isOpen()) return &failed;
    if (auto* own = new (std::nothrow) Impl(std::move(opened))) return own;
    LOG_ERR("SD", "OOM: %u bytes for a file handle, the open fails", static_cast<unsigned>(sizeof(Impl)));
    opened.close();
    return &failed;
  }

  // An open that may make its file or empty it (changesOnOpen()): the Impl's block is taken BEFORE
  // the open, and the file opened straight into it. adopt() comes too late for one: the open has
  // made or emptied the file by then, so a refused Impl lost what an existing file held. Without
  // the block the open fails here with the card untouched; an open that fails gives the block back
  // and gets `failed`.
  static Impl* openInto(const char* path, const oflag_t oflag) {
    void* const block = ::operator new(sizeof(Impl), std::nothrow);
    if (!block) {
      LOG_ERR("SD", "OOM: %u bytes for a file handle, the open fails", static_cast<unsigned>(sizeof(Impl)));
      return &failed;
    }
    auto* const own = new (block) Impl(path, oflag);  // the file opened straight into its block
    if (own->file.isOpen()) return own;
    delete own;
    return &failed;
  }

  // A closed FsFile answers every call as a failed open does and changes nothing, so one serves
  // every failed open, from every task.
  static Impl failed;
};

HalFile::Impl HalFile::Impl::failed{FsFile()};

void HalFile::ImplDeleter::operator()(Impl* impl) const {
  if (impl != &Impl::failed) delete impl;
}

HalFile::HalFile() = default;

HalFile::HalFile(Impl* impl) : impl(impl) {}

HalFile::~HalFile() {
  if (!impl) return;
  HalStorage::StorageLock lock;
  impl.reset();
}

HalFile::HalFile(HalFile&&) = default;

HalFile& HalFile::operator=(HalFile&& other) {
  if (this == &other) return *this;
  HalStorage::StorageLock lock;
  impl = std::move(other.impl);
  return *this;
}

HalFile HalStorage::open(const char* path, const oflag_t oflag) {
  StorageLock lock;  // ensure thread safety for the duration of this function
  // Refused before the open: an open for writing empties the file as it opens it.
  if (cacheFolderRefuses(path)) return HalFile(&HalFile::Impl::failed);
  HalFile file = openRaw(path, oflag);
  attachCacheCipher(file, path, opensForWriting(oflag));
  return file;
}

HalFile HalStorage::openRaw(const char* path, const oflag_t oflag) {
  StorageLock lock;
  if (opensForWriting(oflag)) noteContentChange(path);
  if (changesOnOpen(oflag)) return HalFile(HalFile::Impl::openInto(path, oflag));
  return HalFile(HalFile::Impl::adopt(cardOpen(path, oflag)));
}

namespace {

// The card's bytes of an open file, for cache_cipher's templates.
struct RawFsFile {
  FsFile& file;
  uint64_t size() const { return file.fileSize(); }
  uint64_t position() const { return file.position(); }
  bool seek(const uint64_t pos) { return file.seekSet(pos); }
  int read(void* buf, const size_t count) { return file.read(buf, count); }
  size_t write(const void* buf, const size_t count) { return file.write(buf, count); }
};

void fillRandom(uint8_t* out, const size_t len) { esp_fill_random(out, len); }

// A buffer cache_cipher::write() may encipher where it is for the length of a write: in RAM, internal or PSRAM. Never
// one in flash (a constant), where a store faults.
bool writableRam(const void* buf) { return esp_ptr_in_dram(buf) || esp_ptr_external_ram(buf); }

}  // namespace

void HalStorage::setCacheKeySource(const cache_cipher::KeySource source) {
  StorageLock lock;
  cacheKeySource_ = source;
  cipherFolders_.clear();  // a folder judged Unreadable without a key may have one now
}

cache_cipher::FolderState HalStorage::cacheFolderState(const char* path, const size_t folderLen,
                                                       uint8_t (&key)[cache_cipher::kKeyBytes]) {
  const auto readMarker = [](const char* markerPath, uint8_t* bytes, const size_t cap) -> int {
    if (cardLookUp(markerPath) == Found::No) return 0;
    // There, or the card gave an error, and not readable: refuse the folder rather than take it as plain, which wrote
    // the book's text on the card in the clear and lost what was there enciphered.
    FsFile marker = cardOpen(markerPath, O_RDONLY);
    if (!marker) return -1;
    const int got = marker.read(bytes, cap);
    marker.close();
    return got > 0 ? got : -1;
  };
  return cache_cipher::resolve(cipherFolders_, path, folderLen, cacheKeySource_, readMarker, key);
}

void HalStorage::attachCacheCipher(HalFile& file, const char* path, const bool mayWrite) {
  if (!file.isOpen()) return;
  const size_t folderLen = cache_cipher::folderLength(path);
  if (folderLen == 0 || cache_cipher::isMarker(path, folderLen) || file.impl->file.isDirectory()) return;
  uint8_t key[cache_cipher::kKeyBytes];
  const cache_cipher::FolderState state = cacheFolderState(path, folderLen, key);
  cache_cipher::Attach attached = cache_cipher::Attach::Plain;
  if (state == cache_cipher::FolderState::Enciphered) {
    RawFsFile raw{file.impl->file};
    attached = cache_cipher::attach(raw, mayWrite, key, fillRandom, file.impl->cipher);
  }
  memset(key, 0, sizeof(key));
  if (state == cache_cipher::FolderState::Plain) return;
  switch (attached) {
    case cache_cipher::Attach::Plain:
    case cache_cipher::Attach::Enciphered:
      return;
    case cache_cipher::Attach::Failed:
      // The heap or the card refused, not the file: the open fails as one whose Impl cannot be had does, and the file
      // stays for the next. Removed as damaged cache, a valid progress.bin went for want of about 120 B of heap.
      LOG_ERR("SD", "%s: no memory for its cipher, or a card error: the open fails", path);
      file.impl->file.close();
      file = HalFile(&HalFile::Impl::failed);
      return;
    case cache_cipher::Attach::Damaged:
      break;
  }
  // Not one of the folder's own files (no header: copied in, damaged, or an older layout): damaged cache, removed so
  // that whatever wanted it makes it again, as for a missing file. Closed first: SdFat must not remove an open file.
  LOG_ERR("SD", "%s: not an enciphered cache file, removed", path);
  file.impl->file.close();
  file = HalFile(&HalFile::Impl::failed);
  noteContentChange(path);
  cardRemove(path);
}

bool HalStorage::markCacheFolderEnciphered(const char* folder) {
  StorageLock lock;
  uint8_t salt[cache_cipher::kSaltBytes];
  esp_fill_random(salt, sizeof(salt));
  uint8_t bytes[cache_cipher::kMarkerBytes];
  cache_cipher::makeMarker(salt, bytes);
  memset(salt, 0, sizeof(salt));
  const std::string path = std::string(folder) + "/" + cache_cipher::kMarkerName;
  noteContentChange(path.c_str());
  FsFile marker = cardOpen(path.c_str(), O_RDWR | O_CREAT | O_TRUNC);
  const bool ok = marker && marker.write(bytes, sizeof(bytes)) == sizeof(bytes) && marker.close();
  memset(bytes, 0, sizeof(bytes));
  cipherFolders_.forget(folder);
  if (!ok) {
    LOG_ERR("SD", "Could not mark %s enciphered", folder);
    cardRemove(path.c_str());
  }
  return ok;
}

bool HalStorage::cacheFolderEnciphered(const char* folder) {
  StorageLock lock;
  // The state of a file inside it: the folder's own path is not "inside" anything.
  const std::string probe = std::string(folder) + "/" + cache_cipher::kMarkerName;
  const size_t folderLen = cache_cipher::folderLength(probe.c_str());
  if (folderLen != strlen(folder)) return false;
  uint8_t key[cache_cipher::kKeyBytes];
  const bool enciphered = cacheFolderState(probe.c_str(), folderLen, key) == cache_cipher::FolderState::Enciphered;
  memset(key, 0, sizeof(key));
  return enciphered;
}

bool HalStorage::cacheFolderRefuses(const char* path) {
  const size_t folderLen = cache_cipher::folderLength(path);
  if (folderLen == 0 || cache_cipher::isMarker(path, folderLen)) return false;
  uint8_t key[cache_cipher::kKeyBytes];
  const bool refused = cacheFolderState(path, folderLen, key) == cache_cipher::FolderState::Unreadable;
  memset(key, 0, sizeof(key));
  if (refused) LOG_ERR("SD", "%s: its folder's marker cannot be read, or its key is another device's", path);
  return refused;
}

bool HalStorage::insideEncipheredFolder(const char* path) {
  StorageLock lock;
  const size_t folderLen = cache_cipher::folderLength(path);
  if (folderLen == 0) return false;
  uint8_t key[cache_cipher::kKeyBytes];
  const bool plain = cacheFolderState(path, folderLen, key) == cache_cipher::FolderState::Plain;
  memset(key, 0, sizeof(key));
  return !plain;
}

bool HalStorage::mkdir(const char* path, const bool pFlag) {
  noteContentChange(path);
  StorageLock lock;
  return cardMakeFolder(path, pFlag);
}

bool HalStorage::exists(const char* path) {
  StorageLock lock;
  return cardExists(path);
}

HalStorage::Found HalStorage::lookUp(const char* path) {
  StorageLock lock;
  return cardLookUp(path);
}

HalStorage::Found HalStorage::lookUpSaved(const char* path) {
  StorageLock lock;
  const Found found = cardLookUp(path);
  if (found != Found::No || insideEncipheredFolder(path)) return found;  // writeFile() makes no .bak of the latter
  const Found copy = cardLookUp((std::string(path) + ".bak").c_str());
  if (copy != Found::Yes) return copy;
  heldFolder.forgetIfInside(path);  // SdFat's helper renames from the root
  if (!SDCard.recoverWrittenFile(path)) return Found::Unknown;
  noteContentChange(path);
  LOG_INF("SD", "Restored %s from the copy its interrupted save left", path);
  return cardLookUp(path);
}

// SdFat removes a file by opening it for writing, and refuses that for a file with the FAT
// read-only flag: one set on a PC (Windows' Read-only box, a file locked on a Mac, a read-only file
// copied from Linux) opens, reads and moves as usual but can never be deleted here (#750). Every
// remove is either of the firmware's own file or of one the user chose to delete, so the flag is
// cleared and the remove tried once more. rmdir() takes no such flag into account.
bool HalStorage::remove(const char* path) {
  noteContentChange(path);
  StorageLock lock;
  cipherFolders_.forget(path);
  if (cardRemove(path)) return true;

  FsFile file = cardOpen(path, O_RDONLY);
  if (!file || file.isDirectory()) return false;
  const int attributes = file.attrib();
  if (attributes < 0 || (attributes & FS_ATTRIB_READ_ONLY) == 0) return false;
  const bool cleared = file.attrib(static_cast<uint8_t>(attributes & FS_ATTRIB_USER_SETTABLE & ~FS_ATTRIB_READ_ONLY));
  file.close();
  if (!cleared) {
    LOG_ERR("SD", "Could not clear the read-only flag of %s", path);
    return false;
  }
  LOG_INF("SD", "Cleared the read-only flag of %s to remove it", path);
  return cardRemove(path);
}
bool HalStorage::rename(const char* oldPath, const char* newPath) {
  noteContentChange(oldPath);
  noteContentChange(newPath);
  StorageLock lock;
  cipherFolders_.forget(oldPath);
  cipherFolders_.forget(newPath);
  heldFolder.forgetIfAbove(oldPath);
  return cardRename(oldPath, newPath);
}

namespace {

using FolderRemoval = HalStorage::FolderRemoval;

FolderRemoval removeOpenFolder(FsFile& folder) {
  if (!folder.isSubDir()) return FolderRemoval::Failed;  // not open, a file, or the card's root
  if (folder.rmdir()) return FolderRemoval::Removed;
  // SdFat as we patch it (scripts/sdfat_patches/0005 and 0006) leaves an error, unless the folder has files in it.
  return folder.getError() == 0 ? FolderRemoval::NotEmpty : FolderRemoval::Failed;
}

// Removes the folder at `path` with everything in it. `name` is a buffer for the names in it, one for the whole tree
// and long enough for any. Not SDCardManager::removeDir(): that deletes the files of a folder inside without asking
// whether another name has them.
bool removeTree(std::string& path, char* name, const size_t nameSize) {
  FsFile folder = SDCard.open(path.c_str(), O_RDONLY);
  const FolderRemoval removal = removeOpenFolder(folder);
  if (removal != FolderRemoval::NotEmpty) return removal == FolderRemoval::Removed;
  folder.rewind();
  const size_t end = path.size();
  for (FsFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) {
    // A name the card did not give comes back empty, and "<folder>/" would be this folder again.
    if (entry.getName(name, nameSize) == 0) return false;
    const bool isFolder = entry.isDirectory();
    entry.close();
    if (path.back() != '/') path += '/';
    path += name;
    if (!(isFolder ? removeTree(path, name, nameSize) : SDCard.remove(path.c_str()))) return false;
    path.resize(end);
  }
  return removeOpenFolder(folder) == FolderRemoval::Removed;
}

}  // namespace

HalStorage::FolderRemoval HalStorage::removeFolder(const char* path) {
  noteContentChange(path);
  StorageLock lock;
  cipherFolders_.forget(path);
  heldFolder.forget();
  FsFile folder = SDCard.open(path, O_RDONLY);
  return removeOpenFolder(folder);
}

// Ported from crosspoint-reader PR #3979 (phuclee, @phucisstupid). A directory entry is known by
// where it sits: the first cluster of its folder and its index in that folder. Every spelling that
// opens it, other letter case or 8.3 alias alike, lands on the same entry.
bool HalStorage::areSameFile(const char* first, const char* second, bool& same) {
  StorageLock lock;
  same = false;
  const auto locate = [](const char* path, uint32_t& folderCluster, uint32_t& entryIndex) {
    const std::string name(path);
    const size_t slash = name.rfind('/');
    const std::string folderPath = slash == std::string::npos || slash == 0 ? "/" : name.substr(0, slash);
    FsFile folder = SDCard.open(folderPath.c_str(), O_RDONLY);
    FsFile entry = SDCard.open(path, O_RDONLY);
    if (!folder || !folder.isDirectory() || !entry) {
      LOG_ERR("SD", "Cannot tell which file %s is", path);
      return false;
    }
    folderCluster = folder.firstCluster();
    entryIndex = entry.dirIndex();
    return true;
  };
  uint32_t firstFolder = 0, firstEntry = 0, secondFolder = 0, secondEntry = 0;
  if (!locate(first, firstFolder, firstEntry) || !locate(second, secondFolder, secondEntry)) return false;
  same = firstFolder == secondFolder && firstEntry == secondEntry;
  return true;
}

bool HalStorage::openFileForRead(const char* moduleName, const char* path, HalFile& file) {
  StorageLock lock;  // ensure thread safety for the duration of this function
  if (cacheFolderRefuses(path)) {
    file = HalFile(&HalFile::Impl::failed);
    return false;
  }
  FsFile fsFile = cardOpen(path, O_RDONLY);
  const bool ok = fsFile.isOpen();
  if (!ok) LOG_ERR(moduleName, "Failed to open file for reading: %s", path);
  file = HalFile(HalFile::Impl::adopt(std::move(fsFile)));
  attachCacheCipher(file, path, false);
  return ok && file.isOpen();  // not open after all when its Impl could not be had, or its cipher
}

bool HalStorage::openFileForRead(const char* moduleName, const std::string& path, HalFile& file) {
  return openFileForRead(moduleName, path.c_str(), file);
}

bool HalStorage::openFileForRead(const char* moduleName, const String& path, HalFile& file) {
  return openFileForRead(moduleName, path.c_str(), file);
}

bool HalStorage::openFileForWrite(const char* moduleName, const char* path, HalFile& file) {
  // With the flags SDCardManager::openFileForWrite opens it with, through open(): its Impl is had
  // before the file is emptied or made.
  file = open(path, O_RDWR | O_CREAT | O_TRUNC);
  if (!file) LOG_ERR(moduleName, "Failed to open %s for writing", path);
  return file.isOpen();
}

bool HalStorage::openFileForWrite(const char* moduleName, const std::string& path, HalFile& file) {
  return openFileForWrite(moduleName, path.c_str(), file);
}

bool HalStorage::openFileForWrite(const char* moduleName, const String& path, HalFile& file) {
  return openFileForWrite(moduleName, path.c_str(), file);
}

bool HalStorage::openFileForUpdate(const char* moduleName, const char* path, HalFile& file) {
  StorageLock lock;  // ensure thread safety for the duration of this function
  if (cacheFolderRefuses(path)) {
    file = HalFile(&HalFile::Impl::failed);
    return false;
  }
  FsFile fsFile = cardOpen(path, O_RDWR);
  const bool ok = static_cast<bool>(fsFile);
  if (!ok) {
    LOG_ERR(moduleName, "Failed to open %s for update", path);
  }
  file = HalFile(HalFile::Impl::adopt(std::move(fsFile)));
  attachCacheCipher(file, path, true);
  return ok && file.isOpen();
}

bool HalStorage::openFileForUpdate(const char* moduleName, const std::string& path, HalFile& file) {
  return openFileForUpdate(moduleName, path.c_str(), file);
}

bool HalStorage::removeDir(const char* path) {
  noteContentChange(path);
  StorageLock lock;
  cipherFolders_.forget(path);
  heldFolder.forget();
  constexpr size_t kNameBytes = 768;  // for any name: up to 255 UTF-16 units, three bytes each in UTF-8
  const auto name = makeUniqueNoThrow<char[]>(kNameBytes);
  if (!name) {
    LOG_ERR("SD", "OOM: %u byte name buffer to remove %s", static_cast<unsigned>(kNameBytes), path);
    return false;
  }
  std::string at = path;
  return removeTree(at, name.get(), kNameBytes);
}

bool HalStorage::copyFile(const char* moduleName, const std::string& srcPath, const char* dstPath) {
  HalFile src, dst;
  if (!openFileForRead(moduleName, srcPath, src)) return false;
  if (!openFileForWrite(moduleName, dstPath, dst)) {
    src.close();
    return false;
  }
  constexpr size_t BUF_SIZE = 4096;
  auto* buf = new (std::nothrow) uint8_t[BUF_SIZE];
  if (!buf) {
    dst.close();
    src.close();
    remove(dstPath);
    return false;
  }
  bool ok = true;
  while (src.available()) {
    const auto bytesRead = src.read(buf, BUF_SIZE);
    if (bytesRead <= 0) {
      // available() said there was more, so this is a failed read, not the end of the file.
      ok = false;
      break;
    }
    if (dst.write(buf, bytesRead) != static_cast<size_t>(bytesRead)) {
      ok = false;
      break;
    }
  }
  delete[] buf;
  dst.close();
  src.close();
  // Callers treat an existing destination as a finished copy (cover and thumb caches do), so a
  // failed or partial one must not stay behind.
  if (!ok) remove(dstPath);
  return ok;
}

// HalFile implementation
// Allow doing file operations while ensuring thread safety via HalStorage's mutex.
// Please keep the list below in sync with the HalFile.h header

#define HAL_FILE_WRAPPED_CALL(method, ...) \
  HalStorage::StorageLock lock;            \
  assert(impl != nullptr);                 \
  return impl->file.method(__VA_ARGS__);

#define HAL_FILE_FORWARD_CALL(method, ...) \
  assert(impl != nullptr);                 \
  return impl->file.method(__VA_ARGS__);

void HalFile::flush() { HAL_FILE_WRAPPED_CALL(flush, ); }
size_t HalFile::getName(char* name, size_t len) { HAL_FILE_WRAPPED_CALL(getName, name, len); }
// An enciphered file's header is not the file's: sizes and positions leave it out, seeks skip it.
namespace {
constexpr uint64_t kCipherHeader = cache_cipher::kHeaderBytes;
uint64_t contentSize(const uint64_t onCard) { return onCard > kCipherHeader ? onCard - kCipherHeader : 0; }
}  // namespace

size_t HalFile::size() { return static_cast<size_t>(size64()); }
size_t HalFile::fileSize() { return static_cast<size_t>(fileSize64()); }
bool HalFile::seek(size_t pos) { return seekSet64(pos); }
bool HalFile::seekCur(int64_t offset) {
  HalStorage::StorageLock lock;
  assert(impl != nullptr);
  if (impl->cipher && static_cast<int64_t>(impl->file.position() - kCipherHeader) + offset < 0) return false;
  return impl->file.seekCur(offset);
}
bool HalFile::seekSet(size_t offset) { return seekSet64(offset); }
int HalFile::available() const { HAL_FILE_WRAPPED_CALL(available, ); }
size_t HalFile::position() const { return static_cast<size_t>(position64()); }
int HalFile::read(void* buf, size_t count) {
  HalStorage::StorageLock lock;
  assert(impl != nullptr);
  if (!impl->cipher) return impl->file.read(buf, count);
  RawFsFile raw{impl->file};
  return cache_cipher::read(raw, *impl->cipher, buf, count);
}
int HalFile::read() {
  uint8_t b = 0;
  return read(&b, 1) == 1 ? b : -1;
}
size_t HalFile::write(const void* buf, size_t count) {
  HalStorage::StorageLock lock;
  assert(impl != nullptr);
  if (!impl->cipher) return impl->file.write(buf, count);
  RawFsFile raw{impl->file};
  return cache_cipher::write(raw, *impl->cipher, buf, count, writableRam(buf));
}
size_t HalFile::write(const uint8_t* buf, size_t count) { return write(static_cast<const void*>(buf), count); }
size_t HalFile::write(uint8_t b) { return write(static_cast<const void*>(&b), 1); }
bool HalFile::truncate(const uint64_t length) {
  HalStorage::StorageLock lock;
  assert(impl != nullptr);
  return impl->file.truncate(impl->cipher ? length + kCipherHeader : length);
}
bool HalFile::rename(const char* newPath) {
  Storage.noteContentChange(nullptr);  // the old path is not known here
  HalStorage::StorageLock lock;
  assert(impl != nullptr);
  // A folder may be the held one, or hold it; a file goes from the root.
  if (impl->file.isDirectory()) {
    heldFolder.forget();
  } else {
    heldFolder.forgetIfInside(newPath);
  }
  return impl->file.rename(newPath);
}
bool HalFile::getModifyDateTime(uint16_t* pdate, uint16_t* ptime) {
  HAL_FILE_WRAPPED_CALL(getModifyDateTime, pdate, ptime);
}
uint32_t HalFile::firstCluster() { HAL_FILE_WRAPPED_CALL(firstCluster, ); }
bool HalFile::getCreateDateTime(uint16_t* pdate, uint16_t* ptime) {
  HAL_FILE_WRAPPED_CALL(getCreateDateTime, pdate, ptime);
}
bool HalFile::isDirectory() const { HAL_FILE_FORWARD_CALL(isDirectory, ); }  // already thread-safe, no need to wrap
uint32_t HalFile::dirIndex() const { HAL_FILE_WRAPPED_CALL(dirIndex, ); }
void HalFile::rewindDirectory() { HAL_FILE_WRAPPED_CALL(rewindDirectory, ); }
bool HalFile::close() { HAL_FILE_WRAPPED_CALL(close, ); }
bool HalFile::detectContiguous() { HAL_FILE_WRAPPED_CALL(contiguousRange, nullptr, nullptr); }
uint64_t HalFile::size64() {
  assert(impl != nullptr);
  return impl->cipher ? contentSize(impl->file.size()) : impl->file.size();
}
uint64_t HalFile::fileSize64() {
  assert(impl != nullptr);
  return impl->cipher ? contentSize(impl->file.fileSize()) : impl->file.fileSize();
}
bool HalFile::seek64(uint64_t pos) { return seekSet64(pos); }
bool HalFile::seekSet64(uint64_t offset) {
  HalStorage::StorageLock lock;
  assert(impl != nullptr);
  return impl->file.seekSet(impl->cipher ? offset + kCipherHeader : offset);
}
uint64_t HalFile::position64() const {
  assert(impl != nullptr);
  const uint64_t onCard = impl->file.position();
  return impl->cipher ? contentSize(onCard) : onCard;
}
HalFile HalFile::openNextFile() {
  HalStorage::StorageLock lock;
  assert(impl != nullptr);
  // A falsy handle ends a listing, so one whose Impl could not be had ends it early: logged by
  // adopt(), said by listingCut(), and no worse than the abort it replaces.
  FsFile next = impl->file.openNextFile();
  const bool found = next.isOpen();
  HalFile entry(Impl::adopt(std::move(next)));
  if (found && !entry.impl->file.isOpen()) impl->entryRefused = true;
  return entry;
}
bool HalFile::listingCut() const {
  HalStorage::StorageLock lock;
  assert(impl != nullptr);
  // SdFat ends a folder at a sector it cannot read as it does at the last entry, and keeps the error with the folder.
  return impl->entryRefused || impl->file.getError() != 0;
}
bool HalFile::isOpen() const { return impl != nullptr && impl->file.isOpen(); }  // already thread-safe, no need to wrap
HalFile::operator bool() const { return isOpen(); }
