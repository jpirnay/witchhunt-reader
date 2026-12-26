#pragma once

#include <string>

// Whose place the book just downloaded to `path` may take, which wanted the name `wanted` and got FreePath::of() it. A
// newer copy of a book takes the old one's, and goes on where that was left (BookCacheReset.h), and so does a loan
// borrowed again. Two books can want one name all the same: the volumes of an edition whose names are cut to the same
// 100 bytes, or two called "Poems" where the name is the title alone. So the books under all the names before `path`
// are asked. A loan ends: it never takes the place of a book that is owned. Empty when there is no such copy.
std::string opdsOlderCopy(const std::string& path, const std::string& wanted, bool loan);
