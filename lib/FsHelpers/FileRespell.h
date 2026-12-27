#pragma once

// The same name in another letter case ("dune.epub" to "Dune.epub").
//
// FAT keeps the case of a name but compares without it, so the new spelling counts as taken, by the file itself, and
// SdFat's rename refuses it. The File Manager answered that the target exists; a WebDAV MOVE answered that all is done
// and changed nothing.
// Found through matcha-reader PR #1142 (eszter007).
namespace FileRespell {

// Where the file is between its two names: "<toPath>.renaming".
inline constexpr char kBetweenSuffix[] = ".renaming";

// True when `toPath` is the file or folder at `fromPath`, in the same folder, under a name spelled another way. False
// for a folder on the way spelled another way: that one would stay as it is.
bool isRespelling(const char* fromPath, const char* toPath);

// Gives it that name, in two renames. False leaves it under the old one, or, should even going back fail, under
// <toPath>.renaming. It also refuses, touching nothing, when something has that name already. The log says which.
// After a cut between the two, or when even going back failed, the next boot gives it the old name back
// (FileReplace::recoverCutRename()): what is kept for a book goes by its path and follows only a finished rename.
bool respell(const char* fromPath, const char* toPath);

}  // namespace FileRespell
