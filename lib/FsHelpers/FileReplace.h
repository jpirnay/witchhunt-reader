#pragma once

#include <string>

// Putting a file in the place of another without ever losing the one that was there.
//
// FAT cannot rename onto a name that is taken, so a replace has to free the name first. The
// transfers used to free it by removing the old file: an upload removed it before the new data
// had arrived, a WebDAV PUT or MOVE removed it before the rename that then failed, and either way
// a dropped connection or a failed rename left the card with neither copy. Here the old file only
// steps aside, and goes for good once the new one is in place.
//
// Adapted from CrossInk (uxjulia/CrossInk) commit e092f81da (Julia Nguyen), MIT, whose WebDAV
// replaceFile() parks the old file as .davold; shared here by every transfer that replaces a file.
namespace FileReplace {

// Where the old file waits while the new one moves in: "<destPath>.old".
inline constexpr char kAsideSuffix[] = ".old";

// Moves `fromPath` (a complete file, or what a WebDAV MOVE moves) to `destPath`, replacing the file
// there if there is one. The old file is first renamed to <destPath>.old and removed only once
// `fromPath` is in place; when that rename fails it goes back.
//
// False leaves both where they were: `destPath` as it was (or, should even putting it back fail,
// as <destPath>.old), and `fromPath` for the caller to remove or keep. It also refuses, touching
// nothing, when `destPath` is a folder (the old one could not be removed afterwards) or when
// <destPath>.old is already there: an old file that an earlier replace could not put back, or a
// file of the user's. The log says which.
bool replace(const char* fromPath, const char* destPath);

// The same, but the old file stays: as <destPath>.bak, or as .bak2, .bak3 and so on, the first of them that is
// free. No older copy is touched, so .bak is the first original. `kept` is the name it got.
//
// False leaves `destPath` and `fromPath` where they were, as above, except that a file that could not be put back
// stays under `kept` until recoverCutRename() can. There must be a file at `destPath`.
bool replaceKeeping(const char* fromPath, const char* destPath, std::string& kept);

// Where the user's own file stands for a moment under a name no list shows, <book>.bak or <book>.renaming, a note says
// which, and which name is its own. There only during replaceKeeping() and FileRespell::respell().
inline constexpr char kNotePath[] = "/.crosspoint/renaming";

// `aside` is the file's name for the moment, `path` its own. `incoming`, when there is one, is the new file that was to
// take `path`, which nobody misses once the old one is back.
//
// True when the note is on the card: the caller drops it once a file is at `path`. There is one note only, so an
// earlier one gets its recoverCutRename() first, and where that fails it stays and this rename has none. Without a note
// a rename is only less safe against a cut: nobody refuses one for want of it.
bool noteAside(const char* aside, const char* path, const char* incoming = "");
void dropNote();

// Gives the file its own name back when a power cut or a reset came in between, or when the card took neither name at
// the time, and removes the note. After a card error the note stays. Called at every boot and before the next note.
void recoverCutRename();

// For a file only the firmware writes, whose <path>.old can be nothing but a replace() that a reset or a
// power cut stopped half way. Not for one the user names: theirs may have a .old of its own.
//
// Without the new file in place the old one is the only copy, and goes back; beside it, it only wants
// removing. True when the file went back, so a loader that found none can read it now.
bool recover(const char* path);

// For the same files: whether there is neither one at `path` nor one set aside. False too when the card gives an error
// for either: nothing is then to be made anew over what may be there.
bool isMissing(const char* path);

// For the same files: removes the one at `path` and one set aside, which a loader would take for it. False when either
// may still be there.
bool removeOwn(const char* path);

// recover(), then replace(), for the same files. A left-over .old made replace() refuse every later
// save of the file, for good.
bool replaceOwn(const char* fromPath, const char* destPath);

}  // namespace FileReplace
