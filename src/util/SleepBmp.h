#pragma once

#include <string>

// /sleep.bmp, the one picture the Custom sleep screen shows before any other, replaced without ever losing the old one
// to a copy that fails.
namespace SleepBmp {

inline constexpr char kPath[] = "/sleep.bmp";
inline constexpr char kTempPath[] = "/sleep.bmp.tmp";
// Where the old picture waits while the new one moves in. A name of the firmware's own: "/sleep.bmp.bak" may be the
// user's.
inline constexpr char kAsidePath[] = "/.sleep.bmp.old";

// Moves the finished kTempPath to kPath. False leaves the old picture where it was, and kTempPath too.
bool replaceFromTemp();

// Puts the old picture back that a power cut in replaceFromTemp() left aside, where there is none at kPath. True when
// it did.
bool recover();

// Makes a copy of the BMP at `path` the sleep picture. True without one when it is that picture already.
bool setFrom(const std::string& path);

}  // namespace SleepBmp
