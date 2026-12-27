#pragma once

#include <CacheCipherFile.h>
#include <Print.h>
#include <common/FsApiConstants.h>  // for oflag_t
#include <freertos/semphr.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class HalFile;

// Lifecycle of a USB Drive session, as the activity driving it sees it.
// Mirrors freeink::UsbMassStorageState but keeps the SDK type out of every
// translation unit that includes HalStorage, and collapses Connected/Accessed
// (the UI has nothing different to say about a host that has started reading).
enum class UsbDriveState : uint8_t {
  Unsupported,     // build without FREEINK_CAP_USB_MSC, or no session running
  WaitingForHost,  // MSC is up, no host has enumerated us yet
  Connected,       // a host has the drive mounted
  Ejected,         // the host ejected the volume
  Disconnected,    // the cable went away after a host had been seen
  IoError,         // a sector read/write failed; the session is not trustworthy
};

class HalStorage {
 public:
  HalStorage();
  bool begin();
  bool ready() const;
  // Unmount cleanly on the way into deep sleep: flushes the FAT/directory cache
  // and ends the card session. Call it AFTER the sleep path's last write. On a
  // board whose SD rail stays powered through sleep (the T5S3) this is what
  // leaves the card idle in a state it defines rather than mid-transaction; on
  // boards whose rail is cut a moment later it is still safer than yanking the
  // power under a dirty cache. begin() re-mounts on the next boot — a deep-sleep
  // wake is a chip reset, so nothing has to survive.
  void prepareForSleep();

  // USB Drive ("act as a USB stick"): hands the raw SD card to a USB host as a
  // removable disk. While a session is live the filesystem is UNMOUNTED and the
  // host owns every sector, so the caller must have stopped all filesystem work
  // before beginUsbDrive() and must reboot after endUsbDrive() rather than
  // resume — nothing in the firmware's caches survives a host writing behind
  // its back. Returns false on boards without the capability.
  bool beginUsbDrive();
  // Ask the host to let go (soft USB disconnect). Application/task context only,
  // never from an MSC callback. endUsbDrive() still owns the final teardown.
  bool disconnectUsbDriveHost();
  void endUsbDrive();
  UsbDriveState usbDriveState() const;
  // Cable-liveness signals for a running session. usbDriveState() alone cannot
  // report an unplug on the ESP32-S3 — see UsbMassStorage::hostSuspended() —
  // so the owner has to corroborate with these.
  //
  // usbDriveHostSuspended(): the bus has gone idle. True on unplug, but also
  // while a host suspends an idle bus, so require persistence before acting.
  // usbDriveExternalPower(): a physical VBUS reading, unambiguous but not
  // available on every board — `known` is false when the board cannot tell.
  bool usbDriveHostSuspended() const;
  bool usbDriveExternalPower(bool& known) const;

  std::vector<String> listFiles(const char* path = "/", int maxFiles = 200);
  // Read the entire file at `path` into a String. Returns an empty string on failure, which includes a file larger
  // than 50,000 bytes: it is never returned cut short.
  String readFile(const char* path);
  // Low-memory helpers:
  // Stream the file contents to a `Print` (e.g. `Serial`, or any `Print`-derived object).
  // Returns true on success, false on failure.
  bool readFileToStream(const char* path, Print& out, size_t chunkSize = 256);
  // Read up to `bufferSize-1` bytes into `buffer`, null-terminating it. Returns bytes read.
  size_t readFileToBuffer(const char* path, char* buffer, size_t bufferSize, size_t maxBytes = 0);
  // Read the whole file at `path` into `out`. Unlike readFile(), the size is
  // checked against `cap` before anything is allocated, so an unexpectedly
  // large file fails instead of claiming the heap. Fails on missing,
  // directory, empty, above-`cap` and short-read files.
  bool readFileToString(const char* moduleName, const std::string& path, size_t cap, std::string& out);
  // Write a string to `path` on the SD card. Overwrites existing file.
  // Returns true on success.
  bool writeFile(const char* path, const String& content);
  // Ensure a directory exists, creating it if necessary. Returns true on success.
  bool ensureDirectoryExists(const char* path);

