#pragma once

// Putting a folder in the place of another without ever losing the one that was there: what FileReplace does for a
// file, for the folders the firmware installs (a plugin, a font family).
//
// The folder there steps aside, under a name only the firmware gives, and goes once the new one is in its place. The
// plugin install used to remove it first: a rename that then failed, or a power cut between the two, left neither. The
// fonts did set theirs aside, but nothing brought it back after a cut.
namespace FolderReplace {

// Asked for each entry of the old folder that the new one lacks: true moves it into the new folder, as an update keeps
// what a plugin has saved in its own. Null: the old folder goes whole.
using Keeps = bool (*)(const char* name);

// Moves the complete folder `from` to `dest`. A folder there waits as `aside` until the new one is in place.
//
// False leaves `dest` as it was (or, should even putting it back fail, as `aside`, for recover()), and `from` for the
// caller to remove or keep. It also refuses, touching nothing, when `aside` cannot be cleared away or the card gives an
// error for either name.
bool replace(const char* from, const char* dest, const char* aside, Keeps keeps = nullptr);

// Ends a replace() that a reset or a power cut stopped. Without a folder at `dest` the one set aside is the only copy,
// and goes back; beside it, the new one is complete: what `keeps` asks for moves in, the rest goes.
//
// True when the folder went back, so a listing or a lookup that missed it can read it now. Does nothing on a card
// error, and while a replace() runs in another task.
bool recover(const char* dest, const char* aside, Keeps keeps = nullptr);

// Moves the entries of the folder `from` that `keeps` asks for and `dest` lacks into `dest`, as replace() does with the
// old folder. For one the new folder takes over from while it stays where it is. False when one may still be there.
bool moveKept(const char* from, const char* dest, Keeps keeps);

// recover() for every folder "<name><asideSuffix>" in `root`, one name held at a time. For a listing that met one.
void recoverAll(const char* root, const char* asideSuffix, Keeps keeps = nullptr);

}  // namespace FolderReplace
