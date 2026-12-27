#include "JsonFile.h"

#include <FailedSaves.h>
#include <HalStorage.h>
#include <JsonText.h>
#include <Logging.h>
#include <RecordFile.h>

#include <atomic>
#include <cstring>
#include <string>

namespace JsonFile {

namespace {

// Longer than any file the firmware saves this way; Storage.readFile()'s limit.
constexpr size_t MAX_SIZE = 50000;

// What became of one file's bytes.
enum class Bytes : uint8_t {
  Whole,
  None,
  TooLong,
  NoMemory,
  CardError,  // it is there, and does not open or read
  Unknown,    // the card does not say whether it is there
};

// The file's bytes into `out`, or only read through when that is null.
Bytes readBytes(const char* tag, const char* path, String* out) {
  switch (Storage.lookUpSaved(path)) {
    case HalStorage::Found::No:
      return Bytes::None;
    case HalStorage::Found::Unknown:
      return Bytes::Unknown;
    case HalStorage::Found::Yes:
      break;
  }
  HalFile file;
  if (!Storage.openFileForRead(tag, path, file)) return Bytes::CardError;
  const size_t size = file.fileSize();
  if (size == 0) return Bytes::None;
  if (size > MAX_SIZE) return Bytes::TooLong;
  if (out && !out->reserve(size)) return Bytes::NoMemory;
  char chunk[128];
  for (size_t done = 0; done < size;) {
    const size_t want = size - done < sizeof(chunk) ? size - done : sizeof(chunk);
    const int got = file.read(chunk, want);
    if (got <= 0) return Bytes::CardError;
    if (out && !out->concat(chunk, static_cast<unsigned>(got))) return Bytes::NoMemory;
    done += static_cast<size_t>(got);
  }
  return Bytes::Whole;
}

Loaded readOnce(const char* tag, const char* path, JsonDocument& doc) {
  doc.clear();
  String json;
  switch (readBytes(tag, path, &json)) {
    case Bytes::None:
      return Loaded::None;
    case Bytes::TooLong:
      LOG_ERR(tag, "%s not read: over %u bytes", path, static_cast<unsigned>(MAX_SIZE));
      return Loaded::Unread;
    case Bytes::NoMemory:
      LOG_ERR(tag, "%s not read: out of memory", path);
      return Loaded::Unread;
    case Bytes::CardError:
    case Bytes::Unknown:
      LOG_ERR(tag, "%s not read: card error", path);
      return Loaded::Unread;
    case Bytes::Whole:
      break;
  }
  const DeserializationError error = JsonText::parse(doc, json);
  if (!error) return Loaded::Yes;
  LOG_ERR(tag, "%s: %s", path, error.c_str());
  doc.clear();
  return error == DeserializationError::NoMemory ? Loaded::Unread : Loaded::Broken;
}

// The files load() was asked for and whether the store holds what they say. The stores load at the start, on one task;
// a later load or save can come from another (the sync worker), so the entries are atomic. One more than there are
// stores: a file past the end is not guarded, which is logged.
struct Guarded {
  std::atomic<const char*> path{nullptr};
  std::atomic<bool> unread{false};
};
#ifndef JSON_FILE_GUARDS
#define JSON_FILE_GUARDS 8  // the host tests, one process for many files, set more
#endif
Guarded guarded[JSON_FILE_GUARDS];

Guarded* guardOf(const char* path) {
  for (Guarded& entry : guarded) {
    const char* const at = entry.path.load(std::memory_order_acquire);
    if (at && strcmp(at, path) == 0) return &entry;
  }
  return nullptr;
}

void note(const char* tag, const char* path, const bool unread) {
  if (Guarded* const known = guardOf(path)) {
    // Once held, held: a load that fails later leaves the store as it was.
    if (!unread) known->unread.store(false, std::memory_order_release);
    return;
  }
  for (Guarded& entry : guarded) {
    if (entry.path.load(std::memory_order_acquire)) continue;
    entry.unread.store(unread, std::memory_order_release);
    entry.path.store(path, std::memory_order_release);
    return;
  }
  LOG_ERR(tag, "No room to guard %s", path);
}

// Whether `path`, which could not be read, is out of the way of a new file: its content cannot be read now either, or
// is too long to read, and it has been moved aside.
bool clearTheWay(const char* tag, const char* path) {
  Bytes now = readBytes(tag, path, nullptr);
  // An open that fails for want of memory looks the same, and passes sooner than a bad sector.
  if (now == Bytes::CardError) now = readBytes(tag, path, nullptr);
  switch (now) {
    case Bytes::Whole:
      LOG_ERR(tag, "%s not saved: it could not be read before and can now, so it stands", path);
      return false;
    case Bytes::NoMemory:
    case Bytes::Unknown:  // the card fails as a whole: that says nothing about this file
      return false;
    case Bytes::None:
      return true;
    case Bytes::TooLong:
    case Bytes::CardError:
      break;
  }
  return RecordFile::setAside(tag, path);
}

// Whether save() may write `path`: see JsonFile.h.
bool mayWrite(const char* tag, const char* path) {
  Guarded* const entry = guardOf(path);
  if (!entry || !entry->unread.load(std::memory_order_acquire)) return true;
  if (!clearTheWay(tag, path)) return false;
  entry->unread.store(false, std::memory_order_release);
  return true;
}

// A String as a Print, so the document is written by the firmware's one Print serializer
// (JsonText::write) instead of ArduinoJson's String writer, a serializer of its own. Buffered as that
// writer is, because a String grows by one realloc per append. An append the heap refuses is dropped,
// and serializeWhole()'s length check reports it.
class StringPrint final : public Print {
 public:
  explicit StringPrint(String& out) : out_(out) {}
  ~StringPrint() override { flush(); }
  StringPrint(const StringPrint&) = delete;
  StringPrint& operator=(const StringPrint&) = delete;

