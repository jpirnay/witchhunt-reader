#pragma once

#include <LastPushCache.h>

#include <optional>
#include <string>

// LastPush on the card: kosync_push.bin in the book's cache folder.
namespace LastPushFile {

// Our last push of the book, when the server's record (`remoteXPath` under `documentHash`, at `remotePercentage`) is
// exactly that.
std::optional<LastPush> matching(const std::string& bookCachePath, const std::string& documentHash,
                                 const std::string& remoteXPath, std::optional<ProgressPpb> remotePercentage);

// After a push that went through. nullopt (LastPush::make refused it) removes the record before, so that the file
// always holds the last push or nothing. A book opened without a saved place passes nullopt too.
void save(const std::string& bookCachePath, const std::optional<LastPush>& push);

}  // namespace LastPushFile
