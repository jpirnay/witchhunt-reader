// Host stand-in for the SDK's SDCardManager: the calls HalStorage.cpp makes, on an FsVolume the test
// mounts over an in-memory card (HalStorageTest.cpp). Those the tests do not reach answer as an
// empty card would.
#pragma once
#include <Print.h>
#include <SdFat.h>
#include <WString.h>

#include <string>
#include <vector>

class SDCardManager {
 public:
  bool begin() { return vol != nullptr; }
  bool ready() const { return vol != nullptr; }
  void prepareForSleep() {}
  uint64_t sdTotalBytes() const { return 0; }
  uint64_t sdUsedBytes() { return 0; }
  std::vector<String> listFiles(const char*, int) { return {}; }
  String readFile(const char*) { return String(); }
  bool readFileToStream(const char*, Print&, size_t) { return false; }
  size_t readFileToBuffer(const char*, char*, size_t, size_t) { return 0; }
  bool writeFile(const char*, const String&) { return false; }
  bool ensureDirectoryExists(const char* path) { return vol->exists(path) || vol->mkdir(path, true); }

  FsFile open(const char* path, const oflag_t oflag = O_RDONLY) { return vol->open(path, oflag); }
  bool mkdir(const char* path, const bool pFlag = true) { return vol->mkdir(path, pFlag); }
  bool exists(const char* path) { return vol->exists(path); }
  bool remove(const char* path) { return vol->remove(path); }
  bool rmdir(const char* path) { return vol->rmdir(path); }
  bool rename(const char* path, const char* newPath) { return vol->rename(path, newPath); }
  // As the SDK's since Free-Ink #271: a file beside its .bak is the published save and the .bak goes; a .bak alone
  // goes back. True when nothing was left to finish.
  bool recoverWrittenFile(const char* path) {
    const std::string backup = std::string(path) + ".bak";
    if (!vol->exists(backup.c_str())) return true;
    return vol->exists(path) ? vol->remove(backup.c_str()) : vol->rename(backup.c_str(), path);
  }
  // As the SDK's: a failed open answers false and leaves `file` closed.
  bool openFileForRead(const char*, const char* path, FsFile& file) {
    file = vol->open(path, O_RDONLY);
    return file.isOpen();
  }
  bool openFileForWrite(const char*, const char* path, FsFile& file) {
    file = vol->open(path, O_RDWR | O_CREAT | O_TRUNC);
    return file.isOpen();
  }
  // As the SDK's: what the folder holds, folders in it first, then the folder.
  bool removeDir(const char* path) {
    FsFile dir = vol->open(path, O_RDONLY);
    if (!dir || !dir.isDirectory()) return false;
    char name[128];
    for (FsFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      if (entry.getName(name, sizeof(name)) == 0) return false;
      const std::string child = std::string(path) + "/" + name;
      const bool folder = entry.isDirectory();
      entry.close();
      if (!(folder ? removeDir(child.c_str()) : vol->remove(child.c_str()))) return false;
    }
    dir.close();
    return vol->rmdir(path);
  }

  static SDCardManager& getInstance() {
    static SDCardManager instance;
    return instance;
  }

  FsVolume* vol = nullptr;  // mounted by the test
};