  HalFile open(const char* path, const oflag_t oflag = O_RDONLY);
  // False also when the folder is there already. Inside /.crosspoint an empty file where the folder, or one above it,
  // goes makes way for it: what a power cut inside a mkdir() leaves. exists() and lookUp() say of such a file by the
  // name of a book's folder that there is none.
  bool mkdir(const char* path, const bool pFlag = true);
  bool exists(const char* path);
  // What exists() cannot say: it answers false for a file that is not there and for a card that gave an error, and
  // whoever then starts the file anew writes over what it holds. A store that does asks this.
  enum class Found : uint8_t {
    Yes,
    No,
    Unknown,  // the card gave an error on the way: it may be there
  };
  Found lookUp(const char* path);
  // exists() for a file that writeFile() saves (settings.json, the credential stores). writeFile() moves the old copy
  // to <path>.bak before it moves the new one in, so a power cut between the two leaves only the .bak, and a load
  // that asked exists() fell back to defaults that the next save then wrote over it. When `path` is missing, this
  // puts that copy back first. While the file is there it costs what exists() does.
  bool savedFileExists(const char* path) { return lookUpSaved(path) == Found::Yes; }
  // lookUp() for such a file. Unknown too when the copy is there and could not be put back.
  Found lookUpSaved(const char* path);
  bool remove(const char* path);
  bool rename(const char* oldPath, const char* newPath);
  bool rmdir(const char* path) { return removeFolder(path) == FolderRemoval::Removed; }
  // rmdir(), and why the folder stayed. A power cut in the middle of a rename can leave a folder by two names, which
  // both show its files. This takes the one name and leaves the files to the other, so whoever deletes a folder with
  // what is in it asks this first, for every folder on the way down.
  enum class FolderRemoval : uint8_t {
    Removed,
    NotEmpty,  // it has no other name: what is in it may be deleted
    Failed,    // no folder, or a card error, which says nothing about its files: another name may have them
  };
  FolderRemoval removeFolder(const char* path);
  // Whether two paths name one file or folder. FAT compares names without case, so
  // "/Books/a.epub" and "/books/A.EPUB" are the same file, which comparing the strings misses.
  // False when either cannot be opened, `same` then false as well.
  bool areSameFile(const char* first, const char* second, bool& same);

  bool openFileForRead(const char* moduleName, const char* path, HalFile& file);
  bool openFileForRead(const char* moduleName, const std::string& path, HalFile& file);
  bool openFileForRead(const char* moduleName, const String& path, HalFile& file);
  bool openFileForWrite(const char* moduleName, const char* path, HalFile& file);
  bool openFileForWrite(const char* moduleName, const std::string& path, HalFile& file);
  bool openFileForWrite(const char* moduleName, const String& path, HalFile& file);
  // Opens an EXISTING file for reading and writing without truncating it, so a caller can seek
  // and rewrite part of it. openFileForWrite truncates, which is right for caches written in one
  // go and wrong for any store that grows in place (see FootnotePreviews, which appends note
  // text as the reader moves through a book). Fails when the file does not exist.
  bool openFileForUpdate(const char* moduleName, const char* path, HalFile& file);
  bool openFileForUpdate(const char* moduleName, const std::string& path, HalFile& file);
  bool removeDir(const char* path);
  // Copies srcPath to dstPath (replacing it). True only for a complete copy: on any failure,
  // a read error included, dstPath is removed rather than left half-written.
  bool copyFile(const char* moduleName, const std::string& srcPath, const char* dstPath);

  uint64_t sdTotalBytes() const;
  uint64_t sdUsedBytes();
  uint64_t sdFreeBytes();

