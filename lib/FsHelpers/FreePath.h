#pragma once

#include <string>

// A name on the card for a file that must not take another one's place.
namespace FreePath {

constexpr int kLastNumber = 999;

// The names of() goes through: `path` itself for 0, then "name (1).ext", "name (2).ext" and so on.
std::string numbered(const std::string& path, int number);

// The first of them that is free. Empty when all are taken, or when the card gives an error: the name may then be
// another file's.
std::string of(const std::string& path);

}  // namespace FreePath
