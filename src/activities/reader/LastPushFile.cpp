#include "LastPushFile.h"

#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <RecordFile.h>

#include <utility>

namespace LastPushFile {
namespace {

std::string pathIn(const std::string& bookCachePath) { return bookCachePath + "/kosync_push.bin"; }

// The encoded record is ~240 bytes, past what a loop-task frame should hold; one heap block for it.
struct Encoded {
  uint8_t bytes[LastPush::kMaxEncoded];
};

}  // namespace

Match matching(const std::string& bookCachePath, const std::string& documentHash, const std::string& remoteXPath,
               const std::optional<ProgressPpb> remotePercentage) {
  if (bookCachePath.empty() || documentHash.empty()) return {};
  const auto buffer = makeUniqueNoThrow<Encoded>();
  if (!buffer) {
    LOG_ERR("KOSync", "No memory to read the last push");
    return {RecordOwner::NotKnown, std::nullopt};
  }
  size_t size = 0;
  switch (RecordFile::read("KOSync", pathIn(bookCachePath), buffer->bytes, sizeof(buffer->bytes), size)) {
    case RecordFile::Read::Whole:
      break;
    case RecordFile::Read::None:
      return {};
    case RecordFile::Read::Unread:
      return {RecordOwner::NotKnown, std::nullopt};
  }
  auto last = LastPush::decode(buffer->bytes, size);
  if (!last) {
    LOG_ERR("KOSync", "The last push on the card is no record (%u bytes)", static_cast<unsigned>(size));
    return {RecordOwner::NotKnown, std::nullopt};
  }
  if (!remoteIsOurLastPush(*last, documentHash.c_str(), remoteXPath.c_str(), remotePercentage)) return {};
  return {RecordOwner::Us, std::move(last)};
}

RemoteRecordChoice liveRecord(const std::string& bookCachePath, const RemoteRecordChoice further,
                              const ServerRecord& primary, const ServerRecord& alternate) {
  const bool takesAlternate = further == RemoteRecordChoice::Alternate;
  const ServerRecord& taken = takesAlternate ? alternate : primary;
  const ServerRecord& other = takesAlternate ? primary : alternate;
  if (taken.timestamp <= 0 || other.timestamp <= taken.timestamp ||
      matching(bookCachePath, taken.documentHash, taken.xpath, taken.percentage).owner != RecordOwner::Us) {
    return further;
  }
  return takesAlternate ? RemoteRecordChoice::Primary : RemoteRecordChoice::Alternate;
}

void save(const std::string& bookCachePath, const std::optional<LastPush>& push) {
  if (bookCachePath.empty()) return;
  const std::string path = pathIn(bookCachePath);
  if (!push) {
    // Not exists(), which says no after a card error too: the push before would stay, and be taken for the last one.
    if (Storage.lookUp(path.c_str()) != HalStorage::Found::No && !Storage.remove(path.c_str())) {
      LOG_ERR("KOSync", "Could not remove %s", path.c_str());
    }
    return;
  }
  const auto buffer = makeUniqueNoThrow<Encoded>();
  if (buffer && RecordFile::write("KOSync", path, buffer->bytes, push->encode(buffer->bytes))) return;
  // The server has a push of ours that the card does not know. By the note before it, or by none, that record would be
  // another reader's, so the file is made one that is no record: not known whose (matching()).
  constexpr uint8_t noRecord = 0;
  const bool marked = RecordFile::write("KOSync", path, &noRecord, sizeof(noRecord));
  LOG_ERR("KOSync", "The last push is not noted%s", marked ? "" : ", and the one before stands for it");
}

}  // namespace LastPushFile
