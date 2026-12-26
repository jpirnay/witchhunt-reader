#include "LastPushFile.h"

#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>

namespace LastPushFile {
namespace {

std::string pathIn(const std::string& bookCachePath) { return bookCachePath + "/kosync_push.bin"; }

// The encoded record is ~240 bytes, past what a loop-task frame should hold; one heap block for it.
struct Encoded {
  uint8_t bytes[LastPush::kMaxEncoded];
};

}  // namespace

std::optional<LastPush> matching(const std::string& bookCachePath, const std::string& documentHash,
                                 const std::string& remoteXPath, const std::optional<ProgressPpb> remotePercentage) {
  if (bookCachePath.empty() || documentHash.empty()) return std::nullopt;
  const std::string path = pathIn(bookCachePath);
  if (!Storage.exists(path.c_str())) return std::nullopt;
  const auto buffer = makeUniqueNoThrow<Encoded>();
  if (!buffer) return std::nullopt;
  FsFile f;
  if (!Storage.openFileForRead("KOSync", path, f)) return std::nullopt;
  const int size = f.read(buffer->bytes, sizeof(buffer->bytes));
  f.close();
  auto last = LastPush::decode(buffer->bytes, size > 0 ? static_cast<size_t>(size) : 0);
  if (last && !remoteIsOurLastPush(*last, documentHash.c_str(), remoteXPath.c_str(), remotePercentage)) last.reset();
  return last;
}

RemoteRecordChoice liveRecord(const std::string& bookCachePath, const RemoteRecordChoice further,
                              const ServerRecord& primary, const ServerRecord& alternate) {
  const bool takesAlternate = further == RemoteRecordChoice::Alternate;
  const ServerRecord& taken = takesAlternate ? alternate : primary;
  const ServerRecord& other = takesAlternate ? primary : alternate;
  if (taken.timestamp <= 0 || other.timestamp <= taken.timestamp ||
      !matching(bookCachePath, taken.documentHash, taken.xpath, taken.percentage)) {
    return further;
  }
  return takesAlternate ? RemoteRecordChoice::Primary : RemoteRecordChoice::Alternate;
}

void save(const std::string& bookCachePath, const std::optional<LastPush>& push) {
  if (bookCachePath.empty()) return;
  const std::string path = pathIn(bookCachePath);
  if (!push) {
    if (Storage.exists(path.c_str())) Storage.remove(path.c_str());
    return;
  }
  const auto buffer = makeUniqueNoThrow<Encoded>();
  if (!buffer) return;
  const size_t size = push->encode(buffer->bytes);
  FsFile f;
  if (!Storage.openFileForWrite("KOSync", path, f)) {
    LOG_ERR("KOSync", "Could not write the last-push cache: %s", path.c_str());
    return;
  }
  f.write(buffer->bytes, size);
  f.close();
}

}  // namespace LastPushFile
