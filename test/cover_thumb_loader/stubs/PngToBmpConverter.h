#pragma once

#include <cstdint>

class PngDecodeSession {
 public:
  enum class Status { Running, Done, Error };
  Status continueRows(uint32_t rows);
};
