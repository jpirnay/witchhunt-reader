#pragma once

#include <string>

// /sleep.bmp, the one picture the Custom sleep screen shows before any other, replaced without ever losing the old one
// to a copy that fails.
namespace SleepBmp {

inline constexpr char kPath[] = "/sleep.bmp";
inline constexpr char kTempPath[] = "/sleep.bmp.tmp";

// Moves the finished kTempPath to kPath. False leaves the old picture where it was, and kTempPath too.
bool replaceFromTemp();

// Makes a copy of the BMP at `path` the sleep picture. True without one when it is that picture already.
bool setFrom(const std::string& path);

}  // namespace SleepBmp
