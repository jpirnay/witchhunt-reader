#pragma once

#include <HalStorage.h>

#include <cstdint>
#include <string>

// The pictures of the Custom sleep screen: the BMP and PNG files of /.sleep and /sleep, the two folders alike.
//
// Chosen in one pass over the folders, holding a candidate or two and never a list: the card decides how many there
// are. A list of all their names and paths restarted an X3 or X4 with some hundred pictures each time it was to sleep.
namespace SleepPictures {

enum class Order : uint8_t { ByName, Random };

// The end of the name of a BMP's kept rows, ".<picture>.t<n>[m].rows" beside it (BitmapRowCache.h).
inline constexpr char kRowCacheSuffix[] = ".rows";

// Whether a BMP can be shown, told from the open file. A PNG is only known to be good once it is decoded.
using BmpCheck = bool (*)(HalFile& file);

// The path of the picture to show after `last` ("": none was shown yet), empty when there is none.
// ByName: the next one by path, from the front again after the last; `last` need not be there any more.
// Random: any of them, each as likely as the others, but not `last` unless it is the only one.
//
// Looks after one of the kept rows (BitmapRowCache.h) it met, and removes them if their picture is gone.
std::string pick(Order order, const std::string& last, BmpCheck isGoodBmp);

}  // namespace SleepPictures
