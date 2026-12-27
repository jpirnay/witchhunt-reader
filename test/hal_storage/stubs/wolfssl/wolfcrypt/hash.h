#pragma once

// Host stand-in for wolfCrypt's one-shot SHA-256, for the key of a cache folder in a test. NOT SHA-256: some 32 bytes
// that depend on every byte of the input (FNV-1a, once for each byte of the hash), since this target links no OpenSSL.

#include <cstdint>

inline int wc_Sha256Hash(const uint8_t* data, const uint32_t len, uint8_t* hash) {
  for (uint32_t i = 0; i < 32; ++i) {
    uint32_t h = 2166136261u ^ i;
    for (uint32_t j = 0; j < len; ++j) h = (h ^ data[j]) * 16777619u;
    hash[i] = static_cast<uint8_t>(h ^ (h >> 16));
  }
  return 0;
}
