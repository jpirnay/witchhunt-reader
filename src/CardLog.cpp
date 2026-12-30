#include "CardLog.h"

#if LOG_TO_CARD

#include <Arduino.h>
#include <HalStorage.h>
#include <Logging.h>

#include <cstdio>

#include "SystemStatus.h"

namespace {

constexpr const char* kFolder = "/logs";
constexpr size_t kWriteAtBytes = 2048;
constexpr unsigned long kWriteEveryMs = 2000;
constexpr size_t kMaxFileBytes = 2UL * 1024UL * 1024UL;  // then the session goes on in the next file
constexpr unsigned kMaxRemovedPerFile = 40;              // what is left over goes with the next one
constexpr int kMaxFailures = 5;                          // a card that takes nothing is left alone until the next boot

char path[32] = "";
char chunk[512];
unsigned long lastWriteMs = 0;
int failures = 0;

void nameOf(const unsigned number, char* out, const size_t size) {
  snprintf(out, size, "%s/log-%05u.txt", kFolder, number);
}

// Picks the file after the newest one there is, and removes those that are too old by now. False when the card does
// not answer.
bool openSession() {
  Storage.mkdir(kFolder);
  unsigned newest = 0;
  unsigned oldest = 0;
  {
    HalFile folder = Storage.open(kFolder);
    if (!folder || !folder.isDirectory()) return false;
    for (HalFile file = folder.openNextFile(); file; file = folder.openNextFile()) {
      char name[32];
      unsigned number = 0;
      file.getName(name, sizeof(name));
      if (sscanf(name, "log-%5u.txt", &number) != 1 || number == 0) continue;
      if (number > newest) newest = number;
      if (oldest == 0 || number < oldest) oldest = number;
    }
  }
  const unsigned number = newest + 1;
  unsigned removed = 0;
  for (unsigned old = oldest; old != 0 && old + card_log::kSessions <= number && removed < kMaxRemovedPerFile; ++old) {
    char oldPath[sizeof(path)];
    nameOf(old, oldPath, sizeof(oldPath));
    if (Storage.exists(oldPath)) Storage.remove(oldPath);
    ++removed;
  }
  nameOf(number, path, sizeof(path));
  return true;
}

bool writeWaiting() {
  const bool fresh = path[0] == '\0';
  if (fresh && !openSession()) return false;
  // Never emptied: should the folder have been read short, an older session is added to, not lost.
  HalFile file = Storage.open(path, O_WRONLY | O_CREAT | O_APPEND);
  if (!file) return false;
  if (fresh) {
    const int len = snprintf(chunk, sizeof(chunk), "== %s, version %s, commit %s, the last %u sessions are kept ==\n",
                             path, SystemStatus::firmwareVersion(), SystemStatus::gitCommit(), card_log::kSessions);
    if (len > 0) file.write(reinterpret_cast<const uint8_t*>(chunk), static_cast<size_t>(len));
  }
  bool ok = true;
  // Lines that come in meanwhile wait for the next time, so a busy task cannot hold the loop here.
  for (size_t left = spooledLogBytes(); left != 0 && ok;) {
    const size_t len = takeSpooledLog(chunk, left < sizeof(chunk) ? left : sizeof(chunk));
    if (len == 0) break;
    ok = file.write(reinterpret_cast<const uint8_t*>(chunk), len) == len;
    left -= len;
  }
  const bool full = file.fileSize() >= kMaxFileBytes;
  ok = file.close() && ok;
  if (full) path[0] = '\0';
  return ok;
}

}  // namespace

namespace card_log {

void flush() {
  if (failures >= kMaxFailures || spooledLogBytes() == 0 || !Storage.ready()) return;
  failures = writeWaiting() ? 0 : failures + 1;
  lastWriteMs = millis();
}

void service() {
  if (spooledLogBytes() < kWriteAtBytes && millis() - lastWriteMs < kWriteEveryMs) return;
  flush();
}

}  // namespace card_log

#else

namespace card_log {
void service() {}
void flush() {}
}  // namespace card_log

#endif