  // Goes up whenever the firmware creates, removes, renames or opens for writing anything on the
  // card outside its own cache folder (/.crosspoint), and when a USB Drive session ends: whatever
  // was worked out from the card's contents before -- a folder's book count -- may no longer
  // hold. It errs towards going up: a write that changed nothing costs a recount, never a wrong
  // answer. Kept in RAM, so it means "since boot"; a card edited elsewhere while the device was
  // off or asleep (a wake is a boot) is not something it can see.
  uint32_t contentGeneration() const { return contentGeneration_.load(std::memory_order_relaxed); }

  // Whether the card may have changed since markContentSeen() -- across reboots too, which the
  // generation cannot say. The first change after the mark leaves a marker file in the firmware's
  // cache folder, and markContentSeen() removes it. A USB Drive session counts from its start: the
  // host may write anything, and the power may go before the session ends.
  bool contentChangedSinceMark();
  // Marks the card seen as it was at `generation` (a contentGeneration() read earlier): the marker
  // goes unless a change came since. Decided under the storage lock, so a change made by another
  // task while it runs is never lost with the marker.
  void markContentSeen(uint32_t generation);
  // A change the firmware found on the card rather than made -- a book it never wrote -- counted like
  // one of its own: the generation goes up and the marker is left.
  void noteFoundChange() { noteContentChange(nullptr); }

  // At-rest cipher for a protected book's cache folder (lib/CacheCipher/CacheCipherFile.h, D2 in
  // docs/design/cache-cipher.md). Every file opened under a folder that holds the marker is enciphered on
  // the card and plain through its handle, whoever opens it: the reader, the home screen, the sleep screen. A folder
  // whose marker has no key (no key source installed, a damaged marker) opens nothing at all, so nothing in it is
  // ever read or written in the clear.
  //
  // The folder's key from its marker's salt; installed once at boot.
  void setCacheKeySource(cache_cipher::KeySource source);
  // Leaves the marker (a fresh salt) in `folder`, which must exist and hold nothing yet. From then on every file
  // written there is enciphered.
  bool markCacheFolderEnciphered(const char* folder);
  // Whether `folder` (a book cache folder, ".../epub_<n>") is marked.
  bool cacheFolderEnciphered(const char* folder);
  // The file's bytes as they are on the card, never deciphered: for whatever hands files to the outside (the web
  // server's download, the serial transfers), which then gives out an enciphered folder's files enciphered.
  HalFile openRaw(const char* path, oflag_t oflag = O_RDONLY);

  static HalStorage& getInstance() { return instance; }

  class StorageLock;  // private class, used internally

 private:
  friend class HalFile;  // HalFile::rename() changes the card too

  void noteContentChange(const char* path);
  void persistChangeMarker();
  // Attaches the cipher to `file`, just opened at `path`, when its folder is enciphered; closes it and fails the
  // open when the folder cannot be read, the file is not one of its own (then removes it), or the heap or the card
  // refuses the cipher (then keeps it). Under the storage lock.
  void attachCacheCipher(HalFile& file, const char* path, bool mayWrite);
  // A book cache folder's state, under the storage lock.
  cache_cipher::FolderState cacheFolderState(const char* path, size_t folderLen,
                                             uint8_t (&key)[cache_cipher::kKeyBytes]);
  // Whether `path` lies in a folder enciphered under a key this device cannot have: such a file is never opened, so
  // never read as if plain nor emptied by an open for writing.
  bool cacheFolderRefuses(const char* path);
  // A whole-file helper's path inside an enciphered folder goes through HalFile, not SdFat directly.
  bool insideEncipheredFolder(const char* path);

  static HalStorage instance;

  bool initialized = false;
  SemaphoreHandle_t storageMutex = nullptr;
  std::atomic<uint32_t> contentGeneration_{0};
  int8_t changeMarker_ = -1;  // the marker file: -1 not looked for yet, 0 absent, 1 present
  cache_cipher::FolderTable cipherFolders_;
  cache_cipher::KeySource cacheKeySource_ = nullptr;
};

