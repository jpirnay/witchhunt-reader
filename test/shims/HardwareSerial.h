#pragma once

#include <string>

#include "Print.h"

class HWCDC : public Print {
 public:
  void begin(unsigned long) {}
  operator bool() const { return true; }

  size_t write(uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, size_t size) override {
    if (hostGone) return 0;
    if (keepSent) sent.append(reinterpret_cast<const char*>(data), size);
    return size;
  }
  void flush() override {}
  int available() { return static_cast<int>(input.size() - inputAt_); }
  int read() { return inputAt_ < input.size() ? static_cast<uint8_t>(input[inputAt_++]) : -1; }

  // For a test: what the host sent, what the reader answered (kept only when asked for), and a host that reads no more.
  std::string input;
  std::string sent;
  bool keepSent = false;
  bool hostGone = false;

 private:
  size_t inputAt_ = 0;
};

inline HWCDC Serial;
