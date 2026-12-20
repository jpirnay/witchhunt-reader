#pragma once
#include <string>
#include <functional>

// Returns the completed cached archive, or an empty path on storage/conversion failure.
std::string prepareTxtEpub(const std::string& source, const std::function<void()>& onBuild);
