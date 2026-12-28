#pragma once

#include <cstdint>

class CoverThumbSession {
 public:
  enum class Status : uint8_t { Running, Done, Error };
  Status continueSteps(uint16_t units);
};
