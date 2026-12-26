#pragma once

#include <string>

// A name on the card for a file that must not take another one's place.
namespace FreePath {

// `path` itself while nothing has that name, else "name (1).ext", "name (2).ext" and so on, the first that is free.
// Empty when 999 of them are taken.
std::string of(const std::string& path);

}  // namespace FreePath
