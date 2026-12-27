#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

// What WebDAVHandler.cpp, UploadStallTolerance.h and HttpFileStreamer.h touch of the framework's NetworkClient. What
// the client sent is waiting in full; reading past it is a read that timed out.
class NetworkClient {
 public:
  void setTimeout(unsigned long) {}
  void clear() {}
  void stop() { stopped = true; }
  bool stopped = false;

  void receive(std::string bytes) { waiting_ = std::move(bytes); }
  size_t readBytes(uint8_t* buffer, const size_t length) {
    const size_t count = std::min(length, waiting_.size());
    std::copy_n(waiting_.begin(), count, buffer);
    waiting_.erase(0, count);
    return count;
  }
  // As Stream's: the terminator is taken off and not returned; a timeout ends the read as well.
  size_t readBytesUntil(const char terminator, char* buffer, const size_t length) {
    size_t count = 0;
    while (count < length && !waiting_.empty()) {
      const char c = waiting_.front();
      waiting_.erase(0, 1);
      if (c == terminator) break;
      buffer[count++] = c;
    }
    return count;
  }

 private:
  std::string waiting_;
};