  size_t write(const uint8_t c) override {
    if (used_ == sizeof(buffer_)) flush();
    buffer_[used_++] = static_cast<char>(c);
    return 1;
  }
  void flush() override {
    if (used_ > 0) out_.concat(buffer_, used_);
    used_ = 0;
  }

 private:
  String& out_;
  char buffer_[32] = {};
  unsigned used_ = 0;
};

}  // namespace

bool serializeWhole(const char* tag, const char* path, const JsonDocument& doc, String& out) {
  if (doc.overflowed()) {
    LOG_ERR(tag, "%s not saved: JSON document out of memory", path);
    return false;
  }
  const size_t expected = JsonText::measure(doc);
  {
    StringPrint sink(out);
    JsonText::write(doc, sink);
  }
  if (out.length() != expected) {
    LOG_ERR(tag, "%s not saved: %u of %u bytes of JSON fitted", path, static_cast<unsigned>(out.length()),
            static_cast<unsigned>(expected));
    return false;
  }
  return true;
}

Loaded read(const char* tag, const char* path, JsonDocument& doc) {
  Loaded result = readOnce(tag, path, doc);
  if (result == Loaded::Unread) result = readOnce(tag, path, doc);
  return result;
}

Loaded load(const char* tag, const char* path, JsonDocument& doc) {
  const Loaded result = read(tag, path, doc);
  note(tag, path, result == Loaded::Unread);
  return result;
}

bool readToChange(const char* tag, const char* path, JsonDocument& doc) {
  return read(tag, path, doc) != Loaded::Unread || clearTheWay(tag, path);
}

bool save(const char* tag, const char* path, const JsonDocument& doc) {
  String json;
  if (!serializeWhole(tag, path, doc, json)) return false;
  if (mayWrite(tag, path) && Storage.writeFile(path, json)) return true;
  FailedSaves::note();
  return false;
}

}  // namespace JsonFile
