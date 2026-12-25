#pragma once

#include <HeapFit.h>

#include <cstddef>
#include <cstdint>
#include <string>

// An answer from the network collected in a string. The server decides its length, and a string that cannot grow
// restarts the device, so every piece asks first.
namespace BoundedText {

// Appends `len` bytes to `out`. False, with `out` unchanged, when that would pass `maxBytes` or the heap has no block
// for it.
inline bool append(std::string& out, const uint8_t* data, const size_t len, const size_t maxBytes) {
  if (len == 0) return true;
  if (out.size() >= maxBytes || len > maxBytes - out.size()) return false;
  if (!heapReserveFor(out, len)) return false;
  out.append(reinterpret_cast<const char*>(data), len);
  return true;
}

}  // namespace BoundedText
