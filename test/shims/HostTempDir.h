#pragma once

#include <unistd.h>

#include <filesystem>
#include <string>
#include <system_error>

// The folder a host test writes its files into: one for each process, empty at the first call and removed when the
// process ends. ctest runs every test as its own process, and two checkouts often test at once, so a fixed name under
// /tmp is a folder that another run deletes or overwrites in the middle of a test.
//
// A test still names its own file or folder in here, because a test program run by hand runs all its tests in one
// process. Include it as "test/shims/HostTempDir.h": most suites must not have test/shims on their include path, where
// its HalStorage.h would hide theirs.
//
// The folder's name is short on purpose: SdCardFont keeps a path of at most 127 characters.
class HostTempDir {
 public:
  static const std::filesystem::path& path() {
    static const HostTempDir dir;
    return dir.path_;
  }

  HostTempDir(const HostTempDir&) = delete;
  HostTempDir& operator=(const HostTempDir&) = delete;

 private:
  HostTempDir() : owner_(getpid()), path_(std::filesystem::temp_directory_path() / ("wht-" + std::to_string(owner_))) {
    std::filesystem::remove_all(path_);  // a crashed run with the same process id left it
    std::filesystem::create_directories(path_);
  }
  ~HostTempDir() {
    // The child of a death test is a copy of this process and may end through exit(): the folder is its parent's.
    if (getpid() != owner_) return;
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
  }

  const pid_t owner_;
  const std::filesystem::path path_;
};

inline const std::filesystem::path& hostTempDir() { return HostTempDir::path(); }