#define Storage HalStorage::getInstance()

class HalFile : public Print {
  friend class HalStorage;
  class Impl;
  // Frees an open's Impl, never the one every failed open shares (HalStorage.cpp).
  struct ImplDeleter {
    void operator()(Impl* impl) const;
  };
  // Null only in a handle that was never opened (or was moved from): an open always leaves an
  // Impl, a failed one too, so a handle may be closed whatever its open returned.
  std::unique_ptr<Impl, ImplDeleter> impl;
  explicit HalFile(Impl* impl);

 public:
  HalFile();
  ~HalFile();
  HalFile(HalFile&&);
  HalFile& operator=(HalFile&&);
  HalFile(const HalFile&) = delete;
  HalFile& operator=(const HalFile&) = delete;

  void flush();
  size_t getName(char* name, size_t len);
  size_t size();
  size_t fileSize();
  bool seek(size_t pos);
  bool seekCur(int64_t offset);
  bool seekSet(size_t offset);
  int available() const;
  size_t position() const;
  int read(void* buf, size_t count);
  int read();  // read a single byte

  uint64_t size64();
  uint64_t fileSize64();
  bool seek64(uint64_t pos);
  bool seekSet64(uint64_t offset);
  uint64_t position64() const;
  size_t write(const void* buf, size_t count);
  // Print's own write(buffer, size) sends the bytes one by one through write(uint8_t), each taking the storage
  // lock and SdFat's sector cache on its own. Anything that writes a file through a Print& went that way: the zip
  // extractor (CSS, the cover), BufferedPrint (every BMP the image converters write), ArduinoJson (state.json).
  // Measured on the X3, 2026-11-13: 37,031 calls for 36 KB of CSS at a book's first open.
  size_t write(const uint8_t* buf, size_t count) override;
  size_t write(uint8_t b) override;
  // Cuts the file, open for writing, to its first `length` bytes, and leaves the position there. False for a length
  // past its end.
  bool truncate(uint64_t length);
  bool rename(const char* newPath);
  bool getModifyDateTime(uint16_t* pdate, uint16_t* ptime);
  bool getCreateDateTime(uint16_t* pdate, uint16_t* ptime);
  // The file's first cluster (0 while it is empty). A file written anew gets clusters of its own even under the same
  // name, size and time (a device without a set clock stamps 1980), so this tells a replaced file from the one it
  // replaced without reading either.
  uint32_t firstCluster();
  bool isDirectory() const;
  // Where the entry sits in its folder: two handles in one folder with the same index are the same entry, however
  // each was opened. One opened through an 8.3 alias does not know its long name (getName() gives the alias back),
  // while one from openNextFile() on the folder does, so this is how the long name behind an alias is found.
  uint32_t dirIndex() const;
  void rewindDirectory();
  bool close();
  // Whether the file is one run of clusters. On FAT32 SdFat walks the file's cluster chain once to find out and, when
  // it is, keeps that: every later seek then finds its cluster directly, where it walked the chain from the file's
  // start for any seek backwards (an exFAT file carries the fact itself). For a file read at scattered offsets for a
  // long time, as an SD-mode font is.
  bool detectContiguous();
  HalFile openNextFile();
  // Whether openNextFile() found nothing for another reason than the end of this folder: the card gave an error, or
  // there was no heap for the entry's handle. Whoever takes what the listing did not name for missing has to ask.
  bool listingCut() const;
  bool isOpen() const;
  operator bool() const;
};

// Only do renaming FsFile to HalFile if this header is included by downstream code
// The renaming is to allow using the thread-safe HalFile instead of the raw FsFile, without needing to change the
// downstream code
#ifndef HAL_STORAGE_IMPL
using FsFile = HalFile;
#endif

// Downstream code must use Storage instead of SdMan
#ifdef SdMan
#undef SdMan
#endif
