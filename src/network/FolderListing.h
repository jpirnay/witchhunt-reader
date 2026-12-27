#pragma once

#include <FsHelpers.h>
#include <HalStorage.h>
#include <HalSystem.h>

// Reads the entries of `folder` one after the other, for an answer that is sent while the folder is read: calls
// visit(entry, name) for each, `name` a buffer of FsHelpers::MAX_FILE_NAME_BYTES.
//
// False when that was not all of them: the card gave an error, or there was no memory for an entry. A client that syncs
// a folder takes a book the list does not name for deleted, so such an answer must not look whole
// (ChunkedResponse::fail()).
template <typename Visit>
[[nodiscard]] bool readWholeFolder(HalFile& folder, char* const name, const Visit& visit) {
  for (HalFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) {
    if (entry.getName(name, FsHelpers::MAX_FILE_NAME_BYTES) == 0) return false;
    visit(entry, static_cast<const char*>(name));
    entry.close();
    yield();  // to Wi-Fi and the other tasks: a folder of thousands takes seconds
    HalSystem::feedWatchdog();
  }
  return !folder.listingCut();
}
