#pragma once

#include <LastPushCache.h>
#include <ProgressComparison.h>

#include <cstdint>
#include <optional>
#include <string>

// LastPush on the card: kosync_push.bin in the book's cache folder.
namespace LastPushFile {

struct Match {
  RecordOwner owner = RecordOwner::AnotherReader;
  std::optional<LastPush> push;  // our last push, when the record is that
};

// Whose the server's record (`remoteXPath` under `documentHash`, at `remotePercentage`) is: ours when it is exactly our
// last push. Not known after a card error, and for a file that is no record: it says that something was pushed, not
// what. Taken for another reader's then, our own record moved a reader who had gone back.
Match matching(const std::string& bookCachePath, const std::string& documentHash, const std::string& remoteXPath,
               std::optional<ProgressPpb> remotePercentage);

// The server's record under one document id. `timestamp` is the server's own, in seconds; 0 when it sent none.
struct ServerRecord {
  const std::string& documentHash;
  const std::string& xpath;
  std::optional<ProgressPpb> percentage;
  int64_t timestamp;
};

// Which of the book's records under its two document ids a sync goes by. The further one (selectRemoteRecord()), unless
// that is our own last push and the other came to the server later: ours moves nobody (keptPlace()), and the place of
// another reader that went on since would not be looked at.
RemoteRecordChoice liveRecord(const std::string& bookCachePath, RemoteRecordChoice further, const ServerRecord& primary,
                              const ServerRecord& alternate);

// After a push that went through. nullopt (LastPush::make refused it) removes the record before, so that the file
// always holds the last push or nothing. A book opened without a saved place passes nullopt too. A push that cannot be
// written leaves a file that is no record.
void save(const std::string& bookCachePath, const std::optional<LastPush>& push);

}  // namespace LastPushFile
