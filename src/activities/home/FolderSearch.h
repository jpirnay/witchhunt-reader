#pragma once

#include <string>

class HalFile;

// Whether a folder, or any folder below it, holds a file of the kind asked for: a search that stops
// at the first one. The Library's Books tab leaves out the folders that hold no book.
//
// Depth first, one open directory per level, like FileBrowserModel::countBooksBelow. Pure storage
// walking -- what counts as a book, as hidden, or as already known comes in through Rules -- so it
// runs on the host over a real directory tree.
namespace FolderSearch {

struct Rules {
  // The entries looked at; the others, files and folders alike, are passed over (hidden entries).
  bool (*listable)(const char* name) = nullptr;
  // The files searched for.
  bool (*wanted)(const char* name) = nullptr;
  // How many levels of folders below the one asked about are searched.
  int maxDepth = 8;
  // Optional. What is already known about a folder: -1 nothing, 0 none below it, more than 0 some.
  // A known folder is answered from that and not entered.
  int (*known)(void* user, const std::string& path) = nullptr;
  // Optional. Told of each folder searched to its end without a find, within maxDepth all the way.
  void (*foundNone)(void* user, const std::string& path) = nullptr;
  // Optional. Told of the file that ended the search: the folder it is in, its name, and its entry.
  void (*found)(void* user, const std::string& folder, const char* name, HalFile& entry) = nullptr;
  // Optional, asked before each entry. True gives up, and the answer is then true: a folder that may
  // hold what is looked for is kept.
  bool (*stop)(void* user) = nullptr;
  void* user = nullptr;
};

// True when `dirPath` or a folder below it holds a file `wanted` accepts, or the search gave up or met a folder the
// card did not read to its end.
bool anyBelow(const std::string& dirPath, const Rules& rules);
// The same, for a folder whose handle the caller already has open: the entry a listing's openNextFile() returned. It
// is rewound and walked, and left open. Opening the folder by path instead searches its parent from the first entry:
// a listing that checks each of 300 author folders that way spent 4.3 s of 4.8 s opening them on an X3.
bool anyBelow(HalFile& dir, const std::string& dirPath, const Rules& rules);

}  // namespace FolderSearch
