#pragma once

#include <cstdint>
#include <string>

// Every file below a folder, in a walk whose memory grows with the depth of the tree, never with
// its width. One folder is open at a time; each folder above it keeps only where its listing
// stopped, a directory position, and is reopened there once the folder below is done. A queue of
// the folders still to visit holds the path of every folder of a level at once: a library of
// thousands of author folders could take the heap, and on this target a growth that fails aborts.
//
// The walk reopens folders by path and seeks back into their listings, so the tree it walks must
// not change while it runs. `visit` may change the card anywhere else.
namespace FolderWalk {

// Takes each file's path, "<dir>/<folder>/.../<name>", and the `ctx` eachFile() was given. False ends the walk.
using FileVisitor = bool (*)(const std::string& path, void* ctx);
// Takes each folder's path before it is walked. False leaves it out, with what is below it.
using FolderFilter = bool (*)(const std::string& path, void* ctx);

// Hands `visit` every file below `dir`, depth first in listing order; folders are not handed over, only shown to
// `enter`. True when that was every file. False when `visit` ended the walk, and when something was left out: `dir` is
// no folder, a folder below it would not open or not seek back, the card cut a listing short or did not give a name, or
// the buffer for names was not to be had. The walk goes on past what it leaves out.
bool eachFile(const std::string& dir, FileVisitor visit, void* ctx, FolderFilter enter = nullptr);

enum class Removal : uint8_t {
  Done,    // the folder is gone
  More,    // stopped by the visitor; the same call again goes on with what is left
  Failed,  // something could not be removed, or `dir` is no folder: what is left is still there
};

// Told of each file once it is off the card, with the `ctx` removeTree() was given. False stops there.
using RemovedVisitor = bool (*)(const std::string& path, void* ctx);

// Removes the folder `dir` with everything below it, hidden files too. It holds one path, however wide or deep the
// tree: each folder is listed from its start again when one below it is gone, and what was before that is gone as
// well. Never the card's root.
Removal removeTree(const std::string& dir, RemovedVisitor removed, void* ctx);

}  // namespace FolderWalk
