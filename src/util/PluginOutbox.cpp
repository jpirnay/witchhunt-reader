#include "PluginOutbox.h"

#include <FileReplace.h>
#include <HalStorage.h>
#include <Logging.h>

#include <cstdint>
#include <cstring>

#include "PluginEventCore.h"

namespace plugin_events {

namespace {

enum class Copied : uint8_t { Yes, Unreadable, Unwritable };

// Writes the whole lines among the last `keep` bytes of `from` to `to`. Read from there on and passed on piece by
// piece, so a queue of any length costs the same.
Copied copyNewestLines(HalFile& from, const size_t keep, HalFile& to) {
  // One byte earlier: a line that starts just where the rest does is whole.
  if (!from.seekSet(from.fileSize() - keep - 1)) return Copied::Unreadable;
  char buf[256];
  bool inLine = false;  // past the end of the line the rest starts in
  size_t left = keep + 1;
  while (left > 0) {
    const int got = from.read(buf, left < sizeof(buf) ? left : sizeof(buf));
    if (got <= 0) return Copied::Unreadable;
    left -= static_cast<size_t>(got);
    const char* text = buf;
    size_t bytes = static_cast<size_t>(got);
    if (!inLine) {
      const auto* end = static_cast<const char*>(memchr(buf, '\n', bytes));
      if (end == nullptr) continue;
      inLine = true;
      text = end + 1;
      bytes -= static_cast<size_t>(text - buf);
    }
    if (bytes > 0 && to.write(reinterpret_cast<const uint8_t*>(text), bytes) != bytes) return Copied::Unwritable;
  }
  return Copied::Yes;
}

bool writeLines(HalFile& file, const std::string_view lines) {
  return file.write(reinterpret_cast<const uint8_t*>(lines.data()), lines.size()) == lines.size();
}

}  // namespace

bool outboxExists(const std::string& path) {
  return Storage.exists(path.c_str()) || FileReplace::recover(path.c_str());
}

void removeOutbox(const std::string& path) {
  if (!FileReplace::removeOwn(path.c_str())) {
    LOG_ERR("PEVT", "cannot remove %s", path.c_str());
  }
}

bool appendToOutbox(const std::string& path, const std::string& line) {
  // A new queue beside one set aside would make the next replaceOwn() remove that one. A second look: an error is often
  // gone by then, and the queue is there after all.
  if (!outboxExists(path) && Storage.lookUp(path.c_str()) != HalStorage::Found::Yes &&
      !FileReplace::isMissing(path.c_str())) {
    LOG_ERR("PEVT", "%s may be there and cannot be had", path.c_str());
    return false;
  }
  {
    HalFile file = Storage.open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND);
    if (!file) {
      LOG_ERR("PEVT", "cannot open %s", path.c_str());
      return false;
    }
    if (file.fileSize() <= kMaxOutboxBytes) {
      // A short write leaves a torn line, which the drain drops as corrupt together with the next: no wedged queue.
      const bool written = writeLines(file, line);
      if (!written) {
        LOG_ERR("PEVT", "short write to %s", path.c_str());
      }
      return file.close() && written;
    }
    file.close();
  }

  // Into a sibling first, so a failed write leaves the queue as it was.
  const std::string tmp = path + ".tmp";
  HalFile to;
  Copied copied = Copied::Unreadable;
  for (int attempt = 0; attempt < 2 && copied == Copied::Unreadable; attempt++) {  // an error is often gone at the next
    if (to) to.close();
    HalFile from;
    if (!Storage.openFileForRead("PEVT", path, from) || !Storage.openFileForWrite("PEVT", tmp, to)) return false;
    copied = copyNewestLines(from, kMaxOutboxBytes - line.size(), to);
    from.close();
  }
  if (copied == Copied::Unreadable) {
    // The drain reads the queue whole, so this one is never sent; kept, it would take in no event either.
    LOG_ERR("PEVT", "%s cannot be read: started anew", path.c_str());
    to.close();
    if (Storage.openFileForWrite("PEVT", tmp, to)) copied = Copied::Yes;
  }
  bool written = copied == Copied::Yes && writeLines(to, line);
  if (to) written = to.close() && written;
  if (!written || !FileReplace::replaceOwn(tmp.c_str(), path.c_str())) {
    Storage.remove(tmp.c_str());
    LOG_ERR("PEVT", "no room made in %s", path.c_str());
    return false;
  }
  LOG_INF("PEVT", "%s was over %u bytes: its oldest events went", path.c_str(), static_cast<unsigned>(kMaxOutboxBytes));
  return true;
}

bool rewriteOutbox(const std::string& path, const std::string_view kept, const std::string_view added) {
  const std::string tmp = path + ".tmp";
  HalFile file;
  bool written = Storage.openFileForWrite("PEVT", tmp, file);
  written = written && writeLines(file, kept) && writeLines(file, added);
  if (file) written = file.close() && written;
  if (!written || !FileReplace::replaceOwn(tmp.c_str(), path.c_str())) {
    Storage.remove(tmp.c_str());
    LOG_ERR("PEVT", "%s: rewrite failed", path.c_str());
    return false;
  }
  return true;
}

}  // namespace plugin_events
